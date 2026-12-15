#!/usr/bin/env bash
# check-config.sh <kernel-gen_config.h> [build-settings.txt|CMakeCache.txt]
# Adaptado de /tmp/opencode/sel4-lab/verification/scripts/check-verification-config.sh
# (heuristic gate, 2026-12-12).
#
# Exit 0 = no known disqualifier seen (candidate only; proof correspondence
#          commit x arch x platform x flags x toolchain vs l4v NOT checked)
# Exit 1 = at least one DISQUALIFIER (not a published verified configuration)
# Exit 2 = usage / missing input
# Output lines: DISQUALIFIER<TAB>... | INFO<TAB>... | OK... | RESULT...
set -u
case "${1:-}" in -h|--help) sed -n '2,12p' "$0"; exit 0;; esac
GEN="${1:?usage: $0 <kernel-gen_config.h> [build-settings.txt]}"
SET="${2:-}"
fail=0
note(){ printf 'DISQUALIFIER\t%s\n' "$1"; fail=1; }
info(){ printf 'INFO\t%s\n' "$1"; }
[ -f "$GEN" ] || { echo "missing: $GEN" >&2; exit 2; }
if [ -n "$SET" ] && [ ! -f "$SET" ]; then echo "missing settings: $SET" >&2; exit 2; fi

has_def(){ grep -q "^#define $1\\b" "$GEN"; }
has_dis(){ grep -q "^/\\* disabled: $1 \\*/" "$GEN"; }

# --- Verification builds (the core gate) -----------------------------------
if has_dis CONFIG_VERIFICATION_BUILD; then
  note "CONFIG_VERIFICATION_BUILD disabled (gen_config.h)"
elif ! has_def CONFIG_VERIFICATION_BUILD; then
  note "CONFIG_VERIFICATION_BUILD not defined in gen_config.h (absent)"
fi
if has_dis CONFIG_BINARY_VERIFICATION_BUILD; then
  info "CONFIG_BINARY_VERIFICATION_BUILD disabled: no C-to-binary proof claim for this build (not fatal per lab checker)"
elif ! has_def CONFIG_BINARY_VERIFICATION_BUILD; then
  info "CONFIG_BINARY_VERIFICATION_BUILD not defined: no C-to-binary proof claim for this build"
fi

# --- Debug / printing / tracing interfaces (unverified features) -----------
has_def CONFIG_DEBUG_BUILD        && note "CONFIG_DEBUG_BUILD enabled (debug interfaces are an unverified feature)"
has_def CONFIG_PRINTING           && note "CONFIG_PRINTING enabled (printing interfaces are an unverified feature)"
has_def CONFIG_COLOUR_PRINTING    && note "CONFIG_COLOUR_PRINTING enabled (colour printing interface)"
has_def CONFIG_HARDWARE_DEBUG_API && note "CONFIG_HARDWARE_DEBUG_API enabled (hardware debug API is an unverified feature)"
has_def CONFIG_KERNEL_LOG_BUFFER  && note "CONFIG_KERNEL_LOG_BUFFER enabled (log buffer feature)"
has_def CONFIG_ENABLE_BENCHMARKS  && note "CONFIG_ENABLE_BENCHMARKS enabled (profiling interfaces are an unverified feature)"
has_def CONFIG_BENCHMARK_TRACK_KERNEL_ENTRIES && note "benchmark tracking of kernel entries enabled"
has_def CONFIG_BENCHMARK_TRACEPOINTS && note "benchmark tracepoints enabled"
has_def CONFIG_BENCHMARK_TRACK_UTILISATION && note "benchmark utilisation tracking enabled"
has_def CONFIG_DANGEROUS_CODE_INJECTION && note "CONFIG_DANGEROUS_CODE_INJECTION enabled"
has_def CONFIG_EXPORT_PMC_USER    && note "CONFIG_EXPORT_PMC_USER enabled"
has_def CONFIG_KERNEL_X86_DANGEROUS_MSR && note "CONFIG_KERNEL_X86_DANGEROUS_MSR enabled"
has_def CONFIG_DEBUG_DISABLE_PREFETCHERS && note "CONFIG_DEBUG_DISABLE_PREFETCHERS enabled (debug variant)"

# --- Architectural / feature incompatibilities with published X64 verified -
has_def CONFIG_IOMMU              && note "CONFIG_IOMMU enabled (device address translation is an unverified feature)"
has_def CONFIG_KERNEL_MCS         && note "CONFIG_KERNEL_MCS enabled (no X64_MCS verified config in published list, 2026-12-12)"
has_def CONFIG_ENABLE_SMP_SUPPORT && note "CONFIG_ENABLE_SMP_SUPPORT enabled (no X64 SMP verified config in published list)"
has_def CONFIG_FASTPATH           && note "CONFIG_FASTPATH enabled (published X64 verified config: 'no fast path')"
has_def CONFIG_SIGNAL_FASTPATH    && note "CONFIG_SIGNAL_FASTPATH enabled (fastpath variant)"
has_def CONFIG_EXCEPTION_FASTPATH && note "CONFIG_EXCEPTION_FASTPATH enabled (fastpath variant)"
has_def CONFIG_VTX                && note "CONFIG_VTX enabled (virtualisation extensions not in X64 verified config)"

# --- Optional settings file (build-settings.txt or CMakeCache.txt) ---------
if [ -n "$SET" ] && [ -f "$SET" ]; then
  grep -q '^KernelDebugBuild:BOOL=ON' "$SET"        && note "build-settings: KernelDebugBuild=ON"
  grep -q '^KernelIsMCS:BOOL=ON' "$SET"             && note "build-settings: KernelIsMCS=ON"
  grep -q '^KernelPrinting:BOOL=ON' "$SET"          && note "build-settings: KernelPrinting=ON"
  grep -q '^KernelColourPrinting:BOOL=ON' "$SET"    && note "build-settings: KernelColourPrinting=ON"
  grep -q '^KernelFastpath:BOOL=ON' "$SET"          && note "build-settings: KernelFastpath=ON"
  grep -q '^KernelIOMMU:BOOL=ON' "$SET"              && note "build-settings: KernelIOMMU=ON"
  grep -q '^KernelVerificationBuild:BOOL=OFF' "$SET" && note "build-settings: KernelVerificationBuild=OFF"
  grep -q '^CMAKE_BUILD_TYPE:STRING=Debug' "$SET"   && note "build-settings: CMAKE_BUILD_TYPE=Debug"
  grep -q '^KernelBenchmarks:STRING=ON' "$SET"      && note "build-settings: KernelBenchmarks=ON"
fi

if [ "$fail" -eq 0 ]; then
  echo "OK(no known disqualifier; proof correspondence still NOT checked)"
else
  echo "RESULT: not a published verified configuration (see DISQUALIFIER lines above)"
fi
exit "$fail"
