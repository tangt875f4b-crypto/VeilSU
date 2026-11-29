# VeilSU LSM-first hook architecture

## Status

This document defines the migration foundation. It does not claim that the current runtime patcher is equivalent to a kernel-native LSM registration path, and it does not claim that Kprobes have been removed.

The current `ksu_lsm_hook()` implementation patches an existing LSM callback slot at runtime. On kernels >= 6.12 it also updates LSM static-call metadata. This is an out-of-tree compatibility adapter with kernel-internal dependencies; it is not `security_add_hooks()`.

## Design goals

1. Prefer LSM security decision points for access control and security policy.
2. Keep hook registration, rollback, synchronization, and teardown in one owned subsystem.
3. Make backend capability detection explicit; fail closed when the expected kernel layout cannot be validated.
4. Preserve behavior during migration. A hook is not considered migrated until its old path is removed or disabled and regression coverage exists.
5. Keep non-LSM mechanisms isolated behind separate backends while any remaining feature still needs them.
6. Never unload code while a callback can still reference it.

## Important kernel boundary

`security_add_hooks()` is intended for LSM initialization/registration, normally during boot. It must not be treated as a generally available late-registration API for an arbitrary LKM. A true built-in LSM backend requires kernel-tree integration and registration during the LSM initialization phase.

For LKM mode, the current project uses a runtime adapter that locates and patches existing LSM callback entries. That adapter must be treated as version- and configuration-sensitive. The existence of an LSM hook does not mean its callback slot is safe to modify at runtime.

## Proposed layers

### 1. Hook API / contract

Each hook descriptor must identify:
- semantic hook name;
- target LSM callback and member;
- replacement callback;
- exact callback prototype for the target kernel;
- backend and required capabilities;
- original callback captured before publication;
- registration state and teardown state.

Registration must be idempotent only where explicitly documented. Duplicate registration should return `-EALREADY`. Missing symbols, ambiguous matches, invalid offsets, unsupported layouts, and capacity exhaustion must return explicit errors without publishing a partial hook.

### 2. Backend separation

- **Built-in LSM backend (future):** hooks are declared and registered in the kernel tree during LSM initialization using the target kernel's supported LSM interfaces.
- **LKM LSM adapter (current):** patches a verified existing callback slot. This is a compatibility path, not native dynamic LSM registration.
- **Legacy Kprobes backend (temporary):** retained only for features that have no equivalent LSM decision point or supported alternative. Every remaining use must have an owner, rationale, and removal condition.

### 3. Lifecycle

The required lifecycle is:

`UNINITIALIZED -> READY -> REGISTERING -> ACTIVE -> QUIESCING -> RESTORED`

Any registration failure must roll back every already-published callback in reverse order. Teardown must:
1. prevent new registrations;
2. restore every published callback;
3. wait for in-flight readers/callbacks using the synchronization primitive appropriate to that callback path;
4. release descriptor and callback-owned data only after synchronization succeeds.

A failed restore is a fatal teardown condition. It must not be logged and ignored before module memory is released. Until safe unload behavior is implemented and tested, LKM unload after a failed restore must be considered unsupported.

### 4. Kernel compatibility

Do not infer internal structure layout solely from `LINUX_VERSION_CODE`. Android vendor kernels backport changes. Validate the actual target headers, symbols, structure sizes, active LSM count, callback member offsets, static-call metadata, and required configuration.

If validation is incomplete or ambiguous, do not patch.

### 5. Migration rules

- Map each Kprobe to the security operation it observes or controls.
- Use LSM only when the target operation has a semantically equivalent LSM hook and callback context.
- Do not replace generic syscall dispatch with an unrelated LSM hook.
- Keep a feature-level behavior checklist and test both allow and deny paths.
- Remove `CONFIG_KPROBES` dependencies only after the last compiled and runtime Kprobe consumer has been removed or replaced.

## Current repository findings to track

- `kernel/Kconfig` still makes `CONFIG_KPROBES` a hard dependency.
- `kernel/hook/syscall_hook_manager.c` contains Kretprobe-based syscall entry/exit handling.
- `kernel/hook/lsm_hook.c` uses a fixed 16-entry tracking array.
- The >= 6.12 path depends on internal `static_calls_table` / `lsm_active_cnt` layout and `__static_call_update`.
- The runtime adapter patches callback slots directly; this is not equivalent to calling `security_add_hooks()`.
- SELinux hide still patches SELinux write-operation callbacks in addition to using LSM callback replacements.
- Existing teardown paths need a fail-safe policy when any callback restore fails.

## Definition of done for the foundation

The foundation is ready for feature migration only after:
- backend identity and capabilities are queryable;
- every registered callback is tracked without silent overflow;
- partial registration rollback is tested;
- callback teardown and in-flight synchronization are tested;
- unsupported kernel layouts fail closed;
- LKM and built-in modes have separate documented contracts;
- CI covers at least one representative kernel for each supported layout.

No Kprobes configuration dependency should be removed before the remaining consumers are accounted for.


## First target platform

The first bring-up target is documented in [TARGET_ONEPLUS15_ANDROID17_6.12.69.md](TARGET_ONEPLUS15_ANDROID17_6.12.69.md). Android 17 does not imply the android17-6.18 KMI: this device reports 6.12.69, so the exact vendor kernel source/configuration must be identified before building or patching runtime hook internals.


## 6.12 runtime adapter audit notes

The current `kernel/hook/lsm_hook.c` implementation has additional source-level risks that must be resolved before a live-device test. These are code-review findings, not claims that a runtime failure has already been observed:

- If `lsm_active_cnt` cannot be resolved, the code retains the hard-coded fallback value `5` and continues deriving the table geometry. This is not fail-closed behavior.
- If `kallsyms_lookup_size_offset()` fails, the code logs the failure but retains the initial `sizeof(struct lsm_static_calls_table)` value and continues. The resulting scan range is not proven to describe the actual table.
- The `hook->offset` path selects a different static-call entry but does not verify that the selected slot still contains the expected target callback before patching it. A layout or indexing mismatch could therefore overwrite an unrelated callback.
- The code derives table indexing from `lsm_max_cnt` and the flattened static-call table geometry. The runtime `/sys/kernel/security/lsm` list is useful evidence, but its item count must not be substituted for the internal table count without checking the exact target kernel implementation.
- `ksu_lsm_hook_update_scall()` wraps `__static_call_update()`, which is invoked as a void operation, and then returns zero. The caller's static-call-update failure/rollback branch therefore does not currently provide a meaningful failure signal.
- On unhook, a callback restore failure leaves the hook installed. `ksu_lsm_hook_exit()` calls the void unhook function and cannot propagate a restore failure to prevent module teardown. This violates the requirement that module code must not be released while a live callback can still point into it.
- The fixed 16-entry tracking array remains a hard capacity limit. It must be sized or managed explicitly, and capacity exhaustion must be handled before any callback is published.

Required remediation before Gate 2/3:
1. Resolve and validate the exact static-call table symbol, size, active-count metadata, entry layout, and callback member offset; abort registration on any missing or inconsistent evidence.
2. Validate the selected target slot's current value immediately before patching, including the offset-selected slot.
3. Make registration and teardown state explicit, and provide a teardown result that can prevent unsafe module unload if any callback cannot be restored.
4. Rework the static-call update sequence around the actual target kernel API and its synchronization semantics; do not retain a synthetic error path that cannot report failure.
5. Add tests for missing symbols, incorrect table size/count, invalid offsets, unrelated selected callbacks, partial registration, concurrent invocation, and failed restore.

No runtime patch should be attempted on the OnePlus 15 until these checks are implemented and validated against its exact kernel source and generated build artifacts.


## Implementation update — 2026-11-29

The first source-hardening pass is now present on `audit/lsm-hook-migration`. This is source-level work only; it is **not yet build- or device-validated**.

### 6.12+ measured-layout adapter

The 6.12+ path no longer derives a flattened-table stride from `lsm_active_cnt`. It resolves `static_calls_table`, requires the runtime symbol size to equal the build-time `sizeof(struct lsm_static_calls_table)`, and uses the descriptor's `head_offset` and `head_size` to inspect only the selected hook member. For the OnePlus 15 BTF capture, the implementation currently fails closed unless the measured geometry matches: table 40,320 bytes; each hook member 160 bytes (five 32-byte entries); `lsm_static_call` offsets key=0, trampoline=8, hl=16, active=24; `security_hook_list` size=24 with scalls=0, hook=8, lsmid=16. The selected member must also be in bounds and aligned. Non-zero descriptor offsets are rejected on 6.12+ until their meaning is validated.

This is intentionally a target-layout gate, not a claim that every 6.12 kernel shares the same layout. The build headers, randstruct layout, and target kernel must agree or registration fails.

### Callback ownership and teardown

Registration rejects an already-owned callback slot and pins the module while the callback is published. Teardown is two-phase:

1. `ksu_lsm_unhook()` restores the callback and static-call target, then waits for normal RCU and a task-based grace period before returning. The current adapter is restricted to task-context callbacks.
2. The feature restores its other module-owned entry points, then calls `ksu_lsm_hook_release()`. A deferred kthread waits for another tasks-RCU grace period so the teardown caller itself has left module text before `module_put_and_exit()` drops the final self-reference.

If `synchronize_rcu_tasks` cannot be resolved or the deferred release thread cannot be created, teardown fails closed and retains the callback/module state needed for safety. Force-unloading a module remains unsupported.

The current in-tree LSM call sites are the SELinux `setprocattr` and `inode_setxattr` replacements. Additional hooks must be audited for task-context execution before using this adapter.

### Remaining gates

- Compile the changed source against the exact `android16-6.12` DDK headers and inspect all warnings/errors.
- Verify the OnePlus device's `static_calls_table` symbol size is available through the resolver and equals 40,320 at runtime.
- Verify `synchronize_rcu_tasks` resolves and passes Clang CFI indirect-call checks.
- Test callback invocation during attach/detach, failed patch/restore, kthread creation failure, repeated enable/disable, and normal module removal.
- Do not flash or load this branch on the phone before CI and review pass.


### SELinux feature-owned callback ordering

The SELinux status-open callback is no longer installed unconditionally during module initialization. It is installed only after both LSM hooks have acquired module pins. Teardown restores the status-open, context-write, and access-write entry points before calling `ksu_lsm_hook_release()`; a second tasks-RCU grace period after restoring the status-open pointer covers any in-flight invocation of that separate callback. This prevents a non-LSM function pointer from outliving the module pin.
