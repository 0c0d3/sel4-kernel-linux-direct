#!/usr/bin/env bash
# TLS-UNLOCK reproduction: pristine first-build kernel (no FSGSBASE_INST),
# W2 guest-integration (001 patch) + TLS-UNLOCK 002 patch on a COPY of the
# F2 dispatcher, OpenSSL rebuilt -fno-stack-protector, QEMU usernet +
# real python HTTPS server on host. Guest /bin/tlstest must print
# "TLSTEST PASS" (status 200 + W2-TLS-MARKER title) with 0 user exceptions.
#
# Usage: run_qemu_tlsunlock.sh [SANDBOX] [TAG]
#   SANDBOX default /tmp/opencode/sel4-direct6/tlsfix (no spaces!)
#   TAG     default final   (log names: $SANDBOX/logs/<TAG>*.log)
# No sudo, no package installs. Downloads the pinned OpenSSL 3.0.13 source
# tarball only if the rebuilt install is not already present in SANDBOX.
set -eu
SAND="${1:-/tmp/opencode/sel4-direct6/tlsfix}"
TAG="${2:-final}"
HERE="$(cd "$(dirname "$0")" && pwd)"
REPO="$(cd "$HERE/../../.." && pwd)"
DISP="$SAND/disp"
ROOTFS_B1="${ROOTFS_B1:-/tmp/opencode/sel4-direct/userspace/rootfs}"
KERNEL="/home/e/Documentos/Proyecto predeterminado/sel4-linux-integration/first-build/kernel-x86_64-pc99"
OSSL_VER="3.0.13"
OSSL_SHA256="88525753f79d3bec27d2fa7c66aa0b92b3aa9498dafd93d7cfa4b3780cdae313"
OSSL_DIR="$SAND/openssl-install"
mkdir -p "$SAND/logs"
echo "sand=$SAND tag=$TAG repo=$REPO kernel=$KERNEL"

# --- 1. OpenSSL 3.0.13 static, -fno-stack-protector (the actual fix) ---
if [ ! -f "$OSSL_DIR/lib64/libcrypto.a" ]; then
  echo "[tlsunlock] building OpenSSL $OSSL_VER (no-shared, -fno-stack-protector)..."
  if [ ! -f "$SAND/openssl-$OSSL_VER.tar.gz" ]; then
    curl -L -o "$SAND/openssl-$OSSL_VER.tar.gz" \
      "https://www.openssl.org/source/openssl-$OSSL_VER.tar.gz"
  fi
  echo "$OSSL_SHA256  $SAND/openssl-$OSSL_VER.tar.gz" | sha256sum -c -
  rm -rf "$SAND/openssl-$OSSL_VER"
  tar -xzf "$SAND/openssl-$OSSL_VER.tar.gz" -C "$SAND"
  ( cd "$SAND/openssl-$OSSL_VER" \
    && __CNF_CFLAGS=-fno-stack-protector ./Configure linux-x86_64 no-shared no-tests \
         --prefix="$OSSL_DIR" \
    && make -j"$(nproc)" \
    && make install_sw ) > "$SAND/logs/openssl-build.log" 2>&1
  echo "[tlsunlock] OpenSSL build log: $SAND/logs/openssl-build.log"
fi
FS28_LIBS=$(objdump -d "$OSSL_DIR/lib64/libcrypto.a" "$OSSL_DIR/lib64/libssl.a" 2>/dev/null | grep -c '%fs:0x28' || true)
CHK_LIBS=$(nm "$OSSL_DIR/lib64/libcrypto.a" "$OSSL_DIR/lib64/libssl.a" 2>/dev/null | grep -c __stack_chk || true)
echo "[tlsunlock] rebuilt OpenSSL: %fs:0x28=$FS28_LIBS __stack_chk_refs=$CHK_LIBS"
[ "$FS28_LIBS" = "0" ] || { echo "FAIL: rebuilt libs still contain %fs:0x28 canary accesses"; exit 1; }
[ "$CHK_LIBS" = "0" ] || { echo "FAIL: rebuilt libs still reference __stack_chk_*"; exit 1; }

# --- 2. Fresh dispatcher copy: F2 originals + W2 001 + TLS-UNLOCK 002 ---
rm -rf "$DISP"; mkdir -p "$DISP/src/f5" "$SAND/webroot" "$SAND/webroot_tls"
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
# W2 sandbox-only adaptations (same as guest-integration/run_qemu_net.sh):
sed -i 's|#include "../net/net_api.h"|#include "net_api.h" /* W2 sandbox flatten */|' "$DISP/src/f5/tls_client.h"
sed -i 's|(16u\*1024u\*1024u)|(6u*1024u*1024u) /* W2: root cnode budget */|' "$DISP/src/f5/openssl_freestanding_stubs.c"
patch -d "$DISP" -p1 < "$REPO/src/network-tls/guest-integration/001-dispatcher-socket-bridge.patch"
patch -d "$DISP" -p1 < "$HERE/002-tls-unlock-no-wrfsbase.patch"

# --- 3. Guest test binaries (also -fno-stack-protector) + cert/webroots ---
if [ ! -x "$SAND/rootfs/bin/busybox" ]; then
  mkdir -p "$SAND/rootfs"; cp -a "$ROOTFS_B1/." "$SAND/rootfs/"
fi
gcc -static -O1 -fno-stack-protector -Wall -o "$SAND/rootfs/bin/nettest" \
  "$REPO/src/network-tls/guest-integration/nettest.c"
gcc -static -O1 -fno-stack-protector -Wall -o "$SAND/rootfs/bin/tlstest" \
  "$REPO/src/network-tls/guest-integration/tlstest.c"
if [ ! -f "$SAND/tls_cert.pem" ]; then
  openssl req -x509 -newkey rsa:2048 -nodes -keyout "$SAND/tls_key.pem" -out "$SAND/tls_cert.pem" \
    -days 3650 -subj /CN=localhost \
    -addext subjectAltName=DNS:localhost,IP:127.0.0.1,IP:10.0.2.2 \
    -addext basicConstraints=critical,CA:TRUE 2>/dev/null
fi
cat > "$SAND/webroot/index.html" <<'HTML'
<html><head><title>W2-NET-MARKER</title></head><body><h1>W2 guest-F2/F5 http ok</h1><p>W2-NET-MARKER dns-tcp-http-plain-ok</p></body></html>
HTML
cat > "$SAND/webroot_tls/index.html" <<'HTML'
<html><head><title>W2-TLS-MARKER</title></head><body><h1>W2 TLS-MARKER https ok</h1><p>W2-TLS-MARKER tls-plain-ok</p></body></html>
HTML
cp "$HERE/drive_tlsfix.py" "$SAND/drive_tlsfix.py"
cp "$REPO/src/network-tls/guest-integration/https_server.py" "$SAND/https_server.py"

# --- 4. Build integrated root-task and audit the ELF for %fs / *fsbase ---
make -C "$DISP" ROOTFS="$SAND/rootfs" F5_CA_PEM="$SAND/tls_cert.pem" \
  OPENSSL_DIR="$OSSL_DIR" > "$SAND/logs/build-$TAG.log" 2>&1
ELF="$DISP/out/root-task.elf"
FS28_ELF=$(objdump -d "$ELF" | grep -c '%fs:0x28' || true)
FSBASE_ELF=$(objdump -d "$ELF" | grep -cE 'rdfsbase|wrfsbase|rdgsbase|wrgsbase' || true)
CHK_CALLS=$(objdump -d "$ELF" | grep -c 'call.*__stack_chk_fail' || true)
echo "[tlsunlock] root-task.elf: %fs:0x28=$FS28_ELF *fsbase_insns=$FSBASE_ELF call___stack_chk_fail=$CHK_CALLS"
[ "$FS28_ELF" = "0" ] || { echo "FAIL: root-task still reads %fs:0x28"; exit 1; }
[ "$FSBASE_ELF" = "0" ] || { echo "FAIL: root-task still contains *fsbase instructions"; exit 1; }

# --- 5. Boot QEMU (pristine kernel, CPU WITHOUT +fsgsbase) + real servers ---
LOG="$SAND/logs/$TAG.log"
HTTPPORT=$(python3 -c 'import socket;s=socket.socket();s.bind(("127.0.0.1",0));print(s.getsockname()[1]);s.close()')
TLSPORT=$(python3 -c 'import socket;s=socket.socket();s.bind(("127.0.0.1",0));print(s.getsockname()[1]);s.close()')
python3 -m http.server "$HTTPPORT" --bind 127.0.0.1 --directory "$SAND/webroot" \
  >"$SAND/logs/$TAG-httpserver.log" 2>&1 &
SRVPID=$!
python3 "$SAND/https_server.py" "$TLSPORT" "$SAND/tls_cert.pem" "$SAND/tls_key.pem" \
  "$SAND/webroot_tls" >"$SAND/logs/$TAG-httpsserver.log" 2>&1 &
SRVPID2=$!
sleep 1
python3 "$SAND/drive_tlsfix.py" "$LOG" "$HTTPPORT" "$TLSPORT" "$ELF"
kill $SRVPID $SRVPID2 2>/dev/null || true
wait $SRVPID $SRVPID2 2>/dev/null || true
echo "--- serial (net/tlstest lines) ---"
grep -a "NETTEST PASS\|TLSTEST\|TLS result\|tls-syscall9999 OK\|user exception" "$LOG" || true
echo "--- host https.server ---"; cat "$SAND/logs/$TAG-httpsserver.log" || true
if grep -a -q "TLSTEST PASS" "$LOG" && grep -a -q '"GET / HTTP/1.0" 200' "$SAND/logs/$TAG-httpsserver.log"; then
  echo "TLSUNLOCK PASS (serial log: $LOG)"
else
  echo "TLSUNLOCK FAIL (see $LOG)"; exit 1
fi
