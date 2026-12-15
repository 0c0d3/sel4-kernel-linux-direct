#!/usr/bin/env python3
"""ff-cnode log analyzer: summarize a serial log (NO-SLOT, evictions, swap,
promotion counters, pstat census, terminal). Usage: analyze_log.py LOG [...]"""
import re, sys

def clean(path):
    return open(path, 'rb').read().replace(b'\x00', b'').decode('utf-8', 'replace')

for path in sys.argv[1:]:
    t = clean(path)
    print(f"== {path}")
    m = re.search(r'\[boot\] cnode_bits=(\d+) empty=\[(\d+),(\d+)\)', t)
    if m:
        b, e0, e1 = map(int, m.groups())
        print(f"  boot: cnode_bits={b} empty=[{e0},{e1}) free={e1-e0}")
    for pat, name in [
        (r'alloc_object NO-SLOT', 'NO-SLOT'),
        (r'filemap evict ', 'filemap evict (logged, 1/256)'),
        (r'\[swap\] out ', 'swap out (logged, 1/128)'),
        (r'\[swap\] in ', 'swap in (logged, 1/64)'),
        (r'promote OK', 'promote OK (logged, 1/8)'),
        (r'promote (MAP FAIL|file fill FAILED|PT_Unmap err|win err|unmap err)', 'promote failure'),
        (r'filemap demote', 'demote'),
        (r'anon LARGE', 'anon LARGE (logged, 1/32)'),
    ]:
        n = len(re.findall(pat, t))
        if n:
            print(f"  {name}: {n}")
    ps = re.findall(r'\[pstat\] ([^\r\n]*)', t)
    if ps:
        print(f"  last pstat: {ps[-1].strip()}")
    ev = re.search(r'\[disp\] evict give-up: ([^\r\n]*)', t)
    if ev:
        print(f"  last evict give-up: {ev.group(1)}")
    rc = re.findall(r'ff-rc=(-?\d+)', t)
    if rc:
        print(f"  ff-rc: {rc[-1]}")
    for pat, name in [(r'MOZ_CRASH reason \(pid=\d+\): ?([^\r\n]*)', 'MOZ_CRASH'),
                      (r'\[disp\] VMFault pid=(\d+) tid=(\d+) ip=(\w+) addr=(\w+)', 'VMFault'),
                      (r'\[disp\] pid=(\d+) killed by VMFault addr=(\w+) class=([\w-]+)', 'killed')]:
        found = re.findall(pat, t)
        if found:
            print(f"  last {name}: {found[-1]}")
