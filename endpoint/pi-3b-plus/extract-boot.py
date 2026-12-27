from pathlib import Path
import struct,sys
b=Path(sys.argv[1]).read_bytes()
out=Path(sys.argv[2]);out.mkdir(exist_ok=True,parents=True)
u16=lambda p:struct.unpack_from('<H',b,p)[0]
u32=lambda p:struct.unpack_from('<I',b,p)[0]
assert u16(510)==0xaa55
p=u32(454)*512
s=u16(p+11);spc=b[p+13];r=u16(p+14);nf=b[p+16];fs=u32(p+36)
fat=p+r*s;data=p+(r+nf*fs)*s
def chain(c):
    visited=set()
    while 2<=c<0x0ffffff8:
        assert c not in visited
        visited.add(c)
        o=data+(c-2)*s*spc
        yield b[o:o+s*spc]
        c=u32(fat+4*c)&0x0fffffff
lfn={}
for block in chain(u32(p+44)):
    for i in range(0,len(block),32):
        e=block[i:i+32]
        if e[0]==0:break
        if e[0]==0xe5:lfn={};continue
        if e[11]==0xf:
            lfn[e[0]&0x1f]=e[1:11]+e[14:26]+e[28:32];continue
        if e[11]&0x18:lfn={};continue
        if lfn:
            name=b''.join(lfn[k] for k in sorted(lfn)).decode('utf-16le').split('\0')[0].rstrip('\uffff')
        else:
            name=(e[:8].decode().rstrip()+'.'+e[8:11].decode().rstrip()).lower()
        lfn={}
        c=(struct.unpack_from('<H',e,20)[0]<<16)|struct.unpack_from('<H',e,26)[0]
        size=struct.unpack_from('<I',e,28)[0]
        payload=b''.join(chain(c))[:size]
        assert len(payload)==size
        (out/name).write_bytes(payload)
        print(name,size)
