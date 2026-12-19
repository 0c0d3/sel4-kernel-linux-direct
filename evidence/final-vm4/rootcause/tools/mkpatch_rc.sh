#!/bin/sh
# Generate ff-rootcause.patch against the ff-childcap base and verify it:
#  - applies cleanly to a clean copy of src.childcap-base
#  - the patched tree rebuilds to the same ELF as proj/out/root-task.elf
set -eu
SAND=/tmp/opencode/sel4-direct7/ff-rootcause
WORK=$SAND/patchgen
rm -rf "$WORK"; mkdir -p "$WORK/a/src" "$WORK/b/src"
cp -a "$SAND/proj/src.childcap-base/." "$WORK/a/src/"
cp -a "$SAND/proj/src/." "$WORK/b/src/"
( cd "$WORK" && diff -ruN a b > "$SAND/ff-rootcause.patch" ) || true
echo "patch: $(sha256sum "$SAND/ff-rootcause.patch")"
rm -rf "$SAND/patchcheck"; mkdir -p "$SAND/patchcheck"
cp -a "$SAND/proj/src.childcap-base" "$SAND/patchcheck/src"
( cd "$SAND/patchcheck" && patch -p1 --dry-run < "$SAND/ff-rootcause.patch" )
rm -rf "$SAND/rebuild"; cp -a "$SAND/proj" "$SAND/rebuild"
rm -rf "$SAND/rebuild/src" "$SAND/rebuild/build" "$SAND/rebuild/out"
cp -a "$SAND/proj/src.childcap-base" "$SAND/rebuild/src"
( cd "$SAND/rebuild" && patch -p1 < "$SAND/ff-rootcause.patch" >/dev/null && make -j3 ROOTFS="$SAND/rootfs" >/dev/null 2>&1 )
echo "rebuild: $(sha256sum "$SAND/rebuild/out/root-task.elf")"
echo "booted:  $(sha256sum "$SAND/proj/out/root-task.elf")"
