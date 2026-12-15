#!/bin/bash
# run.sh -- F6 one-shot: build rootfs and capture the guest graphics demo.
#
#   ./run.sh [--device virtio-gpu|vga] [--outdir DIR]
#
# Defaults: virtio-gpu-pci, captures in the sandbox cycle dir, final GIF
# copied to ../../evidence/gif/gfx-app-demo.gif (repo evidence). No sudo.
set -euo pipefail
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
DEVICE="virtio-gpu"
OUTDIR="/tmp/opencode/sel4-direct4/graphics/captures/final"
while [ $# -gt 0 ]; do
  case "$1" in
    --device) DEVICE="$2"; shift 2;;
    --outdir) OUTDIR="$2"; shift 2;;
    *) echo "unknown arg: $1" >&2; exit 2;;
  esac
done

bash "$SCRIPT_DIR/build-rootfs.sh"
python3 "$SCRIPT_DIR/capture.py" --mode linux --device "$DEVICE" \
  --kernel /boot/vmlinuz-6.14.0-37-generic \
  --initrd /tmp/opencode/sel4-direct4/graphics/out/rootfs.cpio.gz \
  --outdir "$OUTDIR"

mkdir -p "$SCRIPT_DIR/../../evidence/gif"
cp "$OUTDIR/gfx-app-demo.gif" "$SCRIPT_DIR/../../evidence/gif/gfx-app-demo.gif"
echo "GIF -> $SCRIPT_DIR/../../evidence/gif/gfx-app-demo.gif"
echo "PNGs + serial.log + capture-info.txt -> $OUTDIR"
