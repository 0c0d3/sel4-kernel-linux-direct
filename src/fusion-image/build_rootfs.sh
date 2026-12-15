#!/usr/bin/env bash
# build_rootfs.sh DEST_ROOTFS [B1_ROOTFS]
# FUSION rootfs: B1 base (original /init shell kept) + W1 dynamic guests &
# glibc + W2 nettest + W3 gfx-app. No sudo, no packages (host gcc + host libc).
set -eu
DEST=${1:?usage: build_rootfs.sh DEST [B1]}
B1=${2:-/tmp/opencode/sel4-direct/userspace/rootfs}
HERE="$(cd "$(dirname "$0")" && pwd)"
rm -rf "$DEST"; mkdir -p "$DEST"; cp -a "$B1/." "$DEST/"
gcc -O2 -o "$DEST/bin/hello_dyn"   "$HERE/guest/hello_dyn.c"
gcc -O2 -o "$DEST/bin/uname_dyn"   "$HERE/guest/uname_dyn.c"
gcc -O2 -no-pie -o "$DEST/bin/hello_nopie" "$HERE/guest/hello_nopie.c"
mkdir -p "$DEST/lib/x86_64-linux-gnu" "$DEST/lib64"
cp -L /lib/x86_64-linux-gnu/libc.so.6 "$DEST/lib/x86_64-linux-gnu/libc.so.6"
cp -L /lib/x86_64-linux-gnu/ld-linux-x86-64.so.2 "$DEST/lib/x86_64-linux-gnu/ld-linux-x86-64.so.2"
cp -L /lib/x86_64-linux-gnu/ld-linux-x86-64.so.2 "$DEST/lib64/ld-linux-x86-64.so.2"
gcc -static -O1 -Wall -o "$DEST/bin/nettest" "$HERE/guest/nettest.c"
gcc -static -O2 -Wall -DGFX_DRIVER_LABEL='"userspace virtio-gpu PCI (seL4 root task, FUSION W1+W2+W3)"' \
    -o "$DEST/bin/gfx-app" "$HERE/guest/gfx_app_sel4.c" "$HERE/guest/text_ui.c"
# NOTE: /init intentionally stays the B1 shell init (fusion runs gfx-app
# foreground from the shell, unlike W3 whose init_sel4 replaced /init).
ls -l "$DEST/bin/hello_dyn" "$DEST/bin/nettest" "$DEST/bin/gfx-app" "$DEST/lib/x86_64-linux-gnu/libc.so.6" "$DEST/init"
