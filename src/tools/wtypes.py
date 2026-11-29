import struct,sys
d=open(sys.argv[1] if len(sys.argv)>1 else 'orig/AYAPI.DLL','rb').read()
S=0x12e00+6
def blocks(a,b):
    return d[S+a:S+b]
def parse(buf):
    recs=[];o=0
    while o<len(buf):
        n=buf[o]
        if n==0: break
        recs.append(buf[o:o+n]); o+=n
    return recs
def idx(b,o):
    if b[o]&0x80: return ((b[o]&0x7f)<<8)|b[o+1], o+2
    return b[o], o+1
recs=parse(blocks(0x24c0,0x64c8))+parse(blocks(0x64c8,0x7113))
T={}
for i,r in enumerate(recs,1): T[i]=r
names={}
def describe(i):
    r=T[i]; k=r[1]; b=r
    if k==0x10: return f"scalar cls={b[2]:#x} {b[3:].decode('latin1')}"
    if k&0xf0==0x10 and k!=0x12: return f"k{k:#x} {b[2:].hex()}"
    if k==0x12:
        sc,o=idx(b,2); t,o=idx(b,o); return f"NAME scope={sc} type={t:#x} {b[o:].decode('latin1')}"
    if k==0x60:
        nf,sz=struct.unpack_from('<HI',b,2); return f"STRUCT nfields={nf} size={sz:#x}"
    if k in (0x61,0x62,0x63):
        fmt={0x61:'B',0x62:'<H',0x63:'<I'}[k]; off=struct.unpack_from(fmt,b,2)[0]; o=2+struct.calcsize(fmt)
        t,o=idx(b,o); return f"  field +{off:#x} type={t:#x} {b[o:].decode('latin1')}"
    if k&0xf0==0x40:
        t,o=idx(b,2); return f"PTR k{k:#x} -> {t:#x}"
    if k&0xf0==0x30 or k&0xf0==0x20:
        return f"k{k:#x} {b[2:].hex()}"
    return f"k{k:#x} {b[2:].hex()}"
if __name__=='__main__':
    for i in range(1,len(recs)+1): print(f"{i:#06x} {describe(i)}")
