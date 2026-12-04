#include <linux/compiler.h>
#include <linux/errno.h>
#include <linux/kallsyms.h>
#include <linux/kernel.h>
#include <linux/lsm_hooks.h>
#include <linux/mutex.h>
#include <linux/module.h>
#include <linux/kthread.h>
#include <linux/err.h>
#include <linux/rcupdate.h>
#include <linux/string.h>

#include "infra/symbol_resolver.h"
#include "hook/lsm_hook.h"
#include "hook/patch_memory.h"
#include "klog.h" // IWYU pragma: keep
#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 12, 0)
#include "linux/static_call.h"
#endif
struct ksu_lsm_hook_entry {
    struct ksu_lsm_hook *hook;
};

static DEFINE_MUTEX(ksu_lsm_hook_lock);
static struct ksu_lsm_hook_entry ksu_lsm_hook_entries[16];
static int ksu_lsm_hook_count;

static bool ksu_lsm_hook_is_tracked(struct ksu_lsm_hook *hook)
{
    int i;

    for (i = 0; i < ksu_lsm_hook_count; i++) {
        if (ksu_lsm_hook_entries[i].hook == hook)
            return true;
    }

    return false;
}

static int ksu_lsm_hook_track(struct ksu_lsm_hook *hook)
{
    if (ksu_lsm_hook_is_tracked(hook))
        return 0;

    if (ksu_lsm_hook_count >= ARRAY_SIZE(ksu_lsm_hook_entries)) {
        pr_err("lsm_hook: tracking table full, cannot record %s\n", hook->head_name ?: "unknown");
        return -ENOSPC;
    }

    ksu_lsm_hook_entries[ksu_lsm_hook_count++].hook = hook;
    return 0;
}

static void ksu_lsm_hook_untrack(struct ksu_lsm_hook *hook)
{
    int i;

    for (i = 0; i < ksu_lsm_hook_count; i++) {
        if (ksu_lsm_hook_entries[i].hook != hook)
            continue;

        ksu_lsm_hook_entries[i] = ksu_lsm_hook_entries[--ksu_lsm_hook_count];
        return;
    }
}

static int ksu_lsm_hook_patch_slot(void **slot, void *value)
{
    void *patched = value;
    int ret;

    ret = ksu_patch_text(slot, &patched, sizeof(patched), KSU_PATCH_TEXT_FLUSH_DCACHE);
    if (!ret)
        smp_wmb();

    return ret;
}

#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 12, 0)
static int ksu_lsm_hook_update_scall(struct lsm_static_call *scall, void *value)
{
    if (!scall || !scall->key || !scall->trampoline)
        return -EINVAL;

    __static_call_update(scall->key, scall->trampoline, value);
    smp_wmb();
    return 0;
}
#endif

typedef void (*ksu_synchronize_rcu_tasks_t)(void);

static ksu_synchronize_rcu_tasks_t ksu_lsm_hook_get_tasks_sync(void)
{
    static ksu_synchronize_rcu_tasks_t sync_fn;
    unsigned long addr;

    sync_fn = READ_ONCE(sync_fn);
    if (sync_fn)
        return sync_fn;

    addr = find_kernel_symbol_exact("synchronize_rcu_tasks");
    if (!addr)
        return NULL;

    sync_fn = (ksu_synchronize_rcu_tasks_t)addr;
    WRITE_ONCE(*(ksu_synchronize_rcu_tasks_t *)&sync_fn, sync_fn);
    return sync_fn;
}

#ifdef MODULE
/*
 * The callback grace period is completed by the caller before this thread is
 * queued. This second tasks-RCU grace period waits for the unhook caller itself
 * to leave module text before dropping the final module reference.
 */
static int ksu_lsm_hook_module_put_thread(void *unused)
{
    ksu_synchronize_rcu_tasks_t sync_fn = ksu_lsm_hook_get_tasks_sync();

    if (!sync_fn)
        return -ENOSYS;

    sync_fn();
#ifdef module_put_and_kthread_exit
    module_put_and_kthread_exit(0);
#else
    module_put_and_exit(0);
#endif
}

static int ksu_lsm_hook_queue_module_put(void)
{
    struct task_struct *task;

    if (!ksu_lsm_hook_get_tasks_sync())
        return -EOPNOTSUPP;

    task = kthread_run(ksu_lsm_hook_module_put_thread, NULL, "ksu_lsm_put");
    return IS_ERR(task) ? PTR_ERR(task) : 0;
}
#endif

int ksu_lsm_hook(struct ksu_lsm_hook *hook)
{
    int ret = 0;
#ifdef MODULE
    bool release_module = false;
#endif
    struct security_hook_list *entry;
    void *target;
    const char *target_name;
#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 12, 0)
    static unsigned long scalls_addr = 0;
    struct lsm_static_call *scalls = NULL;
    struct security_hook_list *selected_entry = NULL;
    struct lsm_static_call *selected_scall = NULL;
    void **selected_slot = NULL;
    void *selected_origin = NULL;
    size_t i;
#else
    unsigned long heads_addr;
    struct hlist_head *head;
    struct security_hook_list *selected_entry = NULL;
    void **selected_slot = NULL;
    void *selected_origin = NULL;
#endif

    if (!hook || !hook->replacement)
        return -EINVAL;

    mutex_lock(&ksu_lsm_hook_lock);

    if (hook->entry || hook->callback_detached || hook->module_ref_held) {
        ret = -EALREADY;
        goto out_unlock;
    }

#ifdef MODULE
    /* Pin before symbol resolution or table traversal can race module unload. */
    if (!try_module_get(THIS_MODULE)) {
        ret = -ENODEV;
        goto out_unlock;
    }
    hook->module_ref_held = true;
    release_module = true;
#endif

    target_name = hook->target_name;
    if (!target_name) {
        pr_err("lsm_hook: hook %s: target_name is required\n", hook->head_name ?: "unknown");
        ret = -EINVAL;
        goto out_unlock;
    }

    target = hook->original;
    if (!target)
        target = ksu_resolve_symbol_for_functable_hook(target_name);
    if (!target) {
        pr_err("lsm_hook: failed to resolve target for %s\n", hook->head_name ?: "unknown");
        ret = -ENOENT;
        goto out_unlock;
    }
    pr_info("target: 0x%lx %pSb\n", (unsigned long)target, target);

#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 12, 0)
    if (!scalls_addr)
        scalls_addr = find_kernel_symbol_exact("static_calls_table");
    if (!scalls_addr) {
        pr_err("lsm_hook: failed to resolve static_calls_table\n");
        ret = -ENOSYS;
        goto out_unlock;
    }

    /*
     * This adapter dereferences kernel-private data. Require an exact runtime
     * symbol size match instead of falling back to a guessed table size.
     */
    {
        unsigned long sym_size = 0;

        if (!kallsyms_lookup_size_offset(scalls_addr, &sym_size, NULL) ||
            sym_size != sizeof(struct lsm_static_calls_table) ||
            sizeof(struct lsm_static_calls_table) != 40320 ||
            sizeof(struct lsm_static_call) != 32 ||
            offsetof(struct lsm_static_call, key) != 0 ||
            offsetof(struct lsm_static_call, trampoline) != 8 ||
            offsetof(struct lsm_static_call, hl) != 16 ||
            offsetof(struct lsm_static_call, active) != 24 ||
            sizeof(struct security_hook_list) != 24 ||
            offsetof(struct security_hook_list, scalls) != 0 ||
            offsetof(struct security_hook_list, hook) != 8 ||
            offsetof(struct security_hook_list, lsmid) != 16) {
            pr_err("lsm_hook: static_calls_table size mismatch (runtime=%lu build=%zu)\n",
                   sym_size, sizeof(struct lsm_static_calls_table));
            ret = -EOPNOTSUPP;
            goto out_unlock;
        }
    }

    /* The previous flat-table offset arithmetic was not layout-safe. */
    if (hook->offset) {
        pr_err("lsm_hook: non-zero offsets are unsupported on 6.12+\n");
        ret = -EOPNOTSUPP;
        goto out_unlock;
    }

    if (hook->head_size != 160 ||
        hook->head_size % sizeof(struct lsm_static_call) ||
        hook->head_offset % hook->head_size ||
        hook->head_offset > sizeof(struct lsm_static_calls_table) ||
        hook->head_size > sizeof(struct lsm_static_calls_table) - hook->head_offset ||
        hook->hook_offset > sizeof(struct security_hook_list) - sizeof(void *) ||
        hook->hook_offset % __alignof__(void *)) {
        pr_err("lsm_hook: invalid hook layout for %s\n", hook->head_name ?: "unknown");
        ret = -EINVAL;
        goto out_unlock;
    }

    scalls = (struct lsm_static_call *)(scalls_addr + hook->head_offset);
    for (i = 0; i < hook->head_size / sizeof(struct lsm_static_call); i++) {
        struct lsm_static_call *scall = &scalls[i];
        void **slot;
        void *current_origin;
        int j;

        entry = READ_ONCE(scall->hl);
        if (!entry)
            continue;
        if (READ_ONCE(entry->scalls) != scalls) {
            pr_err("lsm_hook: hook-list back-pointer mismatch for %s\n",
                   hook->head_name ?: "unknown");
            ret = -EINVAL;
            goto out_unlock;
        }

        slot = (void **)((char *)entry + hook->hook_offset);
        current_origin = READ_ONCE(*slot);

        if (current_origin == hook->replacement) {
            ret = -EALREADY;
            goto out_unlock;
        }

        /* Never replace a callback already owned by another descriptor. */
        for (j = 0; j < ksu_lsm_hook_count; j++) {
            struct ksu_lsm_hook *tracked = ksu_lsm_hook_entries[j].hook;

            if (tracked->entry == entry && tracked->hook_offset == hook->hook_offset &&
                tracked->replacement == current_origin) {
                pr_err("lsm_hook: %s conflicts with an already tracked callback\n",
                       hook->head_name ?: "unknown");
                ret = -EBUSY;
                goto out_unlock;
            }
        }

        if (current_origin != target)
            continue;

        if (!scall->key || !scall->trampoline || !scall->active) {
            pr_err("lsm_hook: incomplete static-call metadata for %s\n",
                   hook->head_name ?: "unknown");
            ret = -EINVAL;
            goto out_unlock;
        }

        /*
         * The callback slot and static-call key are two representations of
         * the same active LSM callback. Refuse to repair or overwrite a
         * pre-existing divergence: its original execution target is unknown.
         */
        if (READ_ONCE(scall->key->func) != current_origin) {
            pr_err("lsm_hook: callback/static-call target mismatch for %s\n",
                   hook->head_name ?: "unknown");
            ret = -EUCLEAN;
            goto out_unlock;
        }

        selected_entry = entry;
        selected_scall = scall;
        selected_slot = slot;
        selected_origin = current_origin;
        break;
    }

    if (!selected_scall) {
        pr_err("lsm_hook: target %s not found in head %s\n", target_name, hook->head_name ?: "unknown");
        ret = -ENOENT;
        goto out_unlock;
    }

    ret = ksu_lsm_hook_track(hook);
    if (ret) {
        pr_err("lsm_hook: too many hooks to track: %d\n", ret);
#ifdef MODULE
        hook->module_ref_held = false;
        release_module = true;
#endif
        goto out_unlock;
    }

    ret = ksu_lsm_hook_patch_slot(selected_slot, hook->replacement);
    if (ret) {
#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 12, 0)
        if (READ_ONCE(*selected_slot) == hook->replacement) {
            hook->entry = selected_entry;
            hook->scall = selected_scall;
            hook->original = selected_origin;
#ifdef MODULE
            release_module = false;
#endif
            pr_crit("lsm_hook: patch reported failure after publishing %s; retaining hook tracking and module pin\n",
                    hook->head_name ?: "unknown");
            ret = -EFAULT;
            goto out_unlock;
        }
#else
        if (READ_ONCE(*selected_slot) == (selected_origin ? hook->replacement : &hook->list)) {
            hook->entry = selected_entry;
            hook->original = selected_origin;
#ifdef MODULE
            release_module = false;
#endif
            pr_crit("lsm_hook: patch reported failure after publishing %s; retaining hook tracking and module pin\n",
                    hook->head_name ?: "unknown");
            ret = -EFAULT;
            goto out_unlock;
        }
#endif
        pr_err("lsm_hook: failed to patch %s: %d\n", hook->head_name ?: "unknown", ret);
        ret = -EFAULT;
        goto out_untrack;
    }

#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 12, 0)
    ret = ksu_lsm_hook_update_scall(selected_scall, hook->replacement);
    if (ret) {
        int rollback_ret = ksu_lsm_hook_patch_slot(selected_slot, selected_origin);

        if (rollback_ret) {
            /* The callback may still reach module text: retain tracking and pin. */
            hook->entry = selected_entry;
            hook->scall = selected_scall;
            hook->original = selected_origin;
#ifdef MODULE
            release_module = false;
#endif
            pr_err("lsm_hook: rollback failed (%d); keeping callback module pinned\n",
                   rollback_ret);
            goto out_unlock;
        }
        goto out_untrack;
    }
#endif

    if (!selected_origin)
        static_branch_enable(selected_scall->active);

    hook->entry = selected_entry;
    hook->scall = selected_scall;
    hook->original = selected_origin;
    pr_info("lsm_hook: patched %s hook slot %px from %px to %px\n", hook->head_name ?: "unknown", selected_slot,
            selected_origin, hook->replacement);
#else
    heads_addr = find_kernel_symbol_exact("security_hook_heads");
    if (!heads_addr) {
        pr_err("lsm_hook: failed to resolve security_hook_heads\n");
        ret = -ENOENT;
        goto out_unlock;
    }
    unsigned long heads_size = sizeof(struct security_hook_heads);
    if (!kallsyms_lookup_size_offset(heads_addr, &heads_size, NULL)) {
        pr_warn("lookup head size failed");
    }

    head = (struct hlist_head *)heads_addr;
    struct hlist_head *head_end = (struct hlist_head *)(heads_addr + heads_size);
    pr_info("heads_addr 0x%lx head_offset 0x%lx heads_size %ld hook_offset 0x%lx\n", (unsigned long)heads_addr,
            hook->head_offset, heads_size, hook->hook_offset);

    for (; head < head_end; head++) {
        hlist_for_each_entry (entry, head, list) {
            void **slot = (void **)((char *)entry + hook->hook_offset);
            void *current_origin = READ_ONCE(*slot);
            int j;
            for (j = 0; j < ksu_lsm_hook_count; j++) {
                if (ksu_lsm_hook_entries[j].hook->replacement == current_origin) {
                    current_origin = ksu_lsm_hook_entries[j].hook->original;
                    break;
                }
            }
            if (current_origin == hook->replacement) {
                ret = -EALREADY;
                goto out_unlock;
            }
            if (current_origin == target) {
                pr_info("found %s (target %s) at head offset %ld (provided %ld)\n", hook->head_name, hook->target_name,
                        (unsigned long)head - heads_addr, hook->head_offset);
                selected_entry = entry;
                selected_slot = slot;
                selected_origin = current_origin;
                break;
            }
        }
        if (selected_entry) {
            if (hook->offset) {
                head += hook->offset;
                if (head < (struct hlist_head *)heads_addr || head >= head_end) {
                    pr_err("invalid offset\n");
                    ret = -EINVAL;
                    goto out_unlock;
                }
                // just check if already hooked
                hlist_for_each_entry (entry, head, list) {
                    void **slot = (void **)((char *)entry + hook->hook_offset);
                    void *current_origin = READ_ONCE(*slot);
                    if (current_origin == hook->replacement) {
                        ret = -EALREADY;
                        goto out_unlock;
                    }
                }
                if (head->first) {
                    selected_entry = hlist_entry(head->first, struct security_hook_list, list);
                    selected_slot = (void **)((char *)selected_entry + hook->hook_offset);
                    selected_origin = *selected_slot;
                } else {
                    selected_entry = &hook->list;
                    hook->list.head = head;
                    hook->list.list.next = NULL;
                    hook->list.list.pprev = &head->first;
                    hook->list.lsm = "ksu";
                    *(void **)((char *)selected_entry + hook->hook_offset) = hook->replacement;
                    selected_slot = (void **)&head->first;
                    selected_origin = NULL;
                }
            }
            break;
        }
    }

    if (!selected_entry) {
        pr_err("lsm_hook: target %s not found in head %s\n", target_name, hook->head_name ?: "unknown");
        ret = -ENOENT;
        goto out_unlock;
    }

    ret = ksu_lsm_hook_track(hook);
    if (ret) {
        pr_err("lsm_hook: too many hooks to track: %d\n", ret);
#ifdef MODULE
        hook->module_ref_held = false;
        release_module = true;
#endif
        goto out_unlock;
    }

    if (selected_origin) {
        pr_info("patch func addr\n");
        ret = ksu_lsm_hook_patch_slot(selected_slot, hook->replacement);
    } else {
        pr_info("patch head->first\n");
        ret = ksu_lsm_hook_patch_slot(selected_slot, &hook->list);
    }

    if (ret) {
        pr_err("lsm_hook: failed to patch %s\n", hook->head_name ?: "unknown");
        ret = -EFAULT;
        goto out_untrack;
    }

    hook->entry = selected_entry;
    hook->original = selected_origin;
    pr_info("lsm_hook: patched %s hook slot %px from %px to %px\n", hook->head_name ?: "unknown", selected_slot,
            selected_origin, hook->replacement);
#endif
#ifdef MODULE
    release_module = false; /* Successful registration owns the pin. */
#endif
    goto out_unlock;
out_untrack:
    ksu_lsm_hook_untrack(hook);
#ifdef MODULE
    hook->module_ref_held = false;
    release_module = true;
#endif

out_unlock:
    mutex_unlock(&ksu_lsm_hook_lock);
#ifdef MODULE
    if (release_module) {
        hook->module_ref_held = false;
        int put_ret = ksu_lsm_hook_queue_module_put();

        if (put_ret) {
            /* Keep a retryable descriptor when the failed registration owns a pin. */
            hook->module_ref_held = true;
            hook->callback_detached = true;
            pr_crit("lsm_hook: could not defer module reference release (%d); module remains pinned\n",
                    put_ret);
        }
    }
#endif
    return ret;
}

int ksu_lsm_unhook(struct ksu_lsm_hook *hook)
{
    void **slot = NULL;
    ksu_synchronize_rcu_tasks_t sync_fn;
    int ret = 0;

    if (!hook)
        return -EINVAL;

    mutex_lock(&ksu_lsm_hook_lock);

    if (!hook->entry && !hook->callback_detached) {
        mutex_unlock(&ksu_lsm_hook_lock);
        return 0;
    }

    /*
     * This adapter is restricted to task-context LSM hooks. A normal RCU GP
     * alone does not prove that a task already executing a callback has
     * returned from module text.
     */
    sync_fn = ksu_lsm_hook_get_tasks_sync();
    if (!sync_fn) {
        pr_err("lsm_hook: synchronize_rcu_tasks unavailable; refusing unsafe unhook\n");
        mutex_unlock(&ksu_lsm_hook_lock);
        return -EOPNOTSUPP;
    }

    if (!hook->callback_detached) {
#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 12, 0)
        if (!hook->entry || !hook->scall || !hook->scall->key ||
            !hook->scall->trampoline || !hook->scall->active) {
            mutex_unlock(&ksu_lsm_hook_lock);
            return -EINVAL;
        }
        slot = (void **)((char *)hook->entry + hook->hook_offset);
        if (READ_ONCE(*slot) != hook->replacement ||
            READ_ONCE(hook->scall->key->func) != hook->replacement) {
            pr_err("lsm_hook: refusing to restore %s: callback slot or static-call target changed unexpectedly\n",
                   hook->head_name ?: "unknown");
            mutex_unlock(&ksu_lsm_hook_lock);
            return -EBUSY;
        }
#else
        if (!hook->entry) {
            mutex_unlock(&ksu_lsm_hook_lock);
            return -EINVAL;
        }
        if (hook->entry == &hook->list) {
            slot = (void **)&hook->list.head->first;
            pr_info("unhook patch head->first\n");
        } else {
            slot = (void **)((char *)hook->entry + hook->hook_offset);
            if (READ_ONCE(*slot) != hook->replacement) {
                mutex_unlock(&ksu_lsm_hook_lock);
                return -EBUSY;
            }
            pr_info("unhook patch slot\n");
        }
#endif

        ret = ksu_lsm_hook_patch_slot(slot, hook->original);
        if (ret) {
            pr_err("lsm_hook: failed to restore %s: %d\n", hook->head_name ?: "unknown", ret);
            mutex_unlock(&ksu_lsm_hook_lock);
            return ret;
        }

#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 12, 0)
        ret = ksu_lsm_hook_update_scall(hook->scall, hook->original);
        if (ret) {
            int rollback_ret = ksu_lsm_hook_patch_slot(slot, hook->replacement);

            if (rollback_ret)
                pr_err("lsm_hook: failed to reapply %s after restore error: %d\n",
                       hook->head_name ?: "unknown", rollback_ret);
            mutex_unlock(&ksu_lsm_hook_lock);
            return ret;
        }
        if (!hook->original)
            static_branch_disable(hook->scall->active);
#endif
        hook->callback_detached = true;
    }

    /*
     * Complete callback quiescence before returning. The caller may now
     * release callback-owned data, but the module reference is held until the
     * caller has also returned from module text.
     */
    synchronize_rcu();
    sync_fn();

    mutex_unlock(&ksu_lsm_hook_lock);
    return 0;
}

/*
 * Finalize a detached hook only after its owner has finished all other
 * teardown work. The deferred kthread drops the self-reference only after a
 * second tasks-RCU grace period has observed this caller leave module text.
 */
int ksu_lsm_hook_release(struct ksu_lsm_hook *hook)
{
    int ret = 0;

    if (!hook)
        return -EINVAL;

    mutex_lock(&ksu_lsm_hook_lock);
    if (!hook->callback_detached) {
        mutex_unlock(&ksu_lsm_hook_lock);
        return hook->entry ? -EBUSY : 0;
    }

#ifdef MODULE
    if (hook->module_ref_held) {
        ret = ksu_lsm_hook_queue_module_put();
        if (ret) {
            pr_crit("lsm_hook: could not queue final module release for %s (%d); keeping module pinned\n",
                    hook->head_name ?: "unknown", ret);
            mutex_unlock(&ksu_lsm_hook_lock);
            return ret;
        }
        hook->module_ref_held = false; /* Ownership moved to the kthread. */
    }
#endif

    ksu_lsm_hook_untrack(hook);
    hook->entry = NULL;
#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 12, 0)
    hook->scall = NULL;
#endif
    hook->callback_detached = false;
    mutex_unlock(&ksu_lsm_hook_lock);
    return 0;
}

int ksu_register_lsm_hook(struct ksu_lsm_hook *hook)
{
    return ksu_lsm_hook(hook);
}

int ksu_unregister_lsm_hook(struct ksu_lsm_hook *hook)
{
    int ret = ksu_lsm_unhook(hook);

    return ret ? ret : ksu_lsm_hook_release(hook);
}

void __init ksu_lsm_hook_init(void)
{
    pr_info("lsm_hook: init, tracked hooks=%d\n", READ_ONCE(ksu_lsm_hook_count));
}

void __exit ksu_lsm_hook_exit(void)
{
    struct ksu_lsm_hook *hooks[ARRAY_SIZE(ksu_lsm_hook_entries)];
    int count;
    int i;

    mutex_lock(&ksu_lsm_hook_lock);
    count = ksu_lsm_hook_count;
    for (i = 0; i < count; i++)
        hooks[i] = ksu_lsm_hook_entries[i].hook;
    mutex_unlock(&ksu_lsm_hook_lock);

    for (i = count - 1; i >= 0; i--) {
        int ret = ksu_lsm_unhook(hooks[i]);

        if (!ret)
            ret = ksu_lsm_hook_release(hooks[i]);
        if (ret)
            pr_crit("lsm_hook: failed to finalize %s during exit (%d); callback module lifetime remains pinned\n",
                    hooks[i]->head_name ?: "unknown", ret);
    }
}
