#ifndef __KSU_H_LSM_HOOK
#define __KSU_H_LSM_HOOK

#include <linux/lsm_hooks.h>
#include <linux/stddef.h>
#include <linux/types.h>
#include <linux/version.h>

#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 12, 0)
#define KSU_LSM_HOOK_HEADS_TYPE struct lsm_static_calls_table
#else
#define KSU_LSM_HOOK_HEADS_TYPE struct security_hook_heads
#endif

/*
 * Runtime LSM callback-slot adapter descriptor.
 *
 * This describes replacement of an existing callback in the active LSM hook
 * table. It is NOT a descriptor for native/dynamic security_add_hooks()
 * registration. The adapter relies on kernel-internal layouts and must only
 * be used after the target kernel layout has been validated.
 */
struct ksu_lsm_hook {
    const char *head_name;
    const char *target_name;
    size_t head_offset;
    size_t head_size;
    size_t hook_offset;
    void *replacement;
    void *original;
    struct security_hook_list *entry;
    bool module_ref_held;
    bool callback_detached;
#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 12, 0)
    struct lsm_static_call *scall;
#else
    struct security_hook_list list;
#endif
    /*
     * Offset from the located target hook to the intended hook head.
     * This is layout-sensitive and must be validated for the target kernel.
     */
    int offset;
};

/* clang-format off */
#define KSU_LSM_HOOK_INIT(member, target_symbol, replacement_fn, off)                                                  \
    {                                                                                                                  \
        .head_name = #member,                                                                                          \
        .target_name = target_symbol,                                                                                  \
        .head_offset = offsetof(KSU_LSM_HOOK_HEADS_TYPE, member),                                                      \
        .head_size = sizeof(((KSU_LSM_HOOK_HEADS_TYPE *)0)->member),                                                   \
        .hook_offset = offsetof(struct security_hook_list, hook.member),                                               \
        .replacement = (void *)(replacement_fn),                                                                       \
        .offset = off,                                                                                                 \
    }
/* clang-format on */

/*
 * LKM runtime adapter API:
 * - patches an existing callback slot matching target_name;
 * - stores the original callback in hook->original;
 * - caller must ensure replacement prototype matches the target kernel;
 * - each successful registration pins the owning module;
 * - unhook detaches and quiesces callbacks but retains the pin;
 * - release drops the pin only after the caller has finished all related teardown;
 * - callbacks must run in task context for the tasks-RCU quiescence contract.
 *
 * This is not the kernel's native LSM registration API. security_add_hooks()
 * is an LSM initialization interface and must not be assumed to support
 * arbitrary late registration from an LKM.
 */
int ksu_lsm_hook(struct ksu_lsm_hook *hook);
int ksu_lsm_unhook(struct ksu_lsm_hook *hook);
int ksu_lsm_hook_release(struct ksu_lsm_hook *hook);

/*
 * Compatibility aliases retained for existing call sites. These currently
 * use the same runtime callback-slot adapter; they do not register BPF LSM
 * programs and do not provide a distinct BPF chaining backend.
 */
int ksu_register_lsm_hook(struct ksu_lsm_hook *hook);
int ksu_unregister_lsm_hook(struct ksu_lsm_hook *hook);

/* Initialize tracking and restore tracked callbacks during subsystem exit. */
void ksu_lsm_hook_init(void);
void ksu_lsm_hook_exit(void);

#endif
