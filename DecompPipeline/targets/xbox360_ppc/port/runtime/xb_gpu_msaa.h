/* xb_gpu.c: MSAA, the Anti-aliasing option's 2x, 4x and 8x (console_x360.c "msaa"). One translation unit with it.
 *
 * The user, 2026-12-10: "Implement MSAA anti-aliasing, with 2x, 4x, and 8x options." The console drew into EDRAM and resolved each target into a
 * texture before anything read it; the kit keeps that shape (a surface is a host texture, a resolve copies it into another). With MSAA on, each
 * surface of the frame's size (a colour target or a depth surface the game draws the frame into, not a shadow map, a smaller post pass's target
 * or a texture a resolve writes) gets a multisampled twin of the same size and format, and the draws go into the twins:
 * - bind_targets binds the twins' views when every target and the depth texture of the draw has one at this frame's count (ms_bind_views);
 *   otherwise the single-sampled views, as before.
 * - Which of the two holds the newer picture is kept per surface (mst): drawing into the twins makes them newer; anything that reads the surface
 *   (a resolve, a texture a draw samples, the frame shown, a picture saved) first resolves the twin into it (ms_read): colour with the host's
 *   ResolveSubresource (the samples' mean), depth with a draw that writes sample 0's depth (the depth a pass reads back is a scene's, not an
 *   edge's mean). A write of the single-sampled surface (a resolve into it, a draw while the twins are not bound) makes it newer, and the next
 *   draw into the twins first draws it into them (ms_up).
 * - Clears clear both, so a clear leaves them the same.
 * Native HDR's high-brightness buffer has a twin too (xb_gpu_hb.h hb_ms), resolved before it is shown. 3D output (the right eye's twins)
 * keeps MSAA off for its frames.
 * XB_MSAA=1/2/4/8 sets the count whatever the menu says (1 off). Nearest existing: xb_gpu_stereo.h - a twin per target too, but swapped into the
 * record's fields for a whole pass; MSAA's twins are bound only as targets and read back through a resolve. */
static unsigned s_ms_n = 1, s_ms_frame = ~0u, s_ms_twins, s_ms_reads, s_ms_ups, s_ms_frames;   /* the last three: resolves and up-copies, logged per frame */
static ID3D11PixelShader *s_ms_up_ps, *s_ms_zup_ps, *s_ms_zdown_ps;
static ID3D11DepthStencilState *s_ms_zall;
static int s_ms_bad;   /* the helper shaders did not compile: MSAA stays off */
/* DLSS (xb_gpu_dlss.h) shares the twins: its own are tagged in mn */
#define DL_TAG 0x40000000u
static int dl_on(void);
static void dl_frame(unsigned f);
static void dl_read(XbHostTex *t);
static void dl_up(XbHostTex *t);
static int dl_bind_views(ID3D11RenderTargetView **rtv, XbHostTex *dt, ID3D11DepthStencilView **dsv);
static int s_dl_bound;
static float s_dl_zclear;

static const char *const ms_src =
    "Texture2D<float4> c : register(t0);\n"
    "Texture2D<float> z : register(t0);\n"
    "Texture2DMS<float> zm : register(t0);\n"
    "float4 up(float4 p : SV_Position) : SV_Target { return c.Load(int3(p.xy, 0)); }\n"
    "float zup(float4 p : SV_Position) : SV_Depth { return z.Load(int3(p.xy, 0)); }\n"
    "float zdown(float4 p : SV_Position) : SV_Depth { return zm.Load(int2(p.xy), 0); }\n";

static ID3D11PixelShader *ms_ps(const char *entry)
{
    ID3DBlob *code = 0, *err = 0;
    ID3D11PixelShader *ps = 0;
    if (FAILED(D3DCompile(ms_src, strlen(ms_src), "msaa", 0, 0, entry, "ps_5_0", 0, 0, &code, &err)))
        port_log("d3d host: MSAA's %s did not compile: %s\n", entry, err ? (const char *)ID3D10Blob_GetBufferPointer(err) : "(no message)");
    else
        ID3D11Device_CreatePixelShader(s_dev, ID3D10Blob_GetBufferPointer(code), ID3D10Blob_GetBufferSize(code), 0, &ps), ID3D10Blob_Release(code);
    if (err) ID3D10Blob_Release(err);
    return ps;
}

/* this frame's sample count: the option (off, 2x, 4x, 8x), XB_MSAA over it, 1 while native HDR or 3D output is on */
static unsigned ms_count(void)
{
    static int at = -2, env = -2;
    static unsigned said = ~0u;
    unsigned f = xb_frame_number(), n;
    int o;
    dl_frame(f);   /* DLSS's choice for the frame */
    if (f == s_ms_frame) return s_ms_n;
    s_ms_frame = f;
    if (s_ms_n > 1u && ++s_ms_frames % 1200u == 0u)
        port_log("d3d host: MSAA %ux: %.2f resolves and %.2f up-copies a frame over the last 1200 frames\n", s_ms_n, s_ms_reads / 1200.0, s_ms_ups / 1200.0), s_ms_reads = s_ms_ups = 0;
    if (env == -2) env = getenv("XB_MSAA") ? atoi(getenv("XB_MSAA")) : -1;
    o = kit_option("msaa", &at);
    n = env >= 0 ? (unsigned)env : o == 1 ? 2u : o == 2 ? 4u : o == 3 ? 8u : 1u;
    if (n != 2u && n != 4u && n != 8u) n = 1u;
    if (n > 1u && (s_st_on || dl_on())) n = 1u;
    if (n > 1u && !s_ms_bad && !s_ms_up_ps) {
        D3D11_DEPTH_STENCIL_DESC ds;
        s_ms_up_ps = ms_ps("up"), s_ms_zup_ps = ms_ps("zup"), s_ms_zdown_ps = ms_ps("zdown");
        memset(&ds, 0, sizeof ds);
        ds.DepthEnable = TRUE, ds.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL, ds.DepthFunc = D3D11_COMPARISON_ALWAYS;
        if (!s_ms_zall) ID3D11Device_CreateDepthStencilState(s_dev, &ds, &s_ms_zall);
        s_ms_bad = !s_ms_up_ps || !s_ms_zup_ps || !s_ms_zdown_ps || !s_ms_zall;
    }
    if (s_ms_bad) n = 1u;
    if (n != said) said = n, port_log("d3d host: MSAA %ux%s (frame %u)\n", n, n > 1u ? " on the frame's surfaces" : ": off", f);
    return s_ms_n = n;
}

static void ms_release(XbHostTex *t)
{
    if (!t) return;
    if (t->msrv) ID3D11ShaderResourceView_Release(t->msrv);
    if (t->mrtv) ID3D11RenderTargetView_Release(t->mrtv);
    if (t->mdsv) ID3D11DepthStencilView_Release(t->mdsv);
    if (t->mtex) ID3D11Texture2D_Release(t->mtex);
    t->msrv = 0, t->mrtv = 0, t->mdsv = 0, t->mtex = 0, t->mn = 0, t->mst = 0;
    for (int i = 0; i < 2; i++) {   /* DLSS's histories (xb_gpu_dlss_taa.h) go with the twin */
        if (t->hsrv[i]) ID3D11ShaderResourceView_Release(t->hsrv[i]);
        if (t->hrtv[i]) ID3D11RenderTargetView_Release(t->hrtv[i]);
        if (t->htex[i]) ID3D11Texture2D_Release(t->htex[i]);
        t->hsrv[i] = 0, t->hrtv[i] = 0, t->htex[i] = 0;
    }
    t->hf = 0;
}

/* t's twin at n samples, made (from its picture, at the next bind) the first time, after t was made again, or at another count */
static int ms_twin(XbHostTex *t, unsigned n)
{
    D3D11_TEXTURE2D_DESC d;
    UINT q = 0;
    if (!t || !t->tex || !t->surf || t->cube || t->w != s_tgt_w) return 0;
    if (t->mtex && t->mn == n) return 1;
    if (t->mn == 0x80000000u + n) return 0;   /* this count refused before for this format */
    ms_release(t);
    ID3D11Texture2D_GetDesc(t->tex, &d);
    if (t->depth) {
        if (FAILED(ID3D11Device_CheckMultisampleQualityLevels(s_dev, DXGI_FORMAT_D24_UNORM_S8_UINT, n, &q)) || !q) return t->mn = 0x80000000u + n, 0;
    } else {
        UINT fs = 0;
        if (!t->rtv || FAILED(ID3D11Device_CheckMultisampleQualityLevels(s_dev, d.Format, n, &q)) || !q || FAILED(ID3D11Device_CheckFormatSupport(s_dev, d.Format, &fs)) ||
            !(fs & D3D11_FORMAT_SUPPORT_MULTISAMPLE_RESOLVE))
            return t->mn = 0x80000000u + n, 0;
    }
    d.SampleDesc.Count = n, d.SampleDesc.Quality = 0;
    d.BindFlags = t->depth ? D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE : D3D11_BIND_RENDER_TARGET;
    d.MiscFlags = 0;
    if (FAILED(ID3D11Device_CreateTexture2D(s_dev, &d, 0, &t->mtex))) {
        port_log("d3d host: MSAA %ux: a %ux%u twin was not made (memory?)\n", n, t->w, t->h);
        return t->mn = 0x80000000u + n, 0;
    }
    if (t->depth) {
        D3D11_DEPTH_STENCIL_VIEW_DESC dv;
        D3D11_SHADER_RESOURCE_VIEW_DESC sv;
        memset(&dv, 0, sizeof dv), memset(&sv, 0, sizeof sv);
        dv.Format = DXGI_FORMAT_D24_UNORM_S8_UINT, dv.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2DMS;
        sv.Format = DXGI_FORMAT_R24_UNORM_X8_TYPELESS, sv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DMS;
        ID3D11Device_CreateDepthStencilView(s_dev, (ID3D11Resource *)t->mtex, &dv, &t->mdsv);
        ID3D11Device_CreateShaderResourceView(s_dev, (ID3D11Resource *)t->mtex, &sv, &t->msrv);
        if (!t->mdsv || !t->msrv) return ms_release(t), t->mn = 0x80000000u + n, 0;
    } else {
        D3D11_RENDER_TARGET_VIEW_DESC rv;
        memset(&rv, 0, sizeof rv);
        rv.Format = d.Format, rv.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2DMS;
        ID3D11Device_CreateRenderTargetView(s_dev, (ID3D11Resource *)t->mtex, &rv, &t->mrtv);
        if (!t->mrtv) return ms_release(t), t->mn = 0x80000000u + n, 0;
    }
    t->mn = n, t->mst = 2;   /* the picture is the single-sampled surface's: drawn into the twin at the bind */
    if (s_ms_twins++ < 16) port_log("d3d host: MSAA %ux: the twin of a %ux%u %s\n", n, t->w, t->h, t->depth ? "depth surface" : "target");
    return 1;
}

/* a helper's full-frame draw: dst's views bound, src's view read, the game's states set again by its next draw (the filter forgets them) */
static void ms_draw(ID3D11RenderTargetView *rtv, ID3D11DepthStencilView *dsv, ID3D11ShaderResourceView *srv, ID3D11PixelShader *ps, unsigned w, unsigned h)
{
    D3D11_VIEWPORT vp;
    ID3D11ShaderResourceView *none = 0;
    xb_gpu_filter_reset();
    vp.TopLeftX = vp.TopLeftY = 0, vp.Width = (float)w, vp.Height = (float)h, vp.MinDepth = 0, vp.MaxDepth = 1;
    ID3D11DeviceContext_OMSetRenderTargets(s_ctx, rtv ? 1 : 0, rtv ? &rtv : 0, dsv);
    ID3D11DeviceContext_RSSetViewports(s_ctx, 1, &vp);
    ID3D11DeviceContext_RSSetState(s_ctx, s_raster);
    ID3D11DeviceContext_OMSetBlendState(s_ctx, 0, 0, 0xFFFFFFFF);
    ID3D11DeviceContext_OMSetDepthStencilState(s_ctx, dsv ? s_ms_zall : s_depth_off, 0);
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 0, 1, &srv);
    ID3D11DeviceContext_IASetPrimitiveTopology(s_ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_IASetInputLayout(s_ctx, 0);
    ID3D11DeviceContext_VSSetShader(s_ctx, s_blit_vs, 0, 0);
    ID3D11DeviceContext_GSSetShader(s_ctx, 0, 0, 0);
    ID3D11DeviceContext_PSSetShader(s_ctx, ps, 0, 0);
    ID3D11DeviceContext_Draw(s_ctx, 3, 0);
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 0, 1, &none);
    ID3D11DeviceContext_OMSetRenderTargets(s_ctx, 0, 0, 0);
}

/* XB_MSAA_TRACE=frame (bring-up): that frame's syncs, each with its surface and what it was for */
static void ms_trace(const char *what, const XbHostTex *t)
{
    static int at = -2;
    if (at == -2) at = getenv("XB_MSAA_TRACE") ? atoi(getenv("XB_MSAA_TRACE")) : -1;
    if (at >= 0 && xb_frame_number() == (unsigned)at)
        port_log("msaa trace %u: %s of the %ux%u %s %p (%s; vertex shader %08x, pixel shader %08x)\n", xb_frame_number(), what, t->w, t->h, t->depth ? "depth" : "target",
                 (const void *)t, s_ms_why, s_vs_addr, s_ps_addr);
    s_ms_why = "";
}

/* before a read of t's single-sampled surface: the twin's newer picture resolved into it */
static void ms_read(XbHostTex *t)
{
    if (!t || !t->mtex || t->mst != 1) return;
    if ((t->mn & 0xC0000000u) == DL_TAG) { dl_read(t); return; }
    s_ms_reads++;
    ms_trace("resolve", t);
    if (t->depth) ms_draw(0, t->dsv, t->msrv, s_ms_zdown_ps, t->w, t->h);
    else ID3D11DeviceContext_ResolveSubresource(s_ctx, (ID3D11Resource *)t->tex, 0, (ID3D11Resource *)t->mtex, 0, (DXGI_FORMAT)t->format);
    t->mst = 0;
}

/* t's single-sampled surface was written (a resolve into it, a draw with the twins not bound) */
static void ms_wrote(XbHostTex *t)
{
    if (t && t->mtex) ms_read(t), t->mst = 2;   /* a part written: the rest of the twin's picture kept first */
}

/* before a draw into the twin: the single-sampled surface's newer picture drawn into it */
static void ms_up(XbHostTex *t)
{
    if (!t || !t->mtex || t->mst != 2) return;
    if ((t->mn & 0xC0000000u) == DL_TAG) { dl_up(t); return; }
    s_ms_ups++;
    ms_trace("up-copy", t);
    if (t->depth) ms_draw(0, t->mdsv, t->srv, s_ms_zup_ps, t->w, t->h);
    else ms_draw(t->mrtv, 0, t->srv, s_ms_up_ps, t->w, t->h);
    t->mst = 0;
}

/* bind_targets: the views for this draw. The twins' when every bound surface has one at this frame's count (each brought up to date and marked
 * newer), else the single-sampled ones (each twin's picture resolved first, the surface marked newer). Returns 1 when the twins are bound */
static ID3D11DepthStencilState *depth_for_draw(void);   /* xb_gpu_draw.h */
static int ms_post_too(void)
{
    static int on = -1;
    if (on < 0) on = getenv("XB_MSAA_POST") && getenv("XB_MSAA_POST")[0] == '1';
    return on;
}
static int ms_bind_views(ID3D11RenderTargetView **rtv, XbHostTex *dt, ID3D11DepthStencilView **dsv)
{
    unsigned i, n = ms_count(), any = 0, all = 1;
    s_dl_bound = 0;
    if (dl_on()) return dl_bind_views(rtv, dt, dsv);
    for (i = 0; i < 4; i++)
        if (s_target[i]) {
            any |= s_target[i]->mtex != 0;
            if (n == 1u || !ms_twin(s_target[i], n)) all = 0;
        }
    if (dt) {
        any |= dt->mtex != 0;
        if (n == 1u || !ms_twin(dt, n)) all = 0;
    }
    if (n > 1u && all && !ms_post_too() && (!dt || depth_for_draw() == s_depth_off)) {
        /* a draw with no depth test or write (the game's full-screen passes, its 2D): the single-sampled surfaces, unless a twin holds the newer
         * picture. Its edges gain nothing from samples, and the game resolves after nearly each such pass: drawn into the twins, every pass cost a
         * resolve of the frame (14 to 19 a frame in the plaza at 4x, 2026-12-10). XB_MSAA_POST=1 draws them into the twins too */
        int newer = 0;
        for (i = 0; i < 4; i++) newer |= s_target[i] && s_target[i]->mst == 1;
        newer |= dt && dt->mst == 1;
        if (!newer) all = 0;
    }
    if (n > 1u && all && (dt || s_target[0])) {
        for (i = 0; i < 4; i++)
            if (s_target[i]) ms_up(s_target[i]), s_target[i]->mst = 1, rtv[i] = s_target[i]->mrtv;
        if (dt) ms_up(dt), dt->mst = 1, *dsv = dt->mdsv;
        return 1;
    }
    if (any) {
        for (i = 0; i < 4; i++)
            if (s_target[i] && s_target[i]->mtex) s_ms_why = "bound without twins", ms_read(s_target[i]), s_target[i]->mst = 2;
        if (dt && dt->mtex) s_ms_why = "bound without twins", ms_read(dt), dt->mst = 2;
    }
    return 0;
}

/* a clear of t's view: the twin's too, so both hold the cleared picture (a whole clear: the same picture) */
static void ms_clear_rt(XbHostTex *t, const float *rgba)
{
    if (t && t->mrtv) ID3D11DeviceContext_ClearRenderTargetView(s_ctx, t->mrtv, rgba), t->mst = 0;
}
/* a clear of part of t's colour, done on its single-sampled surface by the caller: the twin's too, at the twin's size (DLSS's is smaller). Which of the
 * two is newer stays as it was. Without it, the black beside the main menu's 16:9 backdrop (xb_gpu.c clear_outside_canvas) went only into the surface
 * the next resolve wrote over, and the plaza showed there again with MSAA or DLSS on (the user, 2026-12-12). XB_MS_CLEAR_PART=0: as before */
static void ms_clear_part(ID3D11DeviceContext1 *c1, XbHostTex *t, const float *rgba, const D3D11_RECT *r, unsigned n)
{
    static int on = -1;
    D3D11_TEXTURE2D_DESC d;
    D3D11_RECT q[8];
    unsigned i;
    if (on < 0) on = !(getenv("XB_MS_CLEAR_PART") && getenv("XB_MS_CLEAR_PART")[0] == '0');
    if (!on || !t || !t->mrtv || !t->mtex || !t->w || !t->h) return;
    ID3D11Texture2D_GetDesc(t->mtex, &d);
    for (i = 0; i < n && i < 8; i++) {
        q[i].left = (LONG)((LONGLONG)r[i].left * d.Width / t->w), q[i].right = (LONG)(((LONGLONG)r[i].right * d.Width + t->w / 2) / t->w);
        q[i].top = (LONG)((LONGLONG)r[i].top * d.Height / t->h), q[i].bottom = (LONG)(((LONGLONG)r[i].bottom * d.Height + t->h / 2) / t->h);
    }
    if (i) ID3D11DeviceContext1_ClearView(c1, (ID3D11View *)t->mrtv, rgba, q, i);
}
static void ms_clear_ds(XbHostTex *t, UINT flags, float z, UINT8 stencil)
{
    if (t && t->mdsv) {
        ID3D11DeviceContext_ClearDepthStencilView(s_ctx, t->mdsv, flags, z, stencil);
        if ((t->mn & 0xC0000000u) == DL_TAG && (flags & D3D11_CLEAR_DEPTH)) s_dl_zclear = z;   /* DLSS: which end is far */
        if (flags & D3D11_CLEAR_DEPTH) t->mst = 0;   /* the depth both hold (the stencil is not carried between them) */
    }
}
