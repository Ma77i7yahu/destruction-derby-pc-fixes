import sys; sys.path.insert(0,'G:/Dev/DestructionDerbyMods/tools'); from pe import PE
p=PE('G:/Dev/DestructionDerbyMods/orig/DD.EXE')
BS=chr(92)
for a in (0x41e4a4,0x41e4ad,0x41e4b6,0x41e4be,0x41df2c,0x41df34,0x41df3d,0x41df45):
    b=p.d[p.off(a):p.off(a)+6]
    print('    { 0x%x, "%s" },' % (a, ''.join(BS+'x%02x'%c for c in b)))
