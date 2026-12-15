#!/bin/sh
# prepare_rootfs.sh <B1-rootfs> <dest-rootfs>
# Copies the B1 static rootfs and adds the dynamic guests + glibc
# runtime (libc.so.6, ld-linux-x86-64.so.2) that src/gen_ramfs.py
# embeds. No sudo, no package installs (host gcc + host libc only).
set -eu
SRC=${1:?usage: prepare_rootfs.sh <B1-rootfs> <dest-rootfs>}
DEST=${2:?usage: prepare_rootfs.sh <B1-rootfs> <dest-rootfs>}
HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
mkdir -p "$DEST"
cp -a "$SRC/." "$DEST/"
gcc -O2 -o "$DEST/bin/hello_dyn"   "$HERE/guest/hello_dyn.c"
gcc -O2 -o "$DEST/bin/uname_dyn"   "$HERE/guest/uname_dyn.c"
gcc -O2 -no-pie -o "$DEST/bin/hello_nopie" "$HERE/guest/hello_nopie.c"
mkdir -p "$DEST/lib/x86_64-linux-gnu" "$DEST/lib64" "$DEST/usr/lib/x86_64-linux-gnu"
cp -L /lib/x86_64-linux-gnu/libc.so.6 "$DEST/lib/x86_64-linux-gnu/libc.so.6"
cp -L /lib/x86_64-linux-gnu/ld-linux-x86-64.so.2 "$DEST/lib/x86_64-linux-gnu/ld-linux-x86-64.so.2"
cp -L /lib/x86_64-linux-gnu/ld-linux-x86-64.so.2 "$DEST/lib64/ld-linux-x86-64.so.2"
echo "prepared $DEST"
ls -l "$DEST/bin/hello_dyn" "$DEST/bin/uname_dyn" "$DEST/bin/hello_nopie" \
       "$DEST/lib/x86_64-linux-gnu/libc.so.6" "$DEST/lib64/ld-linux-x86-64.so.2"
"$DEST/bin/hello_dyn"; echo "host hello_dyn exit=$?"
"$DEST/bin/uname_dyn"; echo "host uname_dyn exit=$?"
