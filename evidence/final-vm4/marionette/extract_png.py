#!/usr/bin/env python3
"""Extract the PNG the in-guest marclient prints between MAR_PNG_BEGIN/END."""
import base64
import sys


def main(logpath, outpath):
    data = open(logpath, "rb").read()
    b = data.find(b"MAR_PNG_BEGIN")
    e = data.find(b"MAR_PNG_END", b + 1 if b >= 0 else 0)
    if b < 0 or e < 0:
        print(f"no MAR_PNG markers in {logpath}")
        return 1
    b64 = b"".join(data[b + len(b"MAR_PNG_BEGIN"):e].split())
    png = base64.b64decode(b64)
    open(outpath, "wb").write(png)
    print(f"wrote {outpath}: {len(png)} bytes from {len(b64)} base64 chars")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1], sys.argv[2]))
