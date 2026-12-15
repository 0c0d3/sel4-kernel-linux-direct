#!/usr/bin/env bash
# Host end-to-end test: guest_host (C tcpip_min) <-> peer.py <-> real
# python http.server + real host DNS resolver. No root/TAP/QEMU.
set -u
HERE="$(cd "$(dirname "$0")/.." && pwd)"
SAND="${SANDBOX:-/tmp/opencode/sel4-direct4/network}"
mkdir -p "$SAND/webroot"
cat > "$SAND/webroot/index.html" <<'HTML'
<html><head><title>F5-MARKER-TITLE</title></head><body><h1>F5 hello from real http.server</h1><p>dns-tcp-http-plain-ok</p></body></html>
HTML
HTTPPORT=$(python3 -c 'import socket;s=socket.socket();s.bind(("127.0.0.1",0));print(s.getsockname()[1]);s.close()')
SOCK="$SAND/peer.sock"
echo "http_port=$HTTPPORT sock=$SOCK"
gcc -std=c11 -Wall -Wextra -g -I"$HERE/src/net" -I"$HERE/src/tls" -o "$SAND/guest_host" \
  "$HERE/host/guest_host.c" "$HERE/src/net/tcpip_min.c" "$HERE/src/net/dns_min.c" "$HERE/src/net/http_get.c" "$HERE/src/tls/tls_stub.c" \
  || { echo BUILD_FAIL; exit 1; }
python3 -m http.server "$HTTPPORT" --bind 127.0.0.1 --directory "$SAND/webroot" >"$SAND/httpserver.log" 2>&1 &
SRVPID=$!
python3 "$HERE/host/peer.py" --unix "$SOCK" --http-port "$HTTPPORT" >"$SAND/peer.log" 2>&1 &
PEERPID=$!
sleep 1
timeout 30 "$SAND/guest_host" "$SOCK" "$HTTPPORT" localhost >"$SAND/guest_host.log" 2>&1
RC=$?
sleep 1
kill $SRVPID $PEERPID 2>/dev/null
echo "guest_rc=$RC"
cat "$SAND/guest_host.log"; echo ---peer---; cat "$SAND/peer.log"; echo ---httpserver---; cat "$SAND/httpserver.log"
exit $RC
