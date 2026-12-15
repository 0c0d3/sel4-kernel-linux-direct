#!/usr/bin/env bash
# run.sh -- FUSION reproduce: build fused root-task from THIS tree, boot
# pristine seL4 kernel + virtio-net(us) + virtio-gpu in ONE QEMU session and
# drive sequentially: shell -> hello -> hello_dyn -> nettest -> wget
# localhost -> gfx-app (screendump gpu0 + sendkey RIGHT/DOWN/ESC) -> shell.
# Env: WORK (sandbox, no spaces; default /tmp/opencode/sel4-direct6/fusion),
#      KERNEL, B1, OUTLOG, SKIP_BUILD=1 to boot an existing elf.
set -eu
HERE="$(cd "$(dirname "$0")" && pwd)"
WORK="${WORK:-/tmp/opencode/sel4-direct6/fusion}"
KERNEL="${KERNEL:-/home/e/Documentos/Proyecto predeterminado/sel4-linux-integration/first-build/kernel-x86_64-pc99}"
OUTLOG="${OUTLOG:-$WORK/qemu-fusion-boot.log}"
mkdir -p "$WORK/logs" "$WORK/cycles"
if [ "${SKIP_BUILD:-0}" != "1" ]; then
  rm -rf "$WORK/proj" "$WORK/rootfs"
  mkdir -p "$WORK/proj"
  cp "$HERE/Makefile" "$HERE/gen_ca_c.py" "$WORK/proj/"
  cp -a "$HERE/src" "$WORK/proj/src"
  bash "$HERE/build_rootfs.sh" "$WORK/rootfs" "${B1:-/tmp/opencode/sel4-direct/userspace/rootfs}"
  make -C "$WORK/proj" ROOTFS="$WORK/rootfs" W2_WITH_TLS=0 KERNEL="$KERNEL"
fi
INITRD="${INITRD:-$WORK/proj/out/root-task.elf}" FUSION_DIR="$WORK" \
  python3 "$HERE/drive_fusion.py" "$OUTLOG" "$WORK/frame"
echo "log: $OUTLOG"; ls -l "$WORK"/frame-*.ppm 2>/dev/null || true
