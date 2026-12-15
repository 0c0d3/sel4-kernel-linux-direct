#!/usr/bin/env bash
# build_openssl.sh DEST_DIR [TARBALL]
# Rebuild the pinned OpenSSL 3.0.13 as static libssl.a/libcrypto.a for the
# freestanding TLS client, with the flags the FUSION-TLS image was verified
# with:
#   -O2 -fno-stack-protector        (pristine kernel has FSGSBASE_INST off, so
#                                   no %fs:0x28 canary may survive)
#   -ffunction-sections -fdata-sections
#                                  (lets the root-task link with --gc-sections
#                                   and stay inside the 8192-slot root cnode)
# The final root-task link must also pass -Wl,--gc-sections (the Makefile does).
# No sudo, no packages. Downloads the official tarball only if TARBALL is not
# already present, and verifies its SHA-256 first.
set -eu
DEST=${1:?usage: build_openssl.sh DEST_DIR [TARBALL]}
TARBALL=${2:-$DEST/openssl-3.0.13.tar.gz}
SHA=88525753f79d3bec27d2fa7c66aa0b92b3aa9498dafd93d7cfa4b3780cdae313
SRC=$DEST/openssl-3.0.13
PREFIX=$DEST/install
mkdir -p "$DEST"
if [ ! -f "$TARBALL" ]; then
  echo "downloading pinned OpenSSL 3.0.13 tarball..."
  curl -L -o "$TARBALL" https://www.openssl.org/source/openssl-3.0.13.tar.gz
fi
echo "$SHA  $TARBALL" | sha256sum -c -
if [ ! -d "$SRC" ]; then tar -xzf "$TARBALL" -C "$DEST"; fi
cd "$SRC"
__CNF_CFLAGS="-O2 -fno-stack-protector -ffunction-sections -fdata-sections" \
  ./Configure linux-x86_64 no-shared no-tests --prefix="$PREFIX"
make -j"$(nproc)"
make install_sw
echo "--- audit rebuilt libs ---"
for a in "$PREFIX/lib64/libcrypto.a" "$PREFIX/lib64/libssl.a"; do
  canary=$(objdump -d "$a" | grep -c '%fs:0x28' || true)
  fsbase=$(objdump -d "$a" | grep -cE 'wrfsbase|rdfsbase|wrgsbase|rdgsbase' || true)
  echo "$a: %fs:0x28=$canary fsbase_insns=$fsbase (both must be 0)"
  [ "$canary" = 0 ] && [ "$fsbase" = 0 ]
done
echo "OpenSSL ready at $PREFIX (pass OPENSSL_DIR=$PREFIX to run.sh/Makefile)"
