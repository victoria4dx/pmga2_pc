/* xb_gpu.c: how far the host GPU may fall behind the game (one translation unit with xb_gpu.c; here for the 400-line cap).
 * Nearest existing: xb_gpu_time.h - the same kind of query ring at the end of each frame, for timing only.
 *
 * Why (the user's play log, 2026-12-09, 7680x2160 HDR, unlimited rate, vsync off): the game made 230-270 frames a second
 * while 3.6-3.8 were presented, the gap between two shown frames 300-415 ms and each Present under 2 ms (the Pacopolis
 * board, the world map, the plaza, Cyli Skies). Where the GPU is the slower side, nothing held the game back: a frame the
 * swap chain could not take was dropped (base/present.c), its draws were still sent, and the driver queued them until its
 * own buffers filled, some 300 ms of work. A Present then finishes only once the GPU reaches it, so the swap chain's
 * latency count came back about three times a second and every other frame was drawn and thrown away.
 *
 * Now each frame ends with an event query, and a frame waits here until no more than XB_GPU_AHEAD (2 unless set) earlier
 * frames are still unfinished on the GPU: the game runs at the GPU's rate where that is slower, and the frames it makes are
 * the frames shown. XB_GPU_AHEAD=0 turns the wait off (the old way) and only measures. The 5 s "d3d frames" line gives the
 * deepest and the mean number of frames in flight and the time waited. */
#define GA_RING 32u
static ID3D11Query *s_ga[GA_RING];
static unsigned s_ga_end, s_ga_old;   /* queries ended, and the oldest not yet seen finished */
static unsigned s_ga_most, s_ga_frames, s_ga_waits;
static double s_ga_depth_sum, s_ga_wait_ms, s_ga_wait_most;

static int gpu_ahead_max(void)
{
    static int n = -1;
    if (n < 0) {
        const char *e = getenv("XB_GPU_AHEAD");
        n = e && e[0] ? atoi(e) : 2;
        if (n < 0) n = 0;
        if (n > (int)GA_RING - 2) n = (int)GA_RING - 2;
        port_log("d3d host: the GPU may fall %d frame(s) behind the game%s\n", n, n ? "" : " or more (XB_GPU_AHEAD=0: not held back, measured only)");
    }
    return n;
}

static int ga_done(unsigned i, int flush)
{
    BOOL d = FALSE;
    return ID3D11DeviceContext_GetData(s_ctx, (ID3D11Asynchronous *)s_ga[i % GA_RING], &d, sizeof d, flush ? 0u : D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK && d;
}

static void gpu_ahead_frame(void)   /* at the end of each frame, after its Present */
{
    D3D11_QUERY_DESC q;
    unsigned k, depth;
    int most = gpu_ahead_max();
    while (s_ga_old < s_ga_end && ga_done(s_ga_old, 0)) s_ga_old++;
    if (s_ga_end - s_ga_old >= GA_RING) {   /* only with XB_GPU_AHEAD=0: the ring is full of unfinished frames; this one is not marked */
        s_ga_depth_sum += GA_RING, s_ga_frames++;
        if (GA_RING > s_ga_most) s_ga_most = GA_RING;
        return;
    }
    k = s_ga_end % GA_RING;
    if (!s_ga[k]) {
        memset(&q, 0, sizeof q);
        q.Query = D3D11_QUERY_EVENT;
        if (FAILED(ID3D11Device_CreateQuery(s_dev, &q, &s_ga[k]))) return;
    }
    ID3D11DeviceContext_End(s_ctx, (ID3D11Asynchronous *)s_ga[k]);
    s_ga_end++;
    depth = s_ga_end - s_ga_old;
    s_ga_depth_sum += depth, s_ga_frames++;
    if (depth > s_ga_most) s_ga_most = depth;
    if (most && depth > (unsigned)most) {
        LARGE_INTEGER t0, t1, hz;
        int first = 1;
        QueryPerformanceCounter(&t0);
        while (s_ga_end - s_ga_old > (unsigned)most) {
            if (ga_done(s_ga_old, first)) { s_ga_old++; continue; }
            first = 0;   /* one flush sends this frame's draws; after that only asked */
            SwitchToThread();
        }
        QueryPerformanceCounter(&t1), QueryPerformanceFrequency(&hz);
        {
            double ms = (double)(t1.QuadPart - t0.QuadPart) * 1000.0 / (double)hz.QuadPart;
            s_ga_wait_ms += ms, s_ga_waits++;
            if (ms > s_ga_wait_most) s_ga_wait_most = ms;
        }
    }
}

static void gpu_ahead_line(char *out, size_t n)   /* for the 5 s line, then counted afresh */
{
    out[0] = 0;
    if (!s_ga_frames) return;
    sprintf_s(out, n, ", GPU behind up to %u frame(s) (mean %.1f), waited for it in %u frame(s), %.1f ms in all (longest %.1f)",
              s_ga_most, s_ga_depth_sum / s_ga_frames, s_ga_waits, s_ga_wait_ms, s_ga_wait_most);
    s_ga_most = 0, s_ga_frames = 0, s_ga_waits = 0, s_ga_depth_sum = 0, s_ga_wait_ms = 0, s_ga_wait_most = 0;
}
