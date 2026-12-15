#!/usr/bin/env bash
# run.sh -- FUSION+TLS reproduce: build the fused root-task from THIS tree,
# boot the pristine seL4 kernel + virtio-net(us) + virtio-gpu in ONE QEMU
# session and drive it sequentially:
#   shell -> hello -> hello_dyn(42) -> nettest -> wget localhost ->
#   tlstest (real OpenSSL handshake, HTTPS 200, W2-TLS-MARKER) ->
#   gfx-app (screendump gpu0 + sendkey RIGHT/RIGHT/DOWN/ESC) -> shell.
# Env: WORK (sandbox without spaces; default /tmp/opencode/fusion-tls-work),
#      KERNEL, B1 (B1 rootfs), OPENSSL_DIR (install prefix built by
#      build_openssl.sh), SKIP_BUILD=1 to boot an existing elf.
set -eu
HERE="$(cd "$(dirname "$0")" && pwd)"
WORK="${WORK:-/tmp/opencode/fusion-tls-work}"
KERNEL="${KERNEL:-/home/e/Documentos/Proyecto predeterminado/sel4-linux-integration/first-build/kernel-x86_64-pc99}"
B1="${B1:-/tmp/opencode/sel4-direct/userspace/rootfs}"
OPENSSL_DIR="${OPENSSL_DIR:-$WORK/openssl/install}"
OUTLOG="${OUTLOG:-$WORK/qemu-fusion-tls-boot.log}"
JOBS="${JOBS:-3}"
mkdir -p "$WORK/logs"
if [ ! -f "$OPENSSL_DIR/lib64/libssl.a" ]; then
  echo "error: no OpenSSL static libs at $OPENSSL_DIR" >&2
  echo "       run first: bash $HERE/build_openssl.sh $WORK/openssl" >&2
  exit 1
fi
if [ "${SKIP_BUILD:-0}" != "1" ]; then
  rm -rf "$WORK/proj" "$WORK/rootfs"
  mkdir -p "$WORK/proj"
  cp "$HERE/Makefile" "$HERE/gen_ca_c.py" "$WORK/proj/"
  cp -a "$HERE/src" "$HERE/guest" "$HERE/test-certs" "$WORK/proj/"
  bash "$HERE/build_rootfs.sh" "$WORK/rootfs" "$B1"
  # F5_CA_PEM keeps its relative default (test-certs/tls_cert.pem): make
  # prerequisites cannot carry the repo path's spaces.
  make -C "$WORK/proj" -j"$JOBS" ROOTFS="$WORK/rootfs" W2_WITH_TLS=1 \
    OPENSSL_DIR="$OPENSSL_DIR" KERNEL="$KERNEL"
fi
FUSION_DIR="$WORK" INITRD="${INITRD:-$WORK/proj/out/root-task.elf}" \
  python3 "$HERE/drive_fusion.py" "$OUTLOG" "$WORK/frame"
echo "log: $OUTLOG"; ls -l "$WORK"/frame-*.ppm 2>/dev/null || true
