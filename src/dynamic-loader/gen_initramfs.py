#!/usr/bin/env python3
"""Build an uncompressed newc initramfs for the QEMU scaffold boot.
Layout: /init (dynld_run), /hello_dyn, libc+ld.so at the loader search paths.
This scaffold uses a host Linux bzImage ONLY as bring-up scaffolding for the
loader logic (same role as B1 in sel4-kernel-linux-direct); it is NOT seL4.
"""
import os, sys
out = sys.argv[1]
src_init, src_hello, src_libc, src_ld = sys.argv[2:6]
entries = []  # (name, mode, data)
def d(name): entries.append((name, 0o040755, b""))
def f(name, path):
    entries.append((name, 0o100755, open(path, "rb").read()))
d("."); d("dev"); d("lib"); d("lib/x86_64-linux-gnu"); d("lib64"); d("usr"); d("usr/lib"); d("usr/lib/x86_64-linux-gnu"); d("etc"); d("proc")
f("init", src_init); f("hello_dyn", src_hello)
entries.append(("lib/x86_64-linux-gnu/libc.so.6", 0o100755, open(src_libc, "rb").read()))
entries.append(("lib/x86_64-linux-gnu/ld-linux-x86-64.so.2", 0o100755, open(src_ld, "rb").read()))
entries.append(("lib64/ld-linux-x86-64.so.2", 0o100755, open(src_ld, "rb").read()))
buf = bytearray(); ino = 1
def emit(name, mode, data):
    global ino
    namesz = len(name) + 1
    hdr = ("070701%08X%08X%08X%08X%08X%08X%08X%08X%08X%08X%08X%08X%08X" %
           (ino, mode, 0, 0, 1, 0, len(data), 0, 0, 0, 0, namesz, 0))
    ino += 1
    raw = hdr.encode() + name.encode() + b"\0"
    buf.extend(raw + b"\0" * ((4 - len(raw) % 4) % 4))
    buf.extend(data + b"\0" * ((4 - len(data) % 4) % 4))
for n, m, data in entries: emit(n, m, data)
emit("TRAILER!!!", 0, b"")
open(out, "wb").write(bytes(buf))
print(f"wrote {out} {len(buf)} bytes")
for n, m, data in entries: print(f"  {n} mode={oct(m)} size={len(data)}")
