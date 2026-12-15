#!/usr/bin/env bash
# Boot the Microkit net_pd in QEMU (usernet/slirp + virtio-net-pci) against
# a REAL host python http.server on an ephemeral port (10.0.2.2:<port> from
# the guest). Serial captured to $SANDBOX/qemu-serial.log. Timeout-bounded.
# Exit 0 iff serial contains F5PD HTTP title=F5-MARKER-TITLE and status 200.
set -u
HERE="$(cd "$(dirname "$0")/.." && pwd)"
SAND="${SANDBOX:-/tmp/opencode/sel4-direct4/network}"
SDK="${MICROKIT_SDK:-/tmp/opencode/sel4-direct2/driver-userspace/microkit-sdk-2.4.0}"
SRC="$SAND/qemu-build-src"
mkdir -p "$SRC" "$SAND/webroot"
cat > "$SAND/webroot/index.html" <<'HTML'
<html><head><title>F5-MARKER-TITLE</title></head><body><h1>F5 hello from real http.server (guest QEMU)</h1><p>dns-tcp-http-plain-ok</p></body></html>
HTML
HTTPPORT=$(python3 -c 'import socket;s=socket.socket();s.bind(("127.0.0.1",0));print(s.getsockname()[1]);s.close()')
echo "qemu guest http_port=$HTTPPORT sdk=$SDK"
rm -rf "$SRC"; mkdir -p "$SRC"
cp -r "$HERE/Makefile" "$HERE/pd" "$HERE/src" "$SRC/"
# remove any stale build artefacts-in-src copy
rm -rf "$SRC/build-pd"
python3 -m http.server "$HTTPPORT" --bind 127.0.0.1 --directory "$SAND/webroot" >"$SAND/httpserver_qemu.log" 2>&1 &
SRVPID=$!
make -C "$SRC" pd BUILD_DIR="$SRC/build" MICROKIT_SDK="$SDK" F5_HTTP_PORT="$HTTPPORT" >"$SAND/qemu-build.log" 2>&1
BRC=$?
if [ $BRC -ne 0 ]; then echo BUILD_FAIL; cat "$SAND/qemu-build.log"; kill $SRVPID 2>/dev/null; exit 1; fi
echo "build ok; booting QEMU (timeout 45s)..."
timeout 45 qemu-system-x86_64 \
  -cpu qemu64,+fsgsbase,+pdpe1gb,+xsaveopt,+xsave \
  -machine pc -m 1G -display none -monitor none \
  -serial file:"$SAND/qemu-serial.log" \
  -netdev user,id=net0 -device virtio-net-pci,netdev=net0,id=net0 \
  -kernel "$SRC/build/sel4_32.elf" -initrd "$SRC/build/initialiser.elf" \
  >/dev/null 2>&1
QRC=$?
kill $SRVPID 2>/dev/null
echo "qemu_rc=$QRC (124=timeout esperado, PD de un solo paso)"
grep -a "F5PD" "$SAND/qemu-serial.log" || cat "$SAND/qemu-serial.log"
echo ---httpserver---; cat "$SAND/httpserver_qemu.log"
if grep -aq "F5PD HTTP title=F5-MARKER-TITLE" "$SAND/qemu-serial.log" && grep -aq "F5PD HTTP status=200" "$SAND/qemu-serial.log" \
   && grep -aq "F5PD DNS localhost" "$SAND/qemu-serial.log"; then
  echo "QEMU_GUEST_HTTP_OK"; exit 0
fi
echo "QEMU_GUEST_HTTP_FAIL"; exit 1
