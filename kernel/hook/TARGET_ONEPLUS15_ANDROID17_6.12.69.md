# First target platform: OnePlus 15 / Android 17 / Linux 6.12.69

## Target profile

| Item | Target |
|---|---|
| Device | OnePlus 15 (PLK110) |
| Android release | Android 17 |
| Kernel release | Linux 6.12.69 |
| Architecture | arm64 |
| Delivery mode | LKM |
| Migration strategy | LSM-first; retain non-LSM fallback only where semantics require it |

This is the first bring-up target, not a claim that every OnePlus 15 firmware build has an identical kernel ABI or configuration.

## Important KMI distinction

Android release and kernel release are separate compatibility dimensions. The repository's current LKM workflow lists `android16-6.12` and `android17-6.18`; it does not currently define an `android17-6.12` build target.

Therefore, do not select `android17-6.18` merely because the device runs Android 17. The reported 6.12.69 kernel must be matched to its actual kernel source, KMI generation, exported symbol set, configuration, and vendor backports. A generic KMI label is not proof of binary compatibility.

## Required evidence before changing runtime hook code

Collect from the exact firmware/kernel build:

- `uname -a` and `uname -r`;
- kernel build fingerprint / build ID and the matching source repository or manifest;
- `.config` (or `/proc/config.gz`) including SECURITY, SECURITY_SELINUX, LSM, KPROBES, KRETPROBES, HAVE_SYSCALL_TRACEPOINTS, and module-related options;
- generated kernel headers and `Module.symvers` from the exact build;
- `/proc/kallsyms` availability and whether required LSM/static-call symbols are visible to the module;
- active LSM order from `/sys/kernel/security/lsm`, when exposed;
- module signing, vermagic, KMI and CFI/KCFI constraints.

Do not ask the user to share private keys, signing keys, tokens, or other credentials.

## Bring-up gates

### Gate 0 — identify the actual kernel ABI

No hook implementation changes until the exact source/config/header set is identified. Android 17 + 6.12.69 is a useful target label but does not identify vendor backports or internal structure layout.

### Gate 1 — build-only compatibility

Build the untouched module and the LSM foundation against the exact target tree. Record compiler, LLVM version, config, vermagic, symbol CRCs, and unresolved symbols. A successful build is necessary but not sufficient.

### Gate 2 — passive LSM adapter validation

Validate symbol resolution, active LSM metadata, callback prototype, slot identity, and static-call metadata without patching a live callback. Any mismatch must fail closed.

### Gate 3 — controlled callback test

Only after Gate 2 passes, test one non-critical callback with pass-through chaining, explicit rollback, concurrency checks, and a recoverable boot image available. Do not use SELinux enforcement or privilege-critical hooks as the first smoke test.

### Gate 4 — feature migration

Migrate one feature at a time, compare old/new behavior, and retain a tested recovery path. Do not remove the Kprobes Kconfig dependency until all Kprobe/Kretprobe consumers are accounted for.

## Current known blockers in the repository

- `kernel/Kconfig` currently hard-depends on `KPROBES`.
- `kernel/hook/syscall_hook_manager.c` registers Kretprobes on `syscall_regfunc` and `syscall_unregfunc` when `CONFIG_KRETPROBES` is enabled. These observe tracepoint registration bookkeeping; they are not security decision hooks and cannot be replaced by an arbitrary LSM callback without changing semantics.
- The >= 6.12 LSM adapter relies on internal static-call/LSM metadata. The actual 6.12.69 vendor layout must be verified from the target source tree before any runtime patch is attempted.
- The current generic CI matrix has `android16-6.12` and `android17-6.18`, but no exact `android17-6.12` entry. CI coverage must be added only after the target KMI/source is identified.

## User-side collection

A compact initial report from the device is enough to start:

```sh
uname -a
uname -r
cat /proc/version
cat /sys/kernel/security/lsm 2>/dev/null
zcat /proc/config.gz 2>/dev/null | grep -E 'CONFIG_(ARM64|SECURITY|SECURITY_SELINUX|LSM|KPROBES|KRETPROBES|HAVE_SYSCALL_TRACEPOINTS|MODULES|CFI|KCFI)'
```

If `/proc/config.gz` is unavailable, use the exact kernel source's `.config`; do not infer missing options.
