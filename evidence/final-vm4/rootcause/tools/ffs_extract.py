import struct,sys,os,hashlib
img=sys.argv[1]; outdir=sys.argv[2] if len(sys.argv)>2 else None
f=open(img,'rb')
hdr=f.read(512)
magic,ver,esize,count,flags,idx_off,data_off,img_size=struct.unpack('<8sIIIIQQQ',hdr[:48])
assert magic==b'FFFSIMG1',magic
print("entries",count,"data_off",data_off,"img_size",img_size)
f.seek(idx_off)
for i in range(count):
    f.seek(idx_off+i*512)
    e=f.read(512)
    path=e[:384].split(b'\0')[0].decode()
    off,size,mode,typ,res0=struct.unpack('<QQIII',e[384:384+28])
    sha=e[0x19c:0x19c+32]
    print(f"{i:3d} {path:70s} off={off} size={size} mode={mode:o} type={typ}")
    if outdir and path and typ==1:
        dst=os.path.join(outdir,path.lstrip('/'))
        os.makedirs(os.path.dirname(dst),exist_ok=True)
        f.seek(off); data=f.read(size)
        open(dst,'wb').write(data)
        os.chmod(dst,mode)
