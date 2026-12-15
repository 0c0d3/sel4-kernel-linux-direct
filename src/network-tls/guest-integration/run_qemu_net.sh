#!/usr/bin/env bash
# W2 reproduce: copy F2 dispatcher + F5 stack into a no-spaces sandbox,
# apply 001-dispatcher-socket-bridge.patch, build the integrated root-task,
# boot QEMU (first-build pristine kernel + virtio-net usernet) and drive
# /bin/nettest (+ busybox wget, + tlstest in tls mode) from the guest shell
# against real host python servers. No sudo, no package installs.
#
# Usage: run_qemu_net.sh [http|tls] [SANDBOX]
#   http  nettest + wget(num)                     (cmdset 2, PASS expected)
#   tls   + wget(localhost) + tlstest(https)      (cmdset 5; TLS currently
#         blocked at wrfsbase #UD -- see ../evidence RESULT via
#         evidence/final-vm2/network/RESULT.md)
# Default SANDBOX=/tmp/opencode/sel4-direct5/network-int (must be a path
# without spaces; the repo path has spaces and breaks make target names).
set -eu
MODE="${1:-http}"
SAND="${2:-/tmp/opencode/sel4-direct5/network-int}"
HERE="$(cd "$(dirname "$0")" && pwd)"
REPO="$(cd "$HERE/../../.." && pwd)"
DISP="$SAND/disp"
ROOTFS_B1="${ROOTFS_B1:-/tmp/opencode/sel4-direct/userspace/rootfs}"
KERNEL="/home/e/Documentos/Proyecto predeterminado/sel4-linux-integration/first-build/kernel-x86_64-pc99"

echo "mode=$MODE sand=$SAND repo=$REPO"
rm -rf "$DISP"; mkdir -p "$DISP/src/f5" "$SAND/logs" "$SAND/webroot" "$SAND/webroot_tls"
cp "$REPO/src/personality-dispatcher/root_main.c" "$REPO/src/personality-dispatcher/syscall_core.c" \
   "$REPO/src/personality-dispatcher/syscall_core.h" "$REPO/src/personality-dispatcher/syscall_names.h" \
   "$REPO/src/personality-dispatcher/linker.ld" "$REPO/src/personality-dispatcher/gen_ramfs.py" "$DISP/src/"
cp "$REPO/src/personality-dispatcher/Makefile" "$DISP/Makefile"
cp "$REPO/src/network-tls/host/gen_ca_c.py" "$DISP/gen_ca_c.py"
for f in tcpip_min dns_min net_api; do
  cp "$REPO/src/network-tls/src/net/$f.c" "$REPO/src/network-tls/src/net/$f.h" "$DISP/src/f5/"
done
cp "$REPO/src/network-tls/src/driver/virtio_net_legacy.c" "$REPO/src/network-tls/src/driver/virtio_net_legacy.h" "$DISP/src/f5/"
cp "$REPO/src/network-tls/src/tls/tls_client.c" "$REPO/src/network-tls/src/tls/tls_client.h" \
   "$REPO/src/network-tls/src/tls/openssl_freestanding_stubs.c" "$DISP/src/f5/"
# sandbox-only adaptations of F5 copies (documented in README):
sed -i 's|#include "../net/net_api.h"|#include "net_api.h" /* W2 sandbox flatten */|' "$DISP/src/f5/tls_client.h"
sed -i 's|(16u\*1024u\*1024u)|(6u*1024u*1024u) /* W2: root cnode budget */|' "$DISP/src/f5/openssl_freestanding_stubs.c"
patch -d "$DISP" -p1 < "$HERE/001-dispatcher-socket-bridge.patch"

# sandbox rootfs: B1 copy + guest test binaries (syscalls patched at embed)
if [ ! -x "$SAND/rootfs/bin/busybox" ]; then
  mkdir -p "$SAND/rootfs"; cp -a "$ROOTFS_B1/." "$SAND/rootfs/"
fi
gcc -static -O1 -Wall -o "$SAND/rootfs/bin/nettest" "$HERE/nettest.c"
gcc -static -O1 -Wall -o "$SAND/rootfs/bin/tlstest" "$HERE/tlstest.c"

# local self-signed cert for the TLS attempt (SAN localhost/127.0.0.1/10.0.2.2)
if [ ! -f "$SAND/tls_cert.pem" ]; then
  openssl req -x509 -newkey rsa:2048 -nodes -keyout "$SAND/tls_key.pem" -out "$SAND/tls_cert.pem" \
    -days 3650 -subj /CN=localhost \
    -addext subjectAltName=DNS:localhost,IP:127.0.0.1,IP:10.0.2.2 \
    -addext basicConstraints=critical,CA:TRUE 2>/dev/null
fi

# build integrated root-task (TLS objects linked against host libssl.a/libcrypto.a)
make -C "$DISP" ROOTFS="$SAND/rootfs" F5_CA_PEM="$SAND/tls_cert.pem"

cat > "$SAND/webroot/index.html" <<'HTML'
<html><head><title>W2-NET-MARKER</title></head><body><h1>W2 guest-F2/F5 http ok</h1><p>W2-NET-MARKER dns-tcp-http-plain-ok</p></body></html>
HTML
cat > "$SAND/webroot_tls/index.html" <<'HTML'
<html><head><title>W2-TLS-MARKER</title></head><body><h1>W2 TLS-MARKER https ok</h1><p>W2-TLS-MARKER tls-plain-ok</p></body></html>
HTML
cp "$HERE/drive_net.py" "$SAND/drive_net.py"
cp "$HERE/https_server.py" "$SAND/https_server.py"
# drive_net.py points INITRD at $SAND/disp/out/root-task.elf by default;
# if a non-default SAND was given, repoint it:
sed -i "s|INITRD = \".*\"|INITRD = \"$SAND/disp/out/root-task.elf\"|" "$SAND/drive_net.py"

LOG="$SAND/logs/final-run.log"
HTTPPORT=$(python3 -c 'import socket;s=socket.socket();s.bind(("127.0.0.1",0));print(s.getsockname()[1]);s.close()')
python3 -m http.server "$HTTPPORT" --bind 127.0.0.1 --directory "$SAND/webroot" >"$SAND/logs/final-run-httpserver.log" 2>&1 &
SRVPID=$!
if [ "$MODE" = tls ]; then
  TLSPORT=$(python3 -c 'import socket;s=socket.socket();s.bind(("127.0.0.1",0));print(s.getsockname()[1]);s.close()')
  python3 "$SAND/https_server.py" "$TLSPORT" "$SAND/tls_cert.pem" "$SAND/tls_key.pem" "$SAND/webroot_tls" \
    >"$SAND/logs/final-run-httpsserver.log" 2>&1 &
  SRVPID2=$!
  sleep 1
  python3 "$SAND/drive_net.py" "$LOG" "$HTTPPORT" 5 "$TLSPORT"
  kill $SRVPID2 2>/dev/null || true
else
  sleep 1
  python3 "$SAND/drive_net.py" "$LOG" "$HTTPPORT" 2
fi
kill $SRVPID 2>/dev/null || true
echo "--- serial (net/tlstest lines) ---"
grep -a "NETTEST\|TLSTEST\|\[net\]\|tls-syscall" "$LOG" | head -n 120 || true
echo "--- host http.server ---"; cat "$SAND/logs/final-run-httpserver.log" || true
[ -f "$SAND/logs/final-run-httpsserver.log" ] && { echo "--- host https.server ---"; cat "$SAND/logs/final-run-httpsserver.log"; } || true
