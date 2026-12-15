#!/usr/bin/env bash
# run_qemu_final.sh -- reproduce the final integrated image (W1 + ff-mmap +
# ff-dynlib + ff-threads + ff-bpf) on the pristine seL4 kernel.
#
# What it does:
#   1. stages W1 (src/dynamic-loader/seL4-integration) and applies
#      ff-final.patch (the single integration patch, applies cleanly);
#   2. prepares a rootfs: B1 userspace + dynamic guests + threads/seccomp
#      tests, with libm/libstdc++/libgcc_s/libpthread/libdl deliberately
#      left OUT of the ramfs so ld.so serves them from the FF-FS disk;
#   3. builds the root task;
#   4. boots QEMU with one legacy virtio-blk disk and drives the shell:
#      hello_dyn, pthread_test, seccomp_test, t1, t2, fsmap and finally
#      firefox-bin --version (last: it currently ends in a documented hang).
#
# Env overrides: WORK, KERNEL, BASE_SRC, B1_ROOTFS, FF_IMG, TIMEOUT,
#                SKIP_BUILD=1, SKIP_ROOTFS=1.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
REPO="$(cd "$HERE/../../.." && pwd)"
WORK="${WORK:-/tmp/opencode/sel4-direct7/ff-final}"
KERNEL="${KERNEL:-/home/e/Documentos/Proyecto predeterminado/sel4-linux-integration/first-build/kernel-x86_64-pc99}"
BASE_SRC="${BASE_SRC:-$REPO/src/dynamic-loader/seL4-integration}"
B1_ROOTFS="${B1_ROOTFS:-/tmp/opencode/sel4-direct/userspace/rootfs}"
FF_IMG="${FF_IMG:-/tmp/opencode/sel4-direct7/ff-fs/work/img/firefox.img}"
TIMEOUT="${TIMEOUT:-600}"
mkdir -p "$WORK/work" "$WORK/logs"

if [ ! -f "$FF_IMG" ]; then
    echo "[run] building $FF_IMG with the ff-fs builder"
    mkdir -p "$WORK/work"
    python3 "$REPO/src/firefox-bringup/fs/build_firefox_img.py" \
        --out "$WORK/work/firefox.img" --manifest "$WORK/work/firefox.manifest.json" \
        --expected "$WORK/work/ffread_expected.h"
    FF_IMG="$WORK/work/firefox.img"
fi

echo "[run] staging dispatcher from $BASE_SRC"
rm -rf "$WORK/work/proj"
cp -a "$BASE_SRC" "$WORK/work/proj"
( cd "$WORK/work/proj" && patch -p1 --forward < "$HERE/ff-final.patch" )

if [ "${SKIP_ROOTFS:-0}" != "1" ]; then
    echo "[run] preparing rootfs under $WORK/work/rootfs"
    rm -rf "$WORK/work/rootfs"
    # prepare_rootfs.sh ends by running hello_dyn on the host (exit 42).
    sh "$WORK/work/proj/prepare_rootfs.sh" "$B1_ROOTFS" "$WORK/work/rootfs" || true
    # The threads track's static/raw variants are already validated in that
    # track; they are not part of the final criterion and each embedded MiB
    # costs ~256 root-CNode slots.  gen_ramfs skips them as optional.
    rm -f "$WORK/work/rootfs/bin/pthread_test_static" \
          "$WORK/work/rootfs/bin/clone3_direct" \
          "$WORK/work/rootfs/bin/futex_multi"
    mkdir -p "$WORK/work/rootfs/usr/lib/firefox"
    for f in firefox-bin firefox dependentlibs.list; do
        cp -a "/usr/lib/firefox/$f" "$WORK/work/rootfs/usr/lib/firefox/"
    done
    # These libraries also live on the FF-FS disk: ld.so must resolve them
    # from virtio-blk (generic file layer), not from the ramfs.
    rm -f "$WORK/work/rootfs"/lib/x86_64-linux-gnu/{libm.so.6,libstdc++.so.6,libgcc_s.so.1,libpthread.so.0,libdl.so.2}
    gcc -O2 -o "$WORK/work/rootfs/bin/t1" "$HERE/t1.c" \
        -Wl,--no-as-needed -l:libm.so.6 -l:libpthread.so.0 -l:libdl.so.2 -l:libz.so.1
    g++ -O2 -o "$WORK/work/rootfs/bin/t2" "$HERE/t2.cpp" -lm
    gcc -static -O2 -o "$WORK/work/rootfs/bin/fsmap" "$HERE/fsmap.c"
fi

if [ "${SKIP_BUILD:-0}" != "1" ]; then
    make -C "$WORK/work/proj" -j3 ROOTFS="$WORK/work/rootfs" KERNEL="$KERNEL"
fi

ELF="$WORK/work/proj/out/root-task.elf"
[ -f "$ELF" ] || { echo "missing $ELF" >&2; exit 2; }
echo "[run] kernel   $KERNEL ($(sha256sum "$KERNEL" | cut -c1-16)..)"
echo "[run] roottask $ELF ($(sha256sum "$ELF" | cut -c1-16)..)"
echo "[run] disk     $FF_IMG ($(stat -c%s "$FF_IMG") bytes)"

if [ "${SKIP_BOOT:-0}" = "1" ]; then
    echo "[run] SKIP_BOOT=1: root task built, not booting"
    exit 0
fi

INITRD="$ELF" TIMEOUT="$TIMEOUT" python3 "$HERE/drive_final.py" "$WORK/logs/final-boot.log" "$FF_IMG" \
    'hello_dyn; echo status_hello=$?@@status_hello=' \
    'pthread_test; echo status_pt=$?@@status_pt=' \
    'seccomp_test; echo status_sc=$?@@status_sc=' \
    't1; echo status_t1=$?@@status_t1=' \
    't2; echo status_t2=$?@@status_t2=' \
    'fsmap; echo status_fsmap=$?@@status_fsmap=' \
    '/usr/lib/firefox/firefox-bin --version; echo status_ffbin=$?@@status_ffbin='

echo "[run] serial log: $WORK/logs/final-boot.log"
grep -a 'status_hello=\|status_pt=\|status_sc=\|status_t1=\|status_t2=\|status_fsmap=\|status_ffbin=\|PTHREAD_OK\|SECCOMP_ALL_DONE\|FSMAP ' "$WORK/logs/final-boot.log" || true
