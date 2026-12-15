#!/usr/bin/env bash
# run_qemu_dynlib.sh -- reproduce the FF-FS file layer + file-backed mmap
# milestone on the pristine seL4 kernel.
#
# What it does:
#   1. builds firefox.img (FF-FS index of the Firefox tree + libxul closure)
#      with the builder delivered by track ff-fs, unless FF_IMG exists;
#   2. stages the W1 dispatcher (src/dynamic-loader/seL4-integration),
#      applies ff-mmap.patch then ff-dynlib.patch, builds the root task;
#   3. prepares a rootfs: B1 userspace + the dynamic guests, with libm,
#      libstdc++, libgcc_s, libpthread and libdl deliberately left OUT of
#      the ramfs so ld.so must serve them from the FF-FS disk;
#   4. boots QEMU with one legacy virtio-blk disk and drives the shell:
#      hello_dyn, t1 (generic C app, 5 NEEDED), t2 (generic C++ app),
#      fsmap (184 MiB file-backed mmap of libxul), firefox-bin --version,
#      and an ld.so trace of libxul's full closure.
#
# Env overrides: WORK, KERNEL, BASE_SRC, B1_ROOTFS, FF_IMG, TIMEOUT,
#                SKIP_BUILD=1, SKIP_ROOTFS=1.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
REPO="$(cd "$HERE/../../.." && pwd)"
WORK="${WORK:-/tmp/opencode/sel4-direct7/ff-dynlib}"
KERNEL="${KERNEL:-/home/e/Documentos/Proyecto predeterminado/sel4-linux-integration/first-build/kernel-x86_64-pc99}"
BASE_SRC="${BASE_SRC:-$REPO/src/dynamic-loader/seL4-integration}"
B1_ROOTFS="${B1_ROOTFS:-/tmp/opencode/sel4-direct/userspace/rootfs}"
FF_IMG="${FF_IMG:-$WORK/work/firefox.img}"
TIMEOUT="${TIMEOUT:-600}"
mkdir -p "$WORK/work" "$WORK/logs"

if [ ! -f "$FF_IMG" ]; then
    echo "[run] building $FF_IMG"
    python3 "$REPO/src/firefox-bringup/fs/build_firefox_img.py" \
        --out "$FF_IMG" --manifest "$WORK/work/firefox.manifest.json" \
        --expected "$WORK/work/ffread_expected.h"
fi

if [ "${SKIP_ROOTFS:-0}" != "1" ]; then
    echo "[run] preparing rootfs under $WORK/work/rootfs"
    rm -rf "$WORK/work/rootfs"
    # prepare_rootfs.sh runs the freshly built hello_dyn on the host and
    # exits with its status (42) because of `set -e`: tolerate that.
    sh "$BASE_SRC/prepare_rootfs.sh" "$B1_ROOTFS" "$WORK/work/rootfs" || true
    mkdir -p "$WORK/work/rootfs/usr/lib/firefox"
    for f in firefox-bin firefox dependentlibs.list; do
        cp -a "/usr/lib/firefox/$f" "$WORK/work/rootfs/usr/lib/firefox/"
    done
    # Remove the libraries that also live on the FF-FS disk: ld.so must
    # resolve them from virtio-blk (generic file layer), not from ramfs.
    rm -f "$WORK/work/rootfs"/lib/x86_64-linux-gnu/{libm.so.6,libstdc++.so.6,libgcc_s.so.1,libpthread.so.0,libdl.so.2}
    gcc -O2 -o "$WORK/work/rootfs/bin/t1" "$HERE/t1.c" \
        -Wl,--no-as-needed -l:libm.so.6 -l:libpthread.so.0 -l:libdl.so.2 -l:libz.so.1
    g++ -O2 -o "$WORK/work/rootfs/bin/t2" "$HERE/t2.cpp" -lm
    gcc -static -O2 -o "$WORK/work/rootfs/bin/fsmap" "$HERE/fsmap.c"
fi

if [ "${SKIP_BUILD:-0}" != "1" ]; then
    echo "[run] staging dispatcher from $BASE_SRC"
    rm -rf "$WORK/work/proj"
    cp -a "$BASE_SRC" "$WORK/work/proj"
    ( cd "$WORK/work/proj" && patch -p1 --forward < "$REPO/src/firefox-bringup/mmap/ff-mmap.patch" )
    ( cd "$WORK/work/proj" && patch -p1 --forward < "$HERE/ff-dynlib.patch" )
    make -C "$WORK/work/proj" -j3 ROOTFS="$WORK/work/rootfs" KERNEL="$KERNEL"
fi

ELF="$WORK/work/proj/out/root-task.elf"
[ -f "$ELF" ] || { echo "missing $ELF" >&2; exit 2; }
echo "[run] kernel   $KERNEL ($(sha256sum "$KERNEL" | cut -c1-16)..)"
echo "[run] roottask $ELF ($(sha256sum "$ELF" | cut -c1-16)..)"
echo "[run] disk     $FF_IMG ($(stat -c%s "$FF_IMG") bytes)"

INITRD="$ELF" TIMEOUT="$TIMEOUT" python3 "$HERE/drive_dynlib.py" "$WORK/logs/boot.log" "$FF_IMG" \
    'hello_dyn; echo status_hello=$?@@status_hello=' \
    't1; echo status_t1=$?@@status_t1=' \
    't2; echo status_t2=$?@@status_t2=' \
    'fsmap; echo status_fsmap=$?@@status_fsmap=' \
    '/usr/lib/firefox/firefox-bin --version; echo status_ffbin=$?@@status_ffbin=' \
    'LD_LIBRARY_PATH=/usr/lib/firefox:/lib/x86_64-linux-gnu LD_PRELOAD=/usr/lib/firefox/libxul.so LD_TRACE_LOADED_OBJECTS=1 /bin/hello_dyn; echo status_list=$?@@status_list='

echo "[run] serial log: $WORK/logs/boot.log"
grep -a 'status_hello=\|status_t1=\|status_t2=\|status_fsmap=\|status_ffbin=\|status_list=\|FSMAP ' "$WORK/logs/boot.log" || true
