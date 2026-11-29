/* ------------------------------------------------------------------ car level-of-detail
 * 0x41e4d4 (per-car draw): while (depth >= model->max_depth) model = model->next;
 * depth = [ebp-0x14] (camera-space z), model chain in esi (+0x18 max depth, +0x1c next).
 * We replace the walk with lod_select(), which can extend or bypass the switch distances. */

__asm__(
    ".globl _lod_stub\n"
    "_lod_stub:\n"
    "    pushl -0x14(%ebp)\n"
    "    pushl %esi\n"
    "    call _lod_select\n"
    "    addl $8, %esp\n"
    "    movl %eax, %esi\n"
    "    pushl $0x41e4e1\n"
    "    ret\n");
void lod_stub(void);

#define LOD_MAXCH 16
static BYTE *g_lod_seen[64];
static int g_lod_nseen;

static void lod_log_chain(BYTE *m)
{
    int i, k;
    char buf[400];
    int len;
    for (i = 0; i < g_lod_nseen; i++) if (g_lod_seen[i] == m) return;
    if (g_lod_nseen < 64) g_lod_seen[g_lod_nseen++] = m;
    len = snprintf(buf, sizeof buf, "lod chain %p:", (void *)m);
    for (k = 0; m && k < LOD_MAXCH && !IsBadReadPtr(m, 0x20); k++) {
        len += snprintf(buf + len, sizeof buf - len, " [max %ld w22 %u n0 %ld]", *(long *)(m + 0x18),
                        *(WORD *)(m + 0x22), *(long *)m);
        m = *(BYTE **)(m + 0x1c);
        if (len > 360) break;
    }
    LOG("%s\n", buf);
}

BYTE * __cdecl lod_select(BYTE *m, long depth);
BYTE * __cdecl lod_select(BYTE *m, long depth)
{
    BYTE *first = m;
    int k;
    if (cfg_log >= 2) lod_log_chain(first);
    if (g_lod_pct == 0) {
        /* always the full-detail model: the last valid entry in the chain */
        for (k = 0; k < 16; k++) {
            BYTE *nx = *(BYTE **)(m + 0x1c);
            if (!nx || nx == first || IsBadReadPtr(nx, 0x24)) break;
            m = nx;
        }
        return m;
    }
    /* original walk */
    for (k = 0; k < 16 && m && depth >= *(long *)(m + 0x18); k++) m = *(BYTE **)(m + 0x1c);
    return m ? m : first;
}

static void lod_install(void)
{
    BYTE jmp[13];
    LONG rel;
    if (g_lod_pct == 100) return;
    rel = (LONG)((DWORD)lod_stub - (0x41e4d4 + 5));
    jmp[0] = 0xe9; memcpy(jmp + 1, &rel, 4);
    memset(jmp + 5, 0x90, 8);
    patch_bytes(0x41e4d4, "\x8b\x45\xec\x3b\x46\x18\x7d\x05\x8b\x76\x1c\xeb\xf3", (const char *)jmp, 13);
    LOG("car detail distance %d%%\n", g_lod_pct);
}
