#!/usr/bin/env python3
"""Read/write Firefox 'optimized' omni.ja (CD at front, local headers kept).
repack <in.ja> <out.ja>: rewrite as a standard zip.
extract <in.ja> <entry> <outfile>: dump one entry.
"""
import struct,sys,zlib,zipfile

def entries(data):
    off=4
    while data[off:off+4]==b'PK\x01\x02':
        (vmade,vneed,flags,method,mt,md,crc,csize,usize,nlen,elen,clen,disk,iattr,eattr,loff)=struct.unpack('<HHHHHHIIIHHHHHII',data[off+4:off+4+42])
        name=data[off+46:off+46+nlen].decode()
        yield name,method,csize,usize,crc,loff
        off+=46+nlen+elen+clen

def payload(data,method,csize,loff):
    nlen,elen=struct.unpack('<HH',data[loff+26:loff+30])
    raw=data[loff+30+nlen+elen:loff+30+nlen+elen+csize]
    if method==0: return raw
    return zlib.decompress(raw,-15)

def main():
    cmd=sys.argv[1]
    data=open(sys.argv[2],'rb').read()
    if cmd=='repack':
        out=zipfile.ZipFile(sys.argv[3],'w',zipfile.ZIP_DEFLATED)
        for name,method,csize,usize,crc,loff in entries(data):
            out.writestr(name,payload(data,method,csize,loff))
        out.close()
    elif cmd=='extract':
        want=sys.argv[3]
        for name,method,csize,usize,crc,loff in entries(data):
            if name==want:
                open(sys.argv[4],'wb').write(payload(data,method,csize,loff)); return
        raise SystemExit('not found')
    elif cmd=='list':
        for name,method,csize,usize,crc,loff in entries(data):
            print(name,method,csize,usize)
main()
