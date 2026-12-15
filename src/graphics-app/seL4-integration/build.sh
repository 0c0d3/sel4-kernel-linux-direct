#!/usr/bin/env bash
# build.sh -- reproduce the W3 seL4 graphics boot image.
#
# Layout (mirrors how this session built it, all inside a sandbox dir --
# the F2 original in the project tree is never modified):
#   $WORK/proj/src/     dispatcher/ overlay (modified F2 copy) + Makefile
#   $WORK/rootfs/       copy of the B1 rootfs + our init/gfx-app binaries
#   $WORK/proj/out/root-task.elf   seL4 root-task image (kernel = initrd)
#
# Env overrides:
#   WORK      sandbox dir (default /tmp/opencode/sel4-direct5/graphics-int/work)
#   KERNEL    pristine seL4 kernel ELF
#   ROOTFS_SRC  B1 rootfs tree to copy (must contain bin/busybox etc.)
#
# The Makefile expects to run from a dir containing src/ (F2 quirk kept).
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
WORK="${WORK:-/tmp/opencode/sel4-direct5/graphics-int/work}"
KERNEL="${KERNEL:-/home/e/Documentos/Proyecto predeterminado/sel4-linux-integration/first-build/kernel-x86_64-pc99}"
ROOTFS_SRC="${ROOTFS_SRC:-/tmp/opencode/sel4-direct/userspace/rootfs}"

mkdir -p "$WORK/proj/src"
cp "$HERE"/dispatcher/Makefile "$WORK/proj/Makefile"
cp "$HERE"/dispatcher/root_main.c "$HERE"/dispatcher/syscall_core.c \
   "$HERE"/dispatcher/syscall_core.h "$HERE"/dispatcher/syscall_names.h \
   "$HERE"/dispatcher/gen_ramfs.py "$HERE"/dispatcher/linker.ld \
   "$WORK/proj/src/"

# fresh rootfs copy (B1 base; only /init and bin/gfx-app are replaced)
rm -rf "$WORK/rootfs"
cp -a "$ROOTFS_SRC" "$WORK/rootfs"

# guest payloads (static x86_64 Linux ELFs, loaded by the F2 dispatcher;
# gen_ramfs.py patches their syscall sites to int 0xC8 at build time)
gcc -static -O2 -Wall \
    -DGFX_DRIVER_LABEL='"userspace virtio-gpu PCI (seL4 root task)"' \
    -o "$WORK/rootfs/bin/gfx-app" \
    "$HERE/guest/gfx_app_sel4.c" "$HERE/guest/text_ui.c"
gcc -static -O2 -Wall -o "$WORK/rootfs/init" "$HERE/guest/init_sel4.c"

make -C "$WORK/proj" KERNEL="$KERNEL" ROOTFS="$WORK/rootfs"
echo "built: $WORK/proj/out/root-task.elf"
sha256sum "$WORK/proj/out/root-task.elf" "$KERNEL"
