import gzip,re,sys
path=sys.argv[1]
events=[]
with gzip.open(path,'rt',errors='replace') as f:
    for line in f:
        m=re.search(r'\[disp\] futex park tid=(\d+) comm=(\S*) uaddr=([0-9a-f]+) val=(\d+)',line)
        if m: events.append(('park',int(m.group(1)),m.group(3),int(m.group(4)),m.group(2))); continue
        m=re.search(r'\[disp\] futex wake tid=(\d+) uaddr=([0-9a-f]+) e=(-?\d+)',line)
        if m: events.append(('wake',int(m.group(1)),m.group(2),int(m.group(3)),'')); continue
        m=re.search(r'\[disp\] futex unpark tid=(\d+) uaddr=([0-9a-f]+)',line)
        if m: events.append(('unpark',int(m.group(1)),m.group(2),0,'')); continue
        m=re.search(r'\[disp\] park resume tid=(\d+) kind=1',line)
        if m: events.append(('tout',int(m.group(1)),'',0,'')); continue
# replay: a park is satisfied by a later wake/unpark/tout for that tid
pending={}
for i,(kind,tid,uaddr,val,comm) in enumerate(events):
    if kind=='park': pending[tid]=(i,uaddr,val,comm)
    elif tid in pending:
        # any wake/unpark/tout clears the parker (approximation)
        del pending[tid]
print("events",len(events),"still parked at end:",len(pending))
for tid,(i,uaddr,val,comm) in sorted(pending.items()):
    print(f"tid={tid} comm={comm} uaddr={uaddr} val={val} park_event={i}")
