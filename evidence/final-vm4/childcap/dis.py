#!/usr/bin/env python3
"""Disassemble libxul.so around a *file offset* (the +0x... values printed by
the seL4 dispatcher's filemap resolution: file_off + (guest_va - map_start)).

The guest maps libxul at fixed VAs, but for code we only need the ELF VA:
VA = file_offset + (p_vaddr - p_offset) of the containing PT_LOAD.
Usage: dis.py <foff-hex> [nbytes]
"""
import subprocess, sys, re

LIB = "/tmp/opencode/sel4-direct7/ff-childcap/evidence/host/libxul.so"

def segments():
    out = subprocess.run(["readelf", "-lW", LIB], capture_output=True, text=True).stdout
    segs = []
    for line in out.splitlines():
        m = re.match(r"\s*LOAD\s+(0x[0-9a-f]+)\s+(0x[0-9a-f]+)\s+0x[0-9a-f]+\s+(0x[0-9a-f]+)\s+", line)
        if m:
            off, va, filesz = (int(m.group(1), 16), int(m.group(2), 16), int(m.group(3), 16))
            segs.append((off, off + filesz, va - off))
    return segs

foff = int(sys.argv[1], 16)
n = int(sys.argv[2], 16) if len(sys.argv) > 2 else 0x60
for start, end, delta in segments():
    if start <= foff < end:
        va = foff + delta
        break
else:
    print("offset not in any LOAD segment"); sys.exit(1)
print(f"file_off={foff:#x} -> elf_va={va:#x} (delta={delta:#x})")
lo = va - 0x20
subprocess.run(["objdump", "-d", f"--start-address={lo:#x}", f"--stop-address={va + n:#x}", LIB])
