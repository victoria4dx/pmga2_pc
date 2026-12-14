/* xb_gpu_dlss_taa.h (included by xb_gpu_dlss.h): the frame's other twins brought up steady, by accumulating them over frames as DLSS does.
 * One translation unit with xb_gpu.c.
 *
 * The user, 2026-12-11: "DLSS needs tweaking. There is shimmering in certain areas of the game with it enabled, such as the screen in the
 * plaza." The game's 3D pass writes four colour targets and depth; DLSS brings up one (the lit colour). The others feed the game's
 * full-screen passes: target 2 holds the emissive light (the plaza screen's picture), and the fog and edge passes read the depth and the
 * normals. Brought up alone from a jittered twin, each moved with the jitter, so the screen and every far edge shimmered (8 consecutive
 * plaza frames: the screen changed by 10.8 a frame against 0.02 without DLSS, 0.03 with the jitter off).
 * Each such target now keeps a history at the frame's size (two textures, written in turns): this frame's twin texel nearest to where the
 * jitter moved the pixel (nearest, not bilinear: over the jitter's phases the history gathers the detail a filtered sample would blur) is blended with last frame's history read where the camera's motion vectors (dl_motion) put the pixel, clamped to the
 * twin's 3x3 neighbourhood so moved or uncovered things do not trail. Depth is accumulated the same way (its history a float texture),
 * so an edge's depth settles between the two sides instead of flipping. XB_DLSS_TAA=0: the plain bilinear (nearest for depth) bring-up.
 * Nearest existing: dl_eval - DLSS itself does this for one target; a second DLSS feature per target would cost an evaluation each and
 * cannot take depth. */
static ID3D11PixelShader *s_dt_ps, *s_dt_zps;
static float s_dt_keep = 0.9f;   /* the history's share */

static const char *const dt_src =
    "cbuffer K : register(b4) { row_major float4x4 m; float4 a; float4 b; };\n"   /* a.xy 1/out size, a.zw twin size; b.xy jitter (twin px), b.z out/twin, b.w history's share */
    "Texture2D<float4> c : register(t0);\n"
    "Texture2D<float4> hs : register(t1);\n"
    "Texture2D<float2> mv : register(t2);\n"
    "SamplerState s : register(s0);\n"
    "struct O { float4 c : SV_Target0; float4 h : SV_Target1; };\n"
    "void around(float2 p, out float2 tp, out int2 ti, out float2 prev) {\n"
    "    tp = p * a.xy * a.zw + b.xy; ti = clamp(int2(tp), 0, int2(a.zw) - 1);\n"
    "    prev = (p + mv.Load(int3(ti, 0)) * b.z) * a.xy; }\n"
    "O taa(float4 p : SV_Position) {\n"
    "    float2 tp, prev; int2 ti; around(p.xy, tp, ti, prev);\n"
    "    float4 v = c.Load(int3(ti, 0)), lo = v, hi = v;\n"
    "    [unroll] for (int y = -1; y <= 1; y++) [unroll] for (int x = -1; x <= 1; x++) {\n"
    "        float4 n = c.Load(int3(clamp(ti + int2(x, y), 0, int2(a.zw) - 1), 0)); lo = min(lo, n); hi = max(hi, n); }\n"
    "    O o; o.c = v;\n"
    "    if (b.w > 0 && all(prev >= 0) && all(prev <= 1)) o.c = lerp(v, clamp(hs.SampleLevel(s, prev, 0), lo, hi), b.w);\n"
    "    o.h = o.c; return o; }\n"
    "struct OZ { float4 h : SV_Target0; float d : SV_Depth; };\n"
    "OZ ztaa(float4 p : SV_Position) {\n"
    "    float2 tp, prev; int2 ti; around(p.xy, tp, ti, prev);\n"
    "    float v = c.Load(int3(ti, 0)).r, lo = v, hi = v;\n"
    "    [unroll] for (int y = -1; y <= 1; y++) [unroll] for (int x = -1; x <= 1; x++) {\n"
    "        float n = c.Load(int3(clamp(ti + int2(x, y), 0, int2(a.zw) - 1), 0)).r; lo = min(lo, n); hi = max(hi, n); }\n"
    "    OZ o; o.d = v;\n"
    "    if (b.w > 0 && all(prev >= 0) && all(prev <= 1)) o.d = lerp(v, clamp(hs.Load(int3(prev / a.xy, 0)).r, lo, hi), b.w);\n"
    "    o.h = o.d; return o; }\n";

static void dt_release(XbHostTex *t)   /* as ms_release does for them */
{
    for (int i = 0; i < 2; i++) {
        if (t->hsrv[i]) ID3D11ShaderResourceView_Release(t->hsrv[i]);
        if (t->hrtv[i]) ID3D11RenderTargetView_Release(t->hrtv[i]);
        if (t->htex[i]) ID3D11Texture2D_Release(t->htex[i]);
        t->hsrv[i] = 0, t->hrtv[i] = 0, t->htex[i] = 0;
    }
    t->hf = 0;
}

static int dt_init(void)
{
    static int tried;
    static const char *const e[2] = {"taa", "ztaa"};
    ID3D11PixelShader **ps[2] = {&s_dt_ps, &s_dt_zps};
    if (tried) return s_dt_ps && s_dt_zps;
    tried = 1;
    if (getenv("XB_DLSS_TAA") && !atoi(getenv("XB_DLSS_TAA"))) return 0;
    for (int k = 0; k < 2; k++) {
        ID3DBlob *code = 0, *err = 0;
        if (SUCCEEDED(D3DCompile(dt_src, strlen(dt_src), "dlss_taa", 0, 0, e[k], "ps_5_0", 0, 0, &code, &err)))
            ID3D11Device_CreatePixelShader(s_dev, ID3D10Blob_GetBufferPointer(code), ID3D10Blob_GetBufferSize(code), 0, ps[k]), ID3D10Blob_Release(code);
        else port_log("d3d host: DLSS's %s did not compile: %s\n", e[k], err ? (const char *)ID3D10Blob_GetBufferPointer(err) : "?");
        if (err) ID3D10Blob_Release(err);
    }
    port_log("d3d host: DLSS: the other targets accumulated over frames%s\n", s_dt_ps && s_dt_zps ? "" : " - not available, brought up plainly");
    return s_dt_ps && s_dt_zps;
}

/* t's two histories at its size: its own format for colour, a float for depth */
static int dt_history(XbHostTex *t)
{
    D3D11_TEXTURE2D_DESC d;
    if (t->htex[0]) return 1;
    ID3D11Texture2D_GetDesc(t->tex, &d);
    d.MipLevels = d.ArraySize = 1, d.SampleDesc.Count = 1, d.SampleDesc.Quality = 0, d.MiscFlags = 0, d.CPUAccessFlags = 0, d.Usage = D3D11_USAGE_DEFAULT;
    d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    if (t->depth) d.Format = DXGI_FORMAT_R32_FLOAT;
    for (int i = 0; i < 2; i++) {
        if (FAILED(ID3D11Device_CreateTexture2D(s_dev, &d, 0, &t->htex[i]))) return dt_release(t), 0;
        ID3D11Device_CreateRenderTargetView(s_dev, (ID3D11Resource *)t->htex[i], 0, &t->hrtv[i]);
        ID3D11Device_CreateShaderResourceView(s_dev, (ID3D11Resource *)t->htex[i], 0, &t->hsrv[i]);
        if (!t->hrtv[i] || !t->hsrv[i]) return dt_release(t), 0;
    }
    return 1;
}

/* t (not DLSS's target) brought up from its twin with its history; 0 when it cannot be (then the plain bring-up) */
static int dt_up(XbHostTex *t, unsigned tw, unsigned th)
{
    D3D11_MAPPED_SUBRESOURCE mp;
    D3D11_VIEWPORT vp;
    ID3D11RenderTargetView *rt[2];
    ID3D11ShaderResourceView *sv[3], *none[3] = {0, 0, 0};
    static const float id[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    float a[4], b[4];
    unsigned cur;
    int valid;
    if (!dt_init() || !dl_motion(tw, th) || !dt_history(t) || (t->depth ? !t->dsv : !t->rtv)) return 0;
    valid = t->hf == s_dl_frame;   /* written the frame before */
    cur = t->hcur ^= 1u;
    a[0] = 1.0f / (float)t->w, a[1] = 1.0f / (float)t->h, a[2] = (float)tw, a[3] = (float)th;
    b[0] = s_dl_sx, b[1] = s_dl_sy, b[2] = (float)t->w / (float)tw, b[3] = valid ? s_dt_keep : 0.0f;
    if (SUCCEEDED(ID3D11DeviceContext_Map(s_ctx, (ID3D11Resource *)s_dl_cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &mp))) {
        memcpy(mp.pData, id, 64), memcpy((char *)mp.pData + 64, a, 16), memcpy((char *)mp.pData + 80, b, 16);
        ID3D11DeviceContext_Unmap(s_ctx, (ID3D11Resource *)s_dl_cb, 0);
    }
    xb_gpu_filter_reset();
    rt[0] = t->depth ? t->hrtv[cur] : t->rtv, rt[1] = t->depth ? 0 : t->hrtv[cur];
    sv[0] = t->msrv, sv[1] = t->hsrv[cur ^ 1u], sv[2] = s_dl_mv_srv;
    vp.TopLeftX = vp.TopLeftY = 0, vp.Width = (float)t->w, vp.Height = (float)t->h, vp.MinDepth = 0, vp.MaxDepth = 1;
    ID3D11DeviceContext_OMSetRenderTargets(s_ctx, t->depth ? 1 : 2, rt, t->depth ? t->dsv : 0);
    ID3D11DeviceContext_RSSetViewports(s_ctx, 1, &vp);
    ID3D11DeviceContext_RSSetState(s_ctx, s_raster);
    ID3D11DeviceContext_OMSetBlendState(s_ctx, 0, 0, 0xFFFFFFFF);
    ID3D11DeviceContext_OMSetDepthStencilState(s_ctx, t->depth ? s_ms_zall : s_depth_off, 0);
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 0, 3, sv);
    ID3D11DeviceContext_PSSetConstantBuffers(s_ctx, 4, 1, &s_dl_cb);
    ID3D11DeviceContext_PSSetSamplers(s_ctx, 0, 1, &s_sampler);
    ID3D11DeviceContext_IASetPrimitiveTopology(s_ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_IASetInputLayout(s_ctx, 0);
    ID3D11DeviceContext_VSSetShader(s_ctx, s_blit_vs, 0, 0);
    ID3D11DeviceContext_GSSetShader(s_ctx, 0, 0, 0);
    ID3D11DeviceContext_PSSetShader(s_ctx, t->depth ? s_dt_zps : s_dt_ps, 0, 0);
    ID3D11DeviceContext_Draw(s_ctx, 3, 0);
    ID3D11DeviceContext_PSSetShaderResources(s_ctx, 0, 3, none);
    ID3D11DeviceContext_OMSetRenderTargets(s_ctx, 0, 0, 0);
    t->hf = s_dl_frame + 1u;
    return 1;
}
