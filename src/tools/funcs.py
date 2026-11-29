import sys,struct,bisect,pickle,os
sys.path.insert(0,'G:/Dev/DestructionDerbyMods/tools'); from pe import PE
p=PE('G:/Dev/DestructionDerbyMods/orig/DD.EXE'); d=p.d
n,va,sz,ro,rs=p.secs[0]; code=d[ro:ro+rs]; base=p.base+va
cache='G:/Dev/DestructionDerbyMods/tools/calls.pkl'
if os.path.exists(cache): callers=pickle.load(open(cache,'rb'))
else:
    callers={}
    for i in range(len(code)-5):
        if code[i]==0xe8:
            t=base+i+5+struct.unpack_from('<i',code,i+1)[0]
            if base<=t<base+rs: callers.setdefault(t,[]).append(base+i)
    pickle.dump(callers,open(cache,'wb'))
starts=sorted(callers)
def func_of(a):
    i=bisect.bisect_right(starts,a)-1
    return starts[i] if i>=0 else None
def next_func(a):
    i=bisect.bisect_right(starts,a)
    return starts[i] if i<len(starts) else a+0x400
if __name__=='__main__':
    cmd=sys.argv[1]
    if cmd=='of':
        for x in sys.argv[2:]:
            f=func_of(int(x,16)); print(x,'in',hex(f),'next',hex(next_func(f)),'callers',[hex(c) for c in callers.get(f,[])][:12])
    elif cmd=='callers':
        for x in sys.argv[2:]: print(x,[hex(c) for c in callers.get(int(x,16),[])])
