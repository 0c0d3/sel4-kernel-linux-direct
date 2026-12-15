#!/bin/sh
# Generate ff-childcap.patch (against the ff-marionette state) and verify it:
#  - applies cleanly to a clean copy of the ff-marionette src
#  - the patched tree rebuilds to the same ELF sha as the booted one
set -eu
SAND=/tmp/opencode/sel4-direct7/ff-childcap
WORK=$SAND/patchgen
rm -rf "$WORK"; mkdir -p "$WORK/a/src" "$WORK/b/src"
cp -a "$SAND/proj/src.base/." "$WORK/a/src/"
cp -a "$SAND/proj/src/." "$WORK/b/src/"
( cd "$WORK" && diff -ruN a b > "$SAND/ff-childcap.patch" ) || true
echo "patch: $(sha256sum "$SAND/ff-childcap.patch")"
rm -rf "$SAND/patchcheck"; mkdir -p "$SAND/patchcheck"
cp -a "$SAND/proj/src.base" "$SAND/patchcheck/src"
( cd "$SAND/patchcheck" && patch -p1 --dry-run < "$SAND/ff-childcap.patch" )
rm -rf "$SAND/rebuild"; cp -a "$SAND/proj" "$SAND/rebuild"
rm -rf "$SAND/rebuild/src"; cp -a "$SAND/proj/src.base" "$SAND/rebuild/src"
( cd "$SAND/rebuild" && patch -p1 < "$SAND/ff-childcap.patch" >/dev/null && make -j3 ROOTFS="$SAND/rootfs" >/dev/null 2>&1 )
echo "rebuild: $(sha256sum "$SAND/rebuild/out/root-task.elf")"
echo "booted:  $(sha256sum "$SAND/proj/out/root-task.elf")"
