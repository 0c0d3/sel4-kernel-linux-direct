#!/bin/sh
# ff-gecko: generate ff-gecko.patch as the diff between the ff-clock
# reference tree (proj/Makefile + proj/src) and this sandbox's proj/, then
# verify it applies cleanly to a fresh copy of ff-clock/proj.
set -eu
SAND=/tmp/opencode/sel4-direct7/ff-gecko
BASE=/tmp/opencode/sel4-direct7/ff-clock/proj
OUT=${1:-$SAND/ff-gecko.patch}
case "$OUT" in /*) ;; *) OUT="$PWD/$OUT";; esac
A=/tmp/gk-pk-a; B=/tmp/gk-pk-b; C=/tmp/gk-applycheck
rm -rf "$A" "$B" "$C"
mkdir -p "$A" "$B"
cp -a "$BASE/Makefile" "$A/Makefile"; cp -a "$BASE/src" "$A/src"
cp -a "$SAND/proj/Makefile" "$B/Makefile"; cp -a "$SAND/proj/src" "$B/src"
( cd /tmp && diff -Naur gk-pk-a gk-pk-b || true ) \
  | sed -E 's#^--- gk-pk-a/#--- a/#; s#^\+\+\+ gk-pk-b/#+++ b/#' > "$OUT"
mkdir -p "$C"
cp -a "$BASE/Makefile" "$C/Makefile"; cp -a "$BASE/src" "$C/src"
cd "$C" && patch -p1 --dry-run < "$OUT"
echo "patch OK: $OUT"
sha256sum "$OUT"
