#!/bin/sh
# Generate ff-cnode.patch from base/ vs proj/ (src/ + Makefile) and verify it
# applies cleanly to a fresh copy of the base. Usage: ./mkpatch.sh [outfile]
set -eu
SAND=/tmp/opencode/sel4-direct7/ff-cnode
OUT=${1:-$SAND/ff-cnode.patch}
rm -rf /tmp/ff-pk-a /tmp/ff-pk-b /tmp/ff-cnode-applycheck
mkdir -p /tmp/ff-pk-a /tmp/ff-pk-b
cp -a "$SAND/base/src" /tmp/ff-pk-a/src
cp -a "$SAND/base/Makefile" /tmp/ff-pk-a/Makefile
cp -a "$SAND/proj/src" /tmp/ff-pk-b/src
cp -a "$SAND/proj/Makefile" /tmp/ff-pk-b/Makefile
( cd /tmp && diff -Naur ff-pk-a ff-pk-b || true ) | sed -E 's#^--- ff-pk-a/#--- a/#; s#^\+\+\+ ff-pk-b/#+++ b/#' > "$OUT"
mkdir -p /tmp/ff-cnode-applycheck
cp -a "$SAND/base/src" /tmp/ff-cnode-applycheck/src
cp -a "$SAND/base/Makefile" /tmp/ff-cnode-applycheck/Makefile
cd /tmp/ff-cnode-applycheck && patch -p1 --dry-run < "$OUT"
echo "patch OK: $OUT"
sha256sum "$OUT"
