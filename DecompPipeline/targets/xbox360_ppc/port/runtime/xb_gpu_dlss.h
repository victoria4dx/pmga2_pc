/* xb_gpu.c: DLSS, the game's 3D drawn at a lower resolution and brought to the frame's with NVIDIA DLSS (xb_dlss_ngx.c). One translation unit with it.
 *
 * The user, 2026-12-10: "Add DLSS to the game. This feature does not have to work with 3D enabled." The option "dlss" (console_x360.c): off, DLAA
 * (the frame's own resolution, DLSS as anti-aliasing), Quality, Balanced, Performance, Ultra Performance. It stands on MSAA's twins (xb_gpu_msaa.h):
 * each surface of the frame's size gets a twin, here a smaller one (the quality's render size) in the same fields, tagged mn = 0x40000000 | ratio.
 * - Which draws go into the twins: a draw with its depth test or write on, a viewport over the whole frame (not a shadow map's corner), every
 *   bound surface with a twin and none brought up to the frame's size yet this frame. That is the game's 3D pass; its full-screen passes, its
 *   shadow maps, its 2D and HUD stay at the frame's resolution. The viewport and scissor are scaled to the twin, and the viewport is moved by
 *   this frame's jitter (a Halton 2,3 step under a pixel), so the 3D pass samples a different point of each pixel each frame.
 * - The first read of a twin (the game's resolve after its 3D pass, a texture a draw samples, ...) brings it up (dl_read): the colour target
 *   that was target 0 in most of the frame's 3D draws by DLSS (its twin, the depth twin and motion vectors in, the frame's size out), any
 *   other colour target by a bilinear draw, depth by the nearest sample. From then on that frame's draws use the frame-sized surfaces.
 * - Motion vectors: the camera's, from the depth (xb_gpu_dlss_cam.h finds the camera's motion: last frame's projection of a still object times
 *   the inverse of this frame's); a pass takes each pixel's depth through it. Things that move by themselves (Pac-Man, the ghosts) get the
 *   camera's motion, so DLSS may trail them a little.
 * 3D output keeps DLSS off. With DLSS on, MSAA is off (ms_count). XB_DLSS=0..5 sets the choice over the menu; XB_DLSS_JSIGN=x,y the jitter's signs
 * given to DLSS (default 1,1: the viewport's shift as it is; -1,-1 left the plaza's tile lines soft, 2026-12-10); XB_DLSS_DUMP=frame[,frame...]@dir writes those frames' inputs.
 * Nearest existing: xb_gpu_msaa.h - its twins, bind and read points are reused; a twin of another size needs a scaled viewport, jitter and an upscale. */
#include "xb_dlss_ngx.h"
static int zflip_vs_on(void);   /* xb_gpu_draw.h */
static int dump_tex(ID3D11Texture2D *tex, const char *path);
static int s_dl_q, s_dl_ok = -1, s_dl_bound, s_dl_zflip, s_dl_reset = 1, s_dl_said = -1;
static unsigned s_dl_frame = ~0u, s_dl_draws, s_dl_tag, s_dl_rw, s_dl_rh, s_dl_evals, s_dl_ups, s_dl_downs, s_dl_cams, s_dl_frames, s_dl_evaluated;
static float s_dl_r = 1.0f, s_dl_sx, s_dl_sy, s_dl_zclear = 1.0f;   /* the ratio; this frame's viewport shift (render pixels); the main depth's clear */
static XbHostTex *s_dl_dt;   /* the depth surface of the frame's 3D draws */
static ID3D11Texture2D *s_dl_mv, *s_dl_out;
static ID3D11RenderTargetView *s_dl_mv_rtv;
static ID3D11ShaderResourceView *s_dl_mv_srv;
static unsigned s_dl_mvf;   /* the frame (+1) whose motion vectors s_dl_mv holds */
static unsigned s_dl_mvw, s_dl_mvh, s_dl_ow, s_dl_oh;
static int s_dl_of;
static ID3D11PixelShader *s_dl_up_ps, *s_dl_down_ps, *s_dl_zup_ps, *s_dl_mv_ps;
static ID3D11Buffer *s_dl_cb;

#include "xb_gpu_dlss_cam.h"   /* the camera's motion from the 3D draws' own matrices */

static const char *const dl_src =
    "cbuffer K : register(b4) { row_major float4x4 m; float4 a; float4 b; };\n"
    "Texture2D<float4> c : register(t0);\n"
    "Texture2D<float> z : register(t0);\n"
    "SamplerState s : register(s0);\n"
    "float4 up(float4 p : SV_Position) : SV_Target { return c.SampleLevel(s, p.xy * a.xy + b.xy, 0); }\n"
    "float zup(float4 p : SV_Position) : SV_Depth { float w, h; z.GetDimensions(w, h); return z.Load(int3(clamp(p.xy * a.xy * float2(w, h) + b.zw, 0, float2(w, h) - 1), 0)); }\n"
    "float2 mv(float4 p : SV_Position) : SV_Target {\n"
    "    float d = z.Load(int3(p.xy, 0)); float2 q = p.xy - b.xy;\n"
    "    float4 v = float4(q.x * a.x * 2 - 1, 1 - q.y * a.y * 2, a.z != 0 ? 1 - d : d, 1);\n"
    "    float4 o = mul(m, v); if (abs(o.w) < 1e-12) return 0;\n"
    "    float2 pq = float2((o.x / o.w + 1) * 0.5 / a.x, (1 - o.y / o.w) * 0.5 / a.y);\n"
    "    return pq - q; }\n";

static int dl_on(void) { return s_dl_q > 0 && s_dl_ok > 0; }

/* this frame's choice (once a frame, from ms_count): the ratio, the jitter, last frame's camera kept */
static void dl_frame(unsigned f)
{
    static int at = -2, env = -2;
    static const float fallback[6] = {1, 1, 0.667f, 0.58f, 0.5f, 0.333f};
    int q;
    if (f == s_dl_frame) return;
    s_dl_frame = f, s_dl_draws = 0, s_dl_evaluated = 0;
    if (s_dl_q > 0 && ++s_dl_frames % 1200u == 0u)
        port_log("d3d host: DLSS %ux%u to %ux%u: %.2f evaluations, %.2f upscales, %.2f down-copies a frame; the camera found in %.0f%% of frames\n", s_dl_rw, s_dl_rh, s_tgt_w, s_tgt_h,
                 s_dl_evals / 1200.0, s_dl_ups / 1200.0, s_dl_downs / 1200.0, s_dl_cams / 12.0), s_dl_evals = s_dl_ups = s_dl_downs = s_dl_cams = 0;
    if (env == -2) env = getenv("XB_DLSS") ? atoi(getenv("XB_DLSS")) : -1;
    q = env >= 0 ? env : kit_option("dlss", &at);
    if (q < 0 || q > 5 || s_st_on) q = 0;
    if (q && s_dl_ok < 0) {
        s_dl_ok = xb_ngx_init(s_dev);
        if (s_dl_ok) {
            ID3DBlob *code, *err;
            static const char *const e[4] = {"up", "up", "zup", "mv"};
            ID3D11PixelShader **ps[4] = {&s_dl_up_ps, &s_dl_down_ps, &s_dl_zup_ps, &s_dl_mv_ps};
            D3D11_BUFFER_DESC bd;
            for (int k = 0; k < 4; k++) {
                code = err = 0;
                if (SUCCEEDED(D3DCompile(dl_src, strlen(dl_src), "dlss", 0, 0, e[k], "ps_5_0", 0, 0, &code, &err)))
                    ID3D11Device_CreatePixelShader(s_dev, ID3D10Blob_GetBufferPointer(code), ID3D10Blob_GetBufferSize(code), 0, ps[k]), ID3D10Blob_Release(code);
                else port_log("d3d host: DLSS's %s did not compile: %s\n", e[k], err ? (const char *)ID3D10Blob_GetBufferPointer(err) : "?");
                if (err) ID3D10Blob_Release(err);
            }
            memset(&bd, 0, sizeof bd);
            bd.ByteWidth = 96, bd.Usage = D3D11_USAGE_DYNAMIC, bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER, bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
            ID3D11Device_CreateBuffer(s_dev, &bd, 0, &s_dl_cb);
            if (!s_dl_up_ps || !s_dl_zup_ps || !s_dl_mv_ps || !s_dl_cb) s_dl_ok = 0;
        }
        port_log("d3d host: DLSS %s\n", s_dl_ok ? "ready (NVIDIA NGX)" : xb_ngx_why());
    }
    if (!s_dl_ok) q = 0;
    if (q != s_dl_q) s_dl_reset = 1;
    s_dl_q = q;
    if (q) {
        unsigned rw = 0, rh = 0, n, i;
        float r = fallback[q];
        if (xb_ngx_render_size(q, s_tgt_w, s_tgt_h, &rw, &rh) && rw && rw <= s_tgt_w) r = (float)rw / (float)s_tgt_w;
        if (q == XB_DLSS_DLAA) r = 1.0f;
        if (r != s_dl_r) s_dl_reset = 1;
        s_dl_r = r, s_dl_tag = DL_TAG | (unsigned)(r * 65536.0f + 0.5f);
        s_dl_rw = (unsigned)(s_tgt_w * r + 0.5f), s_dl_rh = (unsigned)(s_tgt_h * r + 0.5f);
        n = (unsigned)(8.0f / (r * r) + 0.5f);   /* the jitter's phases: 8 per output pixel's area */
        i = f % (n ? n : 1u) + 1u;
        {   /* Halton 2 and 3, centred on the pixel */
            float hx = 0, hy = 0, fx = 0.5f, fy = 1.0f / 3.0f;
            unsigned k;
            for (k = i; k; k >>= 1, fx *= 0.5f) hx += fx * (float)(k & 1u);
            for (k = i; k; k /= 3u, fy /= 3.0f) hy += fy * (float)(k % 3u);
            static int jit = -1;
            if (jit < 0) jit = !getenv("XB_DLSS_JITTER") || atoi(getenv("XB_DLSS_JITTER")) != 0;   /* 0: a diagnostic, no jitter */
            s_dl_sx = jit ? hx - 0.5f : 0.0f, s_dl_sy = jit ? hy - 0.5f : 0.0f;
        }
    }
    if (q != s_dl_said) s_dl_said = q, port_log("d3d host: DLSS %s (frame %u)\n", q ? "on" : "off", f);
    s_dl_cur ^= 1u, s_dl_have = 0, s_dl_nsamp[s_dl_cur] = 0;   /* the last frame's draws kept for the camera's motion */
}

/* t's twin at this frame's ratio: the same format, the ratio's size; colour with a view to read it (DLSS's input), depth with its depth view */
static int dl_twin(XbHostTex *t)
{
    D3D11_TEXTURE2D_DESC d;
    if (!t || !t->tex || !t->surf || t->cube || t->w != s_tgt_w) return 0;
    if (t->mtex && t->mn == s_dl_tag) return 1;
    if (t->mn == (s_dl_tag | 0x80000000u)) return 0;
    ms_release(t);
    ID3D11Texture2D_GetDesc(t->tex, &d);
    d.Width = (UINT)(t->w * s_dl_r + 0.5f), d.Height = (UINT)(t->h * s_dl_r + 0.5f);
    d.SampleDesc.Count = 1, d.SampleDesc.Quality = 0, d.MipLevels = 1, d.ArraySize = 1, d.MiscFlags = 0;
    d.BindFlags = t->depth ? D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE : D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    if (t->depth) d.Format = DXGI_FORMAT_R24G8_TYPELESS;
    if (!d.Width || !d.Height || FAILED(ID3D11Device_CreateTexture2D(s_dev, &d, 0, &t->mtex))) return t->mn = s_dl_tag | 0x80000000u, 0;
    if (t->depth) {
        D3D11_DEPTH_STENCIL_VIEW_DESC dv;
        D3D11_SHADER_RESOURCE_VIEW_DESC sv;
        memset(&dv, 0, sizeof dv), memset(&sv, 0, sizeof sv);
        dv.Format = DXGI_FORMAT_D24_UNORM_S8_UINT, dv.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
        sv.Format = DXGI_FORMAT_R24_UNORM_X8_TYPELESS, sv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D, sv.Texture2D.MipLevels = 1;
        ID3D11Device_CreateDepthStencilView(s_dev, (ID3D11Resource *)t->mtex, &dv, &t->mdsv);
        ID3D11Device_CreateShaderResourceView(s_dev, (ID3D11Resource *)t->mtex, &sv, &t->msrv);
        if (!t->mdsv || !t->msrv) return ms_release(t), t->mn = s_dl_tag | 0x80000000u, 0;
    } else {
        ID3D11Device_CreateRenderTargetView(s_dev, (ID3D11Resource *)t->mtex, 0, &t->mrtv);
        ID3D11Device_CreateShaderResourceView(s_dev, (ID3D11Resource *)t->mtex, 0, &t->msrv);
        if (!t->mrtv || !t->msrv) return ms_release(t), t->mn = s_dl_tag | 0x80000000u, 0;
    }
    t->mn = s_dl_tag, t->mst = 2;
    if (s_ms_twins++ < 24) port_log("d3d host: DLSS: the %ux%u twin of a %ux%u %s\n", d.Width, d.Height, t->w, t->h, t->depth ? "depth surface" : "target");
    return 1;
}

static void dl_twin_size(const XbHostTex *t, unsigned *w, unsigned *h)
{
    D3D11_TEXTURE2D_DESC d;
    ID3D11Texture2D_GetDesc(t->mtex, &d);
    *w = d.Width, *h = d.Height;
}

/* a helper's draw (ms_draw) with the kit's constants for it: m (row-major), a, b */
static void dl_draw(ID3D11RenderTargetView *rtv, ID3D11DepthStencilView *dsv, ID3D11ShaderResourceView *srv, ID3D11PixelShader *ps, unsigned w, unsigned h,
                    const float *m, const float *a, const float *b)
{
    D3D11_MAPPED_SUBRESOURCE mp;
    static const float id[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}, zero[4];
    if (!s_ms_zall) {
        D3D11_DEPTH_STENCIL_DESC ds;
        memset(&ds, 0, sizeof ds);
        ds.DepthEnable = TRUE, ds.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL, ds.DepthFunc = D3D11_COMPARISON_ALWAYS;
        ID3D11Device_CreateDepthStencilState(s_dev, &ds, &s_ms_zall);
    }
    if (SUCCEEDED(ID3D11DeviceContext_Map(s_ctx, (ID3D11Resource *)s_dl_cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &mp))) {
        memcpy(mp.pData, m ? m : id, 64), memcpy((char *)mp.pData + 64, a ? a : zero, 16), memcpy((char *)mp.pData + 80, b ? b : zero, 16);
        ID3D11DeviceContext_Unmap(s_ctx, (ID3D11Resource *)s_dl_cb, 0);
    }
    ID3D11DeviceContext_PSSetConstantBuffers(s_ctx, 4, 1, &s_dl_cb);
    ID3D11DeviceContext_PSSetSamplers(s_ctx, 0, 1, &s_sampler);
    ms_draw(rtv, dsv, srv, ps, w, h);
}

/* before a draw into the twin: the frame-sized surface's newer picture drawn into it, smaller */
static void dl_up(XbHostTex *t)
{
    unsigned w, h;
    float a[4];
    if (!t->mtex || t->mst != 2) return;
    dl_twin_size(t, &w, &h);
    a[0] = 1.0f / (float)w, a[1] = 1.0f / (float)h, a[2] = a[3] = 0;
    s_dl_downs++;
    if (t->depth) depth_srv(t), dl_draw(0, t->mdsv, t->srv, s_dl_zup_ps, w, h, 0, a, 0);
    else dl_draw(t->mrtv, 0, t->srv, s_dl_down_ps, w, h, 0, a, 0);
    t->mst = 0;
}

/* XB_DLSS_DUMP: a texture's bytes (motion vectors, two half floats a pixel) after its width and height */
static void dl_raw(ID3D11Texture2D *tex, const char *path)
{
    D3D11_TEXTURE2D_DESC d;
    ID3D11Texture2D *st = 0;
    D3D11_MAPPED_SUBRESOURCE mp;
    FILE *f = 0;
    unsigned y;
    ID3D11Texture2D_GetDesc(tex, &d);
    d.Usage = D3D11_USAGE_STAGING, d.BindFlags = 0, d.CPUAccessFlags = D3D11_CPU_ACCESS_READ, d.MiscFlags = 0;
    if (FAILED(ID3D11Device_CreateTexture2D(s_dev, &d, 0, &st))) return;
    ID3D11DeviceContext_CopyResource(s_ctx, (ID3D11Resource *)st, (ID3D11Resource *)tex);
    if (SUCCEEDED(ID3D11DeviceContext_Map(s_ctx, (ID3D11Resource *)st, 0, D3D11_MAP_READ, 0, &mp))) {
        if (!fopen_s(&f, path, "wb") && f) {
            fwrite(&d.Width, 4, 1, f), fwrite(&d.Height, 4, 1, f);
            for (y = 0; y < d.Height; y++) fwrite((char *)mp.pData + (size_t)y * mp.RowPitch, 4, d.Width, f);
            fclose(f);
        }
        ID3D11DeviceContext_Unmap(s_ctx, (ID3D11Resource *)st, 0);
    }
    ID3D11Texture2D_Release(st);
}

/* this frame's motion vectors (render pixels, last frame's place minus this one's) from the depth twin and the camera's motion, once a frame:
 * DLSS's input, and the history's place for the other targets (xb_gpu_dlss_taa.h). 0 when they cannot be made */
static int dl_motion(unsigned w, unsigned h)
{
    float m[16], a[4], b[4];
    int i;
    if (!s_dl_dt || !s_dl_dt->msrv || !s_dl_mv_ps) return 0;
    if (s_dl_mvf == s_dl_frame + 1u && s_dl_mvw == w && s_dl_mvh == h) return 1;
    if (!s_dl_mv || s_dl_mvw != w || s_dl_mvh != h) {
        D3D11_TEXTURE2D_DESC d;
        if (s_dl_mv_rtv) ID3D11RenderTargetView_Release(s_dl_mv_rtv), s_dl_mv_rtv = 0;
        if (s_dl_mv_srv) ID3D11ShaderResourceView_Release(s_dl_mv_srv), s_dl_mv_srv = 0;
        if (s_dl_mv) ID3D11Texture2D_Release(s_dl_mv), s_dl_mv = 0;
        memset(&d, 0, sizeof d);
        d.Width = w, d.Height = h, d.MipLevels = d.ArraySize = 1, d.Format = DXGI_FORMAT_R16G16_FLOAT, d.SampleDesc.Count = 1;
        d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(ID3D11Device_CreateTexture2D(s_dev, &d, 0, &s_dl_mv))) return 0;
        ID3D11Device_CreateRenderTargetView(s_dev, (ID3D11Resource *)s_dl_mv, 0, &s_dl_mv_rtv);
        ID3D11Device_CreateShaderResourceView(s_dev, (ID3D11Resource *)s_dl_mv, 0, &s_dl_mv_srv);
        s_dl_mvw = w, s_dl_mvh = h;
    }
    dl_solve();
    for (i = 0; i < 16; i++) m[i] = s_dl_have ? (float)s_dl_m[i] : (float)(i % 5 == 0);   /* this frame's clip to the last frame's */
    a[0] = 1.0f / (float)w, a[1] = 1.0f / (float)h, a[2] = s_dl_zflip ? 1.0f : 0.0f, a[3] = 0, b[0] = s_dl_sx, b[1] = s_dl_sy, b[2] = b[3] = 0;
    dl_draw(s_dl_mv_rtv, 0, s_dl_dt->msrv, s_dl_mv_ps, w, h, m, a, b);
    s_dl_mvf = s_dl_frame + 1u;
    return 1;
}

/* t's colour by DLSS: motion vectors from the depth twin, then DLSS into a texture it can write, copied into t. 0 when it could not */
static int dl_eval(XbHostTex *t)
{
    static int dump = -2, sign[2] = {1, 1};
    static unsigned dumps[8], ndump;
    static char dir[260];
    unsigned w, h;
    XbNgxEval e;
    int i;
    if (!s_dl_dt || !s_dl_dt->msrv || !s_dl_mv_ps) return 0;
    if (dump == -2) {
        const char *d = getenv("XB_DLSS_DUMP"), *j = getenv("XB_DLSS_JSIGN");
        dump = d ? atoi(d) : -1;
        for (const char *c = d; c && *c && *c != '@' && ndump < 8; c = *c == ',' ? c + 1 : c) dumps[ndump++] = (unsigned)strtoul(c, (char **)&c, 10);
        if (d && strchr(d, '@')) strncpy_s(dir, sizeof dir, strchr(d, '@') + 1, _TRUNCATE);
        if (j) sign[0] = atoi(j) < 0 ? -1 : 1, sign[1] = strchr(j, ',') && atoi(strchr(j, ',') + 1) < 0 ? -1 : 1;
    }
    dl_twin_size(t, &w, &h);
    if (!dl_motion(w, h)) return 0;
    if (!s_dl_out || s_dl_ow != t->w || s_dl_oh != t->h || s_dl_of != t->format) {
        D3D11_TEXTURE2D_DESC d;
        if (s_dl_out) ID3D11Texture2D_Release(s_dl_out), s_dl_out = 0;
        ID3D11Texture2D_GetDesc(t->tex, &d);
        d.BindFlags = D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE, d.MiscFlags = 0, d.MipLevels = 1, d.CPUAccessFlags = 0, d.Usage = D3D11_USAGE_DEFAULT;
        if (FAILED(ID3D11Device_CreateTexture2D(s_dev, &d, 0, &s_dl_out))) return port_log("d3d host: DLSS: no output texture of format %d\n", t->format), s_dl_ok = 0, 0;
        s_dl_ow = t->w, s_dl_oh = t->h, s_dl_of = t->format;
    }
    memset(&e, 0, sizeof e);
    e.colour = (ID3D11Resource *)t->mtex, e.depth = (ID3D11Resource *)s_dl_dt->mtex, e.mv = (ID3D11Resource *)s_dl_mv, e.output = (ID3D11Resource *)s_dl_out;
    e.rw = w, e.rh = h, e.ow = t->w, e.oh = t->h, e.quality = s_dl_q, e.reset = s_dl_reset;
    e.flags = (t->format == DXGI_FORMAT_R16G16B16A16_FLOAT || t->format == DXGI_FORMAT_R11G11B10_FLOAT || t->format == DXGI_FORMAT_R32G32B32A32_FLOAT ? XB_NGX_HDR : 0) |
              (s_dl_zclear < 0.5f ? XB_NGX_DEPTH_INVERTED : 0);
    e.jx = sign[0] * s_dl_sx, e.jy = sign[1] * s_dl_sy, e.ms = 1000.0f / 60.0f;
    xb_gpu_filter_reset();
    if (!xb_ngx_eval(s_ctx, &e)) {
        port_log("d3d host: DLSS off: %s\n", xb_ngx_why());
        return s_dl_ok = 0, 0;
    }
    xb_gpu_filter_reset();   /* NGX's own states and views */
    ID3D11DeviceContext_CopyResource(s_ctx, (ID3D11Resource *)t->tex, (ID3D11Resource *)s_dl_out);
    for (i = 0; i < (int)ndump && s_dl_frame != dumps[i] && s_dl_frame + 1 != dumps[i]; i++) {}
    if (dir[0] && i < (int)ndump) {   /* XB_DLSS_DUMP=frame[,frame...]@dir: each frame and the one before */
        char p[300];
        sprintf_s(p, sizeof p, "%s\\dl%u_in.bmp", dir, s_dl_frame), dump_tex(t->mtex, p);
        sprintf_s(p, sizeof p, "%s\\dl%u_out.bmp", dir, s_dl_frame), dump_tex(s_dl_out, p);
        sprintf_s(p, sizeof p, "%s\\dl%u_mv.raw", dir, s_dl_frame), dl_raw(s_dl_mv, p);
        port_log("dlss dump %u: render %ux%u, shift %.4f %.4f, camera %s, zflip %d, zclear %g, flags %d, reset %d\n", s_dl_frame, w, h, (double)s_dl_sx, (double)s_dl_sy,
                 s_dl_have ? "found" : "none", s_dl_zflip, (double)s_dl_zclear, e.flags, e.reset);
    }
    s_dl_reset = 0, s_dl_evals++;
    return 1;
}

#include "xb_gpu_dlss_taa.h"   /* the other targets accumulated over frames */

/* A draw into the twins samples its textures with DLSS's mip bias, log2(render width / frame width) (-0.58 at Quality): the twins have fewer
 * pixels, so without it every texture is read a mip blurrier than at the frame's resolution (NVIDIA's DLSS guide). XB_DLSS_BIAS=0: none */
static ID3D11SamplerState *dl_sampler(ID3D11SamplerState *base)
{
    static struct { ID3D11SamplerState *base, *biased; float bias; } map[64];
    static int on = -1;
    D3D11_SAMPLER_DESC d;
    float bias;
    int i;
    if (!base || !s_dl_bound || s_dl_r >= 0.999f) return base;
    if (on < 0) on = !getenv("XB_DLSS_BIAS") || atoi(getenv("XB_DLSS_BIAS")) != 0;
    if (!on) return base;
    bias = log2f(s_dl_r);
    for (i = 0; i < 64 && map[i].base; i++)
        if (map[i].base == base && map[i].bias == bias) return map[i].biased ? map[i].biased : base;
    if (i == 64) return base;
    ID3D11SamplerState_GetDesc(base, &d);
    d.MipLODBias += bias;
    map[i].base = base, map[i].bias = bias, map[i].biased = 0;
    ID3D11Device_CreateSamplerState(s_dev, &d, &map[i].biased);
    return map[i].biased ? map[i].biased : base;
}

/* before a read of t's frame-sized surface: the twin's picture brought up (DLSS for the frame's main colour target, else bilinear or nearest) */
static void dl_read(XbHostTex *t)
{
    static int unjitter = -1;
    float a[4], b[4] = {0, 0, 0, 0};
    unsigned tw, th;
    if (unjitter < 0) unjitter = !getenv("XB_DLSS_UNJITTER") || atoi(getenv("XB_DLSS_UNJITTER")) != 0;
    a[0] = 1.0f / (float)t->w, a[1] = 1.0f / (float)t->h, a[2] = a[3] = 0;
    t->dlf = s_dl_frame + 1u, t->mst = 0;
    dl_twin_size(t, &tw, &th);
    if (unjitter)   /* the twin was drawn moved by this frame's jitter: sample it moved back, so what is not DLSS's stays still (2026-12-11) */
        b[0] = s_dl_sx / (float)tw, b[1] = s_dl_sy / (float)th, b[2] = s_dl_sx, b[3] = s_dl_sy;
    if (t->depth) {
        if (!dt_up(t, tw, th)) dl_draw(0, t->dsv, t->msrv, s_dl_zup_ps, t->w, t->h, 0, a, b);
        s_dl_ups++;
        return;
    }
    if (dl_on() && !s_dl_evaluated && t->dlnf == s_dl_frame + 1u && t->dln * 2u >= s_dl_draws && (s_dl_evaluated = dl_eval(t)) != 0) return;
    if (!dt_up(t, tw, th)) dl_draw(t->rtv, 0, t->msrv, s_dl_up_ps, t->w, t->h, 0, a, b);
    s_dl_ups++;
}

/* bind_targets with DLSS on: the twins for the frame's 3D draws (see the top), else the frame-sized surfaces (each twin brought up first) */
static int dl_bind_views(ID3D11RenderTargetView **rtv, XbHostTex *dt, ID3D11DepthStencilView **dsv)
{
    unsigned i;
    int ok = dt != 0, any = 0;
    s_dl_bound = 0;
    for (i = 0; i < 4; i++) any |= s_target[i] && s_target[i]->mtex;
    any |= dt && dt->mtex;
    if (ok && (depth_for_draw() == s_depth_off || s_vp.w * scale_x(s_vp.w) < (float)s_tgt_w - 1.5f || fabsf(s_vp.x) > 0.5f || fabsf(s_vp.y) > 0.5f)) ok = 0;
    for (i = 0; ok && i < 4; i++)
        if (s_target[i] && (s_target[i]->dlf == s_dl_frame + 1u || !dl_twin(s_target[i]))) ok = 0;
    if (ok && (dt->dlf == s_dl_frame + 1u || !dl_twin(dt))) ok = 0;
    if (ok) {
        for (i = 0; i < 4; i++)
            if (s_target[i]) dl_up(s_target[i]), s_target[i]->mst = 1, rtv[i] = s_target[i]->mrtv;
        dl_up(dt), dt->mst = 1, *dsv = dt->mdsv;
        if (s_target[0]) {
            if (s_target[0]->dlnf != s_dl_frame + 1u) s_target[0]->dlnf = s_dl_frame + 1u, s_target[0]->dln = 0;
            s_target[0]->dln++;
        }
        s_dl_draws++, s_dl_dt = dt, s_dl_zflip = zflip_vs_on(), s_dl_bound = 1;
        dl_camera();
        return 1;
    }
    if (any) {
        for (i = 0; i < 4; i++)
            if (s_target[i] && s_target[i]->mtex) ms_read(s_target[i]), s_target[i]->mst = 2;
        if (dt && dt->mtex) ms_read(dt), dt->mst = 2;
    }
    return 0;
}

/* the viewport and scissor of a draw into the twins: scaled to them, the viewport moved by the jitter */
static void dl_viewport(D3D11_VIEWPORT *vp)
{
    vp->TopLeftX = vp->TopLeftX * s_dl_r + s_dl_sx, vp->TopLeftY = vp->TopLeftY * s_dl_r + s_dl_sy;
    vp->Width *= s_dl_r, vp->Height *= s_dl_r;
}
static void dl_scissor(D3D11_RECT *rc)
{
    rc->left = (LONG)floorf(rc->left * s_dl_r), rc->top = (LONG)floorf(rc->top * s_dl_r);
    rc->right = (LONG)ceilf(rc->right * s_dl_r), rc->bottom = (LONG)ceilf(rc->bottom * s_dl_r);
}
