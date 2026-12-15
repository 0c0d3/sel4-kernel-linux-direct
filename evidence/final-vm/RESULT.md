# RESULT — Linux syscall personality dispatcher on pristine seL4 x86_64 (QEMU)

- **Kernel (pristine, untouched):** `sel4-linux-integration/first-build/kernel-x86_64-pc99`
- **Dispatcher:** freestanding seL4 root task (`src/personality-dispatcher/`), loaded as `-initrd` root-task ELF.
- **Guest:** B1 static `/init` → mounts `/proc /sys /dev /tmp` (ramfs/devfs backing) → spawns BusyBox `sh` (pid 2) on serial COM1.
- **Final evidence boot:** `qemu-dispatcher-boot.log` (boot90, PTY-interactive, sha256 `434d6c60b4251c33c73cc4f7f657ca76910d7b37b141b64a54f092c3cfcdd167`, 4,103,203 bytes). Driven by `src/personality-dispatcher/drive_pty.py` (guest serial via QEMU `-serial pty`); the shell survived 14 s idle at the prompt before commands were sent.
- **Standalone rebuild check:** deliverable sources copied to a clean directory, `make` + QEMU boot re-verified (reached `/ #` prompt, 0 ENOSYS, 0 VMFault).

## Criterion command table (final boot)

| Command | Result | Evidence (verbatim from `qemu-dispatcher-boot.log`) |
|---|---|---|
| (boot) mount /proc,/sys,/dev | OK | `[disp] pid=1 mount target=/proc recorded (ramfs/devfs backing)` (+ `/sys`, `/dev`, `/tmp`) |
| (boot) init banner | OK | `ubuntu-direct init (static x86_64 userspace)` / `kernel: Linux sel4-guest sel4-1.0-personality x86_64` |
| (boot) spawn shell | OK | `[disp] fork pid=1 -> child=2` → `[disp] pid=2 execve /bin/busybox argc=1` → prompt `/ # ` (12 prompts in log) |
| `hello` | OK | `hello from ubuntu-direct userspace` / `static x86_64 userspace running as PID 3` |
| `uname -a` | OK | `Linux sel4-guest sel4-1.0-personality #1 SMP seL4 personality x86_64 GNU/Linux` |
| `id` | OK | `uid=0(root) gid=0(root) groups=0(root)` |
| `pwd` | OK | `/` (shell-builtin `write` of 2 bytes `/\n` traced after `id`) |
| `ls /` | OK | `README.txt  dev  init  proc  sbin  tmp  ...` (columnar listing incl. `bin etc mnt root sys usr`) |
| `ls /bin` | OK | full BusyBox applet listing (`acpid adjtimex ar arch ... busybox ... clear ... ifup pwd tunctl ...`) |
| `cat /etc/os-release` | OK | `PRETTY_NAME="Ubuntu Direct static x86_64 (BusyBox + own programs)"` (+ `ID=ubuntu-direct`) |
| `echo hola` | OK | `hola` |
| `clear` | OK | terminal escape `ESC[H ESC[J` written to serial |
| `exit` | OK | `[disp] pid=2 exit_group(0) exe=/bin/busybox` → `[init] shell exited with 0; respawning in 1s` → respawned shell (pid 10) executed `echo back-from-respawn` → `back-from-respawn`, then second `exit` respawned again |

All criterion paths: **0 ENOSYS** (see `enosys-report.txt`), **0 VMFault**, **0 UserException** in the final boot.

## Root cause of the long-standing `VMFault addr=0x14/0x8000` loop (boot60→boot85) and fix

Reading the pristine kernel source (`handle_fastsyscall` in `traps.S`, `c_handle_syscall` in `c_traps.c`):

- On the fast `syscall` entry path the kernel pushes registers into the saved context but **never writes the RSP slot** (indices for RSP/FaultIP are skipped; `FAULTIP` is reconstructed as `NextIP-2`). libsel4 copes by keeping `rsp` in `rbx` across `syscall` (`movq %rsp,%rbx; syscall; movq %rbx,%rsp` in `syscalls_syscall.h`).
- A Linux guest does not do that, so the UnknownSyscall fault carried a **stale RSP slot** (essentially the initial stack value). Resuming leaf glibc wrappers (`prlimit64`, tunables helper, `mount`) with that RSP made their `ret` pop garbage → jump to small ints (`0`, `0x14`, `0x8000`, …). Framed wrappers healed via `leave`, which is why offsets/scans appeared to “sometimes work” (boot60) and not others.
- **Fix:** at ramfs build time, `gen_ramfs.py` rewrites every genuine guest `syscall` instruction (`0f 05`, sites from `objdump -d`, not a raw byte scan — raw `0f 05` has ~17 false hits per binary) to **`int 0xC8`** (`cd c8`, same length). Vector `0xC8` (200) ≥ `int_trap_min` (158) with DPL=3, so the kernel delivers it as UnknownSyscall via the interrupt path, which saves the **true** user RSP/RIP/FLAGS in hardware. Fault `w` (MR18) in the log confirms the path: `w=ffffffffc800000c` for nr 12, etc. Patched counts: init 129/129, hello 110/110, uname 115/115, busybox 302/302, minish 119/119.
- Resume now restores the fault RSP verbatim (no scan correction; `rsp_scan_delta` retained unused in-tree for reference).
- Supporting tty fixes for a real interactive prompt: `TCGETS` on serial console fds now succeeds with a sane canonical termios (was ENOTTY → ash non-interactive, no prompt), and `poll()` on serial with a finite timeout now blocks for input instead of returning a spurious timeout (ash’s `ESC[6n` cursor query otherwise looked like EOF and the shell exited/respawn-looped).

Progression: boot60 (best before) reached `mount("/proc")` then died in the `mount` leaf wrapper. Boot86 (first `int 0xC8` build) passed all mounts, init banner, fork+execve to BusyBox. Boot90 is the clean interactive final.

## ENOSYS

See `enosys-report.txt`. Final boot: **2662 traced syscalls, 39 distinct nrs, 0 ENOSYS returns** (`[enosys]` lines = 0; `enosys_ret()` logs the first 3 per nr). Residual by construction: any nr without a case in `syscall_dispatch()` returns `-ENOSYS` via `enosys_ret()` (175 implemented case labels; a few explicit sub-cases such as unsupported `clone` flags also go through `enosys_ret`). None were exercised by the criterion paths/binaries (`/init`, `/bin/busybox` applets used, `/bin/hello`, `/bin/uname`).

## Key log lines (final boot)

```
[disp] pid=1 mount target=/proc recorded (ramfs/devfs backing)
[disp] pid=1 mount target=/sys recorded (ramfs/devfs backing)
[disp] pid=1 mount target=/dev recorded (ramfs/devfs backing)
ubuntu-direct init (static x86_64 userspace)
kernel: Linux sel4-guest sel4-1.0-personality x86_64
[disp] fork pid=1 -> child=2
[disp] pid=2 execve /bin/busybox argc=1
/ #
hello from ubuntu-direct userspace
Linux sel4-guest sel4-1.0-personality #1 SMP seL4 personality x86_64 GNU/Linux
uid=0(root) gid=0(root) groups=0(root)
PRETTY_NAME="Ubuntu Direct static x86_64 (BusyBox + own programs)"
hola
[disp] pid=2 exit_group(0) exe=/bin/busybox
[init] shell exited with 0; respawning in 1s
back-from-respawn
```

## Artifacts

- Sources: `sel4-kernel-linux-direct/src/personality-dispatcher/` (`root_main.c`, `syscall_core.c/.h`, `syscall_names.h`, `gen_ramfs.py`, `linker.ld`, `Makefile`, `drive_pty.py`)
- Final boot log: `sel4-kernel-linux-direct/evidence/final-vm/qemu-dispatcher-boot.log` (+ intermediate `qemu-boot60-baseline.log`, `qemu-boot86-int-baseline.log`, `qemu-boot87-int.log`)
- ENOSYS: `sel4-kernel-linux-direct/evidence/final-vm/enosys-report.txt` (also `enosys-counts.txt`), hashes in `MANIFEST.txt`
- Build: `make -C src/personality-dispatcher` (needs host `gcc`, `python3`, `objdump` for the syscall→`int 0xC8` patching, B1 rootfs at `/tmp/opencode/sel4-direct/userspace/rootfs` or `ROOTFS=...`)
- Run interactive final: `python3 src/personality-dispatcher/drive_pty.py <log>` (PTY driver used for the final log)
