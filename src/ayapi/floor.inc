/* ------------------------------------------------------------------ GPU road / ground ("software floor")
 *
 * The race ground is painted by the CPU (0x450e19) into buffer 2 at 320 columns x 200 rows with
 * nearest sampling, then blitted to the screen from the horizon down (0x44de5a).  Each scanline is
 * drawn by 0x454bbb (1 screen row) or 0x45806f (2 rows) with args
 *     (a0, b0, da, db, dst, 319)      a/b = world position of column 0, da/db = step per column
 * World -> texel: texel = pos >> 16 (128 texels per 2^23 map cell), map = 32x32 dwords at 0x760a2c,
 * block pointer = *(BYTE**)(0x47e1f4 + map[cell]), texel byte = block[v * 256 + u],
 * colour = low word of dword LUT at 0x6d022c (RGB555).
 * We record every scanline, build a 4096x4096 atlas of the whole map, and draw the ground as
 * perspective-correct GPU strips (bilinear/anisotropic, mipmapped) instead of the software image. */

#define FL_MAXROWS 400
typedef struct { int y, h; long a0, b0, da, db; } FLROW;
static FLROW g_flrows[FL_MAXROWS];
static int g_nflrows;
static IDirect3DTexture9 *g_floor_tex;
static DWORD g_floor_sig;          /* signature of map + LUT + block pointers the atlas was built from */

typedef void (__cdecl *PFLROW)(long, long, long, long, BYTE *, int);

static void floor_record(long a0, long b0, long da, long db, BYTE *dst, int h)
{
    WORD *base = g_buf_pix[2];
    int y;
    if (!base || g_nflrows >= FL_MAXROWS) return;
    y = (int)((dst - (BYTE *)base) / (g_gw * 2));
    if (y < 0 || y >= g_gh) return;
    g_flrows[g_nflrows].y = y;
    g_flrows[g_nflrows].h = h;
    g_flrows[g_nflrows].a0 = a0; g_flrows[g_nflrows].b0 = b0;
    g_flrows[g_nflrows].da = da; g_flrows[g_nflrows].db = db;
    g_nflrows++;
}

static void __cdecl floor_row1(long a0, long b0, long da, long db, BYTE *dst, int n)
{
    floor_record(a0, b0, da, db, dst, 1);
    ((PFLROW)0x454bbb)(a0, b0, da, db, dst, n);
}

static void __cdecl floor_row2(long a0, long b0, long da, long db, BYTE *dst, int n)
{
    floor_record(a0, b0, da, db, dst, 2);
    ((PFLROW)0x45806f)(a0, b0, da, db, dst, n);
}

static DWORD floor_signature(void)
{
    const DWORD *map = (const DWORD *)0x760a2c, *lut = (const DWORD *)0x6d022c;
    DWORD h = 2166136261u;
    int i;
    for (i = 0; i < 1024; i++) h = (h ^ map[i]) * 16777619u;
    for (i = 0; i < 256; i++) h = (h ^ lut[i]) * 16777619u;
    for (i = 0; i < 1024; i++) {
        DWORD v = map[i];
        if (v < 0x10000) h = (h ^ *(DWORD *)(0x47e1f4 + v)) * 16777619u;
    }
    return h;
}

static int floor_build_atlas(void)
{
    const DWORD *map = (const DWORD *)0x760a2c, *lut = (const DWORD *)0x6d022c;
    DWORD pal[256];
    D3DLOCKED_RECT lr;
    int cx, cz, x, y, i;
    if (!g_floor_tex) {
        if (FAILED(IDirect3DDevice9Ex_CreateTexture(g_dev, 4096, 4096, 0, D3DUSAGE_AUTOGENMIPMAP | D3DUSAGE_DYNAMIC,
                        D3DFMT_X8R8G8B8, D3DPOOL_DEFAULT, &g_floor_tex, NULL))) {
            LOG("floor: atlas texture create failed\n");
            cfg_gpufloor = 0;
            return 0;
        }
    }
    for (i = 0; i < 256; i++) pal[i] = conv_pixel((WORD)(lut[i] & 0xffff) | 0x8000, 0);
    if (FAILED(IDirect3DTexture9_LockRect(g_floor_tex, 0, &lr, NULL, D3DLOCK_DISCARD))) return 0;
    for (cz = 0; cz < 32; cz++)
        for (cx = 0; cx < 32; cx++) {
            DWORD v = map[cz * 32 + cx];
            const BYTE *blk = NULL;
            if (v < 0x10000) blk = *(const BYTE **)(0x47e1f4 + v);
            for (y = 0; y < 128; y++) {
                DWORD *o = (DWORD *)((BYTE *)lr.pBits + (cz * 128 + y) * lr.Pitch) + cx * 128;
                if (!blk || IsBadReadPtr(blk + y * 256, 128)) { for (x = 0; x < 128; x++) o[x] = 0; continue; }
                for (x = 0; x < 128; x++) o[x] = pal[blk[y * 256 + x]];
            }
        }
    IDirect3DTexture9_UnlockRect(g_floor_tex, 0);
    IDirect3DTexture9_GenerateMipSubLevels(g_floor_tex);
    LOG("floor: atlas rebuilt\n");
    return 1;
}

static int floor_cmp(const void *a, const void *b) { return ((const FLROW *)a)->y - ((const FLROW *)b)->y; }

static void floor_vertex(DV *o, float sx, float sy, double a, double b, double rhw)
{
    o->x = sx * g_sx - 0.5f;
    o->y = sy * g_sy - 0.5f;
    o->z = 0.5f;
    o->rhw = (float)rhw;
    o->c = 0xffffffff;
    o->u = (float)((a / 65536.0 + 2048.0) / 4096.0);
    o->v = (float)((b / 65536.0 + 2048.0) / 4096.0);
}

/* returns 1 if the ground was drawn on the GPU (caller then skips the software image) */
static int floor_draw(void)
{
    static DV v[FL_MAXROWS * 6 + 6];
    int i, n = 0, cols = 320;
    DWORD sig;
    if (!cfg_gpufloor || g_nflrows < 2) { g_nflrows = 0; return 0; }
    sig = floor_signature();
    if (!g_floor_tex || sig != g_floor_sig) {
        if (!floor_build_atlas()) { g_nflrows = 0; return 0; }
        g_floor_sig = sig;
    }
    qsort(g_flrows, g_nflrows, sizeof g_flrows[0], floor_cmp);
    for (i = 0; i < g_nflrows; i++) {
        const FLROW *r = &g_flrows[i];
        double y0 = r->y, y1;
        double s0 = sqrt((double)r->da * r->da + (double)r->db * r->db), s1;
        double a0 = r->a0, b0 = r->b0, a1, b1, da1, db1;
        if (s0 < 1) s0 = 1;
        if (i + 1 < g_nflrows) {
            const FLROW *q = &g_flrows[i + 1];
            y1 = q->y; a1 = q->a0; b1 = q->b0; da1 = q->da; db1 = q->db;
        } else {   /* last row: extend by its own height with the same data */
            y1 = r->y + r->h; a1 = a0; b1 = b0; da1 = r->da; db1 = r->db;
        }
        s1 = sqrt(da1 * da1 + db1 * db1);
        if (s1 < 1) s1 = 1;
        if (y1 <= y0) continue;
        {
            DV q0, q1, q2, q3;
            /* software columns 0..320 span the 4:3 view; with the widescreen projection the
               screen edges are at columns cl..cr (the floor plane simply continues) */
            double cx = g_gw * 0.5, k = cfg_wide ? g_wide_k : 1.0;
            double cl = (cx + (0 - cx) / k) * cols / g_gw, cr = (cx + (g_gw - cx) / k) * cols / g_gw;
            (void)cols;
            floor_vertex(&q0, 0, (float)y0, a0 + (double)r->da * cl, b0 + (double)r->db * cl, 1.0e4 / s0);
            floor_vertex(&q1, (float)g_gw, (float)y0, a0 + (double)r->da * cr, b0 + (double)r->db * cr, 1.0e4 / s0);
            floor_vertex(&q2, (float)g_gw, (float)y1, a1 + da1 * cr, b1 + db1 * cr, 1.0e4 / s1);
            floor_vertex(&q3, 0, (float)y1, a1 + da1 * cl, b1 + db1 * cl, 1.0e4 / s1);
            v[n++] = q0; v[n++] = q1; v[n++] = q2;
            v[n++] = q0; v[n++] = q2; v[n++] = q3;
        }
    }
    g_nflrows = 0;
    if (!n) return 0;
    g_wide_frame = 1;
    flush();
    IDirect3DDevice9Ex_SetTexture(g_dev, 0, (IDirect3DBaseTexture9 *)g_floor_tex);
    IDirect3DDevice9Ex_SetTextureStageState(g_dev, 0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    IDirect3DDevice9Ex_SetTextureStageState(g_dev, 0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    IDirect3DDevice9Ex_SetTextureStageState(g_dev, 0, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
    IDirect3DDevice9Ex_SetRenderState(g_dev, D3DRS_ALPHABLENDENABLE, FALSE);
    IDirect3DDevice9Ex_SetRenderState(g_dev, D3DRS_ALPHATESTENABLE, FALSE);
    IDirect3DDevice9Ex_SetSamplerState(g_dev, 0, D3DSAMP_MINFILTER, D3DTEXF_ANISOTROPIC);
    IDirect3DDevice9Ex_SetSamplerState(g_dev, 0, D3DSAMP_MAGFILTER, cfg_filter ? D3DTEXF_LINEAR : D3DTEXF_POINT);
    IDirect3DDevice9Ex_SetSamplerState(g_dev, 0, D3DSAMP_MIPFILTER, D3DTEXF_LINEAR);
    IDirect3DDevice9Ex_SetSamplerState(g_dev, 0, D3DSAMP_MAXANISOTROPY, 16);
    begin_scene();
    IDirect3DDevice9Ex_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLELIST, n / 3, v, sizeof(DV));
    /* restore the normal sampler setup */
    IDirect3DDevice9Ex_SetSamplerState(g_dev, 0, D3DSAMP_MINFILTER, cfg_filter ? (cfg_mips ? D3DTEXF_ANISOTROPIC : D3DTEXF_LINEAR) : D3DTEXF_POINT);
    IDirect3DDevice9Ex_SetSamplerState(g_dev, 0, D3DSAMP_MAXANISOTROPY, 8);
    IDirect3DDevice9Ex_SetSamplerState(g_dev, 0, D3DSAMP_MAGFILTER, cfg_filter ? D3DTEXF_LINEAR : D3DTEXF_POINT);
    IDirect3DDevice9Ex_SetSamplerState(g_dev, 0, D3DSAMP_MIPFILTER, D3DTEXF_LINEAR);
    invalidate_state();
    return 1;
}

static void floor_install(void)
{
    if (!cfg_gpufloor) return;
    patch_call(0x4514d1, 0x454bbb, floor_row1);
    patch_call(0x4514ee, 0x45806f, floor_row2);
}
