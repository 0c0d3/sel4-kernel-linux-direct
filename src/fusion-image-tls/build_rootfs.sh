#!/usr/bin/env bash
# build_rootfs.sh DEST_ROOTFS [B1_ROOTFS]
# FUSION-TLS rootfs: B1 base (original /init shell kept) + W1 dynamic guests
# & glibc + W2 nettest + tlstest + W3 gfx-app. No sudo, no packages.
#
# cnode-budget notes (see README): /bin/uname is a busybox symlink instead of
# a second 739KB ELF, and lib64/ld-linux is a symlink to the single copy
# under lib/x86_64-linux-gnu (gen_ramfs.py emits the symlink node).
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
gcc -static -O1 -Wall -o "$DEST/bin/nettest" "$HERE/guest/nettest.c"
gcc -static -O1 -Wall -fno-stack-protector -o "$DEST/bin/tlstest" "$HERE/guest/tlstest.c"
gcc -static -O2 -Wall -DGFX_DRIVER_LABEL='"userspace virtio-gpu PCI (seL4 root task, FUSION-TLS W1+W2+W3)"' \
    -o "$DEST/bin/gfx-app" "$HERE/guest/gfx_app_sel4.c" "$HERE/guest/text_ui.c"
# cnode budget: one uname implementation (busybox) instead of a second ELF
rm -f "$DEST/bin/uname"; ln -s busybox "$DEST/bin/uname"
# NOTE: /init intentionally stays the B1 shell init (gfx-app runs in
# foreground from the shell, unlike W3 whose init_sel4 replaced /init).
ls -l "$DEST/bin/hello_dyn" "$DEST/bin/nettest" "$DEST/bin/tlstest" "$DEST/bin/gfx-app" "$DEST/lib/x86_64-linux-gnu/libc.so.6" "$DEST/init"
