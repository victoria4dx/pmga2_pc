/* xb_gpu.c: the 3D output's automatic convergence. One translation unit with it.
 *
 * The user, 2026-12-20: "Implement an automatic convergence adjustment option that can be enabled for the game's 3D mode to automatically adjust the
 * convergence levels when the camera shifts perspective, cutscenes, etc." The option stereo-auto-convergence (base/present_stereo.c), off unless turned on.
 *
 * What is measured: the game resolves its depth into a texture for the passes that turn a pixel back into a point, and their matrix says what a depth
 * is in the camera's units (xb_gpu_stereo.h st_fix_unproject). After each shown frame that texture is sampled at 64x36 points and read back a frame
 * or more later, when the GPU is done (never waited for). A frame without them (a menu, a movie, a loading screen) leaves the number as it is.
 * The rule (ac_target), from the recorded intro cutscene, hub, level select and a level, 2026-12-20:
 * - the subject is the distance that the nearest 30% of the picture lies within, the middle counting most (a bell over the middle of the picture);
 * - what is near may not come far out of the screen: the plane is at most at 1.5 times the distance of the nearest 0.3% of a 16:9 picture (7 of its
 *   points) in the middle of the view (a 4:3 picture's width) or by a crosshair, and at most at twice that of the nearest 2% anywhere. Until
 *   2026-12-23 only the second: in the flying levels the player's own copter covers less than 2%, so the plane went to the buildings (122 units, the
 *   copter at 45) and the copter hung out of the screen by 8% of the picture's width, past what the eyes can join. Not 0.3% anywhere: at 32:9 a
 *   ledge at the picture's edge took the screen, and the player's character went behind it.
 *   A character close to the camera pulls the screen to itself, a distant view pushes it away.
 * The subject then takes the place of the 16 units that convergence 50 means, so the player's number still counts: 50 puts the subject at the screen,
 * 60 (and Alt+Up) twice as far, more of the picture out of the screen, less (Alt+Down) pushes the picture in.
 * Over time (ac_measure): a cut (40% of the picture's middle changed its distance by a third at once: 66% to 100% at each cut recorded, 2% and less
 * otherwise) goes straight to the new number, and so does what follows in the next 0.2 s (a fade's or wipe's frames); else the number is
 * eased to with a time constant of 0.4 s, and only once it is off by 8%, so it does not breathe while the player walks.
 * After a cut the first frame or two are still drawn with the old number: the new view's depths are known only once it was drawn.
 * The same measurement serves two more (2026-12-23): how deep the view goes, for the depth setting (s_ac_deep: the farthest thing, all but 2% of the picture
 * nearer than it, has this share of the shift at infinity; eased and cut as the subject is), and what lies under the HUD (xb_gpu_eyehud.h).
 * XB_AUTOCONV_DUMP=FILE: each measurement (frame, matrix, shape, 64x36 depths as floats); XB_AUTOCONV_LOG=1: each cut and, twice a second, the numbers.
 * Nearest existing: xb_gpu_dlss_cam.h (the camera's motion, from two frames' matrices) - it knows how the camera moved, not how far away things are. */
#define AC_W 64
#define AC_H 36
#define AC_RING 4
typedef struct { ID3D11Texture2D *st; int busy; float i0, i1, ar; unsigned frame; } AcRead;
static AcRead s_ac_ring[AC_RING];
static unsigned s_ac_put, s_ac_get;
static ID3D11Texture2D *s_ac_rt;
static ID3D11RenderTargetView *s_ac_rtv;
static ID3D11PixelShader *s_ac_ps;
static int s_ac_bad;
static XbHostTex *s_ac_tex;      /* this frame's depth texture, as the game's own passes read it */
static const XbHostTex *s_ac_res;   /* the texture the game's last resolve of its depth went into (xb_gpu_resolve): a colour texture, the depth in each channel */
static float s_ac_i0, s_ac_i1;   /* and their matrix: 1 / distance = i0 + (i1 - i0) * depth */

static const char *const ac_src =
    "Texture2D<float> z : register(t0);\n"
    "float main(float4 p : SV_Position) : SV_Target { uint w, h; z.GetDimensions(w, h); return z.Load(int3(p.xy * float2(w, h) / float2(64, 36), 0)); }\n";

/* a pass that turns pixels back into points (st_fix_unproject): the frame's first one over a depth texture of the frame's size says what the depths are */
static void ac_seen(float i0, float i1)
{
    unsigned i;
    if (s_ac_tex || s_st_right) return;
    for (i = 0; i < 16; i++)
        if (s_tex[i] && s_tex[i] == s_ac_res && s_tex[i]->srv && s_tex[i]->w == s_tgt_w) { s_ac_tex = s_tex[i], s_ac_i0 = i0, s_ac_i1 = i1; return; }
}

static void ms_draw(ID3D11RenderTargetView *rtv, ID3D11DepthStencilView *dsv, ID3D11ShaderResourceView *srv, ID3D11PixelShader *ps, unsigned w, unsigned h);

static int ac_init(void)
{
    D3D11_TEXTURE2D_DESC d;
    ID3DBlob *code = 0, *err = 0;
    unsigned i;
    if (s_ac_ps || s_ac_bad) return !s_ac_bad;
    s_ac_bad = 1;
    if (SUCCEEDED(D3DCompile(ac_src, strlen(ac_src), "autoconv", 0, 0, "main", "ps_5_0", 0, 0, &code, &err)))
        ID3D11Device_CreatePixelShader(s_dev, ID3D10Blob_GetBufferPointer(code), ID3D10Blob_GetBufferSize(code), 0, &s_ac_ps), ID3D10Blob_Release(code);
    if (err) ID3D10Blob_Release(err);
    memset(&d, 0, sizeof d);
    d.Width = AC_W, d.Height = AC_H, d.MipLevels = d.ArraySize = 1, d.Format = DXGI_FORMAT_R32_FLOAT, d.SampleDesc.Count = 1, d.BindFlags = D3D11_BIND_RENDER_TARGET;
    if (!s_ac_ps || FAILED(ID3D11Device_CreateTexture2D(s_dev, &d, 0, &s_ac_rt)) || FAILED(ID3D11Device_CreateRenderTargetView(s_dev, (ID3D11Resource *)s_ac_rt, 0, &s_ac_rtv))) return 0;
    d.BindFlags = 0, d.Usage = D3D11_USAGE_STAGING, d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    for (i = 0; i < AC_RING; i++)
        if (FAILED(ID3D11Device_CreateTexture2D(s_dev, &d, 0, &s_ac_ring[i].st))) return 0;
    s_ac_bad = 0;
    return 1;
}

static void ac_dump(const AcRead *r, const float *z)
{
    static FILE *f;
    static int on = -1;
    float head[4] = {(float)r->frame, r->i0, r->i1, r->ar};
    if (on < 0) on = getenv("XB_AUTOCONV_DUMP") && !fopen_s(&f, getenv("XB_AUTOCONV_DUMP"), "wb") && f;
    if (on) fwrite(head, 4, 4, f), fwrite(z, 4, AC_W * AC_H, f), fflush(f);
}

static float s_eh_aim;   /* xb_gpu_eyehud.h: where across the picture (-1 to 1) the last crosshair was drawn, in frame s_eh_aim_at */
static u32 s_eh_aim_at;

/* the subject's distance in the game's camera units, from q (1 / distance) at each point; 0 when the picture is empty (all at the far end) */
static float ac_target(const float *q, float far_q, float ar)
{
    enum { BINS = 512 };   /* log2 of the distance in 1/32 steps from 2^-2 */
    static float wt[AC_W * AC_H], wt_ar;
    static unsigned all[BINS], amid[BINS];
    static float mid[BINS];
    float total = 0, sum = 0, subject, nearest, middle, c;
    unsigned i, n = 0, seen = 0, b, few = (unsigned)(7.0f * 1.78f / ar + 0.5f);
    int aim = s_eh_aim_at && s_frames - s_eh_aim_at < 8u;
    if (wt_ar != ar)
        for (wt_ar = ar, i = 0; i < AC_W * AC_H; i++) {
            float x = (((float)(i % AC_W) + 0.5f) / AC_W * 2.0f - 1.0f) * ar / 0.75f, y = (((float)(i / AC_W) + 0.5f) / AC_H * 2.0f - 1.1f) / 0.75f;
            wt[i] = expf(-0.5f * (x * x + y * y));
        }
    memset(all, 0, sizeof all), memset(amid, 0, sizeof amid), memset(mid, 0, sizeof mid);
    for (i = 0; i < AC_W * AC_H; i++) {
        float l = (2.0f - log2f(q[i])) * 32.0f, x = ((float)(i % AC_W) + 0.5f) / AC_W * 2.0f - 1.0f;
        b = l < 0 ? 0 : l >= BINS ? BINS - 1 : (unsigned)l;
        amid[b] += fabsf(x) * ar < 1.33f || (aim && fabsf(x - s_eh_aim) * ar < 0.7f);
        all[b]++, mid[b] += wt[i], total += wt[i], seen += q[i] > 1.3f * far_q;
    }
    if (seen * 50u < AC_W * AC_H) return 0;
    for (b = 0; b < BINS - 1 && (n += all[b]) * 50u < AC_W * AC_H; b++) {}
    nearest = exp2f((float)b / 32.0f - 2.0f);
    for (n = b = 0; b < BINS - 1 && (n += amid[b]) < (few < 3u ? 3u : few); b++) {}
    middle = exp2f((float)b / 32.0f - 2.0f);
    for (b = 0; b < BINS - 1 && (sum += mid[b]) < 0.3f * total; b++) {}
    subject = exp2f(((float)b + 0.5f) / 32.0f - 2.0f);
    c = subject < 2.0f * nearest ? subject : 2.0f * nearest;
    if (c > 1.5f * middle) c = 1.5f * middle;
    return c < 1.0f ? 1.0f : c > 256.0f ? 256.0f : c;
}

static float s_ac_conv;   /* the subject's distance as the picture uses it; 0 nothing measured yet */
static float s_ac_deep = 1.0f;   /* 1 - convergence / the farthest distance in view, 1 nothing measured yet (or open sky) */
static float s_ac_was[AC_W * AC_H];   /* the last measurement: 1 / distance at each point */
static void eh_measure(const float *q, int cut, float dt);

/* the share of the shift at infinity that the farthest thing in view has: 98% of the picture is nearer than it. The k'th smallest q by a partial selection */
static float ac_deep(const float *q)
{
    float s[AC_W * AC_H / 50 + 2], d;
    unsigned i, j, n = 0, k = AC_W * AC_H / 50 + 1;
    for (i = 0; i < AC_W * AC_H; i++) {   /* s: the k smallest so far, in order */
        if (n == k && q[i] >= s[n - 1]) continue;
        for (j = n < k ? n++ : n - 1; j && s[j - 1] > q[i]; j--) s[j] = s[j - 1];
        s[j] = q[i];
    }
    d = 1.0f - s_st_conv * s[n - 1];
    return d < 0.01f ? 0.01f : d;
}

static void ac_measure(const AcRead *r, const float *z)
{
    static float q[AC_W * AC_H];
    static int deeper;
    static int had, moving, log_on = -1;
    static u64 at, cut_at, said;
    u64 now = host_ticks(1000u);
    float far_q = r->i0 < r->i1 ? r->i0 : r->i1, near_q = r->i0 < r->i1 ? r->i1 : r->i0, t, e, d, dt = (float)(now - at) * 0.001f;
    unsigned i, k = 0, n = 0;
    int cut;
    if (log_on < 0) log_on = getenv("XB_AUTOCONV_LOG") != NULL;
    for (i = 0; i < AC_W * AC_H; i++) q[i] = fmaxf(far_q + (near_q - far_q) * z[i], 1e-5f);   /* the game's resolved depth is 1 at the near end, 0 at the far */
    if ((t = ac_target(q, far_q, r->ar)) <= 0) return;
    for (i = 0; i < AC_W * AC_H; i++) {   /* the middle of the picture: a 16:9 picture's middle three quarters */
        float x = ((float)(i % AC_W) + 0.5f) / AC_W * 2.0f - 1.0f;
        if (fabsf(x) * r->ar > 1.33f) continue;
        n++, k += q[i] > s_ac_was[i] * 1.32f || s_ac_was[i] > q[i] * 1.32f;
    }
    cut = !had || k * 5u > n * 2u;   /* a pause in between is none by itself: the same view comes back */
    if (dt > 0.1f) dt = 0.1f;
    memcpy(s_ac_was, q, sizeof s_ac_was);
    had = 1, at = now;
    d = ac_deep(q) - s_ac_deep;
    if (cut || now - cut_at < 200u) s_ac_deep += d, deeper = 0;
    else if (fabsf(d) > 0.05f || (deeper && fabsf(d) > 0.01f)) deeper = 1, s_ac_deep += d * (1.0f - expf(-dt / 0.4f));
    else deeper = 0;
    eh_measure(q, cut || now - cut_at < 200u, dt);
    if (cut) {
        cut_at = now;
        if (log_on) port_log("autoconv: frame %u: a cut (%.0f%% changed), the subject from %.1f to %.1f\n", r->frame, 100.0 * k / (n ? n : 1u), (double)s_ac_conv, (double)t);
    }
    e = s_ac_conv > 0 ? log2f(t / s_ac_conv) : 0;
    if (cut || s_ac_conv <= 0 || now - cut_at < 200u) s_ac_conv = t, moving = 0;
    else if (fabsf(e) > 0.11f || (moving && fabsf(e) > 0.02f)) moving = 1, s_ac_conv *= exp2f(e * (1.0f - expf(-dt / 0.4f)));
    else moving = 0;
    if (log_on && now - said > 500u) said = now, port_log("autoconv: frame %u: subject %.1f, used %.1f\n", r->frame, (double)t, (double)s_ac_conv);
}

/* after each shown frame: the measurements that are ready taken, this frame's started */
static void ac_frame(void)
{
    static int dump = -1, need = -1;
    D3D11_MAPPED_SUBRESOURCE m;
    float z[AC_W * AC_H];
    unsigned y;
    if (dump < 0) dump = getenv("XB_AUTOCONV_DUMP") != NULL;
    if (need < 0) need = !(getenv("XB_EYE_HUD") && getenv("XB_EYE_HUD")[0] == '0');   /* the HUD's place needs it too */
    if (!s_st_on || !(gfx_stereo_auto() || dump || need || gfx_stereo_limit() < gfx_stereo_separation()) || !ac_init()) { s_ac_tex = 0, s_ac_conv = 0, s_ac_deep = 1.0f; return; }
    while (s_ac_ring[s_ac_get].busy && SUCCEEDED(ID3D11DeviceContext_Map(s_ctx, (ID3D11Resource *)s_ac_ring[s_ac_get].st, 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &m))) {
        for (y = 0; y < AC_H; y++) memcpy(z + y * AC_W, (char *)m.pData + y * m.RowPitch, AC_W * 4);
        ID3D11DeviceContext_Unmap(s_ctx, (ID3D11Resource *)s_ac_ring[s_ac_get].st, 0);
        if (dump) ac_dump(&s_ac_ring[s_ac_get], z);
        ac_measure(&s_ac_ring[s_ac_get], z);
        s_ac_ring[s_ac_get].busy = 0, s_ac_get = (s_ac_get + 1) % AC_RING;
    }
    if (s_ac_tex && s_ac_tex->srv && !s_ac_ring[s_ac_put].busy) {
        AcRead *r = &s_ac_ring[s_ac_put];
        ms_draw(s_ac_rtv, 0, s_ac_tex->srv, s_ac_ps, AC_W, AC_H);
        ID3D11DeviceContext_CopyResource(s_ctx, (ID3D11Resource *)r->st, (ID3D11Resource *)s_ac_rt);
        r->busy = 1, r->i0 = s_ac_i0, r->i1 = s_ac_i1, r->ar = (float)s_tgt_w / (float)s_tgt_h, r->frame = s_frames, s_ac_put = (s_ac_put + 1) % AC_RING;
    }
    s_ac_tex = 0;
}
