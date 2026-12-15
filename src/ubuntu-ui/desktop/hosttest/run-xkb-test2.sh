#!/usr/bin/env bash
HERE="$(cd "$(dirname "$0")" && pwd)"
RUN="$HERE/run"; cd "$RUN"
pkill -x compositor-host 2>/dev/null
export XDG_RUNTIME_DIR="$RUN" WL_HOSTTEST=1 WL_HOSTTEST_FRAME="$RUN/frame.ppm" WL_KEYMAP="$HERE/xkb/keymap.xkb" WAYLAND_DISPLAY=wayland-test GDK_BACKEND=wayland
unset DBUS_SESSION_BUS_ADDRESS DISPLAY
"$HERE/compositor-host" > comp.log 2>&1 < /dev/null &
COMP=$!
sleep 0.4
XKB_CONFIG_ROOT="${XKB_ROOT:-/tmp/xkb-test}" timeout 5 zenity --info --text=x > app.log 2>&1 < /dev/null
RC=$?
sleep 0.3; kill $COMP 2>/dev/null; wait $COMP 2>/dev/null
echo "app rc=$RC"; echo "---- app log"; head -20 app.log; echo "---- comp"; grep -a "COMPOSITOR\|presented" comp.log | tail -8
