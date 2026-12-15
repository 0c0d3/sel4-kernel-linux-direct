#!/usr/bin/env bash
# hosttest.sh -- dry-run the Wayland subset on the host (no seL4, no QEMU).
# The compositor runs with WL_HOSTTEST=1: instead of /dev/fb0 it draws into a
# 1024x768 RAM buffer and writes a PPM on every present.  The client connects
# over a normal host AF_UNIX socket.  Useful to iterate on protocol bugs
# without spending a QEMU boot.
set -u
HERE="$(cd "$(dirname "$0")" && pwd)"
OUT="${OUT:-$HERE/hosttest-out}"
mkdir -p "$OUT"
gcc -O2 -Wall -o "$OUT/comp-host" "$HERE/guest/wayland_compositor.c" || exit 1
gcc -O2 -Wall -o "$OUT/demo-host" "$HERE/guest/wl_demo.c" || exit 1
rm -f "$OUT/frame.ppm" "$OUT/comp.log" "$OUT/demo.log"
( sleep 2; printf 'ab'; sleep 3 ) | WL_HOSTTEST=1 WL_HOSTTEST_FRAME="$OUT/frame.ppm" "$OUT/comp-host" > "$OUT/comp.log" 2>&1 &
CPID=$!
sleep 0.3
timeout 6 "$OUT/demo-host" > "$OUT/demo.log" 2>&1 &
DPID=$!
sleep 5
kill "$CPID" "$DPID" 2>/dev/null
wait 2>/dev/null
echo "--- compositor"; head -40 "$OUT/comp.log"
echo "--- client";     head -40 "$OUT/demo.log"
ls -l "$OUT/frame.ppm"
