import gzip,re,sys
names={}
for line in open('proj/src/syscall_names.h'):
    m=re.match(r'\s*\[(\d+)\] = "([^"]+)"',line)
    if m: names[int(m.group(1))]=m.group(2)
path=sys.argv[1]; target=sys.argv[2] if len(sys.argv)>2 else 'last'  # dump index or 'last'
dumps=[]; cur=None
with gzip.open(path,'rt',errors='replace') as f:
    for line in f:
        if line.startswith('[dl] tid='):
            if cur: dumps.append(cur)
            cur={'hdr':line.rstrip(),'h':[],'sw':[],'bp':[]}
        elif cur is not None:
            if line.startswith('[dl]   h['):
                m=re.search(r'h\[(\d+)\] nr=(\d+) a1=([0-9a-f]+) ret=(-?\d+) rip=([0-9a-f]+)',line)
                if m: cur['h'].append((int(m.group(1)),int(m.group(2)),m.group(3),m.group(4),m.group(5)))
            elif line.startswith('[dl]   sw['):
                m=re.search(r'sw\[(\d+)\]=([0-9a-f]+) fm=(\d+)\+([0-9a-f]+)',line)
                if m: cur['sw'].append((int(m.group(1)),m.group(2),m.group(3),m.group(4)))
            elif line.startswith('[dl]   bp['):
                m=re.search(r'bp\[(\d+)\] ret=([0-9a-f]+) fm=(\d+)\+([0-9a-f]+)',line)
                if m: cur['bp'].append((int(m.group(1)),m.group(2),m.group(3),m.group(4)))
            elif not line.startswith('[dl]'):
                dumps.append(cur); cur=None
if cur: dumps.append(cur)
d=dumps[int(target)] if target!='last' else dumps[-1]
print(d['hdr'])
for (i,nr,a1,ret,rip) in d['h'][:12]:
    print(f"  h[{i}] {names.get(nr,nr):20s} a1={a1} ret={ret} rip={rip}")
print(" sw:",d['sw'][:18])
print(" bp:",d['bp'][:8])
print("dumps:",len(dumps))
