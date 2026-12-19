#!/usr/bin/env python3
"""Build the FF-FS raw disk image for the seL4 virtio-blk root task.

No embedded C arrays: the root task reads this image through a userspace
virtio-blk legacy PCI driver. Format documented in ff_fs.h:

  0x000  header (512 B, "FFFSIMG1")
  0x200  index entry[count] (512 B each: path/offset/size/mode/type/sha256)
  data_offset (4096)  payloads, each 4096-aligned

Inputs:
  /usr/lib/firefox/**             (real Firefox 162 install on this host)
  inventory/10-ldd-libxul-with-path.txt  (89-object closure, canonical paths)

Outputs:
  firefox.img             raw read-only disk (fits the QEMU virtio-blk drive)
  firefox.manifest.json   sizes/sha256 per file + test-range hashes
  ffread_expected.h       expected values compiled into the guest test

Usage:
  python3 build_firefox_img.py --out DIR/firefox.img \
      --manifest DIR/firefox.manifest.json --expected DIR/ffread_expected.h
"""
import argparse
import hashlib
import json
import os
import re
import struct
import subprocess
import sys

GUEST_ROOT = ""
MAGIC = b"FFFSIMG1"
VERSION = 1
ENTRY_SIZE = 512
HEADER_SIZE = 512
PATH_FIELD = 384
DATA_ALIGN = 4096
TYPE_FILE = 1

DEFAULT_LDD = ("/home/e/Documentos/Proyecto predeterminado/sel4-kernel-linux-direct/"
               "evidence/final-vm3/firefox/inventory/10-ldd-libxul-with-path.txt")
FIREFOX_DIR = "/usr/lib/firefox"
LIBXUL = "/usr/lib/firefox/libxul.so"
DEPLIST = "/usr/lib/firefox/dependentlibs.list"

TEST_1M_OFF = 100 * 1024 * 1024
TEST_1M_LEN = 1024 * 1024
TEST_UNALIGNED_OFF = TEST_1M_OFF + 12345
TEST_UNALIGNED_LEN = 777
HDR_BYTES = 64


def sha256_file(path, limit=None):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        left = limit
        while True:
            n = 1 << 20 if left is None else min(1 << 20, left)
            if n == 0:
                break
            b = f.read(n)
            if not b:
                break
            h.update(b)
            if left is not None:
                left -= len(b)
    return h.hexdigest()


def sha256_range(path, off, length):
    with open(path, "rb") as f:
        f.seek(off)
        data = f.read(length)
    if len(data) != length:
        raise SystemExit(f"short read {path} off={off} len={length} got={len(data)}")
    return hashlib.sha256(data).hexdigest(), data


def parse_ldd_list(path):
    """Canonical absolute paths from `ldd libxul.so` (inventory format)."""
    out = []
    rx = re.compile(r"(?:=>\s+)?(/[^\s()]+)\s+\(0x[0-9a-fA-F]+\)")
    with open(path, "r", errors="replace") as f:
        for line in f:
            m = rx.search(line)
            if m:
                p = m.group(1)
                if p not in out:
                    out.append(p)
    return out


def ldd_closure():
    env = dict(os.environ)
    env["LD_LIBRARY_PATH"] = FIREFOX_DIR
    try:
        txt = subprocess.run(["ldd", LIBXUL], capture_output=True, text=True,
                             env=env, timeout=120).stdout
    except Exception as e:
        raise SystemExit(f"ldd fallback failed: {e}")
    out = []
    rx = re.compile(r"(?:=>\s+)?(/[^\s()]+)\s+\(0x[0-9a-fA-F]+\)")
    for line in txt.splitlines():
        m = rx.search(line)
        if m and m.group(1) not in out:
            out.append(m.group(1))
    return out


def collect_files(ldd_list):
    """Return {guest_path: source_path} for the Firefox tree + closure."""
    files = {}
    if not os.path.isdir(FIREFOX_DIR):
        raise SystemExit(f"missing Firefox dir {FIREFOX_DIR}")
    for root, dirs, names in os.walk(FIREFOX_DIR):
        dirs.sort()
        for name in sorted(names):
            src = os.path.join(root, name)
            if not os.path.isfile(src):
                continue  # symlinks/dirs are not needed by the read test
            # guest path = canonical absolute path (same namespace the
            # closure list uses: /usr/lib/firefox/..., /lib/x86_64-linux-gnu/...)
            gp = os.path.abspath(src)
            if GUEST_ROOT and gp.startswith(GUEST_ROOT + os.sep):
                gp = "/" + os.path.relpath(gp, GUEST_ROOT)
            files[gp] = src
    closure = parse_ldd_list(ldd_list) if os.path.isfile(ldd_list) else ldd_closure()
    for p in closure:
        if p.startswith("/proc/") or p.endswith("linux-vdso.so.1"):
            continue
        real = os.path.realpath(p)
        if not os.path.isfile(real):
            raise SystemExit(f"closure path missing: {p} -> {real}")
        files.setdefault(p, real)
    return files, len(closure)


def main():
    global FIREFOX_DIR, LIBXUL, DEPLIST
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", required=True, help="output firefox.img")
    ap.add_argument("--manifest", required=True, help="output JSON manifest")
    ap.add_argument("--expected", required=True, help="output C header for guest test")
    ap.add_argument("--ldd-list", default=DEFAULT_LDD)
    ap.add_argument("--firefox-dir", default=FIREFOX_DIR)
    ap.add_argument("--guest-root", default="", help="map files under this root to / guest paths")
    args = ap.parse_args()

    global GUEST_ROOT
    FIREFOX_DIR = args.firefox_dir
    GUEST_ROOT = os.path.abspath(args.guest_root) if args.guest_root else ""
    LIBXUL = os.path.join(FIREFOX_DIR, "libxul.so")
    DEPLIST = os.path.join(FIREFOX_DIR, "dependentlibs.list")
    if not os.path.isfile(LIBXUL) or not os.path.isfile(DEPLIST):
        raise SystemExit(f"missing {LIBXUL} or {DEPLIST}")

    files, closure_count = collect_files(args.ldd_list)
    entries = []
    for guest in sorted(files):
        src = files[guest]
        size = os.path.getsize(src)
        mode = os.stat(src).st_mode & 0o777
        entries.append({"path": guest, "src": src, "size": size, "mode": mode})
    count = len(entries)
    if count > 512:
        raise SystemExit(f"too many entries ({count} > 512)")

    index_size = count * ENTRY_SIZE
    data_offset = (HEADER_SIZE + index_size + DATA_ALIGN - 1) & ~(DATA_ALIGN - 1)

    # per-file sha256 first (manifest + index), then place payloads
    pos = data_offset
    for e in entries:
        e["sha256"] = sha256_file(e["src"])
        e["offset"] = pos
        pos = (pos + e["size"] + DATA_ALIGN - 1) & ~(DATA_ALIGN - 1)
    image_size = pos

    os.makedirs(os.path.dirname(os.path.abspath(args.out)), exist_ok=True)
    with open(args.out, "wb") as out:
        header = struct.pack("<8sIIIIQQQ", MAGIC, VERSION, ENTRY_SIZE, count,
                             1, HEADER_SIZE, data_offset, image_size)
        header += b"\x00" * (HEADER_SIZE - len(header))
        assert len(header) == HEADER_SIZE
        out.write(header)
        for e in entries:
            path = e["path"].encode("utf-8")
            if len(path) >= PATH_FIELD:
                raise SystemExit(f"path too long for field: {e['path']}")
            path = path.ljust(PATH_FIELD, b"\x00")
            rec = struct.pack("<384sQQIII32s68s", path, e["offset"], e["size"],
                              e["mode"], TYPE_FILE, 0,
                              bytes.fromhex(e["sha256"]), b"\x00" * 68)
            assert len(rec) == ENTRY_SIZE
            out.write(rec)
        out.write(b"\x00" * (data_offset - HEADER_SIZE - index_size))
        for e in entries:
            if out.tell() != e["offset"]:
                out.write(b"\x00" * (e["offset"] - out.tell()))
            with open(e["src"], "rb") as f:
                while True:
                    b = f.read(1 << 20)
                    if not b:
                        break
                    out.write(b)
        if out.tell() != image_size:
            out.write(b"\x00" * (image_size - out.tell()))

    # test ranges (host truth compiled into the guest test)
    libxul_size = os.path.getsize(LIBXUL)
    hdr_hash, hdr_bytes = sha256_range(LIBXUL, 0, HDR_BYTES)
    one_m_hash, _ = sha256_range(LIBXUL, TEST_1M_OFF, TEST_1M_LEN)
    unal_hash, _ = sha256_range(LIBXUL, TEST_UNALIGNED_OFF, TEST_UNALIGNED_LEN)
    dep_size = os.path.getsize(DEPLIST)
    dep_hash = sha256_file(DEPLIST)

    manifest = {
        "format": "FF-FS v1",
        "image": args.out,
        "image_size": image_size,
        "image_sha256": sha256_file(args.out),
        "header_offset": 0,
        "index_offset": HEADER_SIZE,
        "entry_size": ENTRY_SIZE,
        "data_offset": data_offset,
        "entry_count": count,
        "firefox_dir": FIREFOX_DIR,
        "closure_objects": closure_count,
        "closure_list": args.ldd_list,
        "libxul": {
            "path": LIBXUL,
            "size": libxul_size,
            "sha256": sha256_file(LIBXUL),
            "elf_header_64": hdr_bytes.hex(),
            "elf_header_sha256": hdr_hash,
            f"range_{TEST_1M_OFF}_{TEST_1M_LEN}_sha256": one_m_hash,
            f"range_{TEST_UNALIGNED_OFF}_{TEST_UNALIGNED_LEN}_sha256": unal_hash,
        },
        "dependentlibs": {
            "path": DEPLIST,
            "size": dep_size,
            "sha256": dep_hash,
        },
        "entries": [{k: e[k] for k in ("path", "offset", "size", "mode", "sha256")}
                    for e in entries],
    }
    with open(args.manifest, "w") as f:
        json.dump(manifest, f, indent=1, sort_keys=True)
        f.write("\n")

    with open(args.expected, "w") as f:
        f.write("/* generated by build_firefox_img.py -- host truth for the guest test */\n")
        f.write("#pragma once\n")
        f.write(f"#define FF_EXP_IMAGE_SIZE        {image_size}ULL\n")
        f.write(f"#define FF_EXP_ENTRY_COUNT       {count}u\n")
        f.write(f"#define FF_EXP_CLOSURE_OBJECTS   {closure_count}u\n")
        f.write(f"#define FF_EXP_LIBXUL_SIZE       {libxul_size}ULL\n")
        f.write(f"#define FF_EXP_LIBXUL_HDR_SHA256 \"{hdr_hash}\"\n")
        f.write(f"#define FF_EXP_LIBXUL_HDR_HEX    \"{hdr_bytes.hex()}\"\n")
        f.write(f"#define FF_EXP_LIBXUL_1M_OFF     {TEST_1M_OFF}ULL\n")
        f.write(f"#define FF_EXP_LIBXUL_1M_LEN     {TEST_1M_LEN}ULL\n")
        f.write(f"#define FF_EXP_LIBXUL_1M_SHA256  \"{one_m_hash}\"\n")
        f.write(f"#define FF_EXP_LIBXUL_UN_OFF     {TEST_UNALIGNED_OFF}ULL\n")
        f.write(f"#define FF_EXP_LIBXUL_UN_LEN     {TEST_UNALIGNED_LEN}ULL\n")
        f.write(f"#define FF_EXP_LIBXUL_UN_SHA256  \"{unal_hash}\"\n")
        f.write(f"#define FF_EXP_DEPLIST_SIZE      {dep_size}ULL\n")
        f.write(f"#define FF_EXP_DEPLIST_SHA256    \"{dep_hash}\"\n")

    print(f"[img] {args.out}: {image_size} bytes ({image_size/1048576:.1f} MiB), "
          f"{count} files, {closure_count} closure objects")
    print(f"[img] index={HEADER_SIZE} data_offset={data_offset} "
          f"image_sha256={manifest['image_sha256']}")
    print(f"[img] libxul size={libxul_size} hdr={hdr_hash[:16]}.. "
          f"1M@{TEST_1M_OFF}={one_m_hash[:16]}.. deps={dep_size} {dep_hash[:16]}..")
    print(f"[img] manifest={args.manifest} expected={args.expected}")


if __name__ == "__main__":
    main()
