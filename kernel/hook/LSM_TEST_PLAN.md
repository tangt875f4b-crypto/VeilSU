# LSM-first hook validation plan

This is a test plan for the foundation and migration. It is not evidence that these tests have already passed.

## Static/build checks

- Build the module against the exact target kernel source and generated headers.
- Build with LSM/SELinux enabled and with each supported LSM ordering/configuration.
- Build representative Android GKI branches separately; do not use a desktop kernel as a substitute.
- Check callback prototypes and structure members against the target tree, including vendor backports.
- Verify all hook descriptors have a non-NULL replacement and a validated target.
- Verify no fixed-size registry can overflow silently.
- Verify every registration error path restores all earlier registrations.

## Runtime registration checks

- Register one supported hook and verify it is reached.
- Attempt duplicate registration and expect a deterministic error.
- Attempt a missing target and expect failure without changing any callback slot.
- Simulate a failure after the first of multiple registrations and verify reverse-order rollback.
- Verify original callback chaining exactly once for pass-through cases.
- Verify callback return values and audit behavior match the pre-migration implementation.

## Concurrency and teardown checks

- Exercise callbacks concurrently with registration/teardown.
- Verify the chosen synchronization primitive covers the actual reader path.
- Force a restore failure and verify module memory cannot be released while a callback may still reference it.
- Repeat load/unload cycles only after safe teardown has been demonstrated.
- Run lockdep/KASAN/KCSAN where available.

## Feature regression checks

For each migrated feature, test:
- expected allow case;
- expected deny case;
- SELinux enforcing and permissive behavior where applicable;
- process credential transitions;
- file label and xattr operations;
- boot-time and late-loaded LKM paths;
- behavior with the relevant LSM disabled or reordered.

## Kprobes exit gate

The Kprobes dependency can be removed only when:
- all Kprobe and Kretprobe registrations are enumerated;
- each consumer has an implemented replacement or is intentionally removed;
- syscall dispatch behavior is covered by an appropriate mechanism (not assumed to be an LSM event);
- no Kprobe symbols or CONFIG_KPROBES compile-time requirements remain in the enabled build;
- build and runtime regression tests pass.


## Additional teardown tests (2026-11-29)

- Confirm the runtime static-call symbol size exactly matches the compile-time table size; a missing or mismatched size must reject registration.
- Confirm the OnePlus 15 BTF geometry gate: table 40,320 bytes, member 160 bytes, static-call entry 32 bytes, hook-list 24 bytes, and measured field offsets.
- Confirm non-zero 6.12+ offsets are rejected without writing any slot.
- Confirm a slot owned by another tracked descriptor is rejected with `-EBUSY`; a replacement already installed returns `-EALREADY`.
- Confirm unhook refuses to overwrite a callback slot changed by another actor.
- Confirm registration rejects a mismatch between `security_hook_list.hook` and `lsm_static_call.key->func` before changing either representation.
- Confirm unhook rejects a mismatch between the installed replacement in the callback slot and `lsm_static_call.key->func`, retaining the module pin.
- Confirm a successful `__static_call_update()` call is treated as a void kernel operation; do not claim that its API reports architecture text-patching failures.
- Confirm `synchronize_rcu_tasks` is resolved before detaching; if unavailable, the callback remains installed and the module pin remains held.
- Confirm the first grace period completes before feature-owned callback data is released.
- Confirm module-reference release is deferred to a kthread and the second tasks-RCU grace period completes before `module_put_and_exit()`.
- Inject kthread creation failure during release: callback must remain detached/quiescent, module reference must remain held, and a later retry must be able to complete release.
- Exercise partial SELinux hide initialization and teardown: a failed unhook/restore must preserve the enabled/running state and must not free backup policy or fake-status data.
- Verify that force unload is not part of the supported test matrix.

These tests remain pending until CI and device execution are available.

- Verify `sel_handle_status_ops.open` is installed only after both LSM registrations have pinned the module, restored before pin release, and followed by a tasks-RCU grace period.
- Verify module initialization with the feature disabled leaves no SELinux status-open function pointer targeting module text.
- Inject a missing `sel_handle_status_ops` symbol, a NULL original `.open`, and a patch failure before/after publication; enable must fail closed and rollback must restore any published module callback before releasing LSM pins.
- Verify a failed SELinux-hide enable returns the original installation error when rollback succeeds, and returns the rollback error when cleanup is incomplete.
- Keep the fake SELinux status page valid across module teardown when open file descriptors or VMAs may still reference it; do not free it until file and mapping lifetimes are explicitly tracked.
- Verify the fully initialized fake status page is published with release semantics and lockless status-open readers acquire the pointer before storing it in `file->private_data`.
