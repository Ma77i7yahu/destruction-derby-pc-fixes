/* ------------------------------------------------------------------ precise 3D models
 * The game rounds every projected model vertex to a whole pixel of its 512x384 frame and passes no
 * depth, so walls and buildings wobble and their textures bend (as on the PlayStation).
 * All 3D models go through 0x411a00: 0x410010 transforms the vertices into the table at 0x490060,
 * then 0x4120ca draws the faces with four static primitives.  We repeat the transform in floating
 * point, take the face's vertex indices from the draw routine's stack frame, and draw the same face
 * with exact positions, perspective-correct textures and real near clipping.
 * The game's own rounded table is left alone (sorting, back-face test and game logic use it). */
#define PG_MAX 8192
typedef struct { float x, y, z; } PGV;
static PGV g_pgv[PG_MAX];
static int g_pgn;
static float g_pg_h, g_pg_ox, g_pg_oy;
DWORD g_face_ebp __asm__("_g_face_ebp");      /* frame of 0x4120ca, set by the call stub */

typedef void (__cdecl *PMODELXF)(int, const short *, int);
static void __cdecl pg_transform(int bias, const short *v, int n)
{
    const short *m = *(const short **)0x47520a;
    const int *t = *(const int **)0x47520e;
    int i;
    ((PMODELXF)0x410010)(bias, v, n);
    g_pgn = n < PG_MAX ? n : PG_MAX;
    g_pg_h = (float)*(short *)0x49eda8;
    g_pg_ox = (float)*(short *)0x49eda6; g_pg_oy = (float)*(short *)0x49eda4;
    for (i = 0; i < g_pgn; i++, v += 4) {
        g_pgv[i].x = (m[0] * (float)v[0] + m[1] * (float)v[1] + m[2] * (float)v[2]) / 4096.0f + t[0];
        g_pgv[i].y = (m[3] * (float)v[0] + m[4] * (float)v[1] + m[5] * (float)v[2]) / 4096.0f + t[1];
        g_pgv[i].z = (m[6] * (float)v[0] + m[7] * (float)v[1] + m[8] * (float)v[2]) / 4096.0f + t[2];
    }
}

typedef struct { float x, y, z, u, v; } PGC;
#define PG_NEAR 48.0f

static int pg_draw(DWORD type, const AYCOL *col, const AYTCOORD **tp, int n, DWORD flags)
{
    static const int loc[4] = { -0x58, -0x60, -0x68, -0x78 };   /* drawing order v0 v1 v3 v2 */
    static const int loc3[3] = { -0x58, -0x60, -0x78 };
    PGC in[4], out[8];
    DV d[8];
    int i, k = 0, textured = tp != NULL;
    TEXH *t = textured ? g_cur_tex : NULL;
    if (textured && !t) return 1;
    for (i = 0; i < n; i++) {
        int id = *(short *)(g_face_ebp + (n == 4 ? loc[i] : loc3[i]));
        if (id < 0 || id >= g_pgn) return 0;
        in[i].x = g_pgv[id].x; in[i].y = g_pgv[id].y; in[i].z = g_pgv[id].z;
        in[i].u = textured ? tp[i]->u : 0; in[i].v = textured ? tp[i]->v : 0;
        if (cfg_log >= 2) {      /* self-check: our position must round to the game's */
            const short *g = (const short *)(0x490060 + id * 8);
            static unsigned cnt; static float worst, sum;
            if (in[i].z > g_pg_h && abs(g[0]) < 2000 && abs(g[1]) < 2000) {
                float ex = fabsf(in[i].x * g_pg_h / in[i].z + g_pg_ox - g[0]), ey = fabsf(in[i].y * g_pg_h * g_pg_h / 512.0f / in[i].z + g_pg_oy - g[1]);
                if (ey > ex) ex = ey;
                if (ex > worst) worst = ex;
                sum += ex;
                if (++cnt % 100000 == 0) { LOG("precise check: mean %.3f worst %.2f px over 100000\n", sum / 100000, worst); sum = worst = 0; }
            }
        }
    }
    for (i = 0; i < n; i++) {
        const PGC *a = &in[i], *b = &in[(i + 1) % n];
        if (a->z >= PG_NEAR) out[k++] = *a;
        if ((a->z >= PG_NEAR) != (b->z >= PG_NEAR)) {
            float s = (PG_NEAR - a->z) / (b->z - a->z);
            out[k].x = a->x + s * (b->x - a->x); out[k].y = a->y + s * (b->y - a->y); out[k].z = PG_NEAR;
            out[k].u = a->u + s * (b->u - a->u); out[k].v = a->v + s * (b->v - a->v); k++;
        }
    }
    if (k < 3) return 1;
    want_state(t, prim_mode(flags, textured) | (textured ? 0 : 4));
    for (i = 0; i < k; i++) {
        float q = g_pg_h / out[i].z;
        mkv(&d[i], out[i].x * q + g_pg_ox, out[i].y * q * g_pg_h / 512.0f + g_pg_oy, PG_NEAR / out[i].z, col, out[i].u, out[i].v, t, 1);
    }
    emit_fan(d, k);
    (void)type;
    return 1;
}

/* the four "call AYRenderPrim" sites of 0x4120ca come here: remember its stack frame */
void pg_stub(void) __asm__("_pg_stub");
__asm__(".text\n.globl _pg_stub\n_pg_stub:\n\tmovl %ebp, _g_face_ebp\n\tjmp _AYRenderPrim\n");

static void pg_install(void)
{
    static const DWORD sites[4] = { 0x4123fe, 0x412615, 0x41278e, 0x4128bd };
    int i;
    if (!ini_int("Display", "PreciseModels", 1)) return;
    for (i = 0; i < 4; i++) {
        BYTE c[7] = { 0xe8, 0, 0, 0, 0, 0x90, 0x90 };
        LONG rel = (LONG)((DWORD)pg_stub - (sites[i] + 5));
        memcpy(c + 1, &rel, 4);
        if (*(WORD *)(sites[i] + 1) != 0x15ff) { LOG("precise models: site %08lx differs\n", sites[i]); return; }
        patch_bytes(sites[i], "\x2e\xff\x15\xf0\x04\x77\x00", (const char *)c, 7);
    }
    patch_call(0x411a60, 0x410010, pg_transform);
    LOG("precise models installed\n");
}
