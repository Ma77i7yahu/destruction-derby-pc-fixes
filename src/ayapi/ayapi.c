/*
 * AYAPI.DLL replacement for Destruction Derby (Diamond Stealth 3D 2000 OEM, Win95 S3D build).
 *
 * The original AYAPI.DLL (S3, 1996) renders PlayStation-style primitive lists through the
 * S3D toolkit (s3dtkw.dll) on an S3 ViRGE.  This replacement draws the same primitives with
 * Direct3D 9 at any resolution, and also makes the game run on a modern PC:
 *   - answers the "Diamond Stealth 3D 2000 present?" display-driver escape
 *   - supplies the Game/Data Directory registry values (no installer / admin rights needed)
 *   - emulates the CD-audio MCI device (track-length check + optional music files)
 *
 * Calling convention of every AY* export: cdecl, args on stack, int return (0 = OK).
 */
#define WIN32_LEAN_AND_MEAN
#define CINTERFACE
#define COBJMACROS
#include <windows.h>
#include <mmsystem.h>
#include <d3d9.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <zlib.h>

#define EXPORT __declspec(dllexport)

/* ------------------------------------------------------------------ config + log */
static char g_dir[MAX_PATH];          /* game folder (no trailing slash) */
static char g_ini[MAX_PATH];
static FILE *g_log;
static int cfg_log, cfg_vsync, cfg_filter, cfg_stretch, cfg_ss, cfg_fps, cfg_windowed;
static int cfg_win_w, cfg_win_h, cfg_dump, cfg_lit2x, cfg_music;
static int cfg_interp;
static int cfg_mips;
static int cfg_hd;
static int g_lod_pct;
static int cfg_gpufloor = 1;
static int cfg_wide, g_wide_frame;
static int g_maxcoord;
static unsigned g_draws_since_present;
static int g_loading_hud;
static float g_wide_k = 1.0f;   /* horizontal squeeze: projection width / game width */
static void wide_install(void);
static int g_interp, g_race_frames, g_present_pending;

static void logf_(const char *fmt, ...)
{
    va_list ap;
    if (!g_log) return;
    va_start(ap, fmt);
    vfprintf(g_log, fmt, ap);
    va_end(ap);
    fflush(g_log);
}
#define LOG(...) do { if (cfg_log) logf_(__VA_ARGS__); } while (0)

static int ini_int(const char *sec, const char *key, int def)
{
    return GetPrivateProfileIntA(sec, key, def, g_ini);
}

static void load_config(void)
{
    char *p;
    GetModuleFileNameA(NULL, g_dir, MAX_PATH);
    p = strrchr(g_dir, '\\');
    if (p) *p = 0;
    snprintf(g_ini, sizeof g_ini, "%s\\ayapi.ini", g_dir);
    cfg_windowed = ini_int("Display", "Windowed", 0);
    cfg_win_w    = ini_int("Display", "WindowWidth", 1280);
    cfg_win_h    = ini_int("Display", "WindowHeight", 960);
    cfg_stretch  = ini_int("Display", "Stretch", 0);
    cfg_vsync    = ini_int("Display", "VSync", 1);
    cfg_ss       = ini_int("Display", "Supersample", 1);
    cfg_filter   = ini_int("Display", "TextureFilter", 1);
    cfg_fps      = ini_int("Display", "FrameRateLimit", 60);
    cfg_lit2x    = ini_int("Display", "Lit2x", 0);
    cfg_interp   = ini_int("Display", "Interpolate", 0);
    g_lod_pct    = ini_int("Display", "CarDetailDistance", 0);
    cfg_gpufloor = ini_int("Display", "GpuRoad", 1);
    cfg_wide     = ini_int("Display", "Widescreen", 1);
    g_maxcoord   = ini_int("Display", "MaxPolyCoord", 12000);
    cfg_music    = ini_int("Audio", "Music", 1);
    cfg_log      = ini_int("Debug", "Log", 0);
    cfg_mips     = ini_int("Display", "Mipmaps", 1);
    cfg_hd       = ini_int("Display", "HdMenus", 1);
    cfg_dump     = ini_int("Debug", "DumpTextures", 0);
    if (cfg_ss < 1) cfg_ss = 1;
    if (cfg_ss > 4) cfg_ss = 4;
    if (cfg_log) {
        char lp[MAX_PATH];
        snprintf(lp, sizeof lp, "%s\\ayapi.log", g_dir);
        g_log = fopen(lp, "w");
    }
}

/* ------------------------------------------------------------------ AY types */
typedef struct { float x, y, z, w; } AYVERT3;
typedef struct { BYTE b, g, r, a; } AYCOL;
typedef struct { float u, v; } AYTCOORD;
typedef struct { int x, y, w, h; } AYRECT;
typedef struct { int width, height, colour_depth, buffers; } AYDRAWMODE;
typedef struct { DWORD numvert, type; void *next; } AYHEAD;

/* texture handle: first 7 dwords mirror the original AYTEXTUREHANDLE */
typedef struct {
    int w, h, depth, flags;
    void *res1, *res2, *res3;
    /* ours */
    BYTE *pix;               /* w*h*depth bytes, game format */
    IDirect3DTexture9 *tex;
    int dirty;
    int id;
} TEXH;

/* prim flag bits (AYPRIMFLAGS) */
#define PF_ALPHA(f)   (((f) >> 6) & 3)
#define PF_PERSP(f)   (((f) >> 15) & 1)
#define PF_LIT(f)     (((f) >> 16) & 1)

/* ------------------------------------------------------------------ D3D state */
static HWND g_hwnd;
static IDirect3D9Ex *g_d3d;
static IDirect3DDevice9Ex *g_dev;
static D3DPRESENT_PARAMETERS g_pp;
static int g_scr_w, g_scr_h;            /* back buffer */
static int g_gw = 512, g_gh = 384;      /* game resolution */
static int g_rw, g_rh;                  /* render target size */
static float g_sx, g_sy;                /* game -> RT scale */
static IDirect3DTexture9 *g_rt[2];      /* 0 = front (shown), 1 = back (drawn) */
static IDirect3DSurface9 *g_rts[2];
static int g_cur_rt = -1;
static int g_display_mask = 1;
static int g_global_filter = 1, g_global_dimming = 0;
static int g_in_scene;

/* offscreen buffers (index >= 2): game-res RGB555 images */
#define MAXBUF 16
static WORD *g_buf_pix[MAXBUF];
static IDirect3DTexture9 *g_buf_tex[MAXBUF];
static int g_buf_dirty[MAXBUF];

static TEXH *g_cur_tex;                 /* S3-style sticky current texture */
static int g_tex_count;

/* stats */
static unsigned g_type_hist[40];
static unsigned g_frame;

/* ------------------------------------------------------------------ batching */
typedef struct { float x, y, z, rhw; DWORD c; float u, v; } DV;
#define DV_FVF (D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1)
#define MAXV 30000
static DV g_vb[MAXV];
static int g_nv;
static struct { TEXH *tex; int mode; } g_bstate = { (TEXH *)-1, -1 };

static void flush(void);

static void begin_scene(void)
{
    if (!g_in_scene && g_dev) {
        IDirect3DDevice9Ex_BeginScene(g_dev);
        g_in_scene = 1;
    }
}

static void set_rt(int n)
{
    if (g_cur_rt == n) return;
    flush();
    IDirect3DDevice9Ex_SetRenderTarget(g_dev, 0, g_rts[n]);
    g_cur_rt = n;
}

static void upload_tex(TEXH *t);

/* mode bits: 0-1 alpha mode, 2 lit, 3 textured */
static void apply_state(TEXH *tex, int mode)
{
    IDirect3DDevice9 *d = (IDirect3DDevice9 *)g_dev;
    int alpha = mode & 3, lit = (mode >> 2) & 1, textured = (mode >> 3) & 1;
    if (textured && tex) {
        upload_tex(tex);
        IDirect3DDevice9_SetTexture(d, 0, (IDirect3DBaseTexture9 *)tex->tex);
        IDirect3DDevice9_SetTextureStageState(d, 0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
        IDirect3DDevice9_SetTextureStageState(d, 0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
        IDirect3DDevice9_SetTextureStageState(d, 0, D3DTSS_COLOROP,
            lit ? (cfg_lit2x ? D3DTOP_MODULATE2X : D3DTOP_MODULATE) : D3DTOP_SELECTARG1);
        IDirect3DDevice9_SetTextureStageState(d, 0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
        IDirect3DDevice9_SetTextureStageState(d, 0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
        IDirect3DDevice9_SetTextureStageState(d, 0, D3DTSS_ALPHAOP,
            alpha == 2 ? D3DTOP_MODULATE : D3DTOP_SELECTARG1);
    } else {
        IDirect3DDevice9_SetTexture(d, 0, NULL);
        IDirect3DDevice9_SetTextureStageState(d, 0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
        IDirect3DDevice9_SetTextureStageState(d, 0, D3DTSS_COLOROP, D3DTOP_SELECTARG2);
        IDirect3DDevice9_SetTextureStageState(d, 0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
        IDirect3DDevice9_SetTextureStageState(d, 0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG2);
    }
    if (alpha) {
        IDirect3DDevice9_SetRenderState(d, D3DRS_ALPHABLENDENABLE, TRUE);
        IDirect3DDevice9_SetRenderState(d, D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
        IDirect3DDevice9_SetRenderState(d, D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
        IDirect3DDevice9_SetRenderState(d, D3DRS_ALPHATESTENABLE, TRUE);
        IDirect3DDevice9_SetRenderState(d, D3DRS_ALPHAREF, 8);
        IDirect3DDevice9_SetRenderState(d, D3DRS_ALPHAFUNC, D3DCMP_GREATEREQUAL);
    } else {
        IDirect3DDevice9_SetRenderState(d, D3DRS_ALPHABLENDENABLE, FALSE);
        IDirect3DDevice9_SetRenderState(d, D3DRS_ALPHATESTENABLE, FALSE);
    }
}

static void flush(void)
{
    if (!g_nv || !g_dev) { g_nv = 0; return; }
    begin_scene();
    IDirect3DDevice9Ex_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLELIST, g_nv / 3, g_vb, sizeof(DV));
    g_nv = 0;
}

static void want_state(TEXH *tex, int mode)
{
    if (!(mode & 8)) tex = NULL;
    if (g_bstate.tex == tex && g_bstate.mode == mode) return;
    flush();
    g_bstate.tex = tex;
    g_bstate.mode = mode;
    apply_state(tex, mode);
}

static void invalidate_state(void) { g_bstate.tex = (TEXH *)-1; g_bstate.mode = -1; }

/* ------------------------------------------------------------------ textures */
static DWORD conv_pixel(WORD p, int fmt4444)
{
    DWORD a, r, g, b;
    if (fmt4444) {
        a = (p >> 12) & 15; r = (p >> 8) & 15; g = (p >> 4) & 15; b = p & 15;
        return (a * 17) << 24 | (r * 17) << 16 | (g * 17) << 8 | (b * 17);
    }
    a = (p & 0x8000) ? 255 : 0;
    r = (p >> 10) & 31; g = (p >> 5) & 31; b = p & 31;
    r = (r << 3) | (r >> 2); g = (g << 3) | (g >> 2); b = (b << 3) | (b >> 2);
    return a << 24 | r << 16 | g << 8 | b;
}

static void dump_bmp(const char *name, int w, int h, const DWORD *px)
{
    char path[MAX_PATH];
    FILE *f;
    BITMAPFILEHEADER bf = {0};
    BITMAPINFOHEADER bi = {0};
    int y;
    CreateDirectoryA("dump", NULL);
    snprintf(path, sizeof path, "%s\\dump\\%s.bmp", g_dir, name);
    f = fopen(path, "wb");
    if (!f) return;
    bf.bfType = 0x4d42; bf.bfOffBits = sizeof bf + sizeof bi; bf.bfSize = bf.bfOffBits + w * h * 4;
    bi.biSize = sizeof bi; bi.biWidth = w; bi.biHeight = -h; bi.biPlanes = 1; bi.biBitCount = 32;
    fwrite(&bf, sizeof bf, 1, f); fwrite(&bi, sizeof bi, 1, f);
    for (y = 0; y < h; y++) fwrite(px + y * w, 4, w, f);
    fclose(f);
}

/* ---- sharper menu pictures: hdmenus.pak, found by the hash of the game's own picture */
#include "hdpack.h"
static FILE *g_hpf;
static HPENT *g_hpe;
static unsigned g_hpn;
static unsigned hash_pix(const void *d, int n) { const BYTE *b = d; unsigned h = 2166136261u; while (n--) h = (h ^ *b++) * 16777619u; return h; }

static void hd_open(void)
{
    char p[MAX_PATH]; DWORD hd[2];
    if (!cfg_hd) return;
    snprintf(p, sizeof p, "%s\\hdmenus.pak", g_dir);
    if (!(g_hpf = fopen(p, "rb"))) { LOG("no hdmenus.pak\n"); return; }
    if (fread(hd, 4, 2, g_hpf) == 2 && hd[0] == HP_MAGIC && hd[1] <= 4096 && (g_hpe = malloc(hd[1] * sizeof *g_hpe))
        && fread(g_hpe, sizeof *g_hpe, hd[1], g_hpf) == hd[1]) g_hpn = hd[1];
    LOG("hdmenus.pak: %u pictures\n", g_hpn);
}

/* src = the game's picture (16-bit, n bytes); returns 32-bit pixels or NULL */
static DWORD *hd_load(char kind, const void *src, int n, int *w, int *hh)
{
    unsigned i, h;
    if (!g_hpn) return NULL;
    h = hash_pix(src, n);
    for (i = 0; i < g_hpn; i++) {
        const HPENT *e = &g_hpe[i];
        uint64_t k[2]; uLongf raw; BYTE *z, *f, *o, *b; int x, y, W, ok;
        if (e->hash != h || e->kind != (DWORD)(BYTE)kind || e->ow * e->oh * 2 != n) continue;
        W = e->w * 4; raw = (uLongf)(W + 1) * e->h;
        z = malloc(e->len); f = malloc(raw); o = malloc((size_t)W * e->h); b = malloc(W);
        ok = z && f && o && b && !fseek(g_hpf, e->off, SEEK_SET) && fread(z, 1, e->len, g_hpf) == e->len;
        if (ok) {
            hp_key(src, n / 2, k); hp_scramble(z, e->len, k);
            ok = uncompress(f, &raw, z, e->len) == Z_OK && raw == (uLongf)(W + 1) * e->h;
        }
        if (ok) {
            for (y = 0; y < e->h; y++) {         /* undo the row filters (as in PNG) */
                const BYTE *q = f + (size_t)y * (W + 1); BYTE *d = o + (size_t)y * W, *u = d - W;
                for (x = 0; x < W; x++) {
                    int A = x > 3 ? d[x - 4] : 0, B = y ? u[x] : 0, C = x > 3 && y ? u[x - 4] : 0;
                    d[x] = q[x + 1] + (q[0] == 0 ? 0 : q[0] == 1 ? A : q[0] == 2 ? B : q[0] == 3 ? (A + B) / 2 : hp_paeth(A, B, C));
                }
            }
            for (y = 0; y < e->h; y++) {         /* add the difference to the game's own picture */
                BYTE *d = o + (size_t)y * W;
                hp_base_row(src, e->ow, e->oh, e->w, e->h, y, b);
                for (x = 0; x < W; x++) d[x] += b[x];
            }
            *w = e->w; *hh = e->h;
        } else LOG("hdmenus.pak: picture %08x unreadable\n", h);
        free(z); free(f); free(b);
        if (!ok) { free(o); o = NULL; }
        return (DWORD *)o;
    }
    return NULL;
}
static FILE *g_layout;                 /* development aid, see present_front */
static unsigned tex_hash(TEXH *t);

/* convert + bleed colour of opaque texels into transparent ones (clean bilinear edges) */
static void build_argb(const TEXH *t, DWORD *out)
{
    int w = t->w, h = t->h, x, y, i, pass;
    int fmt4444 = (t->flags & 0x10) != 0;
    if (t->depth == 2) {
        const WORD *s = (const WORD *)t->pix;
        for (i = 0; i < w * h; i++) out[i] = conv_pixel(s[i], fmt4444);
    } else if (t->depth == 4) {
        memcpy(out, t->pix, w * h * 4);
    } else if (t->depth == 3) {
        for (i = 0; i < w * h; i++)
            out[i] = 0xff000000 | t->pix[i * 3 + 2] << 16 | t->pix[i * 3 + 1] << 8 | t->pix[i * 3];
    } else {
        for (i = 0; i < w * h; i++) out[i] = 0xff000000 | t->pix[i] * 0x010101;
    }
    if (fmt4444) return;
    /* two dilation passes: transparent texels take the average colour of opaque neighbours */
    for (pass = 0; pass < 2; pass++) {
        for (y = 0; y < h; y++)
            for (x = 0; x < w; x++) {
                DWORD *p = &out[y * w + x];
                int n = 0, r = 0, g = 0, b = 0, dx, dy;
                if (*p >> 24) continue;
                if ((*p & 0x00ffffff) && pass == 0) { /* keep explicit colour of keyed texels */ }
                for (dy = -1; dy <= 1; dy++)
                    for (dx = -1; dx <= 1; dx++) {
                        int xx = x + dx, yy = y + dy;
                        DWORD q;
                        if ((!dx && !dy) || xx < 0 || yy < 0 || xx >= w || yy >= h) continue;
                        q = out[yy * w + xx];
                        if (!(q >> 24) && !(q & 0x01000000)) continue;
                        r += (q >> 16) & 255; g += (q >> 8) & 255; b += q & 255; n++;
                    }
                if (n) *p = 0x01000000 | (r / n) << 16 | (g / n) << 8 | (b / n);
            }
    }
    for (i = 0; i < w * h; i++) if ((out[i] >> 24) == 1) out[i] &= 0x00ffffff;
}

static unsigned tex_hash(TEXH *t) { return hash_pix(t->pix, t->w * t->h * t->depth); }
static void upload_tex(TEXH *t)
{
    if (t->dirty || !t->tex) {
        int w, h, yy; D3DLOCKED_RECT l; DWORD *px = t->depth == 2 ? hd_load('t', t->pix, t->w * t->h * 2, &w, &h) : NULL;
        if (!px && t->w == 64 && t->h == 64 && t->depth == 2) {   /* spinning button = top half + bottom half */
            int w2, h2; DWORD *a = hd_load('t', t->pix, 4096, &w, &h), *b = hd_load('t', t->pix + 4096, 4096, &w2, &h2);
            if (a && b && w == w2) { px = malloc(w * (h + h2) * 4); memcpy(px, a, w * h * 4); memcpy(px + w * h, b, w * h2 * 4); h += h2; }
            free(a); free(b);
        }
        if (t->tex) { IDirect3DTexture9_Release(t->tex); t->tex = NULL; }
        if (px) {
            if (SUCCEEDED(IDirect3DDevice9Ex_CreateTexture(g_dev, w, h, 0, D3DUSAGE_DYNAMIC | D3DUSAGE_AUTOGENMIPMAP, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &t->tex, NULL))
                && SUCCEEDED(IDirect3DTexture9_LockRect(t->tex, 0, &l, NULL, D3DLOCK_DISCARD))) {
                for (yy = 0; yy < h; yy++) memcpy((BYTE *)l.pBits + yy * l.Pitch, px + yy * w, w * 4);
                IDirect3DTexture9_UnlockRect(t->tex, 0); t->dirty = 0;
            }
            free(px); if (!t->dirty) return;
        }
    }
    D3DLOCKED_RECT lr;
    DWORD *tmp;
    int y;
    if (!t->dirty && t->tex) return;
    int levels = 1, lv;
    if (cfg_mips && t->res2 != (void *)2) while (levels < 4 && (t->w >> levels) >= 4 && (t->h >> levels) >= 4) levels++;
    if (!t->tex) {
        if (FAILED(IDirect3DDevice9Ex_CreateTexture(g_dev, t->w, t->h, levels, D3DUSAGE_DYNAMIC,
                    D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &t->tex, NULL))) {
            LOG("CreateTexture %dx%d failed\n", t->w, t->h);
            return;
        }
    }
    tmp = malloc(t->w * t->h * 4);
    build_argb(t, tmp);
    if (cfg_dump && !t->tex) {}
    if (SUCCEEDED(IDirect3DTexture9_LockRect(t->tex, 0, &lr, NULL, D3DLOCK_DISCARD))) {
        for (y = 0; y < t->h; y++) memcpy((BYTE *)lr.pBits + y * lr.Pitch, tmp + y * t->w, t->w * 4);
        IDirect3DTexture9_UnlockRect(t->tex, 0);
    }
    if (cfg_dump) {
        char nm[64];
        snprintf(nm, sizeof nm, "t%08x", tex_hash(t));
        dump_bmp(nm, t->w, t->h, tmp);
    }
    if ((int)IDirect3DTexture9_GetLevelCount(t->tex) < levels) levels = IDirect3DTexture9_GetLevelCount(t->tex);
    for (lv = 1; lv < levels; lv++) {        /* smaller copies for distant surfaces (no shimmer) */
        int pw = t->w >> (lv - 1), w = t->w >> lv, h = t->h >> lv, x, c;
        for (y = 0; y < h; y++) for (x = 0; x < w; x++) {
            DWORD q[4] = { tmp[2*y*pw + 2*x], tmp[2*y*pw + 2*x + 1], tmp[(2*y+1)*pw + 2*x], tmp[(2*y+1)*pw + 2*x + 1] }, o = 0;
            int a = (q[0] >> 24) + (q[1] >> 24) + (q[2] >> 24) + (q[3] >> 24), i;
            for (c = 0; c < 24; c += 8) {
                int s = 0;
                for (i = 0; i < 4; i++) s += (int)((q[i] >> c) & 255) * (a ? (int)(q[i] >> 24) : 1);
                o |= (DWORD)(s / (a ? a : 4)) << c;
            }
            tmp[y * w + x] = o | (DWORD)(a / 4) << 24;
        }
        if (SUCCEEDED(IDirect3DTexture9_LockRect(t->tex, lv, &lr, NULL, 0))) {
            for (y = 0; y < h; y++) memcpy((BYTE *)lr.pBits + y * lr.Pitch, tmp + y * w, w * 4);
            IDirect3DTexture9_UnlockRect(t->tex, lv);
        }
    }
    free(tmp);
    t->dirty = 0;
}

/* ------------------------------------------------------------------ geometry emit */
static float g_ox, g_oy;  /* half-pixel offset applied in RT space */

static void emit_tri(const DV *a, const DV *b, const DV *c)
{
    if (g_nv + 3 > MAXV) flush();
    g_vb[g_nv++] = *a; g_vb[g_nv++] = *b; g_vb[g_nv++] = *c;
}

static void mkv(DV *o, float x, float y, float w, const AYCOL *col, float u, float v,
                const TEXH *t, int persp)
{
    o->x = x * g_sx - 0.5f;
    o->y = y * g_sy - 0.5f;
    o->z = 0.5f;
    o->rhw = (persp && w > 0.0f) ? w : 1.0f;
    o->c = col ? (DWORD)col->a << 24 | (DWORD)col->r << 16 | (DWORD)col->g << 8 | col->b : 0xffffffff;
    if (g_global_dimming && col) {
        BYTE r = col->r > 200 ? 200 : col->r, g = col->g > 200 ? 200 : col->g, b = col->b > 200 ? 200 : col->b;
        o->c = (DWORD)col->a << 24 | (DWORD)r << 16 | (DWORD)g << 8 | b;
    }
    if (t) { o->u = u / (float)t->w; o->v = v / (float)t->h; }
    else { o->u = u; o->v = v; }
}

/* draw a convex polygon given in fan order */
static void emit_fan(DV *v, int n)
{
    int i;
    for (i = 1; i + 1 < n; i++) emit_tri(&v[0], &v[i], &v[i + 1]);
}

static int prim_mode(DWORD flags, int textured)
{
    int lit = PF_LIT(flags);
    if (g_global_dimming) lit = 1;
    return (PF_ALPHA(flags)) | (lit << 2) | (textured << 3);
}

#define MAXTEX 32768
static TEXH *g_live_tex[MAXTEX];
static int g_live_n;
static int tex_is_live(const TEXH *t)
{
    int i;
    for (i = 0; i < g_live_n; i++) if (g_live_tex[i] == t) return 1;
    return 0;
}
static DWORD g_cur_prim_type;
extern DWORD g_face_ebp;
static int pg_draw(DWORD type, const AYCOL *col, const AYTCOORD **tp, int n, DWORD flags);
static FILE *g_capture;
static void set_tex(TEXH *t)
{
    static int warned;
    if (!t) return;
    if (!tex_is_live(t)) {
        if (warned++ < 20) LOG("prim type %lu: unknown texture handle %p ignored\n", g_cur_prim_type, (void *)t);
        return;
    }
    g_cur_tex = t;
}

/* untextured polygon: verts + colours (one colour per vertex, or shared) */
/* behind-camera vertices are clamped by the game's projection and come out as huge coordinates
   (up to the 16-bit limit); such polygons are garbage - drop them (widescreen draws more of them) */
static int poly_garbage(const AYVERT3 **vp, int n)
{
    int i;
    if (!cfg_wide || g_maxcoord <= 0) return 0;
    for (i = 0; i < n; i++) {
        float x = vp[i]->x, y = vp[i]->y;
        if (x > g_maxcoord || x < -g_maxcoord || y > g_maxcoord || y < -g_maxcoord || x != x || y != y) return 1;
    }
    return 0;
}

static void poly_lit(const AYVERT3 **vp, const AYCOL **cp, int n, DWORD flags)
{
    DV v[16];
    int i;
    if (n > 16) n = 16;
    if (poly_garbage(vp, n)) return;
    want_state(NULL, prim_mode(flags, 0) | 4);
    for (i = 0; i < n; i++) mkv(&v[i], vp[i]->x, vp[i]->y, vp[i]->w, cp[i], 0, 0, NULL, 0);
    emit_fan(v, n);
}

typedef struct { DWORD type, flags; int w, h; unsigned n; } PSTAT;
static PSTAT g_pstat[256];
static int g_npstat;
static void prim_stat(const TEXH *t, DWORD flags)
{
    int i, w = t ? t->w : -1, h = t ? t->h : -1;
    for (i = 0; i < g_npstat; i++)
        if (g_pstat[i].type == g_cur_prim_type && g_pstat[i].flags == flags && g_pstat[i].w == w && g_pstat[i].h == h) { g_pstat[i].n++; return; }
    if (g_npstat < 256) { PSTAT p = { g_cur_prim_type, flags, w, h, 1 }; g_pstat[g_npstat++] = p; }
}
static void prim_stat_dump(void)
{
    int i;
    for (i = 0; i < g_npstat; i++)
        LOG("  type %lu flags %05lx tex %dx%d : %u\n", g_pstat[i].type, g_pstat[i].flags, g_pstat[i].w, g_pstat[i].h, g_pstat[i].n);
    g_npstat = 0;
}

static void poly_tex(const AYVERT3 **vp, const AYCOL **cp, const AYTCOORD **tp, int n, DWORD flags)
{
    DV v[16];
    int i, persp = PF_PERSP(flags);
    TEXH *t = g_cur_tex;
    if (poly_garbage(vp, n > 16 ? 16 : n)) return;
    if (cfg_log >= 3) {
        static unsigned big, total; static float mx;
        int j, b = 0;
        prim_stat(t, flags);
        for (j = 0; j < n; j++) {
            float ax = fabsf(vp[j]->x), ay = fabsf(vp[j]->y);
            if (ax > mx) mx = ax;
            if (ay > mx) mx = ay;
            if (ax > 2048 || ay > 2048 || vp[j]->x != vp[j]->x) b = 1;
        }
        big += b; total++;
        if ((total % 50000) == 0) LOG("coord check: %u of %u textured polys have |x|,|y| > 2048, max %.0f\n", big, total, mx);
    }
    if (!t) return;
    if (n > 16) n = 16;
    if (g_layout) { fprintf(g_layout, "P %08x %d %d %d", tex_hash(t), t->w, t->h, n); for (i = 0; i < n; i++) fprintf(g_layout, " %g,%g,%g,%g", vp[i]->x, vp[i]->y, (float)tp[i]->u, (float)tp[i]->v); fprintf(g_layout, " m%d c%d p%d W", prim_mode(flags, 1), cp[0]->r, persp); for (i = 0; i < n; i++) fprintf(g_layout, " %g,%g", vp[i]->z, vp[i]->w); fprintf(g_layout, "\n"); }
    want_state(t, prim_mode(flags, 1));
    for (i = 0; i < n; i++)
        mkv(&v[i], vp[i]->x, vp[i]->y, vp[i]->w, cp[i], tp[i]->u, tp[i]->v, t, persp);
    emit_fan(v, n);
}

static void line_draw(const AYVERT3 *a, const AYVERT3 *b, const AYCOL *ca, const AYCOL *cb, DWORD flags)
{
    /* thin quad, one game pixel wide */
    DV v[4];
    float dx = b->x - a->x, dy = b->y - a->y, len = sqrtf(dx * dx + dy * dy), nx, ny;
    if (len < 1e-4f) len = 1;
    nx = -dy / len * 0.5f; ny = dx / len * 0.5f;
    want_state(NULL, prim_mode(flags, 0) | 4);
    mkv(&v[0], a->x + nx, a->y + ny, 1, ca, 0, 0, NULL, 0);
    mkv(&v[1], b->x + nx, b->y + ny, 1, cb, 0, 0, NULL, 0);
    mkv(&v[2], b->x - nx, b->y - ny, 1, cb, 0, 0, NULL, 0);
    mkv(&v[3], a->x - nx, a->y - ny, 1, ca, 0, 0, NULL, 0);
    emit_fan(v, 4);
}

/* HUD sprites are queued and drawn last in the frame, so nearby scenery can't cover them */
typedef struct { TEXH *t; int mode; DV q[4]; } HUDQ;
static HUDQ g_hudq[1024];
static int g_nhudq;

static void hud_flush(void)
{
    int i;
    for (i = 0; i < g_nhudq; i++) {
        want_state(g_hudq[i].t, g_hudq[i].mode);
        emit_fan(g_hudq[i].q, 4);
    }
    g_nhudq = 0;
    flush();
}

static void rect_draw(float x, float y, float w, float h, const AYCOL *c, DWORD flags,
                      TEXH *t, float u, float v, float uw, float vh)
{
    DV q[4];
    AYCOL cc = *c;
    if (t && t->res2 == (void *)2 && cfg_wide && g_wide_frame) {
        /* HUD sprite in a widescreen frame: undo the horizontal stretch, keep it on its side */
        float k = g_wide_k, cx = x + w * 0.5f, W = (float)g_gw;
        if (cx < W / 3) x = x * k;
        else if (cx > W * 2 / 3) x = W - (W - x) * k;
        else x = W * 0.5f + (x - W * 0.5f) * k;
        w *= k;
    }
    if (g_layout && t) fprintf(g_layout, "R %08x %g %g %g %g %g %g %g %g %d %d %d c%d\n", tex_hash(t), x, y, w, h, u, v, uw, vh, t->w, t->h, prim_mode(flags, 1), c->r);
    if (t) {
        mkv(&q[0], x, y, 1, &cc, u, v, t, 0);
        mkv(&q[1], x + w, y, 1, &cc, u + uw, v, t, 0);
        mkv(&q[2], x + w, y + h, 1, &cc, u + uw, v + vh, t, 0);
        mkv(&q[3], x, y + h, 1, &cc, u, v + vh, t, 0);
        if (t->res2 == (void *)2 && cfg_wide && g_wide_frame && g_nhudq < 1024) {
            g_hudq[g_nhudq].t = t;
            g_hudq[g_nhudq].mode = prim_mode(flags, 1);
            memcpy(g_hudq[g_nhudq].q, q, sizeof q);
            g_nhudq++;
            return;
        }
        want_state(t, prim_mode(flags, 1));
    } else {
        want_state(NULL, prim_mode(flags, 0) | 4);
        mkv(&q[0], x, y, 1, &cc, 0, 0, NULL, 0);
        mkv(&q[1], x + w, y, 1, &cc, 0, 0, NULL, 0);
        mkv(&q[2], x + w, y + h, 1, &cc, 0, 0, NULL, 0);
        mkv(&q[3], x, y + h, 1, &cc, 0, 0, NULL, 0);
    }
    emit_fan(q, 4);
}

static void fill_rect(int x, int y, int w, int h, const AYCOL *c)
{
    D3DRECT r;
    flush();
    r.x1 = (LONG)floorf(x * g_sx + 0.5f); r.y1 = (LONG)floorf(y * g_sy + 0.5f);
    r.x2 = (LONG)floorf((x + w) * g_sx + 0.5f); r.y2 = (LONG)floorf((y + h) * g_sy + 0.5f);
    if (r.x1 < 0) r.x1 = 0;
    if (r.y1 < 0) r.y1 = 0;
    if (r.x2 > g_rw) r.x2 = g_rw;
    if (r.y2 > g_rh) r.y2 = g_rh;
    if (r.x2 <= r.x1 || r.y2 <= r.y1) return;
    begin_scene();
    IDirect3DDevice9Ex_Clear(g_dev, 1, &r, D3DCLEAR_TARGET,
                             D3DCOLOR_XRGB(c->r & 0xf8, c->g & 0xf8, c->b & 0xf8), 1.0f, 0);
}

/* ------------------------------------------------------------------ primitive decode */
#define AT(p, off, T) ((T *)((BYTE *)(p) + (off)))
#define FL(p, off) (*AT(p, off, DWORD))

static int g_unknown_logged[40];

static void draw_prim(void *p)
{
    g_draws_since_present++;
    DWORD type = ((AYHEAD *)p)->type;
    g_cur_prim_type = type;
    if (g_capture) {
        int q;
        fprintf(g_capture, "%lu", type);
        for (q = 0; q < 0x94 / 4; q++) fprintf(g_capture, " %08lx", ((DWORD *)p)[q]);
        fprintf(g_capture, "\n");
    }
    const AYVERT3 *vp[16];
    const AYCOL *cp[16];
    const AYTCOORD *tp[16];
    int i, n;

    if (type < 40) g_type_hist[type]++;
    switch (type) {
    case 3: /* F3: interleaved lit verts (vert16+col4) */
    case 4: /* F4: order v0 v1 v3 v2 (fan) */
        n = type == 3 ? 3 : 4;
        for (i = 0; i < n; i++) {
            vp[i] = AT(p, 0xc + i * 0x14, AYVERT3);
            cp[i] = AT(p, 0x1c, AYCOL); /* flat: vertex 0's colour for all (others are unset) */
        }
        if (cfg_log >= 4) LOG("F%d col %d,%d,%d,%d / %d,%d,%d flags %lx\n", n, cp[0]->r, cp[0]->g, cp[0]->b, cp[0]->a,
                              cp[1]->r, cp[1]->g, cp[1]->b, FL(p, type == 3 ? 0x48 : 0x5c));
        if (g_face_ebp && pg_draw(type, cp[0], NULL, n, FL(p, type == 3 ? 0x48 : 0x5c))) break;
        poly_lit(vp, cp, n, FL(p, type == 3 ? 0x48 : 0x5c));
        break;
    case 8: /* G3: col0..2, vert0..2 */
        for (i = 0; i < 3; i++) { cp[i] = AT(p, 0xc + i * 4, AYCOL); vp[i] = AT(p, 0x18 + i * 0x10, AYVERT3); }
        poly_lit(vp, cp, 3, FL(p, 0x48));
        break;
    case 9: { /* G4: col0..3, vert0..3 (PSX order) -> fan 0 1 3 2 */
        static const int ord[4] = { 0, 1, 3, 2 };
        for (i = 0; i < 4; i++) { cp[i] = AT(p, 0xc + ord[i] * 4, AYCOL); vp[i] = AT(p, 0x1c + ord[i] * 0x10, AYVERT3); }
        poly_lit(vp, cp, 4, FL(p, 0x5c));
        break; }
    case 5: /* FN */
    case 10: { /* GN */
        const AYVERT3 *vl = *AT(p, 0x10, AYVERT3 *);
        n = ((AYHEAD *)p)->numvert;
        if (n > 16) n = 16;
        for (i = 0; i < n; i++) {
            vp[i] = &vl[i];
            cp[i] = type == 5 ? AT(p, 0xc, AYCOL) : &(*AT(p, 0xc, AYCOL *))[i];
        }
        poly_lit(vp, cp, n, FL(p, 0x14));
        break; }
    case 13: /* FT3: interleaved tex verts (vert16 col4 pad4 uv8) */
    case 14: /* FT4 */
        n = type == 13 ? 3 : 4;
        set_tex(*AT(p, type == 13 ? 0x70 : 0x90, TEXH *));
        for (i = 0; i < n; i++) {
            BYTE *b = (BYTE *)p + 0xc + i * 0x20;
            vp[i] = (AYVERT3 *)b; cp[i] = AT(p, 0x1c, AYCOL); /* flat: vertex 0 colour */ tp[i] = (AYTCOORD *)(b + 0x18);
        }
        if (cfg_log >= 4) { const BYTE *b = (const BYTE *)p + 0xc; LOG("FT%d c0 %d,%d,%d c1 %d,%d,%d c2 %d,%d,%d flags %lx\n", n, b[0x12], b[0x11], b[0x10], b[0x32], b[0x31], b[0x30], b[0x52], b[0x51], b[0x50], FL(p, type == 13 ? 0x6c : 0x8c)); }
        if (g_face_ebp && pg_draw(type, cp[0], tp, n, FL(p, type == 13 ? 0x6c : 0x8c))) break;
        poly_tex(vp, cp, tp, n, FL(p, type == 13 ? 0x6c : 0x8c));
        break;
    case 18: /* GT3: col0..2, vert0..2, flags 0x48, tex 0x4c, t0..2 0x50 */
        set_tex(*AT(p, 0x4c, TEXH *));
        for (i = 0; i < 3; i++) {
            cp[i] = AT(p, 0xc + i * 4, AYCOL); vp[i] = AT(p, 0x18 + i * 0x10, AYVERT3); tp[i] = AT(p, 0x50 + i * 8, AYTCOORD);
        }
        poly_tex(vp, cp, tp, 3, FL(p, 0x48));
        break;
    case 19: { /* GT4 */
        static const int ord[4] = { 0, 1, 3, 2 };
        set_tex(*AT(p, 0x60, TEXH *));
        for (i = 0; i < 4; i++) {
            int k = ord[i];
            cp[i] = AT(p, 0xc + k * 4, AYCOL); vp[i] = AT(p, 0x1c + k * 0x10, AYVERT3); tp[i] = AT(p, 0x64 + k * 8, AYTCOORD);
        }
        poly_tex(vp, cp, tp, 4, FL(p, 0x5c));
        break; }
    case 15: /* FTN */
    case 20: { /* GTN */
        const AYVERT3 *vl = *AT(p, 0x10, AYVERT3 *);
        const AYTCOORD *tl = *AT(p, 0x1c, AYTCOORD *);
        set_tex(*AT(p, 0x18, TEXH *));
        n = ((AYHEAD *)p)->numvert;
        if (n > 16) n = 16;
        for (i = 0; i < n; i++) {
            vp[i] = &vl[i]; tp[i] = &tl[i];
            cp[i] = type == 15 ? AT(p, 0xc, AYCOL) : &(*AT(p, 0xc, AYCOL *))[i];
        }
        poly_tex(vp, cp, tp, n, FL(p, 0x14));
        break; }
    case 2: /* F2 line */
        line_draw(AT(p, 0x10, AYVERT3), AT(p, 0x20, AYVERT3), AT(p, 0xc, AYCOL), AT(p, 0xc, AYCOL), FL(p, 0x30));
        break;
    case 7: /* G2 line */
        line_draw(AT(p, 0x14, AYVERT3), AT(p, 0x24, AYVERT3), AT(p, 0xc, AYCOL), AT(p, 0x10, AYCOL), FL(p, 0x34));
        break;
    case 1: /* F1 point */
        rect_draw(AT(p, 0x10, AYVERT3)->x, AT(p, 0x10, AYVERT3)->y, 1, 1, AT(p, 0xc, AYCOL), FL(p, 0x20), NULL, 0, 0, 0, 0);
        break;
    case 23: { /* SP: vert 0xc, col 0x1c, t0 0x24, wh 0x2c, flags 0x34, tex 0x38 */
        int w = *AT(p, 0x2c, int), h = *AT(p, 0x30, int);
        if (cfg_log >= 3) { const AYCOL *c = AT(p, 0x1c, AYCOL); LOG("SP %.0f,%.0f %dx%d col %d,%d,%d,%d flags %lx dim %d\n", AT(p, 0xc, AYVERT3)->x, AT(p, 0xc, AYVERT3)->y, w, h, c->r, c->g, c->b, c->a, FL(p, 0x34), g_global_dimming); }
        set_tex(*AT(p, 0x38, TEXH *));
        if (!g_cur_tex) break;
        rect_draw(AT(p, 0xc, AYVERT3)->x, AT(p, 0xc, AYVERT3)->y, (float)w, (float)h, AT(p, 0x1c, AYCOL),
                  FL(p, 0x34), g_cur_tex, AT(p, 0x24, AYTCOORD)->u, AT(p, 0x24, AYTCOORD)->v, (float)w, (float)h);
        break; }
    case 24: { /* SPSC: vert 0xc, col 0x1c, t0 0x24, t1 0x2c, wh 0x34, flags 0x3c, tex 0x40 */
        int w = *AT(p, 0x34, int), h = *AT(p, 0x38, int);
        if (cfg_log >= 3) { const AYCOL *c = AT(p, 0x1c, AYCOL); LOG("SPSC %.0f,%.0f %dx%d col %d,%d,%d,%d flags %lx dim %d\n", AT(p, 0xc, AYVERT3)->x, AT(p, 0xc, AYVERT3)->y, w, h, c->r, c->g, c->b, c->a, FL(p, 0x3c), g_global_dimming); }
        const AYTCOORD *t0 = AT(p, 0x24, AYTCOORD), *t1 = AT(p, 0x2c, AYTCOORD);
        set_tex(*AT(p, 0x40, TEXH *));
        if (!g_cur_tex) break;
        rect_draw(AT(p, 0xc, AYVERT3)->x, AT(p, 0xc, AYVERT3)->y, (float)w, (float)h, AT(p, 0x1c, AYCOL),
                  FL(p, 0x3c), g_cur_tex, t0->u, t0->v, t1->u - t0->u, t1->v - t0->v);
        break; }
    case 21: /* SP8 / SP16: col 0xc, vert 0x10, flags 0x20, tex 0x24, t0 0x28 */
    case 22: {
        float s = type == 21 ? 8.0f : 16.0f;
        set_tex(*AT(p, 0x24, TEXH *));
        if (!g_cur_tex) break;
        rect_draw(AT(p, 0x10, AYVERT3)->x, AT(p, 0x10, AYVERT3)->y, s, s, AT(p, 0xc, AYCOL), FL(p, 0x20),
                  g_cur_tex, AT(p, 0x28, AYTCOORD)->u, AT(p, 0x28, AYTCOORD)->v, s, s);
        break; }
    case 25: case 26: case 27: { /* TI1/TI8/TI16: col 0xc, vert 0x10, flags 0x20 */
        float s = type == 25 ? 1.0f : type == 26 ? 8.0f : 16.0f;
        rect_draw(AT(p, 0x10, AYVERT3)->x, AT(p, 0x10, AYVERT3)->y, s, s, AT(p, 0xc, AYCOL), FL(p, 0x20), NULL, 0, 0, 0, 0);
        break; }
    case 28: /* TI: col 0xc, vert 0x10, wh 0x20, flags 0x28 */
        if (cfg_log >= 3) { const AYCOL *c = AT(p, 0xc, AYCOL); LOG("TI %.0f,%.0f %dx%d col %d,%d,%d,%d flags %lx\n", AT(p, 0x10, AYVERT3)->x, AT(p, 0x10, AYVERT3)->y, *AT(p, 0x20, int), *AT(p, 0x24, int), c->r, c->g, c->b, c->a, FL(p, 0x28)); }
        rect_draw(AT(p, 0x10, AYVERT3)->x, AT(p, 0x10, AYVERT3)->y, (float)*AT(p, 0x20, int), (float)*AT(p, 0x24, int),
                  AT(p, 0xc, AYCOL), FL(p, 0x28), NULL, 0, 0, 0, 0);
        break;
    case 29: /* CLS */
        fill_rect(0, 0, g_gw, g_gh, AT(p, 0xc, AYCOL));
        break;
    case 30: /* RECT: col 0xc, vert 0x10, wh 0x20 */
        fill_rect((int)floorf(AT(p, 0x10, AYVERT3)->x + 0.5f), (int)floorf(AT(p, 0x10, AYVERT3)->y + 0.5f),
                  *AT(p, 0x20, int), *AT(p, 0x24, int), AT(p, 0xc, AYCOL));
        break;
    case 0: case 6: case 16: case 31: case 32:
        break; /* nothing (G1, GT1, CB, VeryLittleOT are no-ops in the original too) */
    default:
        if (type < 40 && !g_unknown_logged[type]++) LOG("unhandled prim type %lu\n", type);
        break;
    }
}

/* ------------------------------------------------------------------ device */
static void release_targets(void)
{
    int i;
    for (i = 0; i < 2; i++) {
        if (g_rts[i]) IDirect3DSurface9_Release(g_rts[i]);
        if (g_rt[i]) IDirect3DTexture9_Release(g_rt[i]);
        g_rts[i] = NULL; g_rt[i] = NULL;
    }
}

static void create_targets(void)
{
    int i;
    float aspect = (float)g_gw / (float)g_gh;
    release_targets();
    /* render at the screen's height (times supersample), game aspect */
    g_rh = g_scr_h * cfg_ss;
    g_rw = (int)(g_rh * aspect + 0.5f);
    if (cfg_stretch) g_rw = g_scr_w * cfg_ss;
    g_sx = (float)g_rw / g_gw;
    g_sy = (float)g_rh / g_gh;
    for (i = 0; i < 2; i++) {
        IDirect3DDevice9Ex_CreateTexture(g_dev, g_rw, g_rh, 1, D3DUSAGE_RENDERTARGET, D3DFMT_X8R8G8B8,
                                         D3DPOOL_DEFAULT, &g_rt[i], NULL);
        IDirect3DTexture9_GetSurfaceLevel(g_rt[i], 0, &g_rts[i]);
        IDirect3DDevice9Ex_ColorFill(g_dev, g_rts[i], NULL, 0);
    }
    g_cur_rt = -1;
    LOG("render targets %dx%d (game %dx%d, screen %dx%d)\n", g_rw, g_rh, g_gw, g_gh, g_scr_w, g_scr_h);
}

static void set_default_states(void)
{
    IDirect3DDevice9 *d = (IDirect3DDevice9 *)g_dev;
    DWORD f = cfg_filter ? D3DTEXF_LINEAR : D3DTEXF_POINT;
    IDirect3DDevice9_SetFVF(d, DV_FVF);
    IDirect3DDevice9_SetRenderState(d, D3DRS_ZENABLE, FALSE);
    IDirect3DDevice9_SetRenderState(d, D3DRS_LIGHTING, FALSE);
    IDirect3DDevice9_SetRenderState(d, D3DRS_CULLMODE, D3DCULL_NONE);
    IDirect3DDevice9_SetRenderState(d, D3DRS_SHADEMODE, D3DSHADE_GOURAUD);
    IDirect3DDevice9_SetRenderState(d, D3DRS_DITHERENABLE, FALSE);
    IDirect3DDevice9_SetSamplerState(d, 0, D3DSAMP_MINFILTER, cfg_filter && cfg_mips ? D3DTEXF_ANISOTROPIC : f);
    IDirect3DDevice9_SetSamplerState(d, 0, D3DSAMP_MAXANISOTROPY, 8);
    IDirect3DDevice9_SetSamplerState(d, 0, D3DSAMP_MIPFILTER, D3DTEXF_LINEAR);
    IDirect3DDevice9_SetSamplerState(d, 0, D3DSAMP_MAGFILTER, f);
    IDirect3DDevice9_SetSamplerState(d, 0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
    IDirect3DDevice9_SetSamplerState(d, 0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
    IDirect3DDevice9_SetTextureStageState(d, 1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    invalidate_state();
}

static void window_setup(void)
{
    RECT r;
    if (cfg_windowed) {
        RECT wr = { 0, 0, cfg_win_w, cfg_win_h };
        DWORD st = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_VISIBLE;
        SetWindowLongA(g_hwnd, GWL_STYLE, st);
        SetWindowLongA(g_hwnd, GWL_EXSTYLE, 0);
        AdjustWindowRect(&wr, st, FALSE);
        SetWindowPos(g_hwnd, HWND_NOTOPMOST, 100, 60, wr.right - wr.left, wr.bottom - wr.top, SWP_FRAMECHANGED | SWP_SHOWWINDOW);
    } else {
        HMONITOR m = MonitorFromWindow(g_hwnd, MONITOR_DEFAULTTOPRIMARY);
        MONITORINFO mi = { sizeof mi };
        GetMonitorInfoA(m, &mi);
        SetWindowPos(g_hwnd, HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top,
                     mi.rcMonitor.right - mi.rcMonitor.left, mi.rcMonitor.bottom - mi.rcMonitor.top,
                     SWP_FRAMECHANGED | SWP_SHOWWINDOW);
    }
    GetClientRect(g_hwnd, &r);
    g_scr_w = r.right; g_scr_h = r.bottom;
    if (g_scr_w < 64) g_scr_w = 640;
    if (g_scr_h < 64) g_scr_h = 480;
}

static int device_init(HWND hwnd)
{
    HRESULT hr;
    typedef HRESULT (WINAPI *PFN)(UINT, IDirect3D9Ex **);
    PFN create = (PFN)GetProcAddress(LoadLibraryA("d3d9.dll"), "Direct3DCreate9Ex");
    g_hwnd = hwnd;
    if (!create || FAILED(create(D3D_SDK_VERSION, &g_d3d))) {
        MessageBoxA(hwnd, "Direct3D 9Ex is not available.", "ayapi", MB_OK);
        return -1;
    }
    window_setup();
    memset(&g_pp, 0, sizeof g_pp);
    g_pp.Windowed = TRUE;
    g_pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    g_pp.BackBufferFormat = D3DFMT_X8R8G8B8;
    g_pp.BackBufferWidth = g_scr_w;
    g_pp.BackBufferHeight = g_scr_h;
    g_pp.BackBufferCount = 1;
    g_pp.hDeviceWindow = hwnd;
    g_pp.PresentationInterval = cfg_vsync ? D3DPRESENT_INTERVAL_ONE : D3DPRESENT_INTERVAL_IMMEDIATE;
    hr = IDirect3D9Ex_CreateDeviceEx(g_d3d, D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, hwnd,
                                     D3DCREATE_HARDWARE_VERTEXPROCESSING | D3DCREATE_FPU_PRESERVE | D3DCREATE_MULTITHREADED,
                                     &g_pp, NULL, &g_dev);
    if (FAILED(hr)) {
        LOG("CreateDeviceEx failed %08lx\n", hr);
        MessageBoxA(hwnd, "Could not create the Direct3D 9 device.", "ayapi", MB_OK);
        return -1;
    }
    set_default_states();
    create_targets();
    wide_install();
    LOG("device ok %dx%d\n", g_scr_w, g_scr_h);
    return 0;
}

/* draw a game-res image (RGB555 buffer) into the current target */
static void blit_image_tex(IDirect3DTexture9 *tex, int tw, int th, const AYRECT *dr, const AYRECT *sr)
{
    DV q[4];
    AYCOL white = { 255, 255, 255, 255 };
    AYRECT d = dr ? *dr : (AYRECT){ 0, 0, g_gw, g_gh };
    AYRECT s = sr ? *sr : (AYRECT){ 0, 0, g_gw, g_gh };
    flush();
    IDirect3DDevice9Ex_SetTexture(g_dev, 0, (IDirect3DBaseTexture9 *)tex);
    IDirect3DDevice9Ex_SetTextureStageState(g_dev, 0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    IDirect3DDevice9Ex_SetTextureStageState(g_dev, 0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    IDirect3DDevice9Ex_SetTextureStageState(g_dev, 0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    IDirect3DDevice9Ex_SetTextureStageState(g_dev, 0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
    IDirect3DDevice9Ex_SetRenderState(g_dev, D3DRS_ALPHABLENDENABLE, FALSE);
    IDirect3DDevice9Ex_SetRenderState(g_dev, D3DRS_ALPHATESTENABLE, FALSE);
    mkv(&q[0], (float)d.x, (float)d.y, 1, &white, (float)s.x / tw, (float)s.y / th, NULL, 0);
    mkv(&q[1], (float)(d.x + d.w), (float)d.y, 1, &white, (float)(s.x + s.w) / tw, (float)s.y / th, NULL, 0);
    mkv(&q[2], (float)(d.x + d.w), (float)(d.y + d.h), 1, &white, (float)(s.x + s.w) / tw, (float)(s.y + s.h) / th, NULL, 0);
    mkv(&q[3], (float)d.x, (float)(d.y + d.h), 1, &white, (float)s.x / tw, (float)(s.y + s.h) / th, NULL, 0);
    begin_scene();
    IDirect3DDevice9Ex_DrawPrimitiveUP(g_dev, D3DPT_TRIANGLEFAN, 2, q, sizeof(DV));
    invalidate_state();
}

static void upload_buffer(int i)
{
    D3DLOCKED_RECT lr;
    int x, y;
    if (!g_buf_pix[i]) return;
    if (!g_buf_tex[i])
        IDirect3DDevice9Ex_CreateTexture(g_dev, g_gw, g_gh, 1, D3DUSAGE_DYNAMIC, D3DFMT_X8R8G8B8,
                                         D3DPOOL_DEFAULT, &g_buf_tex[i], NULL);
    if (!g_buf_tex[i] || !g_buf_dirty[i]) return;
    if (SUCCEEDED(IDirect3DTexture9_LockRect(g_buf_tex[i], 0, &lr, NULL, D3DLOCK_DISCARD))) {
        for (y = 0; y < g_gh; y++) {
            DWORD *o = (DWORD *)((BYTE *)lr.pBits + y * lr.Pitch);
            const WORD *s = g_buf_pix[i] + y * g_gw;
            for (x = 0; x < g_gw; x++) o[x] = conv_pixel(s[x] | 0x8000, 0);
        }
        IDirect3DTexture9_UnlockRect(g_buf_tex[i], 0);
    }
    if (cfg_dump) {
        DWORD *tmp = malloc(g_gw * g_gh * 4);
        char nm[32];
        for (y = 0; y < g_gw * g_gh; y++) tmp[y] = conv_pixel(g_buf_pix[i][y] | 0x8000, 0);
        snprintf(nm, sizeof nm, "b%08x", hash_pix(g_buf_pix[i], g_gw * g_gh * 2));
        dump_bmp(nm, g_gw, g_gh, tmp);
        free(tmp);
    }
    g_buf_dirty[i] = 0;
}

/* show the front buffer on screen */
static LARGE_INTEGER g_qpf, g_next_vsync;

static void present_front(void)
{
    if (g_capture) { fclose(g_capture); g_capture = NULL; }
    if (cfg_log >= 1 && (GetAsyncKeyState(VK_F12) & 1)) {
        char pth[MAX_PATH];
        snprintf(pth, sizeof pth, "%s\\capture.txt", g_dir);
        g_capture = fopen(pth, "w");
    }
    if (cfg_log >= 3) LOG("---- present %u\n", g_frame);
    IDirect3DSurface9 *bb = NULL;
    RECT dst;
    if (!g_dev) return;
    flush();
    begin_scene();
    IDirect3DDevice9Ex_EndScene(g_dev);
    g_in_scene = 0;
    if (FAILED(IDirect3DDevice9Ex_GetBackBuffer(g_dev, 0, 0, D3DBACKBUFFER_TYPE_MONO, &bb))) return;
    IDirect3DDevice9Ex_ColorFill(g_dev, bb, NULL, 0);
    {
        static int last_wide;
        if (g_draws_since_present) last_wide = g_wide_frame;
        g_wide_frame = last_wide;
    }
    if (cfg_stretch || (cfg_wide && g_wide_frame)) {
        SetRect(&dst, 0, 0, g_scr_w, g_scr_h);
    } else {
        int w = (int)((float)g_scr_h * g_gw / g_gh + 0.5f), h = g_scr_h;
        if (w > g_scr_w) { w = g_scr_w; h = (int)((float)g_scr_w * g_gh / g_gw + 0.5f); }
        SetRect(&dst, (g_scr_w - w) / 2, (g_scr_h - h) / 2, (g_scr_w - w) / 2 + w, (g_scr_h - h) / 2 + h);
    }
    IDirect3DDevice9Ex_StretchRect(g_dev, g_rts[0], NULL, bb, &dst, D3DTEXF_LINEAR);
    if (cfg_log >= 1) {   /* development: a file "snap" asks for one frame's layout, then its picture */
        char a[MAX_PATH]; snprintf(a, sizeof a, "%s\\snap", g_dir);
        if (g_layout) {
            IDirect3DSurface9 *m = NULL; D3DLOCKED_RECT l;
            fclose(g_layout); g_layout = NULL;
            { int i; for (i = 0; i < g_live_n; i++) { TEXH *t = g_live_tex[i]; char nm[64]; DWORD *px = malloc(t->w * t->h * 4);
                build_argb(t, px); snprintf(nm, sizeof nm, "L%04d_%08x_%dx%d", t->id, tex_hash(t), t->w, t->h); dump_bmp(nm, t->w, t->h, px); free(px); } }
            if (SUCCEEDED(IDirect3DDevice9Ex_CreateOffscreenPlainSurface(g_dev, g_rw, g_rh, D3DFMT_X8R8G8B8, D3DPOOL_SYSTEMMEM, &m, NULL))) {
                if (SUCCEEDED(IDirect3DDevice9Ex_GetRenderTargetData(g_dev, g_rts[0], m)) && SUCCEEDED(IDirect3DSurface9_LockRect(m, &l, NULL, D3DLOCK_READONLY))) {
                    DWORD *t = malloc(g_rw * g_rh * 4); int yy;
                    for (yy = 0; yy < g_rh; yy++) memcpy(t + yy * g_rw, (BYTE *)l.pBits + yy * l.Pitch, g_rw * 4);
                    IDirect3DSurface9_UnlockRect(m); dump_bmp("snap", g_rw, g_rh, t); free(t);
                }
                IDirect3DSurface9_Release(m);
            }
            DeleteFileA(a);
        } else if (GetFileAttributesA(a) != INVALID_FILE_ATTRIBUTES) {
            char b[MAX_PATH]; snprintf(b, sizeof b, "%s\\layout.txt", g_dir); g_layout = fopen(b, "w");
        }
    }
    IDirect3DSurface9_Release(bb);
    IDirect3DDevice9Ex_PresentEx(g_dev, NULL, NULL, NULL, NULL, 0);
    g_wide_frame = 0;
    g_draws_since_present = 0;
    g_cur_rt = -1;
    g_frame++;
    if (cfg_log) {
        static DWORD t0, f0;
        DWORD t = GetTickCount();
        if (!t0) { t0 = t; f0 = g_frame; }
        if (t - t0 >= 5000) { LOG("fps %.1f\n", (g_frame - f0) * 1000.0 / (t - t0)); t0 = t; f0 = g_frame; }
    }
    if (cfg_log && (g_frame % 600) == 1) {
        int i;
        LOG("frame %u prim types:", g_frame);
        for (i = 0; i < 40; i++) if (g_type_hist[i]) LOG(" %d:%u", i, g_type_hist[i]);
        LOG("\n");
        if (cfg_log >= 3) prim_stat_dump();
    }
}


static void log_stack(const char *what)
{
    static unsigned n;
    void **fp = (void **)__builtin_frame_address(0);
    int i;
    char buf[512];
    int len;
    if (cfg_log < 2 || (n++ % 240)) return;
    len = snprintf(buf, sizeof buf, "%s tid %lu:", what, GetCurrentThreadId());
    for (i = 0; i < 10 && fp && !IsBadReadPtr(fp, 8); i++) {
        void *ret = fp[1];
        len += snprintf(buf + len, sizeof buf - len, " %p", ret);
        if ((void **)fp[0] <= fp) break;
        fp = (void **)fp[0];
    }
    LOG("%s\n", buf);
}

static DWORD patch_call(DWORD at, DWORD expect_target, void *fn);
static void patch_bytes(DWORD addr, const char *expect, const char *repl, int n);
#include "wide.inc"
#include "floor.inc"

/* ------------------------------------------------------------------ exports */
static AYDRAWMODE g_mode;

EXPORT int AYDebugFlags = 0;
EXPORT void *lpDD = 0;
EXPORT void *lpDDSPrimary = 0;
EXPORT void *pS3DTK_Funct = 0;

EXPORT int AYInitDriver(HWND hwnd)
{
    LOG("AYInitDriver hwnd=%p\n", hwnd);
    return device_init(hwnd) ? 1 : 0;
}

EXPORT int AYDeInitDriver(void)
{
    LOG("AYDeInitDriver\n");
    release_targets();
    if (g_dev) { IDirect3DDevice9Ex_Release(g_dev); g_dev = NULL; }
    if (g_d3d) { IDirect3D9Ex_Release(g_d3d); g_d3d = NULL; }
    return 0;
}

EXPORT int AYUnloadDriver(void) { return 0; }
EXPORT int AYResetDriver(void) { return 0; }

EXPORT int AYSetDrawMode(AYDRAWMODE *m)
{
    LOG("AYSetDrawMode %dx%d depth %d buffers %d\n", m->width, m->height, m->colour_depth, m->buffers);
    if (m->buffers < 1) return 7;
    g_mode = *m;
    if (m->width != g_gw || m->height != g_gh || !g_rt[0]) {
        int i;
        g_gw = m->width; g_gh = m->height;
        for (i = 0; i < MAXBUF; i++) {
            if (g_buf_tex[i]) { IDirect3DTexture9_Release(g_buf_tex[i]); g_buf_tex[i] = NULL; }
            if (g_buf_pix[i]) { free(g_buf_pix[i]); g_buf_pix[i] = NULL; }
        }
        if (g_dev) create_targets();
    }
    return 0;
}

EXPORT int AYSetDataBufferMethod(int method) { LOG("AYSetDataBufferMethod %d\n", method); return 0; }

EXPORT int AYRestore(void) { return 0; }

EXPORT int AYCreateBuffer(int buffer)
{
    int i = buffer;
    LOG("AYCreateBuffer %d\n", buffer);
    if (i < 2 || i >= MAXBUF) return 0x2b;
    if (!g_buf_pix[i]) g_buf_pix[i] = calloc(g_gw * g_gh, 2);
    g_buf_dirty[i] = 1;
    return 0;
}

EXPORT int AYDestroyBuffer(int buffer)
{
    int i = buffer;
    if (i < 2 || i >= MAXBUF) return 0;
    if (g_buf_tex[i]) { IDirect3DTexture9_Release(g_buf_tex[i]); g_buf_tex[i] = NULL; }
    free(g_buf_pix[i]); g_buf_pix[i] = NULL;
    return 0;
}

EXPORT int AYLoadBuffer(int buffer, const void *data)
{
    int i = buffer;
    LOG("AYLoadBuffer %d\n", buffer);
    if (i < 2 || i >= MAXBUF || !data) return 0x2b;
    if (!g_buf_pix[i]) g_buf_pix[i] = calloc(g_gw * g_gh, 2);
    memcpy(g_buf_pix[i], data, g_gw * g_gh * 2);
    g_buf_dirty[i] = 1;
    return 0;
}

EXPORT int AYGetBufferBase(int buffer, void **base, int *stride)
{
    if (buffer >= 2 && buffer < MAXBUF && g_buf_pix[buffer]) {
        if (base) *base = g_buf_pix[buffer];
        g_buf_dirty[buffer] = 1;   /* the game paints the road (software floor) straight into it */
        if (stride) *stride = g_gw * 2;
        return 0;
    }
    return 0x2b;
}

/* dest/src: 0 = front (visible), 1 = back (drawn), >=2 offscreen image */
EXPORT int AYBlitBuffer(int dest, int src, AYRECT *dr, AYRECT *sr)
{
    if (!g_display_mask || !g_dev) return 0;
    if (dest < 0 || src < 0) return 0x2a;
    if (dest <= 1 && src <= 1) {
        RECT a, b;
        flush();
        if (dest == src) return 0;
        if (sr) SetRect(&a, (int)(sr->x * g_sx), (int)(sr->y * g_sy), (int)((sr->x + sr->w) * g_sx), (int)((sr->y + sr->h) * g_sy));
        else SetRect(&a, 0, 0, g_rw, g_rh);
        if (dr) SetRect(&b, (int)(dr->x * g_sx), (int)(dr->y * g_sy), (int)((dr->x + dr->w) * g_sx), (int)((dr->y + dr->h) * g_sy));
        else SetRect(&b, 0, 0, g_rw, g_rh);
        if (g_in_scene) { IDirect3DDevice9Ex_EndScene(g_dev); g_in_scene = 0; }
        IDirect3DDevice9Ex_StretchRect(g_dev, g_rts[src], &a, g_rts[dest], &b, D3DTEXF_NONE);
        if (dest == 0) { if (g_interp) g_present_pending = 1; else present_front(); }
        return 0;
    }
    if (dest <= 1 && src >= 2 && src < MAXBUF && g_buf_pix[src]) {
        set_rt(dest);
        if (!(src == 2 && dest == 1 && floor_draw())) {
            int w, h, yy; unsigned hb = 0; static unsigned last; static IDirect3DTexture9 *ht;
            if (g_layout || g_buf_dirty[src] || !last) hb = hash_pix(g_buf_pix[src], g_gw * g_gh * 2); else hb = last;
            if (g_layout) fprintf(g_layout, "B %08x\n", hb);
            upload_buffer(src);
            if (hb != last) {
                D3DLOCKED_RECT l; DWORD *px = hd_load('b', g_buf_pix[src], g_gw * g_gh * 2, &w, &h);
                if (ht) { IDirect3DTexture9_Release(ht); ht = NULL; }
                if (px && SUCCEEDED(IDirect3DDevice9Ex_CreateTexture(g_dev, w, h, 0, D3DUSAGE_DYNAMIC | D3DUSAGE_AUTOGENMIPMAP, D3DFMT_X8R8G8B8, D3DPOOL_DEFAULT, &ht, NULL))
                    && SUCCEEDED(IDirect3DTexture9_LockRect(ht, 0, &l, NULL, D3DLOCK_DISCARD))) {
                    for (yy = 0; yy < h; yy++) memcpy((BYTE *)l.pBits + yy * l.Pitch, px + yy * w, w * 4);
                    IDirect3DTexture9_UnlockRect(ht, 0);
                }
                free(px); last = hb;
            }
            blit_image_tex(ht ? ht : g_buf_tex[src], g_gw, g_gh, dr, sr);
        }
        if (dest == 0) { if (g_interp) g_present_pending = 1; else present_front(); }
        return 0;
    }
    LOG("AYBlitBuffer unsupported %d <- %d\n", dest, src);
    return 0;
}

EXPORT int AYSetDrawBuffer(int n) { (void)n; return 0; }
EXPORT int AYGetDrawBuffer(int *n) { if (n) *n = 1; return 0; }
EXPORT int AYGetDispBuffer(int *n) { if (n) *n = 0; return 0; }

/* "flip": the original copies the back buffer to the visible one */
EXPORT int AYSetDispBuffer(int n)
{
    (void)n;
    log_stack("flip");
    if (!g_dev) return 0;
    if (g_nhudq) { set_rt(1); hud_flush(); }
    flush();
    if (g_in_scene) { IDirect3DDevice9Ex_EndScene(g_dev); g_in_scene = 0; }
    IDirect3DDevice9Ex_StretchRect(g_dev, g_rts[1], NULL, g_rts[0], NULL, D3DTEXF_NONE);
    if (g_interp) g_present_pending = 1;
    else present_front();
    return 0;
}

EXPORT int AYSetDisplayMask(int mask) { LOG("AYSetDisplayMask %d\n", mask); g_display_mask = mask; return 0; }

EXPORT int AYSetClipRegion(AYRECT *r) { (void)r; return 0; }

EXPORT TEXH *AYRegisterTexture(const void *data, int w, int h, int depth, int flags)
{
    TEXH *t;
    if (w <= 0 || h <= 0 || depth <= 0 || depth > 4) return NULL;
    t = calloc(1, sizeof *t);
    t->w = w; t->h = h; t->depth = depth; t->flags = flags;
    t->pix = malloc(w * h * depth);
    if (data) memcpy(t->pix, data, w * h * depth);
    else memset(t->pix, 0, w * h * depth);
    t->dirty = 1;
    t->id = g_tex_count++;
    if (g_loading_hud) t->res2 = (void *)2;   /* HUD texture */
    if (g_live_n < MAXTEX) g_live_tex[g_live_n++] = t;
    LOG("AYRegisterTexture #%d %dx%d depth %d flags %x -> %p\n", t->id, w, h, depth, flags, (void *)t);
    return t;
}

EXPORT int AYFreeTexture(TEXH *t)
{
    /* The game sometimes keeps drawing with a texture after freeing it (harmless on the S3 card).
       Keep the handle and its pixels alive so stale pointers still show the same texture and
       never point at reused memory. */
    if (!t) return 0;
    t->res3 = (void *)1;   /* freed marker */
    return 0;
}

EXPORT int AYModifyTexture(TEXH *t, int flags) { if (t) { t->flags = flags; t->dirty = 1; } return 0; }

/* copy pixels into a sub-rectangle of a texture */
EXPORT int AYLoadImage(TEXH *t, AYRECT *r, const BYTE *data)
{
    int y, rw;
    if (!t || !r || !data) return 0x17;
    if (r->x < 0 || r->y < 0 || r->x + r->w > t->w || r->y + r->h > t->h) {
        LOG("AYLoadImage out of range %d,%d %dx%d on %dx%d\n", r->x, r->y, r->w, r->h, t->w, t->h);
        return 0x17;
    }
    rw = r->w * t->depth;
    for (y = 0; y < r->h; y++)
        memcpy(t->pix + ((r->y + y) * t->w + r->x) * t->depth, data + y * rw, rw);
    t->dirty = 1;
    if (g_bstate.tex == t) flush();
    return 0;
}

/* texture -> texture copy */
EXPORT int AYMoveImage(TEXH *src, AYRECT *sr, TEXH *dst, AYRECT *dr)
{
    int x, y, d;
    if (!src || !dst || !sr || !dr || src->depth != dst->depth) return 0x27;
    d = src->depth;
    if (g_bstate.tex == dst) flush();
    for (y = 0; y < dr->h; y++) {
        int sy = sr->y + (dr->h == sr->h ? y : y * sr->h / dr->h);
        int dy = dr->y + y;
        if (dy < 0 || dy >= dst->h || sy < 0 || sy >= src->h) continue;
        for (x = 0; x < dr->w; x++) {
            int sx = sr->x + (dr->w == sr->w ? x : x * sr->w / dr->w);
            int dx = dr->x + x;
            if (dx < 0 || dx >= dst->w || sx < 0 || sx >= src->w) continue;
            memcpy(dst->pix + (dy * dst->w + dx) * d, src->pix + (sy * src->w + sx) * d, d);
        }
    }
    dst->dirty = 1;
    return 0;
}

EXPORT int AYRenderPrim(void *prim)
{
    if (!g_display_mask || !g_dev || !prim) { g_face_ebp = 0; return 0; }
    set_rt(1);
    draw_prim(prim);
    g_face_ebp = 0;
    return 0;
}

EXPORT int AYRenderOT(void *prim)
{
    log_stack("renderOT");
    if (!g_display_mask || !g_dev) return 0;
    set_rt(1);
    while (prim) {
        draw_prim(prim);
        prim = ((AYHEAD *)prim)->next;
    }
    flush();
    return 0;
}

EXPORT int AYDrawSync(void) { flush(); return 0; }

/* the original waits for the monitor's vertical blank; emulate a fixed-rate vblank */
EXPORT int AYVSync(void)
{
    LARGE_INTEGER now;
    LONGLONG period;
    if (cfg_fps <= 0 || g_race_frames) return 0;
    if (!g_qpf.QuadPart) QueryPerformanceFrequency(&g_qpf);
    period = g_qpf.QuadPart / cfg_fps;
    QueryPerformanceCounter(&now);
    if (!g_next_vsync.QuadPart || now.QuadPart - g_next_vsync.QuadPart > period * 4)
        g_next_vsync.QuadPart = now.QuadPart;
    while (now.QuadPart < g_next_vsync.QuadPart) {
        LONGLONG left = g_next_vsync.QuadPart - now.QuadPart;
        if (left > g_qpf.QuadPart / 500) Sleep(1);
        else YieldProcessor();
        QueryPerformanceCounter(&now);
    }
    g_next_vsync.QuadPart += period;
    return 0;
}

EXPORT int AYGetCaps(void *caps) { (void)caps; return 0; }
EXPORT int AYGetLastError(void) { return 0; }
EXPORT int AYSetGlobalFilter(int f) { g_global_filter = f; return 0; }
EXPORT int AYSetGlobalDimming(int f) { flush(); if (cfg_log >= 2) LOG("dimming %d\n", f); g_global_dimming = f; return 0; }

EXPORT void DebFile(const char *s) { if (cfg_log >= 2 && s) LOG("[game] %s\n", s); }
EXPORT void OurError(const char *where, int err) { (void)where; (void)err; }

/* ------------------------------------------------------------------ compatibility hooks */
#define CDDEV_ID 0x4444
#define CD_TRACKS 15
static DWORD g_cd_pos[CD_TRACKS + 1];   /* track start, in frames (index = track-1) */
static int g_cd_playing, g_cd_track, g_cd_paused;
static HWND g_cd_notify;
static DWORD g_cd_timeformat = MCI_FORMAT_MSF;
static char g_mus_alias_open;
static DWORD g_cd_play_start, g_cd_play_len;

static void cd_build_toc(void)
{
    /* the exe checks the lengths of tracks 7..14 against a table (copy protection) */
    const DWORD *table = (const DWORD *)0x4751a6;
    DWORD pos = 150;
    int k;
    for (k = 0; k < CD_TRACKS; k++) {
        DWORD len = 4 * 60 * 75;
        g_cd_pos[k] = pos;
        if (k >= 6 && k <= 13 && !IsBadReadPtr(&table[k], 4) && table[k] < 100000) len = table[k];
        pos += len + 150;
    }
    g_cd_pos[CD_TRACKS] = pos;
}

static DWORD frames_to_msf(DWORD f) { return MCI_MAKE_MSF(f / 4500, (f / 75) % 60, f % 75); }

static void music_stop(void)
{
    if (g_mus_alias_open) {
        mciSendStringA("close ddmusic", NULL, 0, NULL);
        g_mus_alias_open = 0;
    }
    g_cd_playing = 0;
}

static int music_start(int track)
{
    static const char *ext[] = { "wav", "mp3", "ogg", "flac", "wma" };
    char path[MAX_PATH], cmd[MAX_PATH + 64];
    int i;
    music_stop();
    if (!cfg_music) return 0;
    for (i = 0; i < 5; i++) {
        snprintf(path, sizeof path, "%s\\MUSIC\\Track%02d.%s", g_dir, track, ext[i]);
        if (GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES) break;
    }
    if (i == 5) { LOG("music: no file for track %d\n", track); return 0; }
    snprintf(cmd, sizeof cmd, "open \"%s\" type %s alias ddmusic", path, i == 0 ? "waveaudio" : "mpegvideo");
    if (mciSendStringA(cmd, NULL, 0, NULL)) { LOG("music: open failed %s\n", path); return 0; }
    g_mus_alias_open = 1;
    if (mciSendStringA("play ddmusic", NULL, 0, NULL)) { music_stop(); return 0; }
    g_cd_playing = 1;
    LOG("music: playing %s\n", path);
    return 1;
}

static int music_is_playing(void)
{
    char mode[64] = "";
    if (!g_mus_alias_open) return 0;
    mciSendStringA("status ddmusic mode", mode, sizeof mode, NULL);
    return !strcmp(mode, "playing") || !strcmp(mode, "paused");
}

typedef MCIERROR (WINAPI *PMCI)(MCIDEVICEID, UINT, DWORD_PTR, DWORD_PTR);
static PMCI real_mciSendCommandA;

static MCIERROR WINAPI hook_mciSendCommandA(MCIDEVICEID id, UINT msg, DWORD_PTR flags, DWORD_PTR param)
{
    if (msg == MCI_OPEN) {
        MCI_OPEN_PARMSA *op = (MCI_OPEN_PARMSA *)param;
        int is_cd = 0;
        if (flags & MCI_OPEN_TYPE) {
            if (flags & MCI_OPEN_TYPE_ID) is_cd = LOWORD((DWORD_PTR)op->lpstrDeviceType) == MCI_DEVTYPE_CD_AUDIO;
            else is_cd = op->lpstrDeviceType && !lstrcmpiA(op->lpstrDeviceType, "cdaudio");
        }
        if (is_cd) {
            op->wDeviceID = CDDEV_ID;
            cd_build_toc();
            LOG("mci: cdaudio opened (emulated)\n");
            return 0;
        }
    }
    if (id != CDDEV_ID) return real_mciSendCommandA(id, msg, flags, param);

    switch (msg) {
    case MCI_SET: {
        MCI_SET_PARMS *sp = (MCI_SET_PARMS *)param;
        if (flags & MCI_SET_TIME_FORMAT) g_cd_timeformat = sp->dwTimeFormat;
        return 0; }
    case MCI_STATUS: {
        MCI_STATUS_PARMS *sp = (MCI_STATUS_PARMS *)param;
        int trk = (flags & MCI_TRACK) ? (int)sp->dwTrack : 0;
        switch (sp->dwItem) {
        case MCI_STATUS_NUMBER_OF_TRACKS: sp->dwReturn = CD_TRACKS; break;
        case MCI_STATUS_POSITION:
            if (trk >= 1 && trk <= CD_TRACKS) sp->dwReturn = frames_to_msf(g_cd_pos[trk - 1]);
            else sp->dwReturn = frames_to_msf(g_cd_pos[g_cd_track > 0 ? g_cd_track - 1 : 0]);
            if (g_cd_timeformat == MCI_FORMAT_TMSF) sp->dwReturn = MCI_MAKE_TMSF(trk ? trk : 1, 0, 0, 0);
            break;
        case MCI_STATUS_LENGTH:
            if (trk >= 1 && trk <= CD_TRACKS) sp->dwReturn = frames_to_msf(g_cd_pos[trk] - g_cd_pos[trk - 1] - 150);
            else sp->dwReturn = frames_to_msf(g_cd_pos[CD_TRACKS]);
            break;
        case MCI_STATUS_MODE: {
            int playing = g_cd_playing;
            if (playing && g_mus_alias_open) playing = music_is_playing();
            else if (playing) playing = (GetTickCount() - g_cd_play_start) < g_cd_play_len;
            sp->dwReturn = g_cd_paused ? MCI_MODE_PAUSE : playing ? MCI_MODE_PLAY : MCI_MODE_STOP;
            break; }
        case MCI_STATUS_MEDIA_PRESENT: case MCI_STATUS_READY: sp->dwReturn = TRUE; break;
        case MCI_STATUS_CURRENT_TRACK: sp->dwReturn = g_cd_track ? g_cd_track : 1; break;
        case MCI_STATUS_TIME_FORMAT: sp->dwReturn = g_cd_timeformat; break;
        case MCI_CDA_STATUS_TYPE_TRACK: sp->dwReturn = trk == 1 ? MCI_CDA_TRACK_OTHER : MCI_CDA_TRACK_AUDIO; break;
        default: sp->dwReturn = 0; break;
        }
        return 0; }
    case MCI_PLAY: {
        MCI_PLAY_PARMS *pp = (MCI_PLAY_PARMS *)param;
        if (flags & MCI_FROM) {
            int trk = (g_cd_timeformat == MCI_FORMAT_TMSF) ? (int)MCI_TMSF_TRACK(pp->dwFrom) : 1;
            if (trk < 1 || trk > CD_TRACKS) trk = 2;
            g_cd_track = trk;
            g_cd_paused = 0;
            g_cd_play_start = GetTickCount();
            g_cd_play_len = (g_cd_pos[trk] - g_cd_pos[trk - 1]) * 1000 / 75;
            if (!music_start(trk)) g_cd_playing = 1; /* silent: pretend for the track's length */
            LOG("mci: play track %d\n", trk);
        } else if (g_cd_paused) {
            g_cd_paused = 0;
            if (g_mus_alias_open) mciSendStringA("resume ddmusic", NULL, 0, NULL);
        }
        if (flags & MCI_NOTIFY) g_cd_notify = (HWND)pp->dwCallback;
        return 0; }
    case MCI_PAUSE:
        g_cd_paused = 1;
        if (g_mus_alias_open) mciSendStringA("pause ddmusic", NULL, 0, NULL);
        return 0;
    case MCI_STOP:
    case MCI_CLOSE:
        music_stop();
        g_cd_paused = 0;
        return 0;
    default:
        return 0;
    }
}

typedef int (WINAPI *PEXTESC)(HDC, int, int, LPCSTR, int, LPSTR);
static PEXTESC real_ExtEscape;
static int WINAPI hook_ExtEscape(HDC dc, int esc, int cin, LPCSTR in, int cout, LPSTR out)
{
    if (esc == 0x8057) { /* S3 driver identification: "SHAO" = Diamond Stealth 3D 2000 */
        if (out && cout >= 4) *(DWORD *)out = 0x4f484153;
        return 1;
    }
    return real_ExtEscape(dc, esc, cin, in, cout, out);
}

/* registry: HKLM\SOFTWARE\Psygnosis\Destruction Derby for Stealth 3D 2000 */
#define FAKE_HKEY ((HKEY)(ULONG_PTR)0x7d7d0001)
typedef LONG (WINAPI *PROPEN)(HKEY, LPCSTR, DWORD, REGSAM, PHKEY);
typedef LONG (WINAPI *PRENUM)(HKEY, DWORD, LPSTR, LPDWORD, LPDWORD, LPDWORD, LPBYTE, LPDWORD);
typedef LONG (WINAPI *PRCLOSE)(HKEY);
static PROPEN real_RegOpenKeyExA;
static PRENUM real_RegEnumValueA;
static PRCLOSE real_RegCloseKey;

static LONG WINAPI hook_RegOpenKeyExA(HKEY k, LPCSTR sub, DWORD o, REGSAM sam, PHKEY out)
{
    if (sub && strstr(sub, "Destruction Derby")) {
        HKEY real = NULL;
        /* honour a real install if one exists */
        if (real_RegOpenKeyExA(k, sub, o, sam, &real) == ERROR_SUCCESS) {
            real_RegCloseKey(real);
        }
        *out = FAKE_HKEY;
        return ERROR_SUCCESS;
    }
    return real_RegOpenKeyExA(k, sub, o, sam, out);
}

static LONG WINAPI hook_RegEnumValueA(HKEY k, DWORD idx, LPSTR name, LPDWORD nlen, LPDWORD res,
                                      LPDWORD type, LPBYTE data, LPDWORD dlen)
{
    static const char *names[2] = { "Game Directory", "Data Directory" };
    size_t l;
    if (k != FAKE_HKEY) return real_RegEnumValueA(k, idx, name, nlen, res, type, data, dlen);
    if (idx >= 2) return ERROR_NO_MORE_ITEMS;
    l = strlen(names[idx]);
    if (name && nlen && *nlen > l) { strcpy(name, names[idx]); *nlen = (DWORD)l; }
    if (type) *type = REG_SZ;
    if (data && dlen && *dlen > strlen(g_dir)) { strcpy((char *)data, g_dir); *dlen = (DWORD)strlen(g_dir) + 1; }
    return ERROR_SUCCESS;
}

static LONG WINAPI hook_RegCloseKey(HKEY k)
{
    if (k == FAKE_HKEY) return ERROR_SUCCESS;
    return real_RegCloseKey(k);
}

static void *patch_iat(HMODULE mod, const char *dll, const char *fn, void *hook)
{
    BYTE *base = (BYTE *)mod;
    IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)base;
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base + dos->e_lfanew);
    IMAGE_DATA_DIRECTORY *dd = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    IMAGE_IMPORT_DESCRIPTOR *imp;
    void *orig = NULL;
    if (!dd->VirtualAddress) return NULL;
    for (imp = (IMAGE_IMPORT_DESCRIPTOR *)(base + dd->VirtualAddress); imp->Name; imp++) {
        IMAGE_THUNK_DATA *names, *addrs;
        if (lstrcmpiA((char *)(base + imp->Name), dll)) continue;
        names = (IMAGE_THUNK_DATA *)(base + (imp->OriginalFirstThunk ? imp->OriginalFirstThunk : imp->FirstThunk));
        addrs = (IMAGE_THUNK_DATA *)(base + imp->FirstThunk);
        for (; names->u1.AddressOfData; names++, addrs++) {
            IMAGE_IMPORT_BY_NAME *ibn;
            DWORD old;
            if (names->u1.Ordinal & IMAGE_ORDINAL_FLAG) continue;
            ibn = (IMAGE_IMPORT_BY_NAME *)(base + names->u1.AddressOfData);
            if (strcmp((char *)ibn->Name, fn)) continue;
            orig = (void *)addrs->u1.Function;
            VirtualProtect(&addrs->u1.Function, 4, PAGE_READWRITE, &old);
            addrs->u1.Function = (DWORD_PTR)hook;
            VirtualProtect(&addrs->u1.Function, 4, old, &old);
        }
    }
    return orig;
}

/* patch exe code in memory if the bytes match */
static void patch_bytes(DWORD addr, const char *expect, const char *repl, int n)
{
    DWORD old;
    if (IsBadReadPtr((void *)addr, n) || memcmp((void *)addr, expect, n)) {
        LOG("patch %08lx: bytes differ, skipped\n", addr);
        return;
    }
    VirtualProtect((void *)addr, n, PAGE_EXECUTE_READWRITE, &old);
    memcpy((void *)addr, repl, n);
    VirtualProtect((void *)addr, n, old, &old);
    FlushInstructionCache(GetCurrentProcess(), (void *)addr, n);
}

/* redirect a "call rel32" in the exe to our function; returns the old target */
static DWORD patch_call(DWORD at, DWORD expect_target, void *fn)
{
    BYTE *p = (BYTE *)at;
    DWORD old, tgt;
    if (IsBadReadPtr(p, 5) || p[0] != 0xe8) { LOG("patch_call %08lx: not a call\n", at); return 0; }
    tgt = at + 5 + *(LONG *)(p + 1);
    if (tgt != expect_target) { LOG("patch_call %08lx: target %08lx != %08lx\n", at, tgt, expect_target); return 0; }
    VirtualProtect(p, 5, PAGE_EXECUTE_READWRITE, &old);
    *(LONG *)(p + 1) = (LONG)((DWORD)fn - (at + 5));
    VirtualProtect(p, 5, old, &old);
    FlushInstructionCache(GetCurrentProcess(), p, 5);
    return tgt;
}

#include "interp.inc"
#include "lod.inc"
#include "precise.inc"

static void install_hooks(void)
{
    HMODULE exe = GetModuleHandleA(NULL);
    void *p;
    interp_install();
    lod_install();
    floor_install();
    pg_install();
    hd_open();
    /* cli/sti helpers (allowed on Win95, privileged-instruction crash on NT) -> plain ret */
    patch_bytes(0x4177c8, "\xfa\xc3\xfb\xc3", "\xc3\xc3\xc3\xc3", 4);
    if ((p = patch_iat(exe, "GDI32.dll", "ExtEscape", hook_ExtEscape))) real_ExtEscape = p;
    if ((p = patch_iat(exe, "WINMM.dll", "mciSendCommandA", hook_mciSendCommandA))) real_mciSendCommandA = p;
    if ((p = patch_iat(exe, "ADVAPI32.dll", "RegOpenKeyExA", hook_RegOpenKeyExA))) real_RegOpenKeyExA = p;
    if ((p = patch_iat(exe, "ADVAPI32.dll", "RegEnumValueA", hook_RegEnumValueA))) real_RegEnumValueA = p;
    if ((p = patch_iat(exe, "ADVAPI32.dll", "RegCloseKey", hook_RegCloseKey))) real_RegCloseKey = p;
    if (!real_mciSendCommandA) real_mciSendCommandA = (PMCI)GetProcAddress(LoadLibraryA("winmm.dll"), "mciSendCommandA");
    if (!real_ExtEscape) real_ExtEscape = (PEXTESC)GetProcAddress(LoadLibraryA("gdi32.dll"), "ExtEscape");
    if (!real_RegOpenKeyExA) real_RegOpenKeyExA = (PROPEN)GetProcAddress(LoadLibraryA("advapi32.dll"), "RegOpenKeyExA");
    if (!real_RegEnumValueA) real_RegEnumValueA = (PRENUM)GetProcAddress(LoadLibraryA("advapi32.dll"), "RegEnumValueA");
    if (!real_RegCloseKey) real_RegCloseKey = (PRCLOSE)GetProcAddress(LoadLibraryA("advapi32.dll"), "RegCloseKey");
    LOG("hooks installed (dir %s)\n", g_dir);
}

static LONG CALLBACK crash_logger(EXCEPTION_POINTERS *ep)
{
    static int done;
    EXCEPTION_RECORD *er = ep->ExceptionRecord;
    char path[MAX_PATH], mod[MAX_PATH] = "?";
    HMODULE hm = NULL;
    FILE *f;
    DWORD code = er->ExceptionCode;
    if (done || (code != EXCEPTION_ACCESS_VIOLATION && code != EXCEPTION_PRIV_INSTRUCTION &&
                 code != EXCEPTION_ILLEGAL_INSTRUCTION && code != EXCEPTION_INT_DIVIDE_BY_ZERO))
        return EXCEPTION_CONTINUE_SEARCH;
    done = 1;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       (LPCSTR)er->ExceptionAddress, &hm);
    if (hm) GetModuleFileNameA(hm, mod, sizeof mod);
    snprintf(path, sizeof path, "%s\\ayapi_crash.log", g_dir);
    if ((f = fopen(path, "a"))) {
        CONTEXT *c = ep->ContextRecord;
        fprintf(f, "exception %08lx at %p (%s + %lx), access %lx:%p\n", code, er->ExceptionAddress, mod,
                (unsigned long)((BYTE *)er->ExceptionAddress - (BYTE *)hm),
                er->NumberParameters > 0 ? (unsigned long)er->ExceptionInformation[0] : 0UL,
                er->NumberParameters > 1 ? (void *)er->ExceptionInformation[1] : NULL);
        fprintf(f, "eax %08lx ebx %08lx ecx %08lx edx %08lx esi %08lx edi %08lx ebp %08lx esp %08lx\n",
                c->Eax, c->Ebx, c->Ecx, c->Edx, c->Esi, c->Edi, c->Ebp, c->Esp);
        fprintf(f, "frame %u, last prim type %lu, textures %d\n", g_frame, g_cur_prim_type, g_live_n);
        {
            DWORD *sp = (DWORD *)c->Esp;
            int i;
            fprintf(f, "stack:");
            for (i = 0; i < 24 && !IsBadReadPtr(sp + i, 4); i++) fprintf(f, " %08lx", sp[i]);
            fprintf(f, "\n");
        }
        fclose(f);
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

BOOL WINAPI DllMain(HINSTANCE h, DWORD reason, LPVOID r)
{
    (void)h; (void)r;
    if (reason == DLL_PROCESS_ATTACH) {
        load_config();
        install_hooks();
        AddVectoredExceptionHandler(0, crash_logger);
    } else if (reason == DLL_PROCESS_DETACH) {
        music_stop();
        if (g_log) fclose(g_log);
    }
    return TRUE;
}
