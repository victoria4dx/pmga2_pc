/* xb_gpu.c: native HDR's high-brightness buffer and its shader edits (xb_game.h XB_HDR_NATIVE, HDR output on). One translation unit with it.
 *
 * The user, 2026-12-07: "Add a high-brightness buffer to the game as well as whichever other measures are necessary to ensure that native peak
 * highlights can reach significantly higher nit levels". With native HDR the scene's targets keep the game's light past 1.0 (target_clamp_mode
 * 4); the game then draws its HUD and menus into that same target, over that light. The high-brightness buffer keeps the two apart:
 *
 * - At the frame's first UI draw (XB_HUD_VS) into a target, the target is split: the light over 1.0 (paper white) moves into the buffer, an
 *   FP16 texture the target's size, and the target keeps min(colour, 1), the picture the console's 8-bit target held. The UI then draws over
 *   exactly what it drew over on the console: its dims, fades and panels blend as the game made them.
 * - Every later draw into that target is drawn into the buffer as well, just before it, with the draw's own blend applied twice to what the
 *   buffer holds and nothing added (source factor zero), its depth and stencil tests as the draw's but writing neither: light behind an opaque
 *   piece is gone, behind the menu's dim it falls as the dim's square, through clear parts it stays. So a highlight does not show through a
 *   menu brighter than the menu's own white.
 * - The game's resolves of the target after the split carry the mark to the texture they write; when the frame shown is that texture, the
 *   kit's present adds the buffer back (blit_src rampx, blitx) and the base's pass rolls it off toward the display's peak.
 * - A frame with no UI draw is not split: its light stays in the target as before.
 *
 * Shader edits (XB_HDR_EDITS, xb_game.h): text replaced in a converted pixel shader, drawn instead of the original while native HDR is on (the
 * pattern of make_sharp's XB_DOF_PS / XB_FXAA_PS), compiled at its first draw with native HDR on. pmga2's: its bloom's own saturate taken off,
 * and its emissive light raised. */
#ifdef XB_HDR_NATIVE
static XbHostTex *s_hb_of;           /* the target split this frame, or 0 */
static XbHostTex *s_hb_shown;        /* the texture a resolve of the split target wrote after the split: present adds the buffer to it */
static ID3D11Texture2D *s_hb_tex;
static ID3D11RenderTargetView *s_hb_rtv;
static ID3D11ShaderResourceView *s_hb_srv;
static unsigned s_hb_w, s_hb_h, s_hb_splits, s_hb_draws;
static ID3D11PixelShader *s_hb_split_ps, *s_hb_one_ps;
static ID3D11BlendState *s_hb_min_bs;
static struct { ID3D11BlendState *game, *hb; int skip; } s_hb_bs[32];
static struct { ID3D11DepthStencilState *game, *hb; } s_hb_ds[32];
static unsigned s_hb_nbs, s_hb_nds;
static ID3D11Texture2D *s_hb_mtex;          /* MSAA (xb_gpu_msaa.h): the buffer's multisampled twin, drawn while the split target's twin is bound */
static ID3D11RenderTargetView *s_hb_mrtv;
static unsigned s_hb_mn;
static int s_hb_mused;                      /* the twin was drawn this frame: present resolves it into the buffer */
static unsigned ms_count(void);

/* 3D output (xb_gpu_stereo.h st_swap): each eye has its own buffer and split; this swaps in the other eye's */
static void hb_eye_swap(void)
{
    static XbHostTex *of, *shown;
    static ID3D11Texture2D *tex;
    static ID3D11RenderTargetView *rtv;
    static ID3D11ShaderResourceView *srv;
    static unsigned w, h;
#define HB_SWAP(T, a, b) do { T x_ = a; a = b; b = x_; } while (0)
    HB_SWAP(XbHostTex *, of, s_hb_of); HB_SWAP(XbHostTex *, shown, s_hb_shown); HB_SWAP(ID3D11Texture2D *, tex, s_hb_tex);
    HB_SWAP(ID3D11RenderTargetView *, rtv, s_hb_rtv); HB_SWAP(ID3D11ShaderResourceView *, srv, s_hb_srv);
    HB_SWAP(unsigned, w, s_hb_w); HB_SWAP(unsigned, h, s_hb_h);
#undef HB_SWAP
}

static const char *const hb_src =
    "Texture2D t : register(t0);\n"
    "float4 split(float4 p : SV_Position) : SV_Target { float3 c = t.Load(int3(p.xy, 0)).rgb; return float4(max(c - 1, 0), 0); }\n"
    "float4 one(float4 p : SV_Position) : SV_Target { return float4(1, 1, 1, 1); }\n";

/* Native HDR now: HDR output on and the base's frame FP16 (the present then takes rampx) */
static int hb_native_now(void) { return gfx_hdr_on() && gfx_hdr_frame_format() == DXGI_FORMAT_R16G16B16A16_FLOAT; }

static ID3D11PixelShader *hb_ps(const char *src, const char *entry)
{
    ID3DBlob *code = 0, *err = 0;
    ID3D11PixelShader *ps = 0;
    if (FAILED(D3DCompile(src, strlen(src), "native HDR", 0, 0, entry, "ps_5_0", 0, 0, &code, &err)))
        port_log("d3d host: native HDR's %s did not compile: %s\n", entry, err ? (const char *)ID3D10Blob_GetBufferPointer(err) : "(no message)");
    else
        ID3D11Device_CreatePixelShader(s_dev, ID3D10Blob_GetBufferPointer(code), ID3D10Blob_GetBufferSize(code), 0, &ps), ID3D10Blob_Release(code);
    if (err) ID3D10Blob_Release(err);
    return ps;
}

/* The buffer at the target's size, made again when that changes */
static int hb_make(unsigned w, unsigned h)
{
    D3D11_TEXTURE2D_DESC d;
    if (s_hb_tex && s_hb_w == w && s_hb_h == h) return 1;
    if (s_hb_mrtv) ID3D11RenderTargetView_Release(s_hb_mrtv), s_hb_mrtv = 0;
    if (s_hb_mtex) ID3D11Texture2D_Release(s_hb_mtex), s_hb_mtex = 0;
    if (s_hb_srv) ID3D11ShaderResourceView_Release(s_hb_srv), s_hb_srv = 0;
    if (s_hb_rtv) ID3D11RenderTargetView_Release(s_hb_rtv), s_hb_rtv = 0;
    if (s_hb_tex) ID3D11Texture2D_Release(s_hb_tex), s_hb_tex = 0;
    if (!s_hb_split_ps) {
        D3D11_BLEND_DESC b;
        s_hb_split_ps = hb_ps(hb_src, "split"), s_hb_one_ps = hb_ps(hb_src, "one");
        memset(&b, 0, sizeof b);   /* the target's colour kept at most 1: min(target, 1) */
        b.RenderTarget[0].BlendEnable = TRUE;
        b.RenderTarget[0].SrcBlend = b.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
        b.RenderTarget[0].DestBlend = b.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
        b.RenderTarget[0].BlendOp = b.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_MIN;
        b.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_RED | D3D11_COLOR_WRITE_ENABLE_GREEN | D3D11_COLOR_WRITE_ENABLE_BLUE;
        ID3D11Device_CreateBlendState(s_dev, &b, &s_hb_min_bs);
    }
    memset(&d, 0, sizeof d);
    d.Width = w, d.Height = h, d.MipLevels = d.ArraySize = 1;
    d.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    d.SampleDesc.Count = 1;
    d.Usage = D3D11_USAGE_DEFAULT;
    d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    if (!s_hb_split_ps || !s_hb_one_ps || !s_hb_min_bs || FAILED(ID3D11Device_CreateTexture2D(s_dev, &d, 0, &s_hb_tex))) return 0;
    ID3D11Device_CreateRenderTargetView(s_dev, (ID3D11Resource *)s_hb_tex, 0, &s_hb_rtv);
    ID3D11Device_CreateShaderResourceView(s_dev, (ID3D11Resource *)s_hb_tex, 0, &s_hb_srv);
    s_hb_w = w, s_hb_h = h, s_hb_mn = 0;
    port_log("d3d host: high-brightness buffer %ux%u (native HDR: the scene's light over paper white, kept apart from the HUD and menus)\n", w, h);
    return s_hb_rtv && s_hb_srv;
}

/* MSAA: the buffer's twin at the target's twin's count, made when first needed; 0 when the target has none at this frame's count */
static ID3D11RenderTargetView *hb_ms(const XbHostTex *t)
{
    unsigned n = ms_count();
    D3D11_TEXTURE2D_DESC d;
    if (n < 2u || !t || !t->mrtv || t->mn != n || !s_hb_tex) return 0;
    if (s_hb_mrtv && s_hb_mn == n) return s_hb_mrtv;
    if (s_hb_mrtv) ID3D11RenderTargetView_Release(s_hb_mrtv), s_hb_mrtv = 0;
    if (s_hb_mtex) ID3D11Texture2D_Release(s_hb_mtex), s_hb_mtex = 0;
    ID3D11Texture2D_GetDesc(s_hb_tex, &d);
    d.SampleDesc.Count = n, d.SampleDesc.Quality = 0, d.BindFlags = D3D11_BIND_RENDER_TARGET;
    if (FAILED(ID3D11Device_CreateTexture2D(s_dev, &d, 0, &s_hb_mtex))) return 0;
    ID3D11Device_CreateRenderTargetView(s_dev, (ID3D11Resource *)s_hb_mtex, 0, &s_hb_mrtv);
    if (!s_hb_mrtv) return ID3D11Texture2D_Release(s_hb_mtex), s_hb_mtex = 0, (ID3D11RenderTargetView *)0;
    s_hb_mn = n;
    port_log("d3d host: high-brightness buffer's MSAA %ux twin\n", n);
    return s_hb_mrtv;
}

/* Before a draw is bound (gpu_draw): the frame's first UI draw into a target splits it. The draw's own binding (draw_bind) sets every state again */
static void hb_split(XbHostTex *t, ID3D11RenderTargetView *hb, ID3D11RenderTargetView *tr);
static void hb_before_draw(void)
{
    XbHostTex *t = s_target[0];
#ifdef XB_HUD_VS
    if (s_vs_addr != XB_HUD_VS) return;
#else
    return;
#endif
    if (!t || s_target[1] || t == s_hb_of || !t->srv || !t->rtv || t->depth || !hb_native_now() || !hb_make(t->w, t->h)) return;
    if (s_hb_of && !s_hb_splits++) port_log("d3d host: a second target split in one frame: the first one's light over paper white is not shown\n");
    s_hb_of = t, s_hb_shown = 0;
    {   /* MSAA: the target's newest picture read; with its twin, the split goes into both twins, so the draws after it stay multisampled */
        ID3D11RenderTargetView *hm = hb_ms(t);
        s_ms_why = "the HDR split", ms_read(t);
        if (hm) {
            ID3D11RenderTargetView *tm = t->mrtv;
            hb_split(t, hm, tm);
            s_hb_mused = 1, t->mst = 1;
            return;
        }
        if (t->mtex) ms_wrote(t);
    }
    hb_split(t, s_hb_rtv, t->rtv);
}
static void hb_split(XbHostTex *t, ID3D11RenderTargetView *hb, ID3D11RenderTargetView *tr)
{
    ID3D11ShaderResourceView *srv, *none = 0;
    D3D11_VIEWPORT vp;
    vp.TopLeftX = vp.TopLeftY = 0, vp.Width = (float)t->w, vp.Height = (float)t->h, vp.MinDepth = 0, vp.MaxDepth = 1;
    xb_gpu_filter_reset();   /* XB_SET_FILTER: the split binds states of its own */
    ID3D11DeviceContext_OMSetRenderTargets(s_ctx, 1, &hb, 0);   /* the buffer: the target's light over 1 */
    ID3D11DeviceContext_RSSetViewports(s_ctx, 1, &vp);
    ID3D11DeviceContext_RSSetState(s_ctx, s_raster);
    ID3D11DeviceContext_OMSetBlendState(s_ctx, 0, 0, 0xFFFFFFFF);
    ID3D11DeviceContext_OMSetDepthStencilState(s_ctx, s_depth_off, 0);
    srv = t->srv;
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 0, 1, &srv);
    ID3D11DeviceContext_IASetPrimitiveTopology(s_ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_IASetInputLayout(s_ctx, 0);
    ID3D11DeviceContext_VSSetShader(s_ctx, s_blit_vs, 0, 0);
    ID3D11DeviceContext_GSSetShader(s_ctx, 0, 0, 0);
    ID3D11DeviceContext_PSSetShader(s_ctx, s_hb_split_ps, 0, 0);
    ID3D11DeviceContext_Draw(s_ctx, 3, 0);
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 0, 1, &none);
    ID3D11DeviceContext_OMSetRenderTargets(s_ctx, 1, &tr, 0);   /* the target: min(colour, 1) */
    ID3D11DeviceContext_OMSetBlendState(s_ctx, s_hb_min_bs, 0, 0xFFFFFFFF);
    ID3D11DeviceContext_PSSetShader(s_ctx, s_hb_one_ps, 0, 0);
    ID3D11DeviceContext_Draw(s_ctx, 3, 0);
}

/* The buffer's blend for a draw's: nothing added, the buffer times the draw's destination factor; none (a write of 0) for a draw with no blending;
 * skip for MIN, MAX or SUBTRACT, or a draw that writes no colour */
static ID3D11BlendState *hb_blend(ID3D11BlendState *game, int *skip)
{
    D3D11_BLEND_DESC g, b;
    unsigned i;
    for (i = 0; i < s_hb_nbs; i++)
        if (s_hb_bs[i].game == game) { *skip = s_hb_bs[i].skip; return s_hb_bs[i].hb; }
    if (game) ID3D11BlendState_GetDesc(game, &g);
    else memset(&g, 0, sizeof g), g.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    memset(&b, 0, sizeof b);
    b.RenderTarget[0].BlendEnable = TRUE;
    b.RenderTarget[0].SrcBlend = b.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ZERO;
    b.RenderTarget[0].DestBlend = g.RenderTarget[0].BlendEnable ? g.RenderTarget[0].DestBlend : D3D11_BLEND_ZERO;
    b.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
    b.RenderTarget[0].BlendOp = b.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    b.RenderTarget[0].RenderTargetWriteMask = g.RenderTarget[0].RenderTargetWriteMask & 7;
    *skip = !(g.RenderTarget[0].RenderTargetWriteMask & 7) ||
            (g.RenderTarget[0].BlendEnable && g.RenderTarget[0].BlendOp != D3D11_BLEND_OP_ADD && g.RenderTarget[0].BlendOp != D3D11_BLEND_OP_REV_SUBTRACT);
    if (s_hb_nbs == 32) return 0;
    s_hb_bs[s_hb_nbs].game = game, s_hb_bs[s_hb_nbs].skip = *skip;
    ID3D11Device_CreateBlendState(s_dev, &b, &s_hb_bs[s_hb_nbs].hb);
    return s_hb_bs[s_hb_nbs++].hb;
}

/* The draw's depth and stencil state with nothing written: the tests as the draw makes them, against what the draw itself will meet */
static ID3D11DepthStencilState *hb_depth(ID3D11DepthStencilState *game)
{
    D3D11_DEPTH_STENCIL_DESC d;
    unsigned i;
    if (!game) return s_depth_off;
    for (i = 0; i < s_hb_nds; i++)
        if (s_hb_ds[i].game == game) return s_hb_ds[i].hb;
    if (s_hb_nds == 32) return 0;
    ID3D11DepthStencilState_GetDesc(game, &d);
    d.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    d.StencilWriteMask = 0;
    d.FrontFace.StencilFailOp = d.FrontFace.StencilDepthFailOp = d.FrontFace.StencilPassOp = D3D11_STENCIL_OP_KEEP;
    d.BackFace.StencilFailOp = d.BackFace.StencilDepthFailOp = d.BackFace.StencilPassOp = D3D11_STENCIL_OP_KEEP;
    s_hb_ds[s_hb_nds].game = game;
    ID3D11Device_CreateDepthStencilState(s_dev, &d, &s_hb_ds[s_hb_nds].hb);
    return s_hb_ds[s_hb_nds++].hb;
}

/* A draw into the split target, bound and about to be drawn (gpu_draw): first the same draw into the buffer, twice, with hb_blend's and hb_depth's
 * states; then the draw's own targets, blend and depth state back, and its index buffer bound for draw_issue */
static void hb_draw(ID3D11Buffer *ixb, unsigned nverts)
{
    ID3D11BlendState *bs;
    ID3D11DepthStencilState *ds;
    ID3D11RenderTargetView *hbv;
    int skip = 0, k;
    if (!s_hb_of || s_target[0] != s_hb_of || s_target[1] || !s_hb_rtv) return;
    hbv = s_sf.rtv[0] && s_sf.rtv[0] == s_hb_of->mrtv ? hb_ms(s_hb_of) : s_hb_rtv;   /* MSAA: the buffer's twin when the target's twin is bound */
    if (!hbv) return;
    if (hbv == s_hb_mrtv) s_hb_mused = 1;
    bs = hb_blend(s_sf.bs, &skip);
    ds = hb_depth(s_sf.ds);
    if (!bs || !ds || skip) return;
    s_hb_draws++;
    if (ixb) ID3D11DeviceContext_IASetIndexBuffer(s_ctx, ixb, DXGI_FORMAT_R32_UINT, 0), s_sf.ib = ixb;
    ID3D11DeviceContext_OMSetRenderTargets(s_ctx, 1, &hbv, s_sf.dsv);
    ID3D11DeviceContext_OMSetBlendState(s_ctx, bs, s_sf.bf, 0xFFFFFFFF);
    ID3D11DeviceContext_OMSetDepthStencilState(s_ctx, ds, s_sf.sref);
    for (k = 0; k < 2; k++) {
        if (ixb) ID3D11DeviceContext_DrawIndexed(s_ctx, nverts, 0, 0);
        else ID3D11DeviceContext_Draw(s_ctx, nverts, 0);
    }
    ID3D11DeviceContext_OMSetRenderTargets(s_ctx, 4, s_sf.rtv, s_sf.dsv);
    ID3D11DeviceContext_OMSetBlendState(s_ctx, s_sf.bs, s_sf.bf, 0xFFFFFFFF);
    ID3D11DeviceContext_OMSetDepthStencilState(s_ctx, s_sf.ds, s_sf.sref);
}

/* A colour clear of the split target: its split is over (the buffer is not shown) */
static void hb_cleared(XbHostTex *t) { if (t && t == s_hb_of) s_hb_of = 0, s_hb_shown = 0; }

/* A resolve (xb_gpu_resolve): of the split target, its destination is the frame's picture with the buffer; another resolve into that texture ends it */
static void hb_resolved(XbHostTex *src, XbHostTex *dst)
{
    if (src && src == s_hb_of) s_hb_shown = dst;
    else if (dst && dst == s_hb_shown) s_hb_shown = 0;
}

/* The buffer to add at present, when the frame shown is a resolve of the split target, or that target, at the buffer's size; then the next
 * frame starts unsplit */
static ID3D11ShaderResourceView *hb_present(XbHostTex *src)
{
    ID3D11ShaderResourceView *v = src && (src == s_hb_shown || src == s_hb_of) && src->w == s_hb_w && src->h == s_hb_h && hb_native_now() ? s_hb_srv : 0;
    static unsigned n;
    if (v && s_hb_mused && s_hb_mtex) ID3D11DeviceContext_ResolveSubresource(s_ctx, (ID3D11Resource *)s_hb_tex, 0, (ID3D11Resource *)s_hb_mtex, 0, DXGI_FORMAT_R16G16B16A16_FLOAT);
    s_hb_mused = 0;
    if (v && (!n++ || n % 3600 == 0)) port_log("d3d host: high-brightness buffer shown (%u frames), %u draws over it this frame\n", n, s_hb_draws);
    s_hb_of = 0, s_hb_shown = 0, s_hb_draws = 0;
    return v;
}

/* hb_variant: a pixel shader with XB_HDR_EDITS entries gets ps_hdr, its text with every one of them replaced */
static void make_hdr(HostShader *h, const XbShader *s)
{
#ifdef XB_HDR_EDITS
    static const struct { u32 addr; const char *from, *to; } e[] = {XB_HDR_EDITS};
    char *src = 0, *at;
    unsigned i, n = 0;
    for (i = 0; i < sizeof e / sizeof e[0]; i++) {
        size_t len, k, m;
        if (e[i].addr != s->addr) continue;
        if (!src) src = _strdup(s->hlsl ? s->hlsl : "");
        at = src ? strstr(src, e[i].from) : 0;
        if (!at) { port_log("native HDR: shader %08x's edit %u not found as built: left out\n", s->addr, i); continue; }
        len = strlen(src), k = strlen(e[i].from), m = strlen(e[i].to);
        {
            char *t = (char *)malloc(len - k + m + 1);
            if (!t) continue;
            memcpy(t, src, (size_t)(at - src));
            memcpy(t + (at - src), e[i].to, m);
            memcpy(t + (at - src) + m, at + k, len - (size_t)(at - src) - k + 1);
            free(src), src = t, n++;
        }
    }
    if (n) {
        h->ps_hdr = hb_ps(src, "main");
        port_log("native HDR: pixel shader %08x drawn with %u edit%s while HDR is on%s\n", s->addr, n, n == 1 ? "" : "s", h->ps_hdr ? "" : ": did not compile, drawn as built");
    }
    free(src);
#else
    (void)h, (void)s;
#endif
}

/* draw_bind: the shader's native HDR edit while native HDR is on, made at its first such draw, so SDR play compiles nothing for it; else 0 */
static ID3D11PixelShader *hb_variant(HostShader *h, const XbShader *s)
{
    if (!h || !s || !hb_native_now()) return 0;
    if (!h->hdr_tried) h->hdr_tried = 1, make_hdr(h, s);
    return h->ps_hdr;
}
#else
static ID3D11PixelShader *hb_variant(HostShader *h, const XbShader *s) { (void)h, (void)s; return 0; }
static void hb_before_draw(void) {}
static void hb_eye_swap(void) {}
static void hb_draw(ID3D11Buffer *ixb, unsigned nverts) { (void)ixb, (void)nverts; }
static void hb_cleared(XbHostTex *t) { (void)t; }
static void hb_resolved(XbHostTex *src, XbHostTex *dst) { (void)src, (void)dst; }
static ID3D11ShaderResourceView *hb_present(XbHostTex *src) { (void)src; return 0; }
#endif
