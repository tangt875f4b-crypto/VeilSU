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
