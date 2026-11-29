/* ------------------------------------------------------------------ 60 fps frame interpolation
 *
 * The game latches one "game frame" every 3 ticks of a 14 ms multimedia timer (23.8 Hz) and
 * steps the simulation once per game frame (0x419fc4).  The draw call (0x41a1a6) already
 * extrapolates cars and the chase camera by k = ticks since the latch ([0x479f63], "x*k/3").
 *
 * We patch those "/3" divisors to "/48" so k is in 1/16 ticks, and after every real draw we keep
 * re-running the draw with k = exact time since the latch until the next game frame is due.
 * Game memory (data + bss) is saved before and restored after every extra draw so camera smoothing,
 * HUD counters etc. still advance only once per game frame.  The timer callback is serialised
 * with the extra draws so the restore can never wipe a tick's writes.
 */
#define DG_LO   0x470000u
#define DG_SIZE 0x10800u
#define BSS_LO  0x490000u
#define BSS_SZ  0x2d2000u
#define K_ADDR  ((volatile int *)0x479f63)
#define WIDX    ((volatile short *)0x47c151)    /* frame queue write index (timer) */

typedef void (__cdecl *PFV)(void);
typedef int (__cdecl *PPEND)(int);

static CRITICAL_SECTION g_tick_cs;
static int g_tick_cs_ok;
static LPTIMECALLBACK g_game_tcb;
static UINT g_tick_ms = 14;
static volatile LONGLONG g_latch_qpc;            /* time of the last frame latch */
static BYTE *g_memsave;
static unsigned g_extra_frames;

static void CALLBACK tick_wrap(UINT id, UINT msg, DWORD_PTR user, DWORD_PTR d1, DWORD_PTR d2)
{
    short before;
    EnterCriticalSection(&g_tick_cs);
    before = *WIDX;
    g_game_tcb(id, msg, user, d1, d2);
    if (*WIDX != before) {
        LARGE_INTEGER now;
        QueryPerformanceCounter(&now);
        g_latch_qpc = now.QuadPart;
    }
    LeaveCriticalSection(&g_tick_cs);
}

typedef MMRESULT (WINAPI *PTSE)(UINT, UINT, LPTIMECALLBACK, DWORD_PTR, UINT);
static PTSE real_timeSetEvent;
static MMRESULT WINAPI hook_timeSetEvent(UINT delay, UINT res, LPTIMECALLBACK cb, DWORD_PTR user, UINT flags)
{
    if (cfg_interp && cb == (LPTIMECALLBACK)0x41aefc && !(flags & (TIME_CALLBACK_EVENT_SET | TIME_CALLBACK_EVENT_PULSE))) {
        g_game_tcb = cb;
        g_tick_ms = delay ? delay : 14;
        cb = tick_wrap;
        LOG("game timer wrapped (%u ms)\n", delay);
    }
    return real_timeSetEvent(delay, res, cb, user, flags);
}

static void mem_save(BYTE *b)
{
    memcpy(b, (void *)DG_LO, DG_SIZE);
    memcpy(b + DG_SIZE, (void *)BSS_LO, BSS_SZ);
}

static void mem_load(const BYTE *b)
{
    memcpy((void *)DG_LO, b, DG_SIZE);
    memcpy((void *)BSS_LO, b + DG_SIZE, BSS_SZ);
}

/* k in 1/16 ticks for "now": the game renders one tick ahead of the latch (k = 3 - countdown = 1) */
static int current_k16(void)
{
    LARGE_INTEGER now;
    double ticks;
    int k;
    if (!g_qpf.QuadPart) QueryPerformanceFrequency(&g_qpf);
    QueryPerformanceCounter(&now);
    ticks = (double)(now.QuadPart - g_latch_qpc) * 1000.0 / ((double)g_qpf.QuadPart * g_tick_ms);
    k = (int)(16.0 * (1.0 + ticks) + 0.5);
    if (k < 16) k = 16;
    if (k > 64) k = 64;
    return k;
}

static void trace_frame(char kind, int k16)
{
    LARGE_INTEGER now;
    int pl = *(BYTE *)0x47c1c1;
    QueryPerformanceCounter(&now);
    LOG("%c t=%.1f k=%d ang %d %d %d cam %ld %ld %ld car %d %ld %ld\n", kind, (double)now.QuadPart * 1000.0 / g_qpf.QuadPart, k16,
        *(short *)0x539e7e & 0xfff, *(short *)0x539e80 & 0xfff, *(short *)0x539e82 & 0xfff,
        *(long *)0x539e0e, *(long *)0x539e12, *(long *)0x539e16,
        *(short *)(0x530688 + pl * 316), *(long *)(0x53068c + pl * 316), *(long *)(0x530694 + pl * 316));
}

/* note: car orientation is baked into world-space vertices during the simulation step (the
   matrices at car+20 / car+50 are not read by the draw), so cars rotate at the game rate. */

static void __cdecl hook_race_render(void)
{
    int k16, last;
    if (!cfg_interp || !g_game_tcb || !g_dev) {
        int k = *K_ADDR;
        if (cfg_interp) *K_ADDR = k * 16;   /* divisors are patched: keep the original meaning */
        ((PFV)0x41a1a6)();
        return;
    }
    if (!g_memsave) g_memsave = malloc(DG_SIZE + BSS_SZ);
    g_race_frames = 1;

    /* the real draw for this game frame */
    k16 = current_k16();
    *K_ADDR = k16;
    ((PFV)0x41a1a6)();
    if (cfg_log >= 2) trace_frame('R', k16);
    last = k16;

    /* extra draws until the next game frame is latched */
    for (;;) {
        ((PFV)0x41b138)();                         /* message pump (blocks while minimised) */
        if (((PPEND)0x4356b3)(0) & 0xffff) break;  /* next game frame is waiting */
        k16 = current_k16();
        if (k16 - last < 4) { Sleep(0); continue; }
        EnterCriticalSection(&g_tick_cs);
        if (((PPEND)0x4356b3)(0) & 0xffff) { LeaveCriticalSection(&g_tick_cs); break; }
        k16 = current_k16();
        mem_save(g_memsave);
        *K_ADDR = k16;
        g_interp = 1;
        ((PFV)0x41a1a6)();
        g_interp = 0;
        if (cfg_log >= 2) trace_frame('x', k16);
        mem_load(g_memsave);
        LeaveCriticalSection(&g_tick_cs);
        if (g_present_pending) { g_present_pending = 0; present_front(); g_extra_frames++; }
        last = k16;
    }
    g_race_frames = 0;
}

/* "x*k/3" divisor constants (mov r32, 3) that scale the tick offset k */
static const DWORD k_divisor_sites[] = {
    0x41a23f,                                   /* race draw: car positions */
    0x436a52, 0x436aa3, 0x436afc, 0x436b4d,   /* chase camera */
    0x4418fa, 0x441d39,                          /* start-of-race camera moves */
    0x41b6b3, 0x41b741, 0x41b771,                /* replay */
    0x420ee5, 0x42103a,                          /* attract demo */
};

static void interp_install(void)
{
    unsigned i;
    void *p;
    if (!cfg_interp) return;
    InitializeCriticalSection(&g_tick_cs);
    g_tick_cs_ok = 1;
    for (i = 0; i < sizeof k_divisor_sites / sizeof k_divisor_sites[0]; i++)
        patch_bytes(k_divisor_sites[i] + 1, "\x03\x00\x00\x00", "\x30\x00\x00\x00", 4);
    patch_call(0x41a5df, 0x41a1a6, hook_race_render);   /* race loop */
    patch_call(0x41a51f, 0x41a1a6, hook_race_render);   /* pre-race intro loop */
    if ((p = patch_iat(GetModuleHandleA(NULL), "WINMM.dll", "timeSetEvent", hook_timeSetEvent))) real_timeSetEvent = p;
    if (!real_timeSetEvent) real_timeSetEvent = (PTSE)GetProcAddress(LoadLibraryA("winmm.dll"), "timeSetEvent");
    LOG("interpolation installed\n");
}
