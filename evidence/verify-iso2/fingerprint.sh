#!/usr/bin/env bash
# fingerprint.sh <label> <gen_config.h|-> <build-settings.txt|-> <kernel|-> <image|-> [src-tree-dir]
# Emits a text fingerprint: commit (if src tree is a git checkout), relevant
# gen_config flags, build-settings excerpt, toolchain, sha256+size of artifacts.
# Read-only w.r.t. all inputs. Output to stdout.
set -u
LABEL="${1:?usage: $0 <label> <gen_config|-> <settings|-> <kernel|-> <image|-> [src]}"
GEN="${2:--}"; SET="${3:--}"; KERN="${4:--}"; IMG="${5:--}"; SRC="${6:-}"
echo "== fingerprint: $LABEL =="
echo "date: $(date -Is 2>/dev/null || date)"
echo "host: $(uname -a 2>/dev/null)"
echo "gcc: $(gcc --version 2>/dev/null | head -1)"
echo "ld: $(ld --version 2>/dev/null | head -1)"
echo "cmake: $(cmake --version 2>/dev/null | head -1)"
echo "ninja: $(ninja --version 2>/dev/null)"
echo "--- source tree ---"
if [ -n "$SRC" ] && [ -d "$SRC" ]; then
  echo "src: $SRC"
  if git -C "$SRC" rev-parse HEAD >/dev/null 2>&1; then
    echo "commit: $(git -C "$SRC" rev-parse HEAD)"
    echo "commit_short: $(git -C "$SRC" rev-parse --short HEAD)"
    git -C "$SRC" log -1 --oneline 2>/dev/null | sed 's/^/log1: /'
    echo "dirty (porcelain, may be empty):"
    git -C "$SRC" status --porcelain 2>/dev/null | head -n 100
    echo "diffstat vs HEAD (may be empty):"
    git -C "$SRC" diff --stat HEAD 2>/dev/null | head -n 100
  else
    echo "commit: <not a git checkout / no HEAD yet>"
    if [ -d "$SRC/.git" ]; then echo "src/.git exists but HEAD unresolvable (clone in progress?)"; git -C "$SRC" status 2>&1 | head -n 20; fi
    ls -la "$SRC" 2>/dev/null | head -n 30
  fi
else
  echo "src: <none given>"
fi
echo "--- gen_config.h: $GEN ---"
if [ -f "$GEN" ]; then
  sha256sum "$GEN"
  grep -E 'VERIFICATION|BINARY_VERIF|DEBUG_BUILD|PRINTING|COLOUR|FASTPATH|KERNEL_MCS|ENABLE_SMP|ENABLE_BENCHMARKS|IOMMU|VTX|HARDWARE_DEBUG|ARCH_X86|PLAT_|SEL4_ARCH|OPT_LEVEL|KERNEL_STACK|NUM_DOMAINS|FPU|SYSCALL' "$GEN" || true
else echo "<missing>"; fi
echo "--- build settings: $SET ---"
if [ -f "$SET" ]; then
  sha256sum "$SET"
  grep -E '^(CMAKE_BUILD_TYPE|KernelDebugBuild|KernelIsMCS|KernelPrinting|KernelColourPrinting|KernelFastpath|KernelIOMMU|KernelVerificationBuild|KernelPlatform|KernelArch|KernelBenchmarks)' "$SET" || true
else echo "<missing>"; fi
echo "--- artifacts sha256/size ---"
for f in "$KERN" "$IMG"; do
  if [ -n "$f" ] && [ "$f" != "-" ]; then
    if [ -f "$f" ]; then ls -l "$f"; sha256sum "$f"; else echo "MISSING: $f"; fi
  fi
done
