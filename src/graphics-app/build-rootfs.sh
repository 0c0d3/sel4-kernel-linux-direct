#!/bin/bash
# build-rootfs.sh -- build the F6 graphics test-vm rootfs (static, no sudo).
#
# Compiles gfx-app + init (gcc -static), copies the DRM fbdev modules of
# the chosen host kernel (virtio_dma_buf, virtio-gpu, bochs; .ko.zst is
# decompressed with zstd into the sandbox) and packs a gzip'd newc cpio
# (python writer adapted from TAREA B's gen_newc.py, owner 0:0 with
# synthesized /dev nodes) usable directly as QEMU -initrd.
#
# Usage: ./build-rootfs.sh [--workdir DIR] [--kernelver VER]
# Env:   GFX_WORKDIR, KERNELVER
# Output: $WORKDIR/out/rootfs.cpio.gz (+ MANIFEST.txt with sha256/file)
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
WORKDIR="${GFX_WORKDIR:-/tmp/opencode/sel4-direct4/graphics}"
KERNELVER="${KERNELVER:-6.14.0-37-generic}"
while [ $# -gt 0 ]; do
  case "$1" in
    --workdir) WORKDIR="$2"; shift 2;;
    --kernelver) KERNELVER="$2"; shift 2;;
    *) echo "unknown arg: $1" >&2; exit 2;;
  esac
done

ROOTFS="$WORKDIR/rootfs"
OUT="$WORKDIR/out"
mkdir -p "$ROOTFS/bin" "$ROOTFS/modules" "$ROOTFS/proc" "$ROOTFS/sys" "$ROOTFS/dev" "$ROOTFS/tmp" "$OUT"

echo "== compiling static binaries"
gcc -static -O2 -s -Wall -o "$ROOTFS/bin/gfx-app" "$SCRIPT_DIR/gfx_app.c" "$SCRIPT_DIR/text_ui.c"
gcc -static -O2 -s -Wall -o "$ROOTFS/init" "$SCRIPT_DIR/init.c"
file "$ROOTFS/bin/gfx-app" "$ROOTFS/init"

echo "== modules for kernel $KERNELVER"
MODBASE="/lib/modules/$KERNELVER/kernel"
copy_mod () { # $1 = dest name, $2 = path (may be .ko or .ko.zst)
  if [ -f "$2" ]; then
    case "$2" in
      *.zst) zstd -d -c -q "$2" > "$ROOTFS/modules/$1";;
      *) cp "$2" "$ROOTFS/modules/$1";;
    esac
    echo "  $1 <- $2 ($(stat -c%s "$ROOTFS/modules/$1") bytes)"
  else
    echo "  MISSING $2" >&2
  fi
}
copy_mod virtio_dma_buf.ko "$MODBASE/drivers/virtio/virtio_dma_buf.ko.zst"
copy_mod virtio_dma_buf.ko "$MODBASE/drivers/virtio/virtio_dma_buf.ko"
copy_mod virtio-gpu.ko     "$MODBASE/drivers/gpu/drm/virtio/virtio-gpu.ko.zst"
copy_mod virtio-gpu.ko     "$MODBASE/drivers/gpu/drm/virtio/virtio-gpu.ko"
copy_mod bochs.ko          "$MODBASE/drivers/gpu/drm/tiny/bochs.ko.zst"
copy_mod bochs.ko          "$MODBASE/drivers/gpu/drm/tiny/bochs.ko"

echo "== packing newc cpio"
cat > "$WORKDIR/gen_newc.py" <<'PYEOF'
import os, stat, sys
root, outpath = sys.argv[1], sys.argv[2]
entries = []
def add(arc, full):
    st = os.lstat(full); mode = st.st_mode
    if stat.S_ISLNK(mode):
        entries.append((arc, mode, os.readlink(full).encode(), 0, 0))
    elif stat.S_ISDIR(mode):
        entries.append((arc, mode, b'', 0, 0))
    elif stat.S_ISREG(mode):
        with open(full, 'rb') as fh: entries.append((arc, mode, fh.read(), 0, 0))
    elif stat.S_ISCHR(mode) or stat.S_ISBLK(mode):
        entries.append((arc, mode, b'', os.major(st.st_rdev), os.minor(st.st_rdev)))
    else:
        entries.append((arc, mode, b'', 0, 0))
entries.append((".", stat.S_IFDIR | 0o755, b'', 0, 0))
for cur, dirs, files in os.walk(root):
    for name in dirs + files:
        full = os.path.join(cur, name)
        add("./" + os.path.relpath(full, root), full)
    dirs[:] = [d for d in dirs if not os.path.islink(os.path.join(cur, d))]
have = {e[0] for e in entries}
for arc, mode, maj, mnr in [
    ("./dev/console", stat.S_IFCHR | 0o600, 5, 1),
    ("./dev/null",    stat.S_IFCHR | 0o666, 1, 3),
    ("./dev/zero",    stat.S_IFCHR | 0o666, 1, 5),
    ("./dev/tty",     stat.S_IFCHR | 0o666, 5, 0),
    ("./dev/ttyS0",   stat.S_IFCHR | 0o600, 4, 64),
    ("./dev/ptmx",    stat.S_IFCHR | 0o666, 5, 2),
]:
    if arc not in have:
        entries.append((arc, mode, b'', maj, mnr))
entries.sort(key=lambda e: e[0])
ino = 1
with open(outpath, 'wb') as out:
    def emit(name, mode, data, rmaj, rmin):
        global ino
        hdr = ("070701%08X%08X%08X%08X%08X%08X%08X%08X%08X%08X%08X%08X%08X" %
               (ino, mode, 0, 0, 1, 0, len(data), 0, 0, rmaj, rmin, len(name) + 1, 0))
        ino += 1
        raw = hdr.encode() + name.encode() + b'\0'
        out.write(raw + b'\0' * ((4 - len(raw) % 4) % 4))
        out.write(data + b'\0' * ((4 - len(data) % 4) % 4))
    for arc, mode, data, rmaj, rmin in entries:
        emit(arc, mode, data, rmaj, rmin)
    emit("TRAILER!!!", 0, b'', 0, 0)
    pos = out.tell()
    out.write(b'\0' * ((512 - pos % 512) % 512))
PYEOF
python3 "$WORKDIR/gen_newc.py" "$ROOTFS" "$WORKDIR/rootfs.cpio"
gzip -n -9 -c "$WORKDIR/rootfs.cpio" > "$OUT/rootfs.cpio.gz"

{
  echo "F6 graphics rootfs manifest ($(date -Is 2>/dev/null || echo manual))"
  echo "kernelver: $KERNELVER"
  echo "workdir: $WORKDIR"
  (cd "$ROOTFS" && find . -type f | sort | xargs sha256sum)
  sha256sum "$OUT/rootfs.cpio.gz"
  file "$ROOTFS/bin/gfx-app" "$ROOTFS/init"
} > "$OUT/MANIFEST.txt"
cat "$OUT/MANIFEST.txt"
echo "OK -> $OUT/rootfs.cpio.gz"
