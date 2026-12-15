#!/usr/bin/env python3
"""Decode a list of libxul *file offsets* as candidate return addresses:
for each, disassemble the 48 bytes before it and report the call that
returned there (target address + any objdump symbol label)."""
import subprocess, sys, re

LIB = "/tmp/opencode/sel4-direct7/ff-childcap/evidence/host/libxul.so"
out = subprocess.run(["readelf", "-lW", LIB], capture_output=True, text=True).stdout
segs = []
for line in out.splitlines():
    m = re.match(r"\s*LOAD\s+(0x[0-9a-f]+)\s+(0x[0-9a-f]+)\s+0x[0-9a-f]+\s+(0x[0-9a-f]+)", line)
    if m:
        off, va, fsz = int(m.group(1), 16), int(m.group(2), 16), int(m.group(3), 16)
        segs.append((off, off + fsz, va - off))

def to_va(f):
    for s, e, d in segs:
        if s <= f < e:
            return f + d
    return None

for arg in sys.argv[1:]:
    f = int(arg, 16)
    v = to_va(f)
    if v is None:
        print(f"{arg}: not in a LOAD segment"); continue
    d = subprocess.run(["objdump", "-d", f"--start-address={v-0x40:#x}", f"--stop-address={v+0x4:#x}", LIB],
                       capture_output=True, text=True).stdout
    lines = [l for l in d.splitlines() if re.match(r"\s+[0-9a-f]+:", l)]
    call = None
    for l in lines:
        if re.search(r"\bcall\b", l):
            call = l.strip()
    mark = " <== ret" if lines else ""
    print(f"{arg}: va={v:#x}{mark}")
    print("   last call:", call)
    for l in lines[-6:]:
        print("   ", l.strip())
