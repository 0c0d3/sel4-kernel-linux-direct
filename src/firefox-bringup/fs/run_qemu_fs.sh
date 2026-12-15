#!/usr/bin/env bash
# run_qemu_fs.sh -- reproduce the FF-FS milestone: a read-only virtio-blk
# raw disk carrying the whole Firefox closure is served by the seL4 root
# task (userspace legacy virtio-blk driver, polling, no IRQ), and a static
# guest test reads libxul.so + dependentlibs.list from it and verifies the
# bytes against host truth.
#
# Boot: pristine seL4 kernel (sha256 cfefdf28...) + root-task ELF as initrd.
# QEMU: one virtio-blk-pci legacy (disable-modern=on), serial to a file.
#
# Env overrides:
#   WORK        sandbox dir (must be space-free; default /tmp/opencode/sel4-direct7/ff-fs)
#   KERNEL      pristine seL4 kernel ELF
#   BASE_SRC    dispatcher source tree to patch (default graphics-app dispatcher)
#   ROOTFS_SRC  B1 rootfs (contains /bin/busybox and friends)
#   SKIP_BUILD=1 boot the existing WORK/proj/out/root-task.elf
#   SKIP_IMG=1   reuse WORK/work/img/firefox.img
#   TIMEOUT     seconds to wait for FFFS PASS/FAIL (default 300)
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
REPO="$(cd "$HERE/../../.." && pwd)"
WORK="${WORK:-/tmp/opencode/sel4-direct7/ff-fs}"
KERNEL="${KERNEL:-/home/e/Documentos/Proyecto predeterminado/sel4-linux-integration/first-build/kernel-x86_64-pc99}"
BASE_SRC="${BASE_SRC:-$REPO/src/graphics-app/seL4-integration/dispatcher}"
ROOTFS_SRC="${ROOTFS_SRC:-/tmp/opencode/sel4-direct/userspace/rootfs}"
TIMEOUT="${TIMEOUT:-300}"
IMG="$WORK/work/img/firefox.img"
EXPHD="$WORK/work/img/ffread_expected.h"
MANIFEST="$WORK/work/img/firefox.manifest.json"
ELF="$WORK/work/proj/out/root-task.elf"
OUTLOG="${OUTLOG:-$WORK/logs/qemu-fs-boot.log}"
mkdir -p "$WORK/work/img" "$WORK/logs"

if [ "${SKIP_IMG:-0}" != "1" ]; then
    echo "[run] building $IMG (Firefox tree + ldd closure)"
    python3 "$HERE/build_firefox_img.py" --out "$IMG" --manifest "$MANIFEST" --expected "$EXPHD"
fi

if [ "${SKIP_BUILD:-0}" != "1" ]; then
    echo "[run] staging dispatcher from $BASE_SRC"
    rm -rf "$WORK/work/proj" "$WORK/work/rootfs"
    mkdir -p "$WORK/work/proj"
    cp -a "$BASE_SRC/." "$WORK/work/proj/src/"
    if [ -f "$HERE/ff-fs.patch" ]; then
        ( cd "$WORK/work/proj/src" && patch -p1 --forward < "$HERE/ff-fs.patch" )
    fi
    cp "$WORK/work/proj/src/Makefile" "$WORK/work/proj/Makefile"
    echo "[run] compiling guest test (static Linux ABI ELF)"
    cp -a "$ROOTFS_SRC" "$WORK/work/rootfs"
    gcc -static -O2 -Wall -I "$(dirname "$EXPHD")" -I "$HERE/guest" \
        -o "$WORK/work/rootfs/init" "$HERE/guest/ffread.c" "$HERE/guest/sha256.c"
    echo "[run] building root task"
    make -C "$WORK/work/proj" -j3 ROOTFS="$WORK/work/rootfs" KERNEL="$KERNEL"
fi

[ -f "$IMG" ] || { echo "missing image $IMG" >&2; exit 2; }
[ -f "$ELF" ] || { echo "missing root task $ELF" >&2; exit 2; }

echo "[run] kernel   $KERNEL ($(sha256sum "$KERNEL" | cut -c1-16)..)"
echo "[run] roottask $ELF ($(sha256sum "$ELF" | cut -c1-16)..)"
echo "[run] disk     $IMG ($(stat -c%s "$IMG") bytes)"
rm -f "$OUTLOG"
qemu-system-x86_64 \
    -cpu Nehalem,-vme,+pdpe1gb,-xsave,-xsaveopt,-xsavec,-fsgsbase,-invpcid,+syscall,+lm,enforce \
    -smp 1 -m size=3G -display none -vga none -no-reboot \
    -serial "file:$OUTLOG" \
    -drive "file=$IMG,if=none,id=ffdisk,format=raw,readonly=on" \
    -device virtio-blk-pci,drive=ffdisk,disable-modern=on \
    -kernel "$KERNEL" -initrd "$ELF" &
QPID=$!
trap 'kill $QPID 2>/dev/null || true' EXIT
rc=1
for _ in $(seq 1 "$TIMEOUT"); do
    sleep 1
    if grep -aq "FFFS PASS\|FFFS FAIL\|FFFS CHECK FAIL" "$OUTLOG" 2>/dev/null; then rc=0; break; fi
    if ! kill -0 "$QPID" 2>/dev/null; then break; fi
done
sleep 1
kill "$QPID" 2>/dev/null || true
wait "$QPID" 2>/dev/null || true
trap - EXIT

echo "[run] serial log: $OUTLOG ($(stat -c%s "$OUTLOG" 2>/dev/null || echo 0) bytes)"
if grep -aq "FFFS PASS" "$OUTLOG"; then
    echo "[run] FFFS PASS"
    exit 0
fi
echo "[run] NO FFFS PASS -- tail of log:" >&2
tail -40 "$OUTLOG" >&2 || true
exit 1
