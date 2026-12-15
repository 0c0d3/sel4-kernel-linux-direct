#!/usr/bin/env python3
"""Validate a PNG and summarize its pixels (stdlib only).

Checks the signature, walks the chunks (CRC of each chunk), decodes IHDR,
inflates IDAT, applies the scanline filters and reports dimensions, color
type and the most frequent colors -- proof the image is not a blank frame.
"""
import collections
import struct
import sys
import zlib


def chunks(data):
    off = 8
    while off < len(data):
        (ln,) = struct.unpack(">I", data[off:off + 4])
        typ = data[off + 4:off + 8]
        body = data[off + 8:off + 8 + ln]
        (crc,) = struct.unpack(">I", data[off + 8 + ln:off + 12 + ln])
        if zlib.crc32(typ + body) & 0xffffffff != crc:
            raise ValueError(f"bad CRC in {typ!r}")
        yield typ, body
        off += 12 + ln


def paeth(a, b, c):
    p = a + b - c
    pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
    if pa <= pb and pa <= pc:
        return a
    if pb <= pc:
        return b
    return c


def main(path):
    data = open(path, "rb").read()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        print("FAIL: not a PNG signature")
        return 1
    ihdr = None
    idat = b""
    for typ, body in chunks(data):
        if typ == b"IHDR":
            ihdr = struct.unpack(">IIBBBBB", body)
        elif typ == b"IDAT":
            idat += body
    if not ihdr:
        print("FAIL: no IHDR")
        return 1
    w, h, depth, ctype, comp, filt, inter = ihdr
    print(f"PNG ok: {path} bytes={len(data)} {w}x{h} depth={depth} color_type={ctype} interlace={inter}")
    if depth != 8 or inter != 0:
        print("(pixel summary skipped: only 8-bit non-interlaced)")
        return 0
    bpp = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}[ctype]
    raw = zlib.decompress(idat)
    stride = w * bpp
    prev = bytearray(stride)
    hist = collections.Counter()
    pos = 0
    for _y in range(h):
        ft = raw[pos]
        pos += 1
        line = bytearray(raw[pos:pos + stride])
        pos += stride
        for i in range(stride):
            a = line[i - bpp] if i >= bpp else 0
            b = prev[i]
            c = prev[i - bpp] if i >= bpp else 0
            if ft == 1:
                line[i] = (line[i] + a) & 0xff
            elif ft == 2:
                line[i] = (line[i] + b) & 0xff
            elif ft == 3:
                line[i] = (line[i] + (a + b) // 2) & 0xff
            elif ft == 4:
                line[i] = (line[i] + paeth(a, b, c)) & 0xff
            elif ft != 0:
                raise ValueError(f"bad filter {ft}")
        prev = line
        for x in range(0, stride, bpp):
            hist[bytes(line[x:x + bpp])] += 1
    total = sum(hist.values())
    print(f"pixels={total} distinct_colors={len(hist)}")
    for color, n in hist.most_common(8):
        print(f"  color {color.hex()} x{n} ({100.0 * n / total:.1f}%)")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1]))
