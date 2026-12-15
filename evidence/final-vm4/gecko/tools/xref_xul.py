#!/usr/bin/env python3
"""ff-gecko: cross-reference libxul file offsets from the seL4 stall dump with
the host reference run (same libxul build), using an strace -k trace and the
maps log of that same run.  For every offset of interest, print the host stack
context where it appears, so unresolved libxul frames get surrounding names."""
import re, sys, os

trace, mapslog, dumplog = sys.argv[1], sys.argv[2], sys.argv[3]

# libxul segments of the host run: (start, end, file_off) runtime addresses
segs = []
for ln in open(mapslog, errors='ignore'):
    m = re.match(r'([0-9a-f]+)-([0-9a-f]+) \S+ ([0-9a-f]+) [0-9a-f]+:[0-9a-f]+ \d+\s+(\S+)$', ln.strip())
    if m and m.group(4).endswith('libxul.so'):
        segs.append((int(m.group(1),16), int(m.group(2),16), int(m.group(3),16)))
print('# libxul segments', [(hex(a),hex(b),hex(c)) for a,b,c in segs], file=sys.stderr)

def off_of(addr):
    for s,e,fo in segs:
        if s <= addr < e: return fo + (addr - s)
    return None

# guest offsets of interest
interest = {}
for ln in open(dumplog, errors='ignore'):
    m = re.match(r'\[G\]\s+[SB] tid=(\d+).*?fm=124\+([0-9a-f]+)', ln)
    if m: interest.setdefault(int(m.group(2),16), set()).add(int(m.group(1)))

# parse host trace
events = []; cur = None
for ln in open(trace, errors='ignore'):
    m = re.match(r'^(\d+)\s+(\w+)\((.*)$', ln)
    if m:
        cur = {'tid': int(m.group(1)), 'sc': m.group(2), 'args': m.group(3), 'stack': []}
        events.append(cur); continue
    m = re.match(r'^\s+>\s+(.*)$', ln)
    if m and cur is not None:
        cur['stack'].append(m.group(1)); continue
    m = re.match(r'^(\d+)\s+(.*)$', ln)
    if m and cur is not None and int(m.group(1)) == cur['tid']:
        cur['args'] += ' ' + m.group(2)

# index host stacks by libxul offset.  strace -k prints the address in
# brackets already relative to the library (same value addr2line uses).
host = {}
for i, e in enumerate(events):
    for fr in e['stack']:
        if 'libxul.so' not in fr: continue
        m = re.search(r'\[0x([0-9a-f]+)\]', fr)
        if not m: continue
        o = int(m.group(1), 16)
        host.setdefault(o, []).append((i, e, fr))

for off in sorted(interest):
    tids = ','.join(str(t) for t in sorted(interest[off]))
    hits = host.get(off)
    print(f'== guest off 0x{off:x} (tid {tids}) host hits={len(hits) if hits else 0}')
    if not hits: continue
    for i, e, fr in hits[:2]:
        print(f'   host event {i} tid={e["tid"]} {e["sc"]}({e["args"][:100]}')
        for s in e['stack']:
            mark = ''
            m = re.search(r'\[0x([0-9a-f]+)\]', s)
            if m and 'libxul.so' in s:
                o = int(m.group(1), 16)
                mark = f'   <-- off 0x{o:x}' + (' MATCH' if o == off else '')
            print('     ', s, mark)
        print()
