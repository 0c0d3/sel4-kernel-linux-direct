#!/usr/bin/env bash
# Boot net_pd WITH TLS (static OpenSSL + freestanding stubs) in QEMU
# usernet against a REAL host python HTTPS server (self-signed CN=localhost
# cert, embedded in the PD as trust anchor, hostname-verified).
# Also serves plain HTTP first (PD does DNS -> HTTP -> TLS in one boot).
# Exit 0 iff serial shows F5PD TLS title=F5-TLS-MARKER-TITLE.
set -u
HERE="$(cd "$(dirname "$0")/.." && pwd)"
SAND="${SANDBOX:-/tmp/opencode/sel4-direct4/network}"
SDK="${MICROKIT_SDK:-/tmp/opencode/sel4-direct2/driver-userspace/microkit-sdk-2.4.0}"
SRC="$SAND/qemu-tls-build-src"
mkdir -p "$SRC" "$SAND/webroot" "$SAND/webroot_tls"
printf '<html><head><title>F5-MARKER-TITLE</title></head><body><h1>plain</h1></body></html>\n' > "$SAND/webroot/index.html"
printf '<html><head><title>F5-TLS-MARKER-TITLE</title></head><body><h1>F5-TLS-MARKER hello over real TLS (guest QEMU)</h1><p>handshake-verified-in-guest</p></body></html>\n' > "$SAND/webroot_tls/index.html"
if [ ! -f "$SAND/tls_cert.pem" ]; then
  openssl req -x509 -newkey rsa:2048 -nodes -keyout "$SAND/tls_key.pem" -out "$SAND/tls_cert.pem" \
    -days 2 -subj "/CN=localhost" -addext "subjectAltName=DNS:localhost,IP:127.0.0.1" >/dev/null 2>&1 \
    || { echo CERT_GEN_FAIL; exit 1; }
fi
HTTPPORT=$(python3 -c 'import socket;s=socket.socket();s.bind(("127.0.0.1",0));print(s.getsockname()[1]);s.close()')
TLSPORT=$(python3 -c 'import socket;s=socket.socket();s.bind(("127.0.0.1",0));print(s.getsockname()[1]);s.close()')
echo "qemu guest http_port=$HTTPPORT tls_port=$TLSPORT"
rm -rf "$SRC"; mkdir -p "$SRC"
cp -r "$HERE/Makefile" "$HERE/pd" "$HERE/src" "$HERE/host" "$SRC/"
rm -rf "$SRC/build-pd"
python3 -m http.server "$HTTPPORT" --bind 127.0.0.1 --directory "$SAND/webroot" >"$SAND/httpserver_qtls.log" 2>&1 &
SRVPID=$!
python3 "$HERE/host/https_server.py" "$TLSPORT" "$SAND/tls_cert.pem" "$SAND/tls_key.pem" "$SAND/webroot_tls" >"$SAND/httpsserver_qtls.log" 2>&1 &
TLSPID=$!
sleep 1
make -C "$SRC" pd BUILD_DIR="$SRC/build" MICROKIT_SDK="$SDK" \
  F5_HTTP_PORT="$HTTPPORT" F5_TLS_PORT="$TLSPORT" F5_WITH_TLS=1 F5_CA_PEM="$SAND/tls_cert.pem" \
  >"$SAND/qemu-tls-build.log" 2>&1
BRC=$?
if [ $BRC -ne 0 ]; then echo BUILD_FAIL; tail -n 40 "$SAND/qemu-tls-build.log"; kill $SRVPID $TLSPID 2>/dev/null; exit 1; fi
echo "build ok; booting QEMU (timeout 60s)..."
timeout 60 qemu-system-x86_64 \
  -cpu qemu64,+fsgsbase,+pdpe1gb,+xsaveopt,+xsave \
  -machine pc -m 1G -display none -monitor none \
  -serial file:"$SAND/qemu-tls-serial.log" \
  -netdev user,id=net0 -device virtio-net-pci,netdev=net0,id=net0 \
  -kernel "$SRC/build/sel4_32.elf" -initrd "$SRC/build/initialiser.elf" \
  >/dev/null 2>&1
kill $SRVPID $TLSPID 2>/dev/null
grep -a "F5PD" "$SAND/qemu-tls-serial.log" | grep -v TXNOW || true
echo ---httpsserver---; cat "$SAND/httpsserver_qtls.log"
if grep -aq "F5PD TLS title=F5-TLS-MARKER-TITLE" "$SAND/qemu-tls-serial.log" \
   && grep -aq "F5PD TLS status=200" "$SAND/qemu-tls-serial.log"; then
  echo "QEMU_GUEST_TLS_OK"; exit 0
fi
echo "QEMU_GUEST_TLS_FAIL"; exit 1
