#!/usr/bin/env python3
"""ff-gecko: from a [G] stall dump, locate the pthread_mutex_t associated with
each parked futex/condvar and build a wait-for graph from __owner.

Reads:
  [G] T tid=.. pk=.. ua=.. val=.. cur=..
  [G] O ua=<hex>            followed by 32 hexdump lines of 16 bytes
  [G] G fd/pipe/eventfd/epoll lines
Heuristics for a mutex at address A (all little-endian in the window):
  __lock  u32 @A   in {0,1,2}
  __count u32 @A+4 < 16
  __owner u32 @A+8 == 0 or a live tid/pid
  __nusers u32 @A+12 < 64
  __kind  u32 @A+16 in {0,1,2,3}
  list next/prev @A+24/@A+32 == 0 or a pointer into a plausible heap range
"""
import re, sys, struct

log = sys.argv[1]
threads = {}   # tid -> dict
objects = {}   # ua -> bytes
cur_ua = None; cur_rows = []
tids = set(); pids = set()
io = []

def flush_obj():
    global cur_ua, cur_rows
    if cur_ua is not None and cur_rows:
        objects[cur_ua] = b''.join(cur_rows)
    cur_ua = None; cur_rows = []

for ln in open(log, errors='ignore'):
    m = re.match(r'\[G\] T tid=(\d+) pk=(\d+) pipe=(\d+) fd=(\d+) ua=([0-9a-f]+) val=([0-9a-f]+) cur=([0-9a-f]+) gr=(-?\d+) tidaddr=([0-9a-f]+) nw=(\d+) nws=(\d+)', ln)
    if m:
        flush_obj()
        tid = int(m.group(1))
        threads[tid] = dict(pk=int(m.group(2)), pipe=int(m.group(3)), fd=int(m.group(4)),
                            ua=int(m.group(5), 16), val=int(m.group(6), 16), cur=int(m.group(7), 16),
                            gr=int(m.group(8)), tidaddr=int(m.group(9), 16), nw=int(m.group(10)), nws=int(m.group(11)))
        tids.add(tid)
        continue
    m = re.match(r'\[G\] O ua=([0-9a-f]+)', ln)
    if m:
        flush_obj(); cur_ua = int(m.group(1), 16); cur_rows = []; continue
    m = re.match(r'\[G\]   ([0-9a-f]+):((?: [0-9a-f]{2})+)$', ln)
    if m and cur_ua is not None:
        cur_rows.append(bytes.fromhex(m.group(2).replace(' ', ''))); continue
    m = re.match(r'\[G\] G (.*)', ln)
    if m:
        flush_obj(); io.append(m.group(1)); continue
    if ln.startswith('[G]'):
        flush_obj()
flush_obj()
for t in threads.values():
    if t['tidaddr']: pass
# pid set from fdtable line
for s in io:
    m = re.match(r'fdtable pid=(\d+)', s)
    if m: pids.add(int(m.group(1)))

valid_owner = tids | pids | {0}

def u32(b, off):
    if off < 0 or off + 4 > len(b): return None
    return struct.unpack_from('<I', b, off)[0]
def u64(b, off):
    if off < 0 or off + 8 > len(b): return None
    return struct.unpack_from('<Q', b, off)[0]

def heapish(v):
    if v == 0: return True
    if 0x30000000 <= v < 0x80000000: return True
    if 0xf0000000 <= v < 0x110000000: return True
    return False

def mutex_at(b, off):
    lock = u32(b, off); cnt = u32(b, off+4); own = u32(b, off+8); nus = u32(b, off+12); kind = u32(b, off+16)
    nxt = u64(b, off+24); prv = u64(b, off+32)
    if lock is None or lock not in (0,1,2): return None
    if cnt is None or cnt > 15: return None
    if own is None or own not in valid_owner: return None
    if nus is None or nus > 63: return None
    if kind is None or kind > 3: return None
    if not heapish(nxt) or not heapish(prv): return None
    return dict(lock=lock, count=cnt, owner=own, nusers=nus, kind=kind, next=nxt, prev=prv)

print(f'# threads={len(tids)} pids={sorted(pids)} objects={len(objects)}')
edges = []
for tid, t in sorted(threads.items()):
    if t['pk'] != 1 or not t['ua']: continue
    b = objects.get(t['ua'])
    if not b: continue
    base = t['ua'] - 256
    cands = []
    for off in range(0, len(b) - 40, 8):
        c = mutex_at(b, off)
        if c: cands.append((base + off, c))
    # prefer a candidate whose owner is a live thread and lock != 0
    interesting = [c for c in cands if c[1]['owner'] in tids]
    line = f"tid={tid} ua={t['ua']:x} val={t['val']:x} cur={t['cur']:x} nw={t['nw']} mutex_cands="
    for a, c in cands[:6]:
        line += f" [{a:x} lock={c['lock']} own={c['owner']} kind={c['kind']} nus={c['nusers']}]"
    print(line)
    for a, c in interesting:
        edges.append((tid, c['owner'], a, c['lock']))

print('\n# wait-for edges (waiter -> owner, via mutex, lock word)')
for e in edges: print(' ', e)

# cycle detection
adj = {}
for w, o, a, l in edges: adj.setdefault(w, []).append(o)
color = {}
def dfs(n, stack):
    color[n] = 1
    for m in adj.get(n, []):
        if color.get(m) == 1:
            i = stack.index(m) if m in stack else 0
            print('CYCLE:', ' -> '.join(map(str, stack[i:] + [m])))
        elif color.get(m, 0) == 0: dfs(m, stack + [m])
    color[n] = 2
for n in list(adj): 
    if color.get(n, 0) == 0: dfs(n, [n])

print('\n# io objects')
for s in io: print(' ', s)
