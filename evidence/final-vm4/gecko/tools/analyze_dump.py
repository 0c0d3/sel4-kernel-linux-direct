#!/usr/bin/env python3
"""ff-gecko: summarize one [G] stall dump with full symbolization.
The runtime filemap dump can miss libraries (e.g. libc after promotion), so
addresses are also resolved against every mapping line logged during the boot
(filemap mmap + [mmap] -> base), filtered to the Firefox pid."""
import re, subprocess, sys, os

log = sys.argv[1]
pid_ff = int(sys.argv[2]) if len(sys.argv) > 2 else None
maps = {}; allmaps = []; threads = []; cur = None
for ln in open(log, errors='ignore'):
    m = re.match(r'\[G\] M (\d+) ([0-9a-f]+)-([0-9a-f]+) off=([0-9a-f]+) id=(\d+) (.*)', ln)
    if m: maps[int(m.group(5))] = m.group(6).strip(); continue
    m = re.search(r'\[disp\] filemap mmap pid=(\d+) a=([0-9a-f]+) b=([0-9a-f]+).*?off=([0-9a-f]+).*?file=(\S+)', ln)
    if m:
        allmaps.append((int(m.group(1)), int(m.group(2),16), int(m.group(2),16)+int(m.group(3),16), int(m.group(4),16), m.group(5))); continue
    m = re.search(r'\[mmap\] pid=(\d+) (\S+) addr=([0-9a-f]+) len=([0-9a-f]+).*?off=([0-9a-f]+).*?-> ([0-9a-f]+)', ln)
    if m:
        base = int(m.group(6),16)
        allmaps.append((int(m.group(1)), base, base+int(m.group(4),16), int(m.group(5),16), m.group(2))); continue
    m = re.match(r'\[G\] T (.*)', ln)
    if m:
        cur = {'hdr': m.group(1), 'B': [], 'S': [], 'P': [], 'V': [], 'H': []}; threads.append(cur); continue
    if cur is None: continue
    m = re.match(r'\[G\]   R (.*)', ln)
    if m: cur['R'] = m.group(1); continue
    m = re.match(r'\[G\]   A tid=\d+ (.*)', ln)
    if m: cur['A'] = m.group(1); continue
    m = re.match(r'\[G\]   V tid=\d+ (r\d+=[0-9a-f]+ lock=\d+ cnt=\d+ owner=\d+ nus=\d+ kind=\d+)', ln)
    if m: cur['V'].append(m.group(1)); continue
    m = re.match(r'\[G\]   H tid=\d+ (\d+) nr=(\d+) a1=([0-9a-f]+) ret=(-?\d+) rip=([0-9a-f]+)', ln)
    if m: cur['H'].append((int(m.group(1)), int(m.group(2)), int(m.group(3),16), int(m.group(4)), int(m.group(5),16))); continue
    m = re.match(r'\[G\]   B tid=\d+ (\d+) ret=([0-9a-f]+) fm=(-?\d+)\+([0-9a-f]+)', ln)
    if m: cur['B'].append((int(m.group(1)), int(m.group(2), 16), int(m.group(3)), int(m.group(4), 16))); continue
    m = re.match(r'\[G\]   S tid=\d+ w(\d+)=([0-9a-f]+) fm=(-?\d+)\+([0-9a-f]+)', ln)
    if m: cur['S'].append((int(m.group(1)), int(m.group(2), 16), int(m.group(3)), int(m.group(4), 16))); continue
    m = re.match(r'\[G\]   P tid=\d+ w(\d+)=([0-9a-f]+) ref', ln)
    if m: cur['P'].append((int(m.group(1)), int(m.group(2), 16))); continue

def find_file(path):
    for cand in (path, '/' + path):
        if os.path.isfile(cand): return cand
    return None

cache = {}
def sym(path, off):
    key = (path, off)
    if key in cache: return cache[key]
    r = '?'
    f = find_file(path)
    if f:
        try:
            out = subprocess.run(['addr2line', '-f', '-C', '-e', f, hex(off)],
                                 capture_output=True, text=True, timeout=120).stdout.strip().splitlines()
            if out and out[0] and out[0] != '??': r = out[0]
            else:
                nm = subprocess.run(['nm', '-D', '--defined-only', f], capture_output=True, text=True, timeout=300).stdout
                best = None
                for l in nm.splitlines():
                    p = l.split()
                    if len(p) < 3: continue
                    try: a = int(p[0], 16)
                    except: continue
                    if a <= off and (best is None or a > best[0]): best = (a, p[2])
                if best: r = f'{best[1]}+0x{off-best[0]:x}'
                else: r = f'no-sym@0x{off:x}'
        except Exception as e:
            r = f'err({e})'
    cache[key] = r
    return r

def resolve(fm, off, addr):
    if fm == 4294967295: fm = -1
    if fm >= 0:
        p = maps.get(fm)
        if p: return f'{os.path.basename(p)}+0x{off:x} {sym(p, off)}'
        return f'fm{fm}+0x{off:x}'
    # fall back to the complete mapping table of this boot
    for pid, s, e, foff, path in allmaps:
        if pid_ff is not None and pid != pid_ff: continue
        if s <= addr < e:
            o = foff + (addr - s)
            return f'{os.path.basename(path)}+0x{o:x} {sym(path, o)}'
    if 0x10000000 <= addr < 0x10100000:
        return f'firefox-bin+0x{addr-0x10000000:x} {sym("/usr/lib/firefox/firefox-bin", addr-0x10000000)}'
    return f'anon:{addr:x}'

for t in threads:
    print('###', t['hdr'])
    if 'R' in t: print('   ', t['R'])
    if 'A' in t: print('    A:', t['A'])
    for v in t['V']: print('    V:', v)
    for k, nr, a1, ret, rip in t['H']:
        print(f'    H{k}: nr={nr} a1={a1:x} ret={ret} rip={rip:x} {resolve(-1, 0, rip)}')
    for i, a, fm, off in t['B']:
        print(f'    B{i}: {resolve(fm, off, a)}')
    seen = set()
    for i, a, fm, off in t['S']:
        s = resolve(fm, off, a)
        if s in seen: continue
        seen.add(s)
        print(f'    S{i}: {s}')
    if t['P']:
        print('    P refs:', ' '.join(f'{a:x}' for _, a in t['P']))
    print()
