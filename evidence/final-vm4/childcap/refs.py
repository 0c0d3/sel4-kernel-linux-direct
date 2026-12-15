#!/usr/bin/env python3
"""Scan a libxul VA range for rip-relative references (objdump comments
'# <addr>') and print any that land on printable ASCII strings."""
import subprocess, re, sys

LIB = "/tmp/opencode/sel4-direct7/ff-childcap/evidence/host/libxul.so"

def segs():
    out = subprocess.run(["readelf", "-lW", LIB], capture_output=True, text=True).stdout
    r = []
    for line in out.splitlines():
        m = re.match(r"\s*LOAD\s+(0x[0-9a-f]+)\s+(0x[0-9a-f]+)\s+0x[0-9a-f]+\s+(0x[0-9a-f]+)", line)
        if m:
            off, va, fsz = int(m.group(1), 16), int(m.group(2), 16), int(m.group(3), 16)
            r.append((va, va + fsz, off - va))
    return r

SEGS = segs()

def read_va(va, n=120):
    for s, e, d in SEGS:
        if s <= va < e:
            with open(LIB, "rb") as f:
                f.seek(va + d)
                return f.read(min(n, e - va))
    return b""

start = int(sys.argv[1], 16)
size = int(sys.argv[2], 16) if len(sys.argv) > 2 else 0x400
d = subprocess.run(["objdump", "-d", f"--start-address={start:#x}", f"--stop-address={start+size:#x}", LIB],
                   capture_output=True, text=True).stdout
seen = set()
for line in d.splitlines():
    m = re.search(r"#\s+([0-9a-f]+)", line)
    if not m:
        continue
    tgt = int(m.group(1), 16)
    if tgt in seen:
        continue
    seen.add(tgt)
    data = read_va(tgt)
    printable = bytes(b if 32 <= b < 127 else 0x2e for b in data[:80]).decode(errors="replace")
    if sum(32 <= b < 127 for b in data[:40]) >= 20:
        print(f"  {tgt:#x}: {printable}")
    else:
        print(f"  {tgt:#x}: (data) {data[:16].hex()}")
