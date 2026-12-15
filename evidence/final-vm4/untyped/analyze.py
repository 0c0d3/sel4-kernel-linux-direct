#!/usr/bin/env python3
"""Summarise ff-untyped serial logs: fork copies, untyped pool, terminals."""
import gzip, glob, os, re, sys

def openlog(path):
    if path.endswith('.gz'):
        return gzip.open(path, 'rt', errors='ignore')
    return open(path, errors='ignore')

def summarize(path):
    fork7 = []
    used = []
    terms = {'cap_fault': 0, 'typerror': 0, 'alloc_failed': 0, 'no_slot': 0,
             'ff_rc': [], 'png': 0, 'tcp_url': 0}
    for line in openlog(path):
        line = line.rstrip('\n')
        if '[fork] copy pid=7->' in line:
            fork7.append(line)
        m = re.search(r'\[u\] \S+ used<=(\d+)MiB', line)
        if m:
            used.append(int(m.group(1)))
        if 'Caught cap fault' in line:
            terms['cap_fault'] += 1
        if 'Failure taking screenshot' in line:
            terms['typerror'] += 1
        if 'alloc_object FAILED' in line:
            terms['alloc_failed'] += 1
        if 'alloc_object NO-SLOT' in line:
            terms['no_slot'] += 1
        if 'ff_rc_is_' in line:
            terms['ff_rc'].append(line.split('ff_rc_is_')[-1].strip()[:3])
        if 'ZM_PNG_DONE' in line:
            terms['png'] += 1
        if 'connect STREAM' in line and '18081' in line:
            terms['tcp_url'] += 1
    print(f"== {os.path.basename(path)}")
    for f in fork7:
        mm = re.search(r'spans=(\d+).*shared_spans=(\d+).*shared_pages=(\d+).*shared_p4k=(\d+).*bytes=(\d+)KiB(?: chk_ms=(\d+))?', f)
        chk = re.search(r'chk_ms=(\d+)', f)
        print("   fork7:", f.split('] ')[-1][:170], "| chk_ms=", chk.group(1) if chk else '?')
    print(f"   [u] samples={len(used)} max_used={max(used) if used else 0}MiB last={used[-1] if used else 0}MiB")
    print(f"   terminals={terms}")
    t = path.replace('.log', '.log.time')
    if os.path.exists(t):
        print("   time:", ' '.join(open(t).read().split()[:6]))

for pat in sys.argv[1:] or ['logs/*.log']:
    for p in sorted(glob.glob(pat)):
        summarize(p)
