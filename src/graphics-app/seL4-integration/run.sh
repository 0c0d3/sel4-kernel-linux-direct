#!/usr/bin/env bash
# run.sh -- build (unless SKIP_BUILD=1) and capture the final W3 evidence:
# pristine seL4 + virtio-gpu-pci only (-vga none), guest gfx-app window,
# sendkey burst, screendumps + GIF into evidence/final-vm2/graphics/.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
WORK="${WORK:-/tmp/opencode/sel4-direct5/graphics-int/work}"
KERNEL="${KERNEL:-/home/e/Documentos/Proyecto predeterminado/sel4-linux-integration/first-build/kernel-x86_64-pc99}"
EVID="${EVID:-/home/e/Documentos/Proyecto predeterminado/sel4-kernel-linux-direct/evidence/final-vm2/graphics}"
mkdir -p "$EVID"

if [ "${SKIP_BUILD:-0}" != "1" ]; then
    WORK="$WORK" KERNEL="$KERNEL" bash "$HERE/build.sh"
fi

python3 "$HERE/capture.py" \
    --kernel "$KERNEL" \
    --initrd "$WORK/proj/out/root-task.elf" \
    --outdir "$EVID" \
    --device virtio \
    --boot-timeout 90 \
    --extra-key-delay 3.0

# regenerate the named evidence GIF from the saved frames (PIL script)
python3 "$HERE/make_frames_gif.py" \
    --in "$EVID/frame-1-initial-gpu0.png" \
    --in "$EVID/frame-2-afterkeys-gpu0.png" \
    --out "$EVID/gfx-sel4-demo.gif" \
    --duration-ms 900
echo "evidence in $EVID"
ls -l "$EVID"
