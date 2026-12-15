#!/usr/bin/env bash
# build.sh -- Track G (Wayland compositor) seL4 boot image.
#
# Layout (everything inside the sandbox; the delivered W3 tree is untouched):
#   $WORK/proj/src/   dispatcher overlay (F2/W3 copy + AF_UNIX + shared memfd)
#   $WORK/rootfs/     B1 rootfs + /init, /bin/wl-compositor, /bin/wl-demo
#   $WORK/proj/out/root-task.elf
#
# Env overrides:
#   WORK       sandbox dir (default /tmp/opencode/sel4-direct7/ff-wayland/work-wl)
#   KERNEL     pristine seL4 kernel ELF
#   ROOTFS_SRC base rootfs tree (default /tmp/opencode/sel4-direct/userspace/rootfs)
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
WORK="${WORK:-/tmp/opencode/sel4-direct7/ff-wayland/work-wl}"
KERNEL="${KERNEL:-/home/e/Documentos/Proyecto predeterminado/sel4-linux-integration/first-build/kernel-x86_64-pc99}"
ROOTFS_SRC="${ROOTFS_SRC:-/tmp/opencode/sel4-direct/userspace/rootfs}"

mkdir -p "$WORK/proj/src"
cp "$HERE"/dispatcher/Makefile "$WORK/proj/Makefile"
cp "$HERE"/dispatcher/root_main.c "$HERE"/dispatcher/syscall_core.c \
   "$HERE"/dispatcher/syscall_core.h "$HERE"/dispatcher/syscall_names.h \
   "$HERE"/dispatcher/gen_ramfs.py "$HERE"/dispatcher/linker.ld \
   "$WORK/proj/src/"

rm -rf "$WORK/rootfs"
cp -a "$ROOTFS_SRC" "$WORK/rootfs"
mkdir -p "$WORK/rootfs/tmp" "$WORK/rootfs/bin"
chmod 1777 "$WORK/rootfs/tmp"

gcc -static -O2 -Wall -o "$WORK/rootfs/bin/wl-compositor" "$HERE/guest/wayland_compositor.c"
gcc -static -O2 -Wall -o "$WORK/rootfs/bin/wl-demo" "$HERE/guest/wl_demo.c"
gcc -static -O2 -Wall -o "$WORK/rootfs/init" "$HERE/guest/init_wl.c"

make -C "$WORK/proj" KERNEL="$KERNEL" ROOTFS="$WORK/rootfs"
echo "built: $WORK/proj/out/root-task.elf"
sha256sum "$WORK/proj/out/root-task.elf" "$KERNEL"
