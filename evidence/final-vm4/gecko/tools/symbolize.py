#!/usr/bin/env python3
"""ff-gecko: resolve `fm=<id>+<off>` entries from a [G] dump against the host
copies of the guest images (the guest rootfs was built from this host's
/usr/lib/firefox + ldd closure, so the same files are available).

Usage: symbolize.py LOG [--max N]
Reads the log, keeps the filemap table ([G] M ... <path>), and for every
[G] {S,B} line resolves fm+off to `symbol+0x...` using nm/addr2line.
"""
import re, subprocess, sys, os

log = sys.argv[1]
maxn = 100000
if '--max' in sys.argv: maxn = int(sys.argv[sys.argv.index('--max')+1])

maps = {}
lines = []
for ln in open(log, errors='ignore'):
    m = re.match(r'\[G\] M (\d+) ([0-9a-f]+)-([0-9a-f]+) off=([0-9a-f]+) id=(\d+) (.*)', ln)
    if m:
        maps[int(m.group(5))] = m.group(6).strip()
        continue
    m = re.match(r'\[G\]\s+([SB]) tid=(\d+) (?:w(\d+)|(\d+))[= ]([0-9a-f]+) fm=(\d+)\+([0-9a-f]+)', ln)
    if m:
        lines.append((m.group(1), int(m.group(2)), int(m.group(6)), int(m.group(7), 16), ln.rstrip()))

cache = {}
def find_file(path):
    for cand in (path, '/' + path, os.path.join('/tmp/opencode/sel4-direct7/ff-gecko/rootfs-s', path.lstrip('/'))):
        if os.path.isfile(cand): return cand
    return None
def sym(path, off):
    key = (path, off)
    if key in cache: return cache[key]
    r = '?'
    path = find_file(path) or path
    if os.path.isfile(path):
        try:
            out = subprocess.run(['addr2line', '-f', '-C', '-e', path, hex(off)],
                                 capture_output=True, text=True, timeout=60).stdout.strip().splitlines()
            if out and out[0] and out[0] != '??':
                r = out[0] + ((' ' + out[1]) if len(out) > 1 and out[1] != '??:0' else '')
            else:
                nm = subprocess.run(['nm', '-D', '--defined-only', path], capture_output=True, text=True, timeout=120).stdout
                best = None
                for l in nm.splitlines():
                    parts = l.split()
                    if len(parts) < 3: continue
                    try: a = int(parts[0], 16)
                    except: continue
                    if a <= off and (best is None or a > best[0]): best = (a, parts[2])
                if best: r = f'{best[1]}+0x{off-best[0]:x}'
                else: r = f'no-sym@0x{off:x}'
        except Exception as e:
            r = f'err({e})'
    cache[key] = r
    return r

n = 0
for kind, tid, fm, off, ln in lines:
    if n >= maxn: break
    p = maps.get(fm, '?')
    print(f'{ln}  ==> {sym(p, off)}')
    n += 1
