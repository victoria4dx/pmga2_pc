/* xb_gpu.c: 3D output, each eye drawn in runs (one translation unit with it).
 *
 * Until 2026-12-23 every draw was made for one eye and then for the other, so the host's targets changed about once a draw: 1,679 times a frame
 * in pmga2's Just Chillin'. At 7680x2160 a 2D frame there took the GPU 4.9 ms and a 3D one 15.5, 5.7 more than two 2D frames. Now the left eye's
 * draws go to the immediate context as they are made, and the right eye's are recorded on a deferred context (a Direct3D 11 command list), which
 * is executed at the next join: the left eye's run, then the right eye's.
 *
 * What keeps the picture the same:
 * - The right eye's draws write only its own twins, and their order among themselves is kept.
 * - What both eyes read (the shadow maps, the art) is not changed between a right-eye draw's recording and its execution: er_join comes first
 *   at a draw only one eye makes, a clear, a resolve, a texture's upload, a readback and the frame's showing.
 * - The constants and the vertices are written to the rings on the immediate context, never on the list. A ring's memory is replaced only when it
 *   wraps (a discard), and a wrap joins first; room for both eyes is made before the left eye's draw, so none comes in the middle of a draw.
 * - Each context has its own state filter (xb_gpu_filter.h s_sf) and kit registers (xb_gpu_ring.h).
 * Needs the constant ring (XB_CB_RING) and a driver with command lists of its own: the runtime's stand-in for them loses a constant buffer's
 * change of offset (Microsoft's note on *SetConstantBuffers1). XB_EYE_RUNS=0, or without those: draw by draw, as before. XB_EYE_RUNS=alt goes
 * from one to the other every 600 frames, for a comparison at one spot.
 * Nearest existing: xb_gpu_stereo.h, the twins and the eyes' cameras, which this only changes the order of; it is at the 400-line cap's half,
 * and this part is about contexts, not cameras */

static ID3D11DeviceContext1 *s_ctx1;   /* xb_gpu_ring.h's */
static int cb_ring_on(void);
static ID3D11DeviceContext *s_er_ctx;          /* the right eye's list being recorded */
static ID3D11DeviceContext1 *s_er_ctx1, *s_er_ictx1;
static unsigned s_er_n;                        /* its draws since the last join */
static unsigned s_er_draws, s_er_joins, s_er_frames;
static struct { const char *why; unsigned n; } s_er_why[12];

static int er_make(void)
{
    const char *e = getenv("XB_EYE_RUNS");
    D3D11_FEATURE_DATA_THREADING t;
    HRESULT h;
    if (e && e[0] == '0') { port_log("d3d host: 3D output: the eyes drawn draw by draw (XB_EYE_RUNS=0)\n"); return 0; }
    memset(&t, 0, sizeof t);
    ID3D11Device_CheckFeatureSupport(s_dev, D3D11_FEATURE_THREADING, &t, sizeof t);
    if (!cb_ring_on() || !set_filter_on() || !t.DriverCommandLists) {
        port_log("d3d host: 3D output: the eyes drawn draw by draw (%s)\n", t.DriverCommandLists ? "the constant ring or the state filter is off" : "the driver has no command lists");
        return 0;
    }
    if (FAILED(h = ID3D11Device_CreateDeferredContext(s_dev, 0, &s_er_ctx)) || FAILED(h = ID3D11DeviceContext_QueryInterface(s_er_ctx, &IID_ID3D11DeviceContext1, (void **)&s_er_ctx1))) {
        port_log("d3d host: 3D output: the eyes drawn draw by draw (no deferred context, %08lx)\n", (unsigned long)h);
        return 0;
    }
    s_er_ictx1 = s_ctx1;
    port_log("d3d host: 3D output: each eye drawn in runs, the right eye's recorded on a list of its own (XB_EYE_RUNS=0: draw by draw)\n");
    return e && e[0] == 'a' ? 2 : 1;
}
static int s_er_on = -1, s_er_now;
static int er_on(void)
{
    if (s_er_on < 0) s_er_now = s_er_on = er_make();
    return s_er_now;
}

/* a frame shown: XB_EYE_RUNS=alt's stretches, each one's frames a second in the log (its first 60 frames left out) */
static void er_frame(void)
{
    static u64 at;
    static unsigned f0;
    er_join("the frame shown"), s_er_frames++;
    if (s_er_on != 2) return;
    if (s_frames % 600u == 60u) at = host_ticks(1000000u), f0 = s_frames;
    if (s_frames % 600u) return;
    if (at && s_frames > f0) port_log("3D runs %s: %.2f ms a frame over %u\n", s_er_now ? "on" : "off", (double)(host_ticks(1000000u) - at) * 0.001 / (s_frames - f0), s_frames - f0);
    s_er_now = s_er_now ? 0 : 2;
}

/* The context, its filter and its kit registers the next calls go to: 0 the immediate, 1 the right eye's list */
static void er_side(int right)
{
    s_er_side = right;
    s_ctx = right ? s_er_ctx : s_ictx, s_ctx1 = right ? s_er_ctx1 : s_er_ictx1;
    s_sfp = &s_sf_of[right];
}

/* The right eye's recorded draws executed, before something they read changes or something reads what they write */
static void er_join(const char *why)
{
    ID3D11CommandList *l = 0;
    HRESULT h;
    unsigned i;
    if (!s_er_n) return;
    if (s_er_side) {   /* never: a join in the middle of the right eye's draw */
        static int said;
        if (!said++) port_log("d3d host: 3D output: a join while the right eye's draw is recorded (%s): not made\n", why);
        return;
    }
    s_er_n = 0, s_er_joins++;
    for (i = 0; i < 11 && s_er_why[i].why && strcmp(s_er_why[i].why, why); i++) {}
    s_er_why[i].why = why, s_er_why[i].n++;
    if (SUCCEEDED(h = ID3D11DeviceContext_FinishCommandList(s_er_ctx, FALSE, &l))) {
        ID3D11DeviceContext_ExecuteCommandList(s_ictx, l, TRUE);   /* the immediate context's states come back, so its filter still holds */
        ID3D11CommandList_Release(l);
    } else {
        static int said;
        if (!said++) port_log("d3d host: 3D output: the right eye's list was not made (%08lx)\n", (unsigned long)h);
    }
    memset(&s_sf_of[1], 0, sizeof s_sf_of[1]);   /* the list's context begins again with nothing bound */
}

/* The 5 s line's part: joins a frame and what they were for */
static void er_line(char *s, size_t n)
{
    unsigned i;
    int at;
    s[0] = 0;
    if (!s_er_joins || !s_er_frames) return;
    at = sprintf_s(s, n, ", 3D runs %.1f a frame of %.0f draws (", (double)s_er_joins / s_er_frames, (double)s_er_draws / s_er_joins);
    for (i = 0; i < 12 && s_er_why[i].why; i++) {
        if (at > 0 && (size_t)at + 60 < n) at += sprintf_s(s + at, n - at, "%s%s %.1f", i ? ", " : "", s_er_why[i].why, (double)s_er_why[i].n / s_er_frames);
        s_er_why[i].n = 0;
    }
    if (at > 0 && (size_t)at + 2 < n) sprintf_s(s + at, n - at, ")");
    s_er_draws = s_er_joins = s_er_frames = 0;
}
