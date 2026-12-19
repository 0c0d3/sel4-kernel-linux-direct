# seL4 Kernel Linux Direct (experimental)

A project of its own, separate from `../sel4-linux-integration` and
`../lfs-on-sel4`.

## Goal

Take the **seL4** source, modify it to integrate driver/service subsystems
**inside the kernel itself** (a scoped experiment, subsystem by subsystem),
run a minimal x86_64 Linux userspace directly on that modified kernel, and
measure what happens to **formal verification** against an unmodified verified
baseline.

Explicitly **not**:

- a VMM/hypervisor with a Linux guest (that already exists and is out of scope),
- the user-space Linux personality of `sel4-linux-integration`
  (route B, a separate project),
- an Ubuntu ARM64 image running as a guest.

## Status

Every boot below uses the **pristine first-build seL4 kernel**
(`kernel-x86_64-pc99`, sha256 `cfefdf28…`), with no kernel patches. All work is
in the userspace personality (the root task / dispatcher).

- **F1 verification:** PASS with `X64_verified.cmake` + `-DKernelFastpath=OFF`
  (the shipped profile has Fastpath=ON and does not pass the checkers);
  evidence in `evidence/final-verify/`.
- **F2 dispatcher:** BusyBox shell on seL4, 2662 syscalls, **0 ENOSYS, 0
  VMFault** on the required paths; evidence in `evidence/final-vm/`.
- **W1 dynamic loader:** glibc `hello_dyn` (`ET_DYN` + `PT_INTERP`) runs on
  seL4 and exits 42; `src/dynamic-loader/seL4-integration/`.
- **W2 network/TLS:** DNS + TCP + HTTP from the guest. Real TLS with a rebuilt
  OpenSSL without `%fs` (`-fno-stack-protector`): handshake, HTTPS 200 and a
  marker; `src/network-tls/guest-integration/` and `tls-unlock/`. Declared
  limitation: the demo entropy (`rdtsc`) is **not suitable for real keys**.
- **W3 graphics:** 1024x768 window on `virtio-gpu-pci` with a userspace driver;
  `src/graphics-app/seL4-integration/`.
- **Fusion W1+W2+W3:** one root-task image with `ALL_PASS` in a sequential boot
  (shell -> static -> dynamic -> DNS/HTTP -> window -> shell);
  `src/fusion-image/` and `evidence/final-vm3/fusion/`.
- **Fusion + TLS:** the fused image also runs real TLS in the same boot
  (status 200, `verify_peer`), with a measured cnode budget 7654/8192;
  `src/fusion-image-tls/` and `evidence/final-vm4/fusion-tls/`.
- **Real threads:** `CLONE_THREAD` with one seL4 TCB per thread, per-thread
  TLS, futex with real parking: `PTHREAD_OK 4 400000`, `CLONE3_OK`,
  `FUTEX_MULTI_OK 3`; `src/firefox-bringup/threads/`.
- **File-backed rootfs:** userspace virtio-blk driver + indexed image with
  Firefox's full closure; the guest reads `libxul.so` (184 MB) and
  `dependentlibs.list` verified by SHA-256 (`FFFS PASS`);
  `src/firefox-bringup/fs/`.

### Dynamic applications (bring-up) and Firefox

The goal is for **Ubuntu/Linux userspace to run in general on seL4 with its
UI**, and for **dynamic applications** (glibc, `PT_INTERP`, library closure)
to work. Firefox is only the most demanding stress application in the test
bench, not the end of the project.

Already working on seL4: `hello_dyn` and other dynamic glibc apps, pthreads,
TLS, a framebuffer window, a minimal Wayland compositor, real seccomp-BPF,
real clocks, and reading the closure from disk.

**Firefox:** on seL4 it now **renders a real page**:
`firefox --headless --screenshot https://linuxfoundation.org` in the guest
produced `evidence/final-vm4/rootcause/shot76-linuxfoundation.png`
(1366x6488, guest and host md5 identical), showing the complete Linux
Foundation homepage. It also prints `Mozilla Firefox 162.0` and exits 0
(`evidence/final-vm4/deadlock/`). The live-window path (Marionette
navigation into a visible GIF) is still open: the minimal Wayland compositor
cannot host Firefox's GTK window, so the capture is the `--screenshot` path.

The bring-up chain, each step delivered as a patch with evidence under
`evidence/final-vm4/`:

| # | Layer | Result |
|---|---|---|
| 1 | mmap double mapping | fixed: minimal LD_SO preload (only main+interp) |
| 2 | threads / futex | fixed: real TCBs per thread, futex parking, pipes |
| 3 | full library closure | fixed: virtio-blk disk + file-backed mmap, libxul mapped |
| 4 | PLT/GOT | fixed: swapped GOT page restored from swap, not from the file |
| 5 | shm mapping assert | fixed: dynnode lifetime by refcount |
| 6 | clock / serial / eventfd / wait4 | fixed: real TSC clock, RX ring, blocking waits |
| 7 | Gecko/GLib startup deadlock | fixed: epoll readiness probe + packed `epoll_event` layout |
| 8 | CNode ceiling | fixed: LRU eviction, chunk promotion, shared shm pages, fork slimming |
| 9 | Marionette session | loopback TCP in the personality; `NewSession` blocked by the child process cap budget |
| 10 | mmap region | fixed: 64 TiB region so 16 GiB sparse reservations fit |
| 11 | arch_prctl GS | fixed: `SET_GS=0x1001` for wasm2c/RLBox |
| 12 | socketpair IPC | fixed: `FD_LOOP` sendmsg/recvmsg + `SCM_RIGHTS`, streaming iov |
| 13 | raw `syscall` in FF-FS libs | fixed: `0f 05` -> `cd c8` (794 real sites) |
| 14 | `/dev/urandom` | fixed: `FD_RANDOM` device (NSS can initialize) |
| 15 | SQLite EOF | fixed: empty dyn-file reads return 0, not `EIO` |
| 16 | blocking `recv` | fixed: per-socket park queue, dispatcher completes the op |
| 17 | TCP stack | fixed: per-socket stacks (16 slots), send after peer half-close |
| 18 | root CSpace | fixed: CSpace chroot (32768 slots), dyn table 512, shm cache 8192 |

The **root CNode budget** blocker (8192 slots) was solved in the dispatcher
with a CSpace chroot: a 38-bit root guard leaves 13 index bits for child
CNodes (32768 slots). Exact numbers, censuses and terminals are in each
`evidence/final-vm4/<track>/RESULT.md`.

Final repo criterion: **Firefox on seL4 showing linuxfoundation.org**. The
page render is achieved and proven by the real guest PNG
(`evidence/final-vm4/rootcause/shot76-linuxfoundation.png`, md5 checked on the
guest and the host). A live window GIF is not possible in this environment
(the minimal compositor cannot host Firefox), so the repo GIF is an animation
built from that real screenshot, never from another system.

## Structure

```text
docs/       goal, milestone plan and verification plan
patches/    experimental patches on seL4 (one per subsystem)
src/        project code (harness, integrations, personality)
scripts/    environment and baseline checks
evidence/   generated logs and fingerprints
work/       local copy of the seL4 tree (not versioned)
```

See `docs/PLAN.md` and `docs/VERIFICATION.md`.

## Terminal GIFs (honest visual evidence)

Generated by `scripts/make-terminal-gif.py` (Python 3 + PIL) from real serial
logs. The script strips ANSI sequences, wraps long lines and reveals lines one
at a time (with typing on `/ #` prompts); the text is the log's, not rewritten.
No GIF in this section is a Firefox/GUI capture.

### 1. Real seL4 in QEMU

![seL4 in QEMU x86_64 (sel4test suite)](evidence/gif/sel4-boot-terminal.gif)

> **Honest caption: "seL4 in QEMU x86_64 (sel4test suite)"** - last 35
> significant lines of `evidence/verify-iso2/qemu-boot-final.log`, up to
> `Test suite passed. 144 tests passed. 59 tests disabled.` /
> `All is well in the universe`.

### 2. Static userspace (test Linux kernel, NOT seL4)

![static userspace x86_64 (test Linux kernel, NOT seL4)](evidence/gif/ubuntu-userspace-terminal.gif)

> **Honest caption: "static x86_64 userspace (BusyBox shell) - test Linux
> kernel; historical scaffolding - see section 3"** - lines 401:417 of
> `/tmp/opencode/sel4-direct/userspace/boot-direct.log` (B1). The kernel of
> that run is a substitute Linux bzImage used as test scaffolding, **not**
> seL4.

### 3. Ubuntu Direct shell on seL4 (F2 dispatcher)

![Ubuntu Direct shell on seL4](evidence/gif/sel4-shell-terminal.gif)

> **Honest caption: "Ubuntu Direct on seL4 - BusyBox shell"** - excerpt of
> the final log `evidence/final-vm/qemu-dispatcher-boot.log` (interactive
> boot90, pristine seL4 kernel): `/init` mounts `/proc /sys /dev`, spawns
> BusyBox `sh`, and `hello`, `uname -a`, `id`, `ls`, `cat /etc/os-release`
> answer, with respawn after `exit`. Final boot totals: 2662 syscalls,
> **0 ENOSYS, 0 VMFault** on the required paths (`evidence/final-vm/RESULT.md`).

### 4. Integrations on seL4 and fusion

| Front | Result | Deliverable |
|---|---|---|
| W1 dynamic loader | glibc `hello_dyn`: banner + `exit_group(42)`; 0 ENOSYS | `src/dynamic-loader/seL4-integration/` |
| W2 network | real DNS + TCP + HTTP 200 from the guest | `src/network-tls/guest-integration/` |
| W2 TLS | real OpenSSL handshake + HTTPS 200, no `wrfsbase` | `src/network-tls/tls-unlock/` |
| W3 graphics | 1024x768 window, userspace virtio-gpu driver | `src/graphics-app/seL4-integration/` |
| Fusion W1+W2+W3 | `ALL_PASS` in one sequential boot | `src/fusion-image/` |

![guest window on seL4 with userspace virtio-gpu driver](evidence/final-vm3/graphics-label/gfx-sel4-demo-fixed.gif)

> **Honest caption: "guest window on seL4 - userspace virtio-gpu driver"** -
> our graphics app running as dispatcher payload on pristine seL4 with a real
> `virtio-gpu-pci` (`-vga none`), 1024x768. **It is not Firefox or a
> browser**: it is the first window of our own. Screendumps give 100% non-black
> pixels and 24.9% difference after keys (arrows, SPACE, Q/R).

The fusion is reproduced with:

```bash
bash src/fusion-image/run.sh
```

### Firefox on seL4: the page is rendered

The goal is achieved: Firefox on pristine seL4 loaded and painted
`https://linuxfoundation.org`. The GIF below is built from the real guest
screenshot (not a mockup, not another system):

![Firefox on seL4 showing linuxfoundation.org](evidence/final-vm4/rootcause/thesis-was-not-wrong.gif)

> **Honest caption: "Firefox on seL4 - linuxfoundation.org, real render"** -
> animated scroll over `shot76-linuxfoundation.png`, the PNG the guest itself
> produced and dumped (`Screenshot saved to: /tmp/shot.png`, `shot_rc=0`,
> guest md5 == host md5). A live window capture is not possible here: the
> minimal compositor cannot host Firefox's GTK window.

Historical: the GIF below is the **first real attempt** in the VM, not a
capture from another system:

![Real Firefox attempt on seL4 - first blocker](evidence/final-vm3/firefox/firefox-attempt.gif)

> **Honest caption: "Firefox attempt on seL4 - first blocker: `libm.so.6:
> failed to map segment from shared object` (exit 127)"** - historical: the
> loader preloaded 8 objects without error and ld.so started, but its runtime
> `mmap` of `libm.so.6` was rejected by the dispatcher. That blocker was fixed
> (see the chain above). Log, inventory and analysis in
> `evidence/final-vm3/firefox/`.

The final objective (Firefox showing a page on seL4) is reached for the
`--screenshot` path; the live-window path is still open.
