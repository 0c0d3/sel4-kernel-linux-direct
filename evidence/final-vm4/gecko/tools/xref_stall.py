#!/usr/bin/env python3
"""ff-gecko: cross-reference a [G] stall dump.
- Y stack words per thread -> who references a given address/page
- V register probes -> mutex-like objects (lock/owner) near each thread
- T park table -> waiters
Reports, for every parked futex object, which other threads have a pointer to
it on their stack, and for every probed mutex with an owner, who owns it.
"""
import re, sys, collections

log = sys.argv[1]
T = {}; Y = collections.defaultdict(list); V = collections.defaultdict(list); H = collections.defaultdict(list)
cur = None
for ln in open(log, errors='ignore'):
    m = re.match(r'\[G\] T tid=(\d+) pk=(\d+) pipe=(\d+) fd=(\d+) ua=([0-9a-f]+) val=([0-9a-f]+) cur=([0-9a-f]+) gr=(-?\d+) tidaddr=([0-9a-f]+) nw=(\d+) nws=(\d+)', ln)
    if m:
        T[int(m.group(1))] = dict(pk=int(m.group(2)), ua=int(m.group(5),16), val=int(m.group(6),16), cur=int(m.group(7),16), nw=int(m.group(10)))
        continue
    m = re.match(r'\[G\]   Y tid=(\d+) \d+:((?: [0-9a-f]+)+)', ln)
    if m:
        Y[int(m.group(1))].extend(int(x,16) for x in m.group(2).split()); continue
    m = re.match(r'\[G\]   V tid=(\d+) (r\d+)=([0-9a-f]+) lock=(\d+) cnt=(\d+) owner=(\d+) nus=(\d+) kind=(\d+)', ln)
    if m:
        V[int(m.group(1))].append(dict(reg=m.group(2), addr=int(m.group(3),16), lock=int(m.group(4)), owner=int(m.group(6)), kind=int(m.group(8))))
        continue
    m = re.match(r'\[G\]   H tid=(\d+) (\d+) nr=(\d+) a1=([0-9a-f]+) ret=(-?\d+) rip=([0-9a-f]+)', ln)
    if m: H[int(m.group(1))].append((int(m.group(3)), int(m.group(4),16), int(m.group(5)), int(m.group(6),16)))

ff = set(T) - {1, 2}
print('# threads', len(T), 'ff', len(ff))
print('\n## parked futex objects: who references them on a stack?')
for tid, t in sorted(T.items()):
    if t['pk'] != 1 or not t['ua']: continue
    refs = []
    for ot in Y:
        if ot == tid: continue
        for w in Y[ot]:
            if (w & ~0xfff) == (t['ua'] & ~0xfff) or abs(w - t['ua']) < 0x40:
                refs.append(ot); break
    print(f"tid={tid} ua={t['ua']:x} val={t['val']:x} nw={t['nw']} refs={refs}")

print('\n## mutex-like register probes with lock or owner set')
for tid, vs in sorted(V.items()):
    for v in vs:
        if v['lock'] == 0 and v['owner'] == 0: continue
        refs = []
        for ot in Y:
            for w in Y[ot]:
                if abs(w - v['addr']) < 0x40: refs.append(ot); break
        print(f"tid={tid} {v['reg']}={v['addr']:x} lock={v['lock']} owner={v['owner']} kind={v['kind']} stackrefs={refs}")

print('\n## owners seen in probes')
own = collections.Counter()
for tid, vs in V.items():
    for v in vs:
        if v['owner']: own[v['owner']] += 1
print(dict(own))

print('\n## last trap per thread (H0)')
for tid, hs in sorted(H.items()):
    if hs: print(f"tid={tid} nr={hs[0][0]} a1={hs[0][1]:x} ret={hs[0][2]} rip={hs[0][3]:x}")
