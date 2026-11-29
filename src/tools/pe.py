import struct, capstone
class PE:
    def __init__(s, path):
        d = s.d = open(path,'rb').read()
        e = struct.unpack_from('<I', d, 0x3c)[0]
        nsec = struct.unpack_from('<H', d, e+6)[0]; opt = struct.unpack_from('<H', d, e+20)[0]
        s.base = struct.unpack_from('<I', d, e+24+28)[0]
        s.secs = []
        o = e+24+opt
        for i in range(nsec):
            name = d[o:o+8].rstrip(b'\0').decode(); vs, va, rs, ro = struct.unpack_from('<IIII', d, o+8)
            s.secs.append((name, va, max(vs,rs), ro, rs if ro else 0)); o += 40
        dd = e+24+96
        s.exp = {}
        erva = struct.unpack_from('<I', d, dd)[0]
        if erva:
            eo = s.off(s.base+erva)
            nf, nn, af, an, ao = struct.unpack_from('<IIIII', d, eo+20)
            ob = struct.unpack_from('<I', d, eo+16)[0]
            fa = [struct.unpack_from('<I', d, s.off(s.base+af)+4*i)[0] for i in range(nf)]
            for i in range(nn):
                np_ = struct.unpack_from('<I', d, s.off(s.base+an)+4*i)[0]
                ordi = struct.unpack_from('<H', d, s.off(s.base+ao)+2*i)[0]
                nm = d[s.off(s.base+np_):].split(b'\0')[0].decode()
                s.exp[nm] = s.base+fa[ordi]
        # imports
        s.imp = {}
        irva = struct.unpack_from('<I', d, dd+8)[0]
        if irva:
            io = s.off(s.base+irva)
            while True:
                olt, ts, fc, nm, ft = struct.unpack_from('<IIIII', d, io)
                if nm == 0: break
                dll = d[s.off(s.base+nm):].split(b'\0')[0].decode()
                t = olt or ft; k = 0
                while True:
                    v = struct.unpack_from('<I', d, s.off(s.base+t)+4*k)[0]
                    if v == 0: break
                    fn = ('#%d'%(v&0xffff)) if v & 0x80000000 else d[s.off(s.base+v)+2:].split(b'\0')[0].decode()
                    s.imp[s.base+ft+4*k] = dll+'!'+fn; k += 1
                io += 20
    def off(s, va):
        r = va - s.base
        for n, v, sz, ro, rs in s.secs:
            if v <= r < v+sz: return r - v + ro
        raise ValueError(hex(va))
    def u32(s, va): return struct.unpack_from('<I', s.d, s.off(va))[0]
    def dis(s, a, n=None, end=None, stop_ret=True, names={}):
        md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32); md.skipdata=True
        o = s.off(a); buf = s.d[o:o+(end-a if end else 0x2000)]
        out=[]; c=0
        for ins in md.disasm(buf, a):
            t = f"{ins.address:08x}  {ins.mnemonic} {ins.op_str}"
            for k,v in names.items():
                if f"{k:#x}" in ins.op_str: t += f"   ; {v}"
            out.append(t); c+=1
            if n and c>=n: break
            if stop_ret and ins.mnemonic.startswith('ret') and not end: break
        return out
