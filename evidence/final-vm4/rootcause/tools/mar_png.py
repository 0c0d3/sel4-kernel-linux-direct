#!/usr/bin/env python3
"""Extract the MAR_PNG_BEGIN/MAR_PNG_END base64 block from a serial log,
decode it to a PNG and report the basic facts (size, dimensions, distinct
colours).  Usage: mar_png.py <log> <out.png>"""
import base64, struct, sys, zlib

log, out = sys.argv[1], sys.argv[2]
data = open(log, 'rb').read() if not log.endswith('.gz') else __import__('gzip').open(log, 'rb').read()
b = data.find(b'MAR_PNG_BEGIN')
e = data.find(b'MAR_PNG_END')
if b < 0 or e < 0 or e <= b:
    print('NO_PNG_MARKERS')
    sys.exit(1)
b64 = b''.join(data[b + len(b'MAR_PNG_BEGIN'):e].split())
png = base64.b64decode(b64)
open(out, 'wb').write(png)
assert png[:8] == b'\x89PNG\r\n\x1a\n', 'bad png magic'
w, h = struct.unpack('>II', png[16:24])
print('png bytes=%d dims=%dx%d file=%s' % (len(png), w, h, out))
