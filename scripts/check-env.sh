#!/usr/bin/env bash
# Chequeo de solo lectura del entorno para este proyecto. No instala nada.
set -u
cd "$(dirname "$0")/.." || exit 1

echo "== Host =="
uname -m
grep -E '^(NAME|VERSION)=' /etc/os-release 2>/dev/null || true
df -h . | tail -1

echo "== Herramientas =="
for tool in git gcc clang cmake ninja make dtc python3 qemu-system-x86_64 qemu-system-aarch64 rustc cargo; do
  if command -v "$tool" >/dev/null 2>&1; then
    printf 'OK      %s -> %s\n' "$tool" "$(command -v "$tool")"
  else
    printf 'MISSING %s\n' "$tool"
  fi
done

echo "== Cross-compiler ARM =="
for tool in aarch64-linux-gnu-gcc aarch64-linux-gnu-g++; do
  if command -v "$tool" >/dev/null 2>&1; then
    printf 'OK      %s -> %s\n' "$tool" "$(command -v "$tool")"
  else
    printf 'MISSING %s\n' "$tool"
  fi
done

echo "== Referencias locales previas (no copiar automaticamente) =="
for d in ../sel4-linux-integration ../lfs-on-sel4 ../sel4-linux-compat; do
  if [[ -d "$d" ]]; then
    printf 'OK      %s\n' "$d"
  else
    printf 'MISSING %s\n' "$d"
  fi
done

echo "== Arbol seL4 en este proyecto =="
if [[ -d work/seL4/.git || -f work/seL4/CMakeLists.txt ]]; then
  echo "OK      work/seL4 presente"
  git -C work/seL4 rev-parse --short HEAD 2>/dev/null || true
else
  echo "MISSING work/seL4 (M1: clonar en un commit exacto y registrarlo)"
fi

echo "== Nota =="
echo "Este chequeo no modifica el sistema. Las faltantes se instalan en una fase separada y explicita."
exit 0
