#!/bin/sh
# Collect the ff-rootcause evidence: compressed serial logs, ELF copies,
# boot ledger and hashes.
set -eu
SAND=/tmp/opencode/sel4-direct7/ff-rootcause
EV=/tmp/opencode/sel4-direct7/ff-rootcause/evidence-out
rm -rf "$EV"; mkdir -p "$EV/logs" "$EV/elfs"
for f in "$SAND"/logs/rootcause-*.log; do
    [ -e "$f" ] || continue
    gzip -c "$f" > "$EV/logs/$(basename "$f").gz"
done
for f in "$SAND"/logs/rootcause-*.log.time; do
    [ -e "$f" ] || continue
    cp "$f" "$EV/logs/"
done
for f in "$SAND"/logs/*.driver.out; do
    [ -e "$f" ] || continue
    gzip -c "$f" > "$EV/logs/$(basename "$f").gz"
done
for f in "$SAND"/elfs/*.elf; do
    [ -e "$f" ] || continue
    cp "$f" "$EV/elfs/"
done
cp "$SAND/ff-rootcause.patch" "$EV/" 2>/dev/null || true
{
  echo "# kernel"
  sha256sum "/home/e/Documentos/Proyecto predeterminado/sel4-linux-integration/first-build/kernel-x86_64-pc99"
  echo "# base patch"
  sha256sum "/home/e/Documentos/Proyecto predeterminado/sel4-kernel-linux-direct/src/firefox-bringup/childcap/ff-childcap.patch"
  echo "# delivered patch"
  sha256sum "$SAND/ff-rootcause.patch"
  echo "# elfs"
  sha256sum "$EV"/elfs/*.elf
  echo "# logs"
  sha256sum "$EV"/logs/*
} > "$EV/hashes.txt"
cat "$EV/hashes.txt"
