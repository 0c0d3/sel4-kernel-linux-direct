#!/usr/bin/env python3
"""ff-page: extract a base64-encoded PNG from a serial log.

The guest prints:
    BEGIN-PNG
    <base64 lines from: base64 /tmp/lf.png>
    END-PNG
Dispatcher diagnostics interleave but always start with '[' or are shell
echo lines, so only lines fully in the base64 alphabet are kept.

Usage: extract_png.py LOG OUT.png"""
import base64, re, sys

log = open(sys.argv[1], "rb").read().decode(errors="ignore")
out = sys.argv[2]
m = re.search(r"BEGIN-PNG(.*?)END-PNG", log, re.S)
if not m:
    sys.exit("no BEGIN-PNG/END-PNG block in log")
b64 = []
for ln in m.group(1).splitlines():
    ln = ln.strip()
    if ln and re.fullmatch(r"[A-Za-z0-9+/=]+", ln):
        b64.append(ln)
data = base64.b64decode("".join(b64))
open(out, "wb").write(data)
print(f"wrote {out}: {len(data)} bytes, magic={data[:8].hex()}")
