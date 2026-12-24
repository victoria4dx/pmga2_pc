/* The Direct3D layer on a thread of its own: XB_GQ (on where a game says XB_GQ_DEFAULT 1, pmga2; XB_GQ=0 off, XB_GQ=1 on). The user, 2026-12-09: "Move the Direct3D layer to its own
 * thread", then "Go for the full move": both halves, the one that reads the game's calls and the host's Direct3D 11 one.
 *
 * The game's thread keeps everything the game can see, the Direct3D thread gets the rest:
 *  - run here (RUN): the state setters and getters (xb_state.c, split: the getters' copy changes here, the draws' copy goes with the next queued
 *    call as a delta), SetTexture and the other entries that only write the game's device, and the sound entries. No waiting.
 *  - queued (DEFER): binding, viewport, scissor, clears, resolves, tiling and the draws. The part the game can see (the device's words, PM_FRONT in
 *    xb_d3d_pm.h; the viewport's floats) is made here at once, and the call goes to the Direct3D thread, which makes only the kit's part (PM_BACK)
 *    against a copy of the device (the shadow). A queued call answers 0, as all of them do. Blocks the calls point at (often on the game's stack)
 *    are copied into an arena of guest memory first.
 *  - made here after the Direct3D thread has caught up (SYNC): Swap (its present, frame pacing, input and the live commands stay on the game's
 *    thread, and the frame number moves where it did), the device's reset and anything not named here. The shadow is the device again after.
 * The shadow follows the device by delta: at each call that reads it (draws, clears, resolves, tiling, viewport), the 64-byte lines of the ranges
 * below that differ from the copy last sent go with the call. Device writes the game's thread makes outside a call (the translated constant
 * setters 82301620 and 823016f8) reach the Direct3D thread that way. XB_GQ_FULL=1 sends the whole device each time instead, to prove the ranges.
 * The game's own threads take the device in turns (822fb400 and 822fb440), so one queue serves whichever thread holds it.
 *
 * XB_GQ_CHECK=1: each queued call waits for the Direct3D thread to make it, which then compares what it wrote to the shadow with the game's
 * device: a word the kit's part wrote and the game's part did not is logged ("gq check"), as is a queued call whose kit part answered other than 0.
 * XB_GQ_LAG=1: the Direct3D thread waits until a SYNC or a full queue before it starts, so every guest read it makes is as late as it can be.
 * Nearest existing: xb_d3d_cb.h, Too Human's command buffers - recorded and replayed calls on the game's render thread, with the device's
 * constants copied per call; it keeps the game's device for the replay and runs it all on one thread, so neither split applies */
#include <immintrin.h>

#define GQ_DEV 0x10000u           /* the device's size as CreateDevice makes it (xb_d3d_res.h 0x821c6c50) */
#define GQ_RING (16u << 20)       /* the queue, host memory */
#define GQ_ARENA (1u << 20)       /* the copied blocks, guest memory, reused each time the queue is empty */
enum { GQ_RUN, GQ_DEFER, GQ_SYNC };
enum { GQ_F_DELTA = 4, GQ_F_HUD = 8, GQ_F_VIEW = 16 };   /* with GQ_DEFER: the device and states go with it, the HUD's node, the viewport's front */

typedef struct GqRec {
    u32 size, entry, nstate, ndev;   /* size 0: the rest of the ring is skipped. Then nstate pairs of u32 and ndev lines {u64 offset, 64 bytes} */
    u32 hud[2], hdr_at[2];   /* hdr_at: the headers the kit reads at the call (gq_headers), as they were when it was queued, in hdr */
    u64 r[8], s[8];
    f64 f0;
    u8 hdr[2][64];
} GqRec;

static u8 *s_gq_ring;
static volatile LONG64 s_gq_w, s_gq_r;   /* bytes written and read, ever: the ring holds w - r */
static volatile LONG s_gq_sleep, s_gq_busy;
static u32 s_gq_dev, s_gq_shadow, s_gq_arena, s_gq_arena_at;
static u8 *s_gq_mirror;   /* the device as last sent */
static int s_gq_check, s_gq_full, s_gq_lag, s_gq_simd;
static __declspec(thread) u32 t_gq_hud[2];
static volatile LONG s_gq_drain;
static volatile LONG64 s_gq_late, s_gq_late_seen;   /* headers changed between a call's queueing and its making; headers compared */

#pragma comment(lib, "synchronization.lib")   /* WaitOnAddress */

/* The device ranges a queued call may read: the dirty words, the fetch constants and constants, the depth-control word, the render target and
 * depth slots Resolve reads when none is bound, and the device's own colour surface beside them */
static const u32 s_gq_ranges[][2] = {{0x0, 0x40}, {0x480, 0x2780}, {0x2900, 0x2940}, {0x3080, 0x30c0}, {0x39c0, 0x3a00}};

/* The HUD's node for the draw being made (xb_gpu_bind.h): on the Direct3D thread as the game's thread had it when it queued the draw */
u32 xb_d3d_hud_arg(int outer)
{
#ifdef XB_HUD_NODE_FN
    if (t_gq_worker) return t_gq_hud[outer ? 0 : 1];
    return outer ? xb_outer_arg(XB_HUD_NODE_FN) : xb_inner_arg(XB_HUD_NODE_FN);
#else
    (void)outer;
    return 0;
#endif
}

static int gq_class(u32 entry, u32 *label_out)   /* and the kit's label for it (lib_call), kept with it */
{
    static struct { volatile u32 entry; u32 label; int c; } cache[512];
    static SRWLOCK lock = SRWLOCK_INIT;   /* the sound threads come here too: a new entry is put in under it, read without it */
    u32 h = (entry * 2654435761u) >> 23, h0 = h, label, n;
    int c;
    for (n = 0; n < 512u && cache[h].entry; n++, h = (h + 1u) & 511u)
        if (cache[h].entry == entry) return *label_out = cache[h].label, cache[h].c;
    *label_out = label = lib_call(entry);
    switch (label) {
    case 0x82300bf8: case 0x822fb450: case 0x8230b560: case 0x82758c98: case 0x821ce2e8: case 0x821e5990: case 0x82264068:
        c = GQ_RUN; break;
    case 0x822fef08: case 0x822fdea0: case 0x82301a60: case 0x82301858: case 0x822fdf98: case 0x822fe140: case 0x82301c78: case 0x82761d90:
        c = GQ_DEFER; break;   /* pmga2's own (their fronts by t_gq_part 1), SetPredication */
    case 0x821c9bf0: c = GQ_DEFER | GQ_F_DELTA | GQ_F_VIEW; break;
    case 0x82765b00: case 0x821d24b0: case 0x82761f00: case 0x821d0708: c = GQ_DEFER | GQ_F_DELTA; break;
    case 0x821d18f0: case 0x829fcfc0: c = GQ_DEFER | GQ_F_DELTA | GQ_F_HUD; break;
    default:
        c = label >= XB_XACT_BASE && label < XB_XACT_BASE + 0x2000 ? GQ_RUN : !label && xb_state_kind(0, entry) ? GQ_RUN : GQ_SYNC;
    }
    AcquireSRWLockExclusive(&lock);
    for (h = h0, n = 0; n < 512u && cache[h].entry && cache[h].entry != entry; n++) h = (h + 1u) & 511u;
    if (n < 512u && !cache[h].entry) {   /* a full table only misses its cache */
        cache[h].c = c, cache[h].label = label;
        _WriteBarrier();
        cache[h].entry = entry;
    }
    ReleaseSRWLockExclusive(&lock);
    return c;
}

/* The blocks a queued call points at: { the kit's label, the register, its size in bytes (0: 16 times register count) } */
static const struct { u32 label; u8 reg; u16 size; } s_gq_blocks[] = {
    {0x822fef08, 1, 120}, {0x822fdea0, 1, 16}, {0x821c9bf0, 1, 24}, {0x82765b00, 2, 0},
    {0x821d24b0, 2, 16}, {0x821d24b0, 4, 8}, {0x821d24b0, 7, 16}, {0x82761f00, 3, 0}, {0x82761f00, 4, 16}, {0x821d0708, 2, 64}, {0x821d0708, 4, 16},
};

static void gq_worker_step(const GqRec *q);

/* The headers a queued call has the kit read that the console's library reads on the processor at the call: a draw's index buffer (+0x320c) and
 * stream 0's buffer (+0x3224), whose data address, size and width it takes; Resolve's and EndTiling's destination texture. Kept as they are now, and
 * compared when the Direct3D thread makes the call (gq_late counts the ones the game changed in between) */
static void gq_headers(GqRec *q, u32 label, u32 dev, const TcArgs *a)
{
    u32 at[2] = {0, 0}, i;
    if (label == 0x829fcfc0 || label == 0x821d18f0) at[0] = label == 0x829fcfc0 ? rd32(dev + 0x320cu) : 0, at[1] = rd32(dev + 0x3224u);
    else if (label == 0x821d24b0 || label == 0x821d0708) at[0] = (u32)a->r[3];
    for (i = 0; i < 2; i++) {
        q->hdr_at[i] = at[i];
        if (at[i]) memcpy(q->hdr[i], tc_base + at[i], 64);
    }
}

/* SetSurfaces' targets and depth as their headers describe them now, after the block's copy at d (xb_d3d_pm.h pm_surface_as): the game rewrites its
 * tile surfaces' headers for the next pass while the Direct3D thread may still be on this one (frame 2 bound one it found zeroed) */
static void gq_surfaces(u32 blk, u32 d)
{
    u32 k;
    for (k = 0; k < 5; k++) {
        u32 hd = rd32(blk + (k < 4 ? 4u + 4u * k : 0)), o = d + 20u + 20u * k, w, h, type;
        wr32(o, 0);
        if (!hd || find_res(hd)) continue;
        type = header_decode(hd, &w, &h);
        wr32(o, CB_RT_MARK), wr32(o + 4u, w), wr32(o + 8u, type << 16 | (h & 0xFFFFu)), wr32(o + 12u, rd32(hd + 0x1cu)), wr32(o + 16u, rd32(hd + 0x18u));
    }
}

/* Wait until the Direct3D thread has made everything queued */
static void gq_drain(void)
{
    unsigned spins = 0;
    if (s_gq_r == s_gq_w) return;
    InterlockedExchange(&s_gq_drain, 1);
    if (s_gq_sleep) WakeByAddressSingle((void *)&s_gq_w);
    while (s_gq_r != s_gq_w)
        if (++spins < 4096u) _mm_pause();
        else SwitchToThread();
    InterlockedExchange(&s_gq_drain, 0);
}

/* The 64-byte lines of [lo, hi) of the device that differ from the mirror, into out as {offset, line}, the mirror made the device; their count */
static u32 gq_delta_range(u8 *out, u32 lo, u32 hi)
{
    const u8 *d = tc_base + s_gq_dev;
    u32 o, n = 0;
    for (o = lo; o < hi; o += 64u) {
        int diff;
#ifndef XB_NO_AVX512
        if (s_gq_simd == 2) {
            __m512i x = _mm512_loadu_si512(d + o), y = _mm512_loadu_si512(s_gq_mirror + o);
            diff = _mm512_cmpneq_epi64_mask(x, y) != 0;
        } else
#endif
        if (s_gq_simd == 0) {
            diff = memcmp(d + o, s_gq_mirror + o, 64) != 0;
        } else {
            __m256i x0 = _mm256_loadu_si256((const __m256i *)(d + o)), y0 = _mm256_loadu_si256((const __m256i *)(s_gq_mirror + o));
            __m256i x1 = _mm256_loadu_si256((const __m256i *)(d + o + 32)), y1 = _mm256_loadu_si256((const __m256i *)(s_gq_mirror + o + 32));
            __m256i e = _mm256_and_si256(_mm256_cmpeq_epi64(x0, y0), _mm256_cmpeq_epi64(x1, y1));
            diff = _mm256_movemask_epi8(e) != -1;
        }
        if (diff) {
            u64 off = o;
            memcpy(out, &off, 8), memcpy(out + 8, d + o, 64), memcpy(s_gq_mirror + o, d + o, 64);
            out += 72, n++;
        }
    }
    return n;
}

/* Room for need bytes at the ring's write position, waiting for the Direct3D thread where the ring is full */
static u8 *gq_reserve(u32 need)
{
    for (;;) {
        LONG64 w = s_gq_w;
        u32 at = (u32)(w % GQ_RING), tail = GQ_RING - at;
        if (tail < need) {   /* the rest skipped: a record of size 0 says so */
            if (w + tail - s_gq_r > GQ_RING) { gq_drain(); continue; }
            *(u32 *)(s_gq_ring + at) = 0;
            InterlockedExchange64(&s_gq_w, w + tail);
            continue;
        }
        if (w + need - s_gq_r > GQ_RING) { gq_drain(); continue; }
        return s_gq_ring + at;
    }
}

static DWORD WINAPI gq_worker(void *unused)
{
    (void)unused;
    t_gq_worker = 1, t_gq_part = 2;
    for (;;) {
        LONG64 w = s_gq_w, r = s_gq_r;
        if (r == w || (s_gq_lag && !s_gq_drain && w - r < GQ_RING / 2)) {
            unsigned i;
            for (i = 0; i < 20000u && s_gq_w == w && !(s_gq_lag && s_gq_drain); i++) _mm_pause();
            if (s_gq_w != w || (s_gq_lag && s_gq_drain && r != w)) continue;
            InterlockedExchange(&s_gq_sleep, 1);
            if (s_gq_w == w && !(s_gq_lag && s_gq_drain)) WaitOnAddress((void *)&s_gq_w, &w, sizeof w, s_gq_lag ? 1 : INFINITE);
            InterlockedExchange(&s_gq_sleep, 0);
            continue;
        }
        {
            const GqRec *q = (const GqRec *)(s_gq_ring + (u32)(r % GQ_RING));
            LONG64 size = q->size ? q->size : GQ_RING - (u32)(r % GQ_RING);
            if (q->size) gq_worker_step(q);
            InterlockedExchange64(&s_gq_r, r + size);
        }
    }
}

/* One queued call on the Direct3D thread: its states and device lines into the draws' copy and the shadow, then the kit's part of the call */
static void gq_worker_step(const GqRec *q)
{
    const u8 *p = (const u8 *)(q + 1);
    TcArgs a;
    u64 r3 = 0;
    f64 f1 = 0;
    u32 i;
    static u8 before[0x4000];
    static int said;
    if (q->nstate) xb_state_apply((const u32 *)p, q->nstate);
    p += 8u * q->nstate;
    for (i = 0; i < q->ndev; i++, p += 72) {
        u64 off;
        memcpy(&off, p, 8), memcpy(tc_base + s_gq_shadow + (u32)off, p + 8, 64);
    }
    memset(&a, 0, sizeof a);
    memcpy(a.r, q->r, sizeof a.r), memcpy(a.s, q->s, sizeof a.s), a.f[0] = q->f0;
    if ((u32)a.r[0] == s_gq_dev) a.r[0] = s_gq_shadow;
    t_gq_hud[0] = q->hud[0], t_gq_hud[1] = q->hud[1];
    for (i = 0; i < 2; i++)   /* a header the game changed since: read later than the console's library reads it (a late read), counted and logged */
        if (q->hdr_at[i]) {
            s_gq_late_seen++;
            if (memcmp(tc_base + q->hdr_at[i], q->hdr[i], 64)) {
                u32 k = 0;
                while (k < 60u && !memcmp(tc_base + q->hdr_at[i] + k, q->hdr[i] + k, 4)) k += 4;
                if (s_gq_late++ < 40)
                    port_log("gq late: %08x (frame %u) header %08x changed at +%x since the call was queued, %08x now, %08x then\n", q->entry, xb_frame_number(),
                             q->hdr_at[i], k, rd32(q->hdr_at[i] + k), _byteswap_ulong(*(const u32 *)(q->hdr[i] + k)));
            }
        }
    if (s_gq_check) memcpy(before, tc_base + s_gq_shadow, sizeof before);
    lib_entry(q->entry, &a, &r3, &f1);
    if (s_gq_check) {   /* the game's thread waits meanwhile (gq_call), so its device holds still */
        const u32 *b = (const u32 *)before, *s = (const u32 *)(tc_base + s_gq_shadow), *d = (const u32 *)(tc_base + s_gq_dev);
        for (i = 0; i < sizeof before / 4u; i++)
            if (s[i] != b[i] && s[i] != d[i] && said < 200)
                said++, port_log("gq check: %08x (frame %u) wrote device +%x = %08x, the game's device has %08x\n", q->entry, xb_frame_number(), 4u * i,
                                 _byteswap_ulong(s[i]), _byteswap_ulong(d[i]));
        if (r3 && said < 200) said++, port_log("gq check: %08x (frame %u) answered %llx, the game was given 0\n", q->entry, xb_frame_number(), (unsigned long long)r3);
    }
}

static void gq_start(u32 dev)
{
    const char *e = getenv("XB_GQ_CHECK");
    s_gq_check = e && e[0] == '1';
    s_gq_full = (e = getenv("XB_GQ_FULL")) && e[0] == '1';
    s_gq_lag = (e = getenv("XB_GQ_LAG")) && e[0] == '1';
    s_gq_simd = host_simd();
    xb_gpu_ready();   /* the window is this thread's, as without the queue: the game's thread presents it and pumps its messages */
    s_gq_ring = (u8 *)VirtualAlloc(NULL, GQ_RING + 4096u, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    s_gq_mirror = (u8 *)VirtualAlloc(NULL, GQ_DEV, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    s_gq_shadow = xb_alloc_top(GQ_DEV), s_gq_arena = xb_alloc_top(GQ_ARENA), s_gq_arena_at = 0;   /* not xb_alloc: the game's blocks keep their addresses */
    s_gq_dev = dev;
    memcpy(tc_base + s_gq_shadow, tc_base + dev, GQ_DEV), memcpy(s_gq_mirror, tc_base + dev, GQ_DEV);
    xb_state_split(1);
    {
        HANDLE t = CreateThread(NULL, 1u << 20, gq_worker, NULL, 0, NULL);
        if (!t) xb_stop("d3d_gq", "the Direct3D thread could not be made", GetLastError());
        SetThreadDescription(t, L"Direct3D (XB_GQ)");
        CloseHandle(t);
    }
    port_log("d3d queue: the Direct3D layer on its own thread (XB_GQ=1), device %08x, shadow %08x%s%s%s\n", dev, s_gq_shadow, s_gq_check ? ", XB_GQ_CHECK" : "",
             s_gq_full ? ", XB_GQ_FULL" : "", s_gq_lag ? ", XB_GQ_LAG" : "");
}

/* After a call made here: the Direct3D thread's copies are the game's again */
static void gq_resync(void)
{
    memcpy(tc_base + s_gq_shadow, tc_base + s_gq_dev, GQ_DEV), memcpy(s_gq_mirror, tc_base + s_gq_dev, GQ_DEV);
}

/* xb_lib_entry's hook: -1 for a call made here as before (RUN, or the queue off), else the call's answer */
static int gq_call(u32 target, const TcArgs *a, u64 *r3, f64 *f1)
{
    static u32 pairs[2u * (XB_RS_COUNT + XB_SAMPLERS * XB_SS_COUNT)];
    int c, r;
    LONG tid, was;
    u32 dev = (u32)a->r[0], label, k, nst, need, ndev = 0, i;
    GqRec *q;
    if (s_gq < 0) {
        const char *e = getenv("XB_GQ");
#ifndef XB_GQ_DEFAULT
#define XB_GQ_DEFAULT 0   /* a game's xb_game.h turns it on where it is proven (pmga2) */
#endif
        s_gq = e && e[0] ? e[0] == '1' : XB_GQ_DEFAULT;
        if (!s_gq) return -1;
    }
    c = gq_class(target, &label);
    if (c == GQ_RUN) return -1;
    if (!s_gq_dev) {   /* the first queued call names the device */
        if (c == GQ_SYNC || !dev) return -1;
        gq_start(dev);
    }
    tid = (LONG)GetCurrentThreadId(), was = s_gq_busy;   /* the game's threads take the device in turns; a call made inside a SYNC one is this thread's */
    if (was && was != tid) xb_stop("d3d_gq", "two threads queue Direct3D calls at once", target);
    s_gq_busy = tid;
    if (c == GQ_SYNC || dev != s_gq_dev) {   /* made here, once the Direct3D thread has caught up, with the draws' states as the game has them */
        gq_drain();
        nst = xb_state_delta(pairs);
        xb_state_apply(pairs, nst);
        s_gq_arena_at = 0;
        r = lib_entry(target, a, r3, f1);
        gq_resync();
        if (label == 0x821ce2f0 && xb_frame_number() % 600u == 0)   /* after Swap, every 600 frames */
            port_log("d3d queue: frame %u, %lld headers compared at their calls, %lld changed since the call was queued\n", xb_frame_number(), s_gq_late_seen, s_gq_late);
        s_gq_busy = was;
        return r;
    }
    if (label == 0x82301a60 || label == 0x82301858 || label == 0x822fdf98 || label == 0x822fe140 || label == 0x82301c78 || label == 0x822fef08 ||
        label == 0x822fdea0) {   /* pmga2's own: the device's words here (t_gq_part 1) */
        u64 ignored;
        t_gq_part = 1, lib_entry(target, a, &ignored, f1), t_gq_part = 0;
    }
    if (c & GQ_F_VIEW) {   /* SetViewport's floats in the device, as the case writes them from the block (xb_d3d_res.h 0x821c9bf0) */
        u32 v = (u32)a->r[1], w;
        float f[6];
        for (k = 0; k < 4; k++) f[k] = (float)rd32(v + 4u * k);
        w = rd32(v + 16), memcpy(&f[4], &w, 4), w = rd32(v + 20), memcpy(&f[5], &w, 4);
        view_to_device(dev, f);
    }
    nst = c & GQ_F_DELTA ? xb_state_delta(pairs) : 0;
    need = (u32)sizeof(GqRec) + 8u * nst;
    if (c & GQ_F_DELTA) need += s_gq_full ? 72u * (GQ_DEV / 64u) : 72u * ((0x40u + 0x2300u + 3u * 0x40u) / 64u);
    q = (GqRec *)gq_reserve(need);
    q->entry = target, q->nstate = nst;
    memcpy(q->r, a->r, sizeof q->r), memcpy(q->s, a->s, sizeof q->s), q->f0 = a->f[0];
    q->hud[0] = q->hud[1] = 0;
    gq_headers(q, label, dev, a);
#ifdef XB_HUD_NODE_FN
    if (c & GQ_F_HUD) xb_outer_inner_arg(XB_HUD_NODE_FN, &q->hud[0], &q->hud[1]);
#endif
    for (i = 0; i < sizeof s_gq_blocks / sizeof s_gq_blocks[0]; i++) {   /* the blocks it points at, copied */
        u32 at = (u32)a->r[s_gq_blocks[i].reg], n;
        if (s_gq_blocks[i].label != label || !at) continue;
        n = s_gq_blocks[i].size ? s_gq_blocks[i].size : 16u * (u32)a->r[1 + (label == 0x82761f00)];
        if (n > 0x10000u) n = 0x10000u;
        if (s_gq_arena_at + n > GQ_ARENA) {   /* the arena full: emptied once the queue is */
            gq_drain();
            s_gq_arena_at = 0;
        }
        memcpy(tc_base + s_gq_arena + s_gq_arena_at, tc_base + at, n);
        q->r[s_gq_blocks[i].reg] = s_gq_arena + s_gq_arena_at;
        if (label == 0x822fef08) gq_surfaces(at, s_gq_arena + s_gq_arena_at);
        s_gq_arena_at += (n + 15u) & ~15u;
    }
    if (nst) memcpy(q + 1, pairs, 8u * nst);
    if (c & GQ_F_DELTA) {
        u8 *out = (u8 *)(q + 1) + 8u * nst;
        if (s_gq_full) ndev = gq_delta_range(out, 0, GQ_DEV);
        else
            for (k = 0; k < sizeof s_gq_ranges / sizeof s_gq_ranges[0]; k++) ndev += gq_delta_range(out + 72u * ndev, s_gq_ranges[k][0], s_gq_ranges[k][1]);
    }
    q->ndev = ndev;
    q->size = ((u32)sizeof(GqRec) + 8u * nst + 72u * ndev + 7u) & ~7u;
    InterlockedExchange64(&s_gq_w, s_gq_w + q->size);   /* a full barrier: the record before the position, and the sleep flag read after it */
    if (s_gq_sleep) WakeByAddressSingle((void *)&s_gq_w);
    if (s_gq_check) gq_drain();
    s_gq_busy = was;
    *r3 = 0;
    return 1;
}
