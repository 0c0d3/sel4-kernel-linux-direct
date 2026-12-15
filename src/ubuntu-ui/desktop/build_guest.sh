#!/usr/bin/env bash
# build_guest.sh -- assemble the ff-desktop guest image and root-task.elf.
#
#   WORK=/tmp/opencode/sel4-direct7/ff-desktop/work ./build_guest.sh
#
# Base dispatcher: ff-final (W1 dynld + mmap/filemap + dynlib + threads + bpf
# + FF-FS virtio-blk) with the W3 virtio-gpu driver and the Wayland AF_UNIX
# transport merged in (guest-build tree ff/proj).
# Rootfs (ramfs): B1 BusyBox + glibc/ld.so (patched) + compositor + init.
# Disk  (FF-FS): the GTK3 closure, fonts, schemas and the app binary.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
WORK="${WORK:-/tmp/opencode/sel4-direct7/ff-desktop/work}"
PROJ="${PROJ:-/tmp/opencode/sel4-direct7/ff-desktop/ff/proj}"
B1="${B1:-/tmp/opencode/sel4-direct/userspace/rootfs}"
KERNEL="${KERNEL:-/home/e/Documentos/Proyecto predeterminado/sel4-linux-integration/first-build/kernel-x86_64-pc99}"
APP="${APP:-/usr/bin/zenity}"
APPS="${APPS:-$APP --info --text=Hola-seL4-desde-GTK3}"
ROOTFS="$WORK/rootfs"

rm -rf "$ROOTFS"
mkdir -p "$ROOTFS"
cp -a "$B1/." "$ROOTFS/"
mkdir -p "$ROOTFS/tmp" "$ROOTFS/bin" "$ROOTFS/dev" "$ROOTFS/root" "$ROOTFS/etc" \
         "$ROOTFS/lib/x86_64-linux-gnu" "$ROOTFS/lib64" "$ROOTFS/usr/share/xkb"
chmod 1777 "$ROOTFS/tmp"

echo "== ff-desktop guest binaries"
gcc -static -O2 -Wall -o "$ROOTFS/bin/wl-compositor" "$HERE/guest/desktop_compositor.c"
gcc -static -O2 -Wall -o "$ROOTFS/init" "$HERE/guest/init_desktop.c"
mkdir -p "$ROOTFS/usr/bin"
cp "$APP" "$ROOTFS/usr/bin/zenity"
gcc -O2 -o "$ROOTFS/bin/hello_dyn" "/home/e/Documentos/Proyecto predeterminado/sel4-kernel-linux-direct/src/fusion-image/guest/hello_dyn.c"

# libc + loader stay in the ramfs: the ramfs generator patches their inline
# `syscall` sites to int 0xC8 (disk-served ELFs are left unpatched).
cp -L /lib/x86_64-linux-gnu/libc.so.6 "$ROOTFS/lib/x86_64-linux-gnu/libc.so.6"
cp -L /lib/x86_64-linux-gnu/ld-linux-x86-64.so.2 "$ROOTFS/lib/x86_64-linux-gnu/ld-linux-x86-64.so.2"
cp -L /lib/x86_64-linux-gnu/ld-linux-x86-64.so.2 "$ROOTFS/lib64/ld-linux-x86-64.so.2"

# xkb keymap text for wl_keyboard (generated on the host with xkbcomp)
if [ ! -s "$HERE/xkb-keymap.xkb" ]; then
    ( setxkbmap -print 2>/dev/null | xkbcomp -xkb - "$HERE/xkb-keymap.xkb" 2>/dev/null ) || true
fi
cp "$HERE/xkb-keymap.xkb" "$ROOTFS/usr/share/xkb/keymap.xkb"
# one font family in the ramfs (fontconfig scans directories, and FF-FS has
# no directory listing) + a minimal fontconfig config
mkdir -p "$ROOTFS/usr/share/fonts/truetype/dejavu" "$ROOTFS/etc/fonts"
cp /usr/share/fonts/truetype/dejavu/DejaVuSans.ttf /usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf "$ROOTFS/usr/share/fonts/truetype/dejavu/"
cat > "$ROOTFS/etc/fonts/fonts.conf" <<'FC'
<?xml version="1.0"?>
<!DOCTYPE fontconfig SYSTEM "fonts.dtd">
<fontconfig>
  <dir>/usr/share/fonts</dir>
  <cachedir>/tmp/fontcache</cachedir>
  <match target="pattern">
    <test name="family"><string>sans-serif</string></test>
    <edit name="family" mode="assign" binding="same"><string>DejaVu Sans</string></edit>
  </match>
</fontconfig>
FC
# minimal xkb data (rules/keycodes/symbols/types/compat) so libxkbcommon can
# compile the default keymap inside the guest: the 29 files strace measured
# (323 KB) from the host's /usr/share/X11/xkb
for f in \
  /usr/share/X11/xkb/compat/accessx \
  /usr/share/X11/xkb/compat/basic \
  /usr/share/X11/xkb/compat/caps \
  /usr/share/X11/xkb/compat/complete \
  /usr/share/X11/xkb/compat/iso9995 \
  /usr/share/X11/xkb/compat/ledcaps \
  /usr/share/X11/xkb/compat/lednum \
  /usr/share/X11/xkb/compat/ledscroll \
  /usr/share/X11/xkb/compat/level5 \
  /usr/share/X11/xkb/compat/misc \
  /usr/share/X11/xkb/compat/mousekeys \
  /usr/share/X11/xkb/compat/xfree86 \
  /usr/share/X11/xkb/keycodes/aliases \
  /usr/share/X11/xkb/keycodes/evdev \
  /usr/share/X11/xkb/rules/evdev \
  /usr/share/X11/xkb/symbols/inet \
  /usr/share/X11/xkb/symbols/keypad \
  /usr/share/X11/xkb/symbols/pc \
  /usr/share/X11/xkb/symbols/srvr_ctrl \
  /usr/share/X11/xkb/symbols/us \
  /usr/share/X11/xkb/types/basic \
  /usr/share/X11/xkb/types/complete \
  /usr/share/X11/xkb/types/extra \
  /usr/share/X11/xkb/types/iso9995 \
  /usr/share/X11/xkb/types/level5 \
  /usr/share/X11/xkb/types/mousekeys \
  /usr/share/X11/xkb/types/numpad \
  /usr/share/X11/xkb/types/pc ; do
    [ -f "$f" ] && cp --parents "$f" "$ROOTFS/"
done

{
  echo "# apps started by /init (one command line per app)"
  echo "$APPS"
} > "$ROOTFS/etc/desktop.apps"

echo "== GTK3 closure disk (FF-FS)"
python3 "$HERE/build_desktop_disk.py" --out "$WORK/desktop.img" \
    --manifest "$WORK/desktop.manifest.json" --apps $APP

echo "== rootfs size"
du -sh "$ROOTFS"

echo "== dispatcher image"
( cd "$PROJ" && rm -f build/ramfs_data.h )
make -C "$PROJ" -j3 ROOTFS="$ROOTFS" KERNEL="$KERNEL"
cp "$PROJ/out/root-task.elf" "$WORK/root-task.elf"
sha256sum "$WORK/root-task.elf" "$KERNEL" "$WORK/desktop.img"
