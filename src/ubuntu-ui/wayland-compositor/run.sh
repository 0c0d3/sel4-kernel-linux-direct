#!/usr/bin/env bash
# run.sh -- build (unless SKIP_BUILD=1) and capture the Track G evidence:
# pristine seL4 + virtio-gpu-pci only (-vga none), guest Wayland compositor
# + wl_demo client, sendkey burst, screendumps into the evidence dir.
# No GIF is produced (capture.py still writes one; it goes to $WORK and is
# deleted, per the track instruction "NO generar GIF todavía").
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
WORK="${WORK:-/tmp/opencode/sel4-direct7/ff-wayland/work-wl}"
KERNEL="${KERNEL:-/home/e/Documentos/Proyecto predeterminado/sel4-linux-integration/first-build/kernel-x86_64-pc99}"
EVID="${EVID:-$HERE/../../../evidence/final-vm4/wayland/cycle-final}"
mkdir -p "$EVID"

if [ "${SKIP_BUILD:-0}" != "1" ]; then
    WORK="$WORK" KERNEL="$KERNEL" bash "$HERE/build.sh"
fi

python3 "$HERE/capture.py" \
    --kernel "$KERNEL" \
    --initrd "$WORK/proj/out/root-task.elf" \
    --outdir "$EVID" \
    --device virtio \
    --wait-ready WLDEMO_READY \
    --boot-timeout 150 \
    --keys a,b,spc \
    --extra-key-delay 4.0 \
    --gif-out "$WORK/_capture_ignore.gif"
rm -f "$WORK/_capture_ignore.gif"
echo "evidence in $EVID"
ls -l "$EVID"
