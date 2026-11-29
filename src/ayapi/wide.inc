/* ------------------------------------------------------------------ widescreen (Hor+)
 * The game keeps rendering into its 512x384 frame, but the 3D projection's horizontal scale
 * (fild [width] / 320 at 0x418803, and the smoke-sprite size at 0x4198f6) is made to read
 * g_proj_w instead of the real width, so a 16:9 field of view is squeezed into 512 pixels.
 * Frames that contain the 3D race view are then stretched to the full screen width
 * (menus and pictures stay 4:3). The GPU road is extrapolated to the wider view.
 * HUD textures (loaded from hud.pla) are un-stretched in rect_draw. */
int g_proj_w = 512;            /* referenced by patched game code: must stay a plain global */

typedef int (__cdecl *PLOADPLA)(int, const char *, const char *);
static int __cdecl hud_load_wrap(int a, const char *pla, const char *dir)
{
    int r;
    g_loading_hud = 1;
    r = ((PLOADPLA)0x45ebc5)(a, pla, dir);
    g_loading_hud = 0;
    return r;
}

/* view-plane culling of cars (0x41e31f) and scenery objects (0x41dda6) uses the original 4:3
   frustum, so things in the extra widescreen area blink out: drop the four plane tests
   (the near/behind-camera test stays; off-screen polygons are clipped by the GPU) */
static const struct { DWORD addr; const char *bytes; } g_cull_jumps[] = {
    { 0x41e4a4, "\x0f\x8c\xc4\x01\x00\x00" },
    { 0x41e4ad, "\x0f\x8c\xbb\x01\x00\x00" },
    { 0x41e4b6, "\x0f\x8c\xb2\x01\x00\x00" },
    { 0x41e4be, "\x0f\x8f\xaa\x01\x00\x00" },
    { 0x41df2c, "\x0f\x8c\x1f\x01\x00\x00" },
    { 0x41df34, "\x0f\x8f\x17\x01\x00\x00" },
    { 0x41df3d, "\x0f\x8c\x0e\x01\x00\x00" },
    { 0x41df45, "\x0f\x8f\x06\x01\x00\x00" },
};

static void wide_install(void)
{
    BYTE ins[6];
    DWORD a = (DWORD)&g_proj_w;
    float aspect;
    unsigned i;
    if (!cfg_wide || g_scr_h <= 0) return;
    aspect = (float)g_scr_w / (float)g_scr_h;
    if (aspect <= 4.0f / 3.0f + 0.01f) { cfg_wide = 0; return; }
    g_wide_k = (4.0f / 3.0f) / aspect;
    g_proj_w = (int)(512.0f * g_wide_k + 0.5f);
    ins[0] = 0xdb; ins[1] = 0x05; memcpy(ins + 2, &a, 4);
    patch_bytes(0x418803, "\xdb\x05\x68\x1f\x53\x00", (const char *)ins, 6);
    patch_call(0x432e14, 0x45ebc5, hud_load_wrap);
    patch_bytes(0x4198f6, "\xdb\x05\x68\x1f\x53\x00", (const char *)ins, 6);
    for (i = 0; i < sizeof g_cull_jumps / sizeof g_cull_jumps[0]; i++)
        patch_bytes(g_cull_jumps[i].addr, g_cull_jumps[i].bytes, "\x90\x90\x90\x90\x90\x90", 6);
    {
        /* near test "depth < 0xc1 - radius -> skip" (scenery 0x41dfd5/0x41e01a, cars 0x41e4c4):
           objects beside the camera with their centre level with/behind it are now partly
           visible at the screen edges, so allow them further back */
        int nb = ini_int("Display", "NearBias", 2000);
        if (nb) {
            int c = 0xc1 - nb;
            BYTE mov[5] = { 0xb8 };
            memcpy(mov + 1, &c, 4);
            patch_bytes(0x41dfd5, "\xb8\xc1\x00\x00\x00", (const char *)mov, 5);
            patch_bytes(0x41e01a, "\xb8\xc1\x00\x00\x00", (const char *)mov, 5);
            patch_bytes(0x41e4c4, "\xb8\xc1\x00\x00\x00", (const char *)mov, 5);
        }
    }
    {
        /* near limit (depth 0x182) for two scenery object types - debug override via ini */
        int lim = ini_int("Debug", "SceneryNear", 0x182);
        BYTE imm[6] = { 0x81, 0xf9 };
        memcpy(imm + 2, &lim, 4);
        if (lim != 0x182) {
            patch_bytes(0x41df70, "\x81\xf9\x82\x01\x00\x00", (const char *)imm, 6);
            patch_bytes(0x41dfaf, "\x81\xf9\x82\x01\x00\x00", (const char *)imm, 6);
        }
    }
    LOG("widescreen: aspect %.3f, projection width %d (k %.3f)\n", aspect, g_proj_w, g_wide_k);
}
