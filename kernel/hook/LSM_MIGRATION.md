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
