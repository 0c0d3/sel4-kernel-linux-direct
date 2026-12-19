import re,sys
names={}
for line in open('proj/src/syscall_names.h'):
    m=re.match(r'\s*\[(\d+)\] = "([^"]+)"',line)
    if m: names[int(m.group(1))]=m.group(2)
path=sys.argv[1]
dumps=[];cur=None
for line in open(path,errors='replace'):
    if line.startswith('[dl] tid='):
        if cur: dumps.append(cur)
        m=re.search(r'tid=(\d+) pid=(\d+) st=(\d+) main=(\d+) park=(\d+) comm=(\S*) uaddr=([0-9a-f]+) val=([0-9a-fx]+)',line)
        if not m:
            cur=None
            continue
        cur={'tid':int(m.group(1)),'pid':int(m.group(2)),'st':int(m.group(3)),'main':int(m.group(4)),
             'park':int(m.group(5)),'comm':m.group(6),'uaddr':m.group(7),'val':m.group(8),'h':[],'never':0}
    elif cur is not None:
        if line.startswith('[dl]   h['):
            m=re.search(r'h\[(\d+)\] nr=(\d+) a1=([0-9a-f]+) ret=(-?\d+)',line)
            if m: cur['h'].append((int(m.group(1)),names.get(int(m.group(2)),m.group(2)),m.group(3),m.group(4)))
        elif 'never-ran=1' in line: cur['never']=1
        elif not line.startswith('[dl]'):
            dumps.append(cur); cur=None
if cur: dumps.append(cur)
last={}
for d in dumps: last[d['tid']]=d
print(f"{'tid':>4} {'pid':>4} {'park':>4} {'comm':15} {'uaddr':>10} {'val':>8} never  last-syscalls")
for tid in sorted(last):
    d=last[tid]
    hs=' '.join(f"{h[1]}({h[2]},{h[3]})" for h in d['h'][:4])
    print(f"{d['tid']:>4} {d['pid']:>4} {d['park']:>4} {d['comm']:15} {d['uaddr']:>10} {d['val']:>8} {d['never']:>5}  {hs}")
