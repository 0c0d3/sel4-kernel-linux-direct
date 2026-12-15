#!/usr/bin/env bash
# hosttest: run the ff-desktop compositor on the host and start a GTK3 app
# against it (no QEMU).  Usage: ./hosttest.sh <app-and-args...>
# env: APP_TIMEOUT (default 6), COMP_LOG, APP_LOG
set -u
HERE="$(cd "$(dirname "$0")" && pwd)"
RUN="$HERE/run"
mkdir -p "$RUN"
cd "$RUN" || exit 1
pkill -x compositor-host 2>/dev/null
rm -f frame.ppm comp.log app.log wayland-test
export XDG_RUNTIME_DIR="$RUN"
export WL_HOSTTEST=1
export WL_HOSTTEST_FRAME="$RUN/frame.ppm"
export WL_KEYMAP="${WL_KEYMAP:-$HERE/xkb/keymap.xkb}"
export WAYLAND_DISPLAY=wayland-test
export GDK_BACKEND=wayland
unset DBUS_SESSION_BUS_ADDRESS
unset DISPLAY
"$HERE/compositor-host" > comp.log 2>&1 < /dev/null &
COMP=$!
sleep 0.4
WAYLAND_DEBUG=1 timeout "${APP_TIMEOUT:-6}" "$@" > app.log 2>&1 < /dev/null
APP_RC=$?
sleep 0.5
kill "$COMP" 2>/dev/null
wait "$COMP" 2>/dev/null
echo "app rc=$APP_RC  frame=$([ -s frame.ppm ] && echo yes || echo no)"
echo "---- compositor log ----"
cat comp.log
echo "---- app log ----"
cat app.log
exit 0
