#!/usr/bin/env bash
HERE="$(cd "$(dirname "$0")" && pwd)"; RUN="$HERE/run"; cd "$RUN"
pkill -x compositor-host 2>/dev/null
export XDG_RUNTIME_DIR="$RUN" WL_HOSTTEST=1 WL_HOSTTEST_FRAME="$RUN/frame-demo.ppm" WL_KEYMAP="$HERE/xkb/keymap.xkb"
unset WAYLAND_DISPLAY DISPLAY DBUS_SESSION_BUS_ADDRESS
"$HERE/compositor-host" > comp-demo.log 2>&1 < /dev/null &
COMP=$!; sleep 0.4
timeout 4 "$HERE/wl-demo-host" > demo.log 2>&1 < /dev/null
sleep 0.3; kill $COMP 2>/dev/null; wait $COMP 2>/dev/null
echo "---- comp"; grep -a "COMPOSITOR" comp-demo.log | tail -6; echo "---- demo"; tail -6 demo.log
python3 - <<'PY'
from PIL import Image
from collections import Counter
im = Image.open('frame-demo.ppm').convert('RGB')
w = im.crop((32,32,672,512))
print('window distinct:', len(Counter(w.resize((64,48)).getdata())))
im.save('frame-demo.png'); w.resize((320,240)).save('frame-demo-window.png')
PY
