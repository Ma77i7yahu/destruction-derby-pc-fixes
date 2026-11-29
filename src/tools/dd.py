import sys; sys.path.insert(0,'G:/Dev/DestructionDerbyMods/tools'); from pe import PE
p=PE('G:/Dev/DestructionDerbyMods/orig/DD.EXE')
names=dict(p.imp)
def strat(a):
    try:
        o=p.off(a); s=p.d[o:o+80].split(b'\0')[0]
        if len(s)>=3 and all(32<=c<127 or c in(9,10,13) for c in s): return s.decode()
    except Exception: pass
import re
def show(a,b):
    for l in p.dis(a,end=b,names=names):
        m=re.findall(r'0x4[7-8][0-9a-f]{4}\b',l)
        for x in m:
            s=strat(int(x,16))
            if s: l+=f'   "{s[:60]}"'
        print(l)
if __name__=='__main__':
    show(int(sys.argv[1],16),int(sys.argv[2],16))
