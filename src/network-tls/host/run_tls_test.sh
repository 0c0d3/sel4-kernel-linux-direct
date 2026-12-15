#!/usr/bin/env bash
# TLS host test: guest_tls_host (net_api + OpenSSL tls_client over tcpip_min)
# <-> peer.py <-> REAL python HTTPS server, self-signed CN=localhost cert,
# verified against that cert PEM as trust anchor. Usage: run_tls_test.sh [verify|insecure|wrongca]
set -u
MODE="${1:-verify}"
HERE="$(cd "$(dirname "$0")/.." && pwd)"
SAND="${SANDBOX:-/tmp/opencode/sel4-direct4/network}"
mkdir -p "$SAND/webroot_tls"
cat > "$SAND/webroot_tls/index.html" <<'HTML'
<html><head><title>F5-TLS-MARKER-TITLE</title></head><body><h1>F5-TLS-MARKER hello over real TLS</h1><p>handshake-verified</p></body></html>
HTML
# self-signed cert (CN=localhost SAN DNS/IP) - generated in sandbox, no root
if [ ! -f "$SAND/tls_cert.pem" ]; then
  openssl req -x509 -newkey rsa:2048 -nodes -keyout "$SAND/tls_key.pem" -out "$SAND/tls_cert.pem" \
    -days 2 -subj "/CN=localhost" -addext "subjectAltName=DNS:localhost,IP:127.0.0.1" >/dev/null 2>&1 \
    || { echo CERT_GEN_FAIL; exit 1; }
fi
if [ ! -f "$SAND/wrong_ca.pem" ]; then
  openssl req -x509 -newkey rsa:2048 -nodes -keyout "$SAND/wrong_key.pem" -out "$SAND/wrong_ca.pem" \
    -days 2 -subj "/CN=wrong-ca" >/dev/null 2>&1
fi
TLSPORT=$(python3 -c 'import socket;s=socket.socket();s.bind(("127.0.0.1",0));print(s.getsockname()[1]);s.close()')
HTTPPORT=$TLSPORT
SOCK="$SAND/peer_tls.sock"
echo "tls_port=$TLSPORT mode=$MODE"
gcc -std=c11 -Wall -Wextra -g -I"$HERE/src/net" -I"$HERE/src/tls" \
  -o "$SAND/guest_tls_host" \
  "$HERE/host/guest_tls_host.c" "$HERE/src/net/tcpip_min.c" "$HERE/src/net/dns_min.c" \
  "$HERE/src/net/http_get.c" "$HERE/src/net/net_api.c" \
  "$HERE/src/tls/tls_stub.c" "$HERE/src/tls/tls_client.c" -lssl -lcrypto \
  || { echo BUILD_FAIL; exit 1; }
python3 "$HERE/host/https_server.py" "$TLSPORT" "$SAND/tls_cert.pem" "$SAND/tls_key.pem" "$SAND/webroot_tls" >"$SAND/httpsserver.log" 2>&1 &
SRVPID=$!
python3 "$HERE/host/peer.py" --unix "$SOCK" --http-port "$HTTPPORT" --tls-port "$TLSPORT" >"$SAND/peer_tls.log" 2>&1 &
PEERPID=$!
sleep 1
CAFILE="$SAND/tls_cert.pem"; VMODE=verify
if [ "$MODE" = "insecure" ]; then VMODE=insecure; fi
if [ "$MODE" = "wrongca" ]; then CAFILE="$SAND/wrong_ca.pem"; VMODE=verify; fi
timeout 30 "$SAND/guest_tls_host" "$SOCK" "$TLSPORT" "$CAFILE" "$VMODE" >"$SAND/guest_tls.log" 2>&1
RC=$?
sleep 1
kill $SRVPID $PEERPID 2>/dev/null
echo "guest_tls_rc=$RC mode=$MODE"
cat "$SAND/guest_tls.log"; echo ---peer---; cat "$SAND/peer_tls.log"; echo ---httpsserver---; cat "$SAND/httpsserver.log"
if [ "$MODE" = "wrongca" ]; then
  # success for this mode = handshake REJECTED (rc != 0 and log shows handshake error)
  if [ $RC -ne 0 ] && grep -q "handshake" "$SAND/guest_tls.log"; then echo "WRONGCA_CORRECTLY_REJECTED"; exit 0; fi
  echo "WRONGCA_NOT_REJECTED_FAIL"; exit 1
fi
exit $RC
