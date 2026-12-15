#!/usr/bin/env python3
"""build_desktop_disk.py -- FF-FS raw disk image with the GTK3 closure.

Format: see dispatcher src/ff_fs.h (header 512B "FFFSIMG1", entries 512B,
4096-aligned payloads).  The guest root task serves these paths to the
guest through its virtio-blk userspace driver; ld.so/fontconfig open them
by their canonical absolute paths.

Usage:
  python3 build_desktop_disk.py --out work/desktop.img [--apps /usr/bin/zenity ...]
                                [--manifest work/desktop.manifest.json]

The file list is the recursive ldd closure of every app plus extra data
trees (fonts, schemas, keymap).  No downloads: everything comes from the
host filesystem.
"""
import argparse, hashlib, json, os, struct, subprocess, sys

MAGIC = b"FFFSIMG1"
VERSION = 1
ENTRY_SIZE = 512
HEADER_SIZE = 512
PATH_FIELD = 384
DATA_ALIGN = 4096
TYPE_FILE = 1

EXTRA_TREES = [
    ("/usr/share/fonts/truetype/dejavu", None),
    ("/usr/share/fonts/truetype/liberation", None),
    ("/etc/fonts", None),
    ("/usr/share/glib-2.0/schemas/gschemas.compiled", None),
    ("/usr/share/xkb", None),
]


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for b in iter(lambda: f.read(1 << 20), b""):
            h.update(b)
    return h.hexdigest()


def ldd_closure(app):
    seen, todo = set(), [app]
    while todo:
        p = todo.pop()
        if p in seen:
            continue
        seen.add(p)
        try:
            out = subprocess.check_output(["ldd", p], stderr=subprocess.DEVNULL, text=True)
        except Exception:
            continue
        for line in out.splitlines():
            line = line.strip()
            if "=>" in line:
                r = line.split("=>")[1].strip().split(" ")[0]
            elif line.startswith("/"):
                r = line.split(" ")[0]
            else:
                continue
            if r.startswith("/") and os.path.exists(r):
                todo.append(r)
    return seen


def collect(paths, trees):
    files = {}
    for app in paths:
        for p in ldd_closure(app):
            rp = os.path.realpath(p)
            files[p] = rp
    for t, _ in trees:
        if os.path.isfile(t):
            files[t] = os.path.realpath(t)
        elif os.path.isdir(t):
            for root, dirs, names in os.walk(t):
                for n in sorted(names):
                    full = os.path.join(root, n)
                    if os.path.islink(full):
                        continue
                    files[full] = os.path.realpath(full)
    return files


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", required=True)
    ap.add_argument("--manifest", default=None)
    ap.add_argument("--apps", nargs="*", default=["/usr/bin/zenity"])
    ap.add_argument("--exclude", nargs="*", default=[])
    args = ap.parse_args()

    files = collect(args.apps, EXTRA_TREES)
    for ex in args.exclude:
        files.pop(ex, None)
    # 'libc.so.6' and the loader stay in the ramfs: their code contains inline
    # syscall instructions and the ramfs generator patches them to int 0xC8.
    for p in ["/lib/x86_64-linux-gnu/libc.so.6", "/lib/x86_64-linux-gnu/ld-linux-x86-64.so.2",
              "/lib64/ld-linux-x86-64.so.2", "/usr/lib/x86_64-linux-gnu/libc.so.6"]:
        files.pop(p, None)

    entries = sorted(files.items())  # (guest path, host path)
    count = len(entries)
    data_off = HEADER_SIZE + count * ENTRY_SIZE
    data_off = (data_off + DATA_ALIGN - 1) & ~(DATA_ALIGN - 1)

    manifest = {"entries": [], "apps": args.apps, "trees": [t for t, _ in EXTRA_TREES]}
    payload = []
    off = data_off
    for guest, host in entries:
        st = os.stat(host)
        payload.append((guest, host, off, st.st_size))
        manifest["entries"].append({"path": guest, "source": host, "offset": off,
                                    "size": st.st_size, "sha256": sha256_file(host)})
        off = (off + st.st_size + DATA_ALIGN - 1) & ~(DATA_ALIGN - 1)
    image_size = off

    os.makedirs(os.path.dirname(args.out) or ".", exist_ok=True)
    with open(args.out, "wb") as f:
        hdr = struct.pack("<8sIIIIQQQ", MAGIC, VERSION, ENTRY_SIZE, count, 1,
                          HEADER_SIZE, data_off, image_size)
        hdr += b"\0" * (HEADER_SIZE - len(hdr))
        f.write(hdr)
        for guest, host, o, size in payload:
            e = guest.encode()[:PATH_FIELD - 1]
            ent = e + b"\0" * (PATH_FIELD - len(e))
            ent += struct.pack("<QQIII", o, size, 0o755, TYPE_FILE, 0)
            ent += bytes.fromhex("00" * 0)  # sha256 left zero on disk (manifest has it)
            ent += b"\0" * 32
            ent += b"\0" * (ENTRY_SIZE - len(ent))
            assert len(ent) == ENTRY_SIZE
            f.write(ent)
        f.write(b"\0" * (data_off - f.tell()))
        for guest, host, o, size in payload:
            with open(host, "rb") as g:
                data = g.read()
            assert f.tell() == o, (f.tell(), o)
            f.write(data)
            pad = (-size) % DATA_ALIGN
            f.write(b"\0" * pad)

    sz = os.path.getsize(args.out)
    print(f"wrote {args.out}: {count} entries, {sz} bytes ({sz/1048576:.1f} MiB), data_off={data_off}")
    if args.manifest:
        manifest["image"] = {"path": args.out, "size": sz, "sha256": sha256_file(args.out)}
        with open(args.manifest, "w") as f:
            json.dump(manifest, f, indent=1)
        print(f"manifest {args.manifest}")


if __name__ == "__main__":
    sys.exit(main())
