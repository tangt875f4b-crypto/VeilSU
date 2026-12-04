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

## Target evidence policy: BTF-first, source-aware

The user has explicitly selected this running OnePlus 15 kernel as the target and does not want to block implementation work on identifying the kernel publisher. Treat the device's measured BTF as the authoritative source for the observed type layout, while keeping source-dependent behavior explicitly unverified.

Evidence hierarchy:

1. Runtime BTF from this exact device build: authoritative for the reported type sizes, member offsets, array dimensions, and table geometry.
2. Android `android16-6.12` upstream source: reference for baseline LSM/static-call semantics only; it is not proof that the vendor kernel has no local changes.
3. Runtime behavior and controlled tests: required to validate symbol resolution, static-call patching, callback execution, rollback, and teardown.
4. Unknown vendor/SukiSU patches: remain unknown. Do not infer either a conflict or compatibility without evidence.

Do not block BTF-backed layout hardening solely because the vendor source tree is unavailable. Conversely, BTF does not reveal function bodies, lock ordering, architecture patching behavior, RCU implementation changes, or module-unload policy.

The user is not expected to collect the same BTF data again. The measurements recorded below are the current target baseline. Do not ask for private keys, signing keys, tokens, or other credentials.

## Bring-up gates

### Gate 0 — lock the observed target layout

Use the recorded runtime BTF geometry as the compile-time and runtime acceptance baseline for this target. The adapter must fail closed if its build-time layout or runtime symbol-size checks differ. Unknown implementation semantics remain separate blockers; they must not be represented as verified by BTF.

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


## Initial device report (2026-11-29)

The first user-side report confirms the following on the tested PLK110 firmware:

| Item | Observed value |
|---|---|
| Kernel release | `6.12.69-android16-6-g5fd39602326e-ab16372235-4k` |
| Architecture | `aarch64` |
| Runtime active LSM list | `capability,landlock,lockdown,safesetid,selinux,bpf` |
| `CONFIG_KPROBES` | `y` |
| `CONFIG_KRETPROBES` | `y` |
| `CONFIG_HAVE_SYSCALL_TRACEPOINTS` | `y` |
| `CONFIG_SECURITY_SELINUX` | `y` |
| `CONFIG_MODULES` | `y` |
| Clang CFI | `CONFIG_CFI_CLANG=y` |

The Android build fingerprint identifies an Android 17 user build; it is intentionally not copied into this repository because the exact per-device build fingerprint is not needed as public project metadata.

The kernel release suffix is concrete evidence that this build identifies itself with the `android16-6.12` kernel branch family. This makes the existing `android16-6.12` CI target the first candidate to investigate, but does not prove KMI or module ABI compatibility.

The runtime active LSM list contains six names. Do not assume this count is interchangeable with the internal `lsm_active_cnt` used by the >= 6.12 static-call table implementation; verify the exact meaning and layout against the matching kernel source before using it for table indexing.


## Additional symbol/BTF probe (2026-11-29)

A follow-up user-side probe returned:

```text
0000000000000000 D static_calls_table
0000000000000000 D lsm_active_cnt
-r--r--r--. 1 root root 7161976 ... /sys/kernel/btf/vmlinux
```

Interpretation and limits:

- The names `static_calls_table` and `lsm_active_cnt` are present in the visible `/proc/kallsyms` output, which is encouraging for symbol discovery.
- Both displayed addresses are zero. Do not treat zero as the real symbol address; kernel address disclosure may be restricted. A module resolver may still face separate visibility/permission constraints.
- `security_hook_heads` and `__static_call_update` did not appear in this grep output. This does not prove the corresponding implementation or functionality is absent; it only means those names were not visible in this result.
- `/sys/kernel/btf/vmlinux` exists and is 7,161,976 bytes. This establishes that kernel BTF data is exposed, but does not yet establish that the required type/member information is present or matches the module's compile-time headers.

Next validation should inspect `kptr_restrict`, whether `bpftool` is available, and whether BTF can provide the exact `lsm_static_calls_table`, `lsm_static_call`, and `security_hook_list` layouts. No runtime patching should be attempted based on symbol names alone.


## BTF structure inspection (2026-11-29)

The device's `bpftool btf dump file /sys/kernel/btf/vmlinux format c` output exposes these definitions:

```c
struct security_hook_list {
        struct lsm_static_call *scalls;
        union security_list_options hook;
        const struct lsm_id *lsmid;
};

struct lsm_static_call {
        struct static_call_key *key;
        void *trampoline;
        struct security_hook_list *hl;
        struct static_key_false *active;
};
```

The BTF C dump also shows `struct lsm_static_calls_table` members as arrays of five `struct lsm_static_call` entries (for example `binder_set_context_mgr[5]`, `binder_transaction[5]`, and `capable[5]`). This is direct target-kernel type evidence that the per-hook static-call array dimension is five.

Important consequence for the existing >= 6.12 adapter: it currently reads `lsm_active_cnt` and uses that value as `lsm_max_cnt`, i.e. as the stride for flattening/indexing the table. The runtime active LSM name list has six entries, but that list count is not proof that the BTF array dimension is six. The observed BTF dimension is five. The adapter must not use `lsm_active_cnt` as the array stride unless the exact target kernel source proves that the variable has the same meaning and value as the compile-time array dimension. This is now a concrete high-priority audit item.

The C-format BTF output does not show member byte offsets or the runtime value stored in `lsm_active_cnt`. Those remain unverified. Request a raw-format BTF excerpt for exact member offsets/type metadata; do not ask the user to dereference hidden kernel addresses or write to kernel memory.


### Raw BTF byte offsets (2026-11-29)

The device's raw BTF dump reports:

```text
STRUCT 'security_hook_list' size=24 vlen=3
  'scalls' bits_offset=0
  'hook' bits_offset=64
  'lsmid' bits_offset=128
STRUCT 'lsm_static_call' size=32 vlen=4
  'key' bits_offset=0
  'trampoline' bits_offset=64
  'hl' bits_offset=128
  'active' bits_offset=192
```

Converted from bit offsets to byte offsets:

| Type | Member | Byte offset |
|---|---|---:|
| `security_hook_list` | `scalls` | 0 |
| `security_hook_list` | `hook` | 8 |
| `security_hook_list` | `lsmid` | 16 |
| `lsm_static_call` | `key` | 0 |
| `lsm_static_call` | `trampoline` | 8 |
| `lsm_static_call` | `hl` | 16 |
| `lsm_static_call` | `active` | 24 |

The reported sizes are 24 bytes and 32 bytes respectively. These BTF facts validate the member ordering and offsets for these two types in the running kernel's BTF. They do not by themselves validate the module's compile-time headers, every hook union member offset, the static-call table's full size, or runtime update/unload safety.

The grep output did not include a `VAR 'lsm_active_cnt'` record. Its absence from this filtered output is not proof the variable is absent from the kernel; the variable may not be represented in this BTF or the grep pattern may not match its encoding. Its runtime value and semantic relationship to the table's fixed per-hook array dimension remain unverified.


### Raw BTF static-call table dimensions (2026-11-29)

A further raw BTF query returned:

```text
STRUCT 'lsm_static_calls_table' size=40320 vlen=252
  'binder_set_context_mgr' bits_offset=0
  'binder_transaction' bits_offset=1280
  'binder_transfer_binder' bits_offset=2560
  'binder_transfer_file' bits_offset=3840
  'ptrace_access_check' bits_offset=5120
  'ptrace_traceme' bits_offset=6400
  'capget' bits_offset=7680
  'capset' bits_offset=8960
  'capable' bits_offset=10240
```

Together with the previously observed BTF declaration of each member as `struct lsm_static_call[5]` and `sizeof(struct lsm_static_call) == 32`:

- Each hook member occupies 5 × 32 = 160 bytes = 1280 bits.
- The `capable` member begins at bit offset 10240, i.e. byte offset 1280, matching nine preceding 160-byte members.
- The full table size is 40320 bytes; 40320 / 160 = 252 hook members, consistent with `vlen=252`.

This independently confirms that the table's per-hook array stride is five entries (160 bytes per hook member), not the runtime active-LSM name count. The adapter must use the actual BTF/source-defined array dimension and must not substitute `lsm_active_cnt` without proving its exact semantics.

The query still produced no `VAR 'lsm_active_cnt'` record. The symbol name was visible in `/proc/kallsyms`, but its BTF variable record/runtime value remain unverified. No attempt should be made to infer or read its value by dereferencing a zeroed kallsyms address.


## Source-hardening status — 2026-11-29

The branch now includes a fail-closed implementation pass based on the BTF measurements above:

- 6.12+ scanning is restricted to the descriptor's hook member; the old guessed `lsm_active_cnt` stride is removed.
- Registration requires the runtime symbol size and compile-time struct geometry to match the OnePlus 15 measurements (40,320-byte table, five 32-byte entries per member, and the recorded field offsets).
- `hook->offset != 0` is rejected for 6.12+ pending a separate verified design.
- Callback ownership conflicts and unexpected slot changes are rejected rather than overwritten.
- SELinux teardown now checks unhook/restore results and preserves feature state when rollback or teardown is incomplete.
- LSM detach/quiescence and final module-reference release are separate operations; the final reference is released from a deferred kthread only after task-based grace periods.

**Not yet verified:** CI compilation, DDK symbol availability, resolver behavior on the device, CFI acceptance of the task-GP function pointer, runtime attach/detach, and boot/runtime stability. The implementation must not be installed on the OnePlus 15 until those gates pass.

The SELinux status-open function pointer is now installed only while the SELinux hide feature is enabled and after the LSM module references have been acquired. It is restored, along with context/access write callbacks, before the final module references are released.