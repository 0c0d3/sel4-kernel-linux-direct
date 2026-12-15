# Final status (2026-12-15)

## Verdict

**The main objective was NOT reached: Firefox does not show a page on seL4 yet.**
There is no PNG produced by Firefox and no screenshot of a rendered page. This
document records that honestly; nothing here is presented as success.

## What does work (verified on the pristine seL4 kernel `cfefdf28…`)

- The userspace personality (root task/dispatcher) on pristine seL4, with the
  BusyBox shell, thousands of syscalls and 0 ENOSYS on the required paths.
- Dynamic glibc applications (`ET_DYN` + `PT_INTERP`), real threads
  (`CLONE_THREAD`, futex parking), real seccomp-BPF, real clocks, eventfd,
  blocking `wait4`, serial RX buffering.
- Guest networking (DNS/TCP/HTTP), TLS, a file-backed rootfs served by a
  userspace virtio-blk driver, a 1024x768 window over a userspace virtio-gpu
  driver, and a minimal Wayland compositor.
- Firefox starts, maps its full 184 MB `libxul.so` closure from disk, creates
  40+ threads, prints `Mozilla Firefox 162.0` and exits 0.

## The final terminal

Marionette over a personality-provided loopback: the guest client receives the
hello (`marionetteProtocol: 3`), sends `WebDriver:NewSession`, and the browser
main thread stays in `Waiting for initial application window`
(`browser-idle-startup-tasks-finished`): Firefox never launches its content
process. The child fork used to fault in `0xffffffffffffff28` because
`plat_exec` cleared `fs_base` before resolving the path; that was fixed (the
child now exits 127 like Linux). A 45-minute boot does not unblock it.

Exact numbers, censuses and per-boot logs are in `evidence/final-vm4/*/RESULT.md`.

## Track summary

Each row is a delivered patch with evidence in `evidence/final-vm4/<track>/`:

| Track | Outcome |
|---|---|
| mmap | minimal LD_SO preload; Firefox reaches `main` |
| threads | real TCBs per thread, futex, pipes |
| fs | virtio-blk + Firefox closure from disk |
| dynlib | file-backed mmap, libxul mapped |
| plt | swapped GOT page restored from swap |
| assert | dynnode lifetime by refcount |
| clock | real TSC/RTC clocks, serial ring, eventfd, wait4 |
| gecko | epoll readiness probe + packed `epoll_event` |
| cnode | LRU eviction, chunk promotion |
| shmcap | shared shm pages, cap accounting |
| stable | reproducible startup to the same point |
| connect | content process reaches `execve` |
| marionette | loopback TCP, Marionette hello, `NewSession` sent |
| childcap | child cap budget measured and reduced; fs_base bug fixed |

## What is left

The remaining gap is architectural: the browser's content process needs more
resources than the 8192-slot root CNode of this kernel can hand out while the
parent keeps running. A real fix needs a redesign of the personality's memory
model (or a kernel with a larger CNode), not another one-line patch.

## Honesty note

The seL4 kernel was never modified: every result above comes from the
userspace personality on the pristine first-build kernel.
