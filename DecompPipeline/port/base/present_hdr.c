/* HDR output for every port (the user, 2026-12-07: "Implement HDR support with a peak nits and paper white adjustment slider, and allow these
 * values to also be manually entered"). With Display > HDR output on and Windows' HDR on for the display, the swap chain is FP16 scRGB (linear,
 * Rec.709 primaries, 1.0 = 80 nits) and present.c draws the frame into it through ps_main below instead of copying it. Two ways in:
 *
 * Native (the user, 2026-12-07: "a native implementation instead of simply an inverse tone map from SDR. Ensure that the menus and UI elements
 * retain appropriate levels of brightness"): a console that calls gfx_hdr_native(1) draws the game's own light past 1.0 into the frame while HDR
 * is on (the Xbox 360 kit for a game whose xb_game.h has XB_HDR_NATIVE: the scene's and post passes' 8-bit targets keep what their shaders write
 * over 1, the HUD and menus are still cut at 1), and the frame is FP16 then (gfx_hdr_frame_format). The frame's values are the game's display
 * code values: decoded with a 2.2 power, 1.0 is paper white, and the light the 8-bit picture cut off sits above it. Everything up to the knee
 * (half the peak, at least paper white, or 3/4 of the peak when the peak is under 4/3 of paper white) is shown as it is, so the menus, the HUD
 * and every SDR part of the picture keep their brightness at paper white at any peak; above the knee the largest channel rolls off toward the peak,
 *   y = k + (r - k)(1 - e^(-(x - k)/(r - k))), r = peak/paper,
 * with the slope 1 at the knee, the hue kept and the peak never passed.
 * Expanded (every other console, whose frames are 8-bit SDR): the code values are decoded with a 2.2 power and the highlights above linear 0.6
 * are expanded on a curve that keeps the slope there and ends at the peak, y = s + (1 - s) t / (1 - t (1 - 1/m)), t = (Y - s) / (1 - s),
 * m = (r - s) / (1 - s), on the luminance, each channel capped at the peak.
 *
 * Settings: hdr=on|off (an option of the base's: Display menu, live), hdr-peak-nits=N (100 to 10000, default 1000) and hdr-paper-white=N
 * (80 to 500, default 200), the launcher's sliders and boxes; the same as --hdr-peak-nits / --hdr-paper-white, read again when the settings
 * file changes. With Windows' HDR off the picture stays SDR (logged): scRGB values over 1 would only clip there.
 * Headless runs make no swap chain; with --hdr on the path is still taken (the console draws natively, the frame is FP16) and at vertical blank
 * PORT_HDR_CHECK_AT (default 600; a list a,b,c for several) the pass is drawn into an FP16 target of the frame's size and logged: how much of the
 * frame is over paper white and by how much, and the output in nits ("gfx: HDR check"). PORT_HDR_CHECK_DUMP=FILE also writes the output there
 * (FILE_<blank>.bin: "HDRC", width, height, then RGB nits as floats, rows top down), for pictures made off the machine's display.
 *
 * Nearest existing: present.c show_inner (the copy this replaces when on) and present_device.c create_swap_chain (the swap chain this changes
 * the format of): a file of its own for the 400-line cap and so neither grows a shader. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "present.h"
#include "console.h"
#include "host.h"

static const PortOption k_options[] = {
    {"hdr", "Display", "&HDR output (Windows HDR on; peak and paper white in the launcher)", PORT_MENU_CHECK, NULL, NULL, 0u, 0u, 0u, 0u, NULL},
};
const PortOptions port_hdr_options = {k_options, 1u};   /* the base's own (game_options.c) */

static float g_peak = 1000.0f, g_paper = 200.0f;
static int g_peak_set, g_paper_set;   /* given on the command line: the settings file's later changes still apply */
float gfx_hdr_nits(int paper) { return paper ? g_paper : g_peak; }
static int g_on;                      /* the swap chain is scRGB now (headless: the path is taken for the check) */
static int g_native;                  /* the console draws the game's own light past 1.0 while HDR is on (gfx_hdr_native) */
static int g_display_hdr = -1;        /* the window's display has Windows' HDR on: -1 not asked */
static float g_display_peak;          /* its reported peak, nits (0 unknown) */
static ID3D11VertexShader *g_vs;
static ID3D11PixelShader *g_ps;
static ID3D11Buffer *g_cb;
static ID3D11ShaderResourceView *g_srv;                /* of g_gfx.frame */
static ID3D11Texture2D *g_srv_of, *g_check;            /* g_check: headless, the stand-in back buffer */
static ID3D11RenderTargetView *g_check_rtv;
static int g_failed;
static unsigned g_seen_changes = ~0u;

static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

int gfx_hdr_option(const char *arg, const char *value)
{
    if (!value) return 0;
    if (!strcmp(arg, "--hdr-peak-nits")) return g_peak = clampf((float)atof(value), 100.0f, 10000.0f), g_peak_set = 1, 2;
    if (!strcmp(arg, "--hdr-paper-white")) return g_paper = clampf((float)atof(value), 80.0f, 500.0f), g_paper_set = 1, 2;
    return 0;
}

/* the settings file's numbers, again whenever it changed (the launcher or a hand edit while the game runs) */
static void read_numbers(void)
{
    char path[1024], line[256];
    const char *f;
    FILE *in;
    if (port_settings_changes() == g_seen_changes) return;
    g_seen_changes = port_settings_changes();
    f = port_settings_file();
    if (!f || !*f) return;
    snprintf(path, sizeof path, "%s", f);
    if (fopen_s(&in, path, "r") || !in) return;
    while (fgets(line, sizeof line, in)) {
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        if (!strcmp(line, "hdr-peak-nits") && !g_peak_set) g_peak = clampf((float)atof(eq + 1), 100.0f, 10000.0f);
        if (!strcmp(line, "hdr-paper-white") && !g_paper_set) g_paper = clampf((float)atof(eq + 1), 80.0f, 500.0f);
    }
    fclose(in);
}

static const char k_hlsl[] =
    "Texture2D<float4> t0 : register(t0);\n"
    "cbuffer k : register(b0) { float4 k0; float4 k1; };   // k0: paper/80, peak/paper, knee, m; k1.xy: the frame's corner in the target, z: native\n"
    "struct V { float4 p : SV_Position; };\n"
    "V vs_main(uint id : SV_VertexID) { V o; float2 t = float2((id << 1) & 2, id & 2); o.p = float4(t * float2(2, -2) + float2(-1, 1), 0, 1); return o; }\n"
    "float4 ps_main(V i) : SV_Target {\n"
    "    float3 v = t0.Load(int3(int2(i.p.xy - k1.xy), 0)).rgb, c;\n"
    "    float r = k0.y, s = k0.z;\n"
    "    if (k1.z > 0) {   // native: the game's own values, 1 = paper white, its light past 1 above it\n"
    "        c = pow(max(v, 0), 2.2);\n"
    "        float x = max(c.r, max(c.g, c.b));\n"
    "        if (x > s) c *= (s + (r - s) * (1 - exp(-(x - s) / max(r - s, 1e-4)))) / x;\n"
    "    } else {          // expanded: an SDR picture's highlights above the knee\n"
    "        c = pow(saturate(v), 2.2);\n"
    "        float y = dot(c, float3(0.2126, 0.7152, 0.0722)), m = k0.w, h = y;\n"
    "        if (y > s) { float t = (y - s) / (1 - s); h = s + (1 - s) * t / max(1 - t * (1 - 1 / m), 1e-4); }\n"
    "        c = min(c * (y > 1e-6 ? h / y : 1), r);\n"
    "    }\n"
    "    return float4(c * k0.x, 1);\n"
    "}\n";

static int make_pass(void)
{
    D3D11_BUFFER_DESC b;
    if (g_ps) return 1;
    if (g_failed) return 0;
    if (!gfx_shaders(k_hlsl, "hdr", &g_vs, &g_ps)) return g_failed = 1, 0;
    memset(&b, 0, sizeof b);
    b.ByteWidth = 32, b.Usage = D3D11_USAGE_DEFAULT, b.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    if (FAILED(ID3D11Device_CreateBuffer(g_gfx.dev, &b, NULL, &g_cb))) return g_failed = 1, 0;
    return 1;
}

/* Windows' HDR on the window's display (DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020), and its peak */
static int display_hdr(void)
{
    IDXGIOutput *o = NULL;
    IDXGIOutput6 *o6 = NULL;
    DXGI_OUTPUT_DESC1 d;
    int on = 0;
    if (!g_gfx.swap || FAILED(IDXGISwapChain1_GetContainingOutput(g_gfx.swap, &o))) return 0;
    if (SUCCEEDED(IDXGIOutput_QueryInterface(o, &IID_IDXGIOutput6, (void **)&o6))) {
        if (SUCCEEDED(IDXGIOutput6_GetDesc1(o6, &d))) on = d.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020, g_display_peak = d.MaxLuminance;
        IDXGIOutput6_Release(o6);
    }
    IDXGIOutput_Release(o);
    return on;
}

int gfx_hdr_wanted(void) { return port_option("hdr") == 1; }
int gfx_hdr_on(void) { return g_on; }
DXGI_FORMAT gfx_hdr_format(void) { return g_on ? DXGI_FORMAT_R16G16B16A16_FLOAT : DXGI_FORMAT_R8G8B8A8_UNORM; }
void gfx_hdr_native(int on) { g_native = on; }
/* the frame's format: FP16 while HDR is on for a console that draws natively (its values over 1 kept), else 8-bit as always */
DXGI_FORMAT gfx_hdr_frame_format(void) { return g_on && g_native ? DXGI_FORMAT_R16G16B16A16_FLOAT : DXGI_FORMAT_R8G8B8A8_UNORM; }

static void say_state(void)
{
    port_log("gfx: HDR output %s (%s; peak %.0f nits, paper white %.0f nits; the display reports a %.0f nit peak)\n", g_on ? "on" : "off",
             !g_on ? "SDR" : g_native ? "native: the game's own light past white, FP16 frame" : "the SDR picture's highlights expanded", (double)g_peak,
             (double)g_paper, (double)g_display_peak);
}

/* present.c, before a frame is shown: the swap chain's format follows the option (and Windows' HDR). 1 if it changed (the targets were made
 * again: the frame shown this time is dropped, the next one is drawn into the new frame) */
int gfx_hdr_follow(void)
{
    int want = gfx_hdr_wanted(), hdr, old = g_on;
    IDXGISwapChain3 *s3 = NULL;
    if (!g_gfx.swap) return 0;
    if (want && g_display_hdr < 0) g_display_hdr = display_hdr();
    if (!want) g_display_hdr = -1;   /* asked again next time it is turned on (the window may be on another display) */
    hdr = want && g_display_hdr == 1 && make_pass();
    if (hdr == g_on) return 0;
    if (want && g_display_hdr != 1) {
        static int said;
        if (!said++) port_log("gfx: HDR output asked for, but Windows' HDR is off for this display: the picture stays SDR\n");
        if (!hdr && !old) return 0;
    }
    g_on = hdr;
    if (!gfx_resize(g_gfx.out_w, g_gfx.out_h)) { g_on = old; return 0; }
    if (SUCCEEDED(IDXGISwapChain1_QueryInterface(g_gfx.swap, &IID_IDXGISwapChain3, (void **)&s3))) {
        DXGI_COLOR_SPACE_TYPE cs = g_on ? DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709 : DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709;
        UINT ok = 0;
        if (SUCCEEDED(IDXGISwapChain3_CheckColorSpaceSupport(s3, cs, &ok)) && (ok & DXGI_SWAP_CHAIN_COLOR_SPACE_SUPPORT_FLAG_PRESENT))
            IDXGISwapChain3_SetColorSpace1(s3, cs);
        IDXGISwapChain3_Release(s3);
    }
    read_numbers();
    say_state();
    return 1;
}

static void constants(void)
{
    float k[8], r;
    read_numbers();
    r = g_peak / g_paper;
    k[0] = g_paper / 80.0f, k[1] = r;
    if (g_native) {
        k[2] = fmaxf(fminf(1.0f, 0.75f * r), 0.5f * r), k[3] = 0.0f;   /* the knee: half the peak, at least paper white unless the peak is near */
    } else {
        k[2] = 0.6f, k[3] = (r - k[2]) / (1.0f - k[2]);
        if (k[3] < 0.05f) k[3] = 0.05f;
    }
    k[4] = (float)g_gfx.frame_x, k[5] = (float)g_gfx.frame_y, k[6] = g_native ? 1.0f : 0.0f, k[7] = 0.0f;
    ID3D11DeviceContext_UpdateSubresource(g_gfx.ctx, (ID3D11Resource *)g_cb, 0, NULL, k, 0, 0);
}

/* The device context's state the pass changes, put back after it: a renderer that keeps track of what it last set (the Xbox 360 kit's shaders,
 * targets and constants) finds it as it left it */
typedef struct {
    ID3D11RenderTargetView *rtv[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT];
    ID3D11DepthStencilView *dsv;
    D3D11_VIEWPORT vp[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE];
    UINT nvp, mask, sref;
    ID3D11RasterizerState *rs;
    ID3D11BlendState *bs;
    FLOAT bf[4];
    ID3D11DepthStencilState *ds;
    ID3D11InputLayout *il;
    D3D11_PRIMITIVE_TOPOLOGY top;
    ID3D11VertexShader *vs;
    ID3D11GeometryShader *gs;
    ID3D11PixelShader *ps;
    ID3D11Buffer *cb;
    ID3D11ShaderResourceView *srv;
} Saved;

static void save(Saved *s)
{
    ID3D11DeviceContext *c = g_gfx.ctx;
    s->nvp = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
    ID3D11DeviceContext_OMGetRenderTargets(c, D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, s->rtv, &s->dsv);
    ID3D11DeviceContext_RSGetViewports(c, &s->nvp, s->vp);
    ID3D11DeviceContext_RSGetState(c, &s->rs);
    ID3D11DeviceContext_OMGetBlendState(c, &s->bs, s->bf, &s->mask);
    ID3D11DeviceContext_OMGetDepthStencilState(c, &s->ds, &s->sref);
    ID3D11DeviceContext_IAGetInputLayout(c, &s->il);
    ID3D11DeviceContext_IAGetPrimitiveTopology(c, &s->top);
    ID3D11DeviceContext_VSGetShader(c, &s->vs, NULL, NULL);
    ID3D11DeviceContext_GSGetShader(c, &s->gs, NULL, NULL);
    ID3D11DeviceContext_PSGetShader(c, &s->ps, NULL, NULL);
    ID3D11DeviceContext_PSGetConstantBuffers(c, 0, 1, &s->cb);
    ID3D11DeviceContext_PSGetShaderResources(c, 0, 1, &s->srv);
}

#define REL(x) do { if (x) IUnknown_Release((IUnknown *)(x)); } while (0)
static void restore(Saved *s)
{
    ID3D11DeviceContext *c = g_gfx.ctx;
    unsigned i;
    ID3D11DeviceContext_OMSetRenderTargets(c, D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, s->rtv, s->dsv);
    if (s->nvp) ID3D11DeviceContext_RSSetViewports(c, s->nvp, s->vp);
    ID3D11DeviceContext_RSSetState(c, s->rs);
    ID3D11DeviceContext_OMSetBlendState(c, s->bs, s->bf, s->mask);
    ID3D11DeviceContext_OMSetDepthStencilState(c, s->ds, s->sref);
    ID3D11DeviceContext_IASetInputLayout(c, s->il);
    ID3D11DeviceContext_IASetPrimitiveTopology(c, s->top);
    ID3D11DeviceContext_VSSetShader(c, s->vs, NULL, 0);
    ID3D11DeviceContext_GSSetShader(c, s->gs, NULL, 0);
    ID3D11DeviceContext_PSSetShader(c, s->ps, NULL, 0);
    ID3D11DeviceContext_PSSetConstantBuffers(c, 0, 1, &s->cb);
    ID3D11DeviceContext_PSSetShaderResources(c, 0, 1, &s->srv);
    for (i = 0; i < D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT; i++) REL(s->rtv[i]);
    REL(s->dsv); REL(s->rs); REL(s->bs); REL(s->ds); REL(s->il); REL(s->vs); REL(s->gs); REL(s->ps); REL(s->cb); REL(s->srv);
}

/* the frame drawn into rtv at the frame's place, through the curve */
static int draw_pass(ID3D11RenderTargetView *rtv)
{
    D3D11_VIEWPORT vp;
    Saved sv;
    if (!make_pass() || !g_gfx.frame) return 0;
    if (g_srv_of != g_gfx.frame) {
        if (g_srv) ID3D11ShaderResourceView_Release(g_srv);
        g_srv = NULL, g_srv_of = NULL;
        if (FAILED(ID3D11Device_CreateShaderResourceView(g_gfx.dev, (ID3D11Resource *)g_gfx.frame, NULL, &g_srv))) return 0;
        g_srv_of = g_gfx.frame;
    }
    save(&sv);
    constants();
    vp.TopLeftX = (float)g_gfx.frame_x, vp.TopLeftY = (float)g_gfx.frame_y, vp.Width = (float)g_gfx.frame_w, vp.Height = (float)g_gfx.frame_h;
    vp.MinDepth = 0.0f, vp.MaxDepth = 1.0f;
    ID3D11DeviceContext_OMSetRenderTargets(g_gfx.ctx, 1, &rtv, NULL), ID3D11DeviceContext_RSSetViewports(g_gfx.ctx, 1, &vp);
    ID3D11DeviceContext_RSSetState(g_gfx.ctx, NULL), ID3D11DeviceContext_OMSetBlendState(g_gfx.ctx, NULL, NULL, 0xffffffffu);
    ID3D11DeviceContext_OMSetDepthStencilState(g_gfx.ctx, NULL, 0), ID3D11DeviceContext_IASetInputLayout(g_gfx.ctx, NULL);
    ID3D11DeviceContext_IASetPrimitiveTopology(g_gfx.ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(g_gfx.ctx, g_vs, NULL, 0), ID3D11DeviceContext_GSSetShader(g_gfx.ctx, NULL, NULL, 0);
    ID3D11DeviceContext_PSSetShader(g_gfx.ctx, g_ps, NULL, 0), ID3D11DeviceContext_PSSetConstantBuffers(g_gfx.ctx, 0, 1, &g_cb);
    ID3D11DeviceContext_PSSetShaderResources(g_gfx.ctx, 0, 1, &g_srv), ID3D11DeviceContext_Draw(g_gfx.ctx, 3, 0);
    restore(&sv);
    return 1;
}

/* present.c show_inner: the frame into the back buffer through the curve, 1 if done (else the plain copy) */
int gfx_hdr_draw(ID3D11RenderTargetView *back)
{
    return g_on && draw_pass(back);
}

static float half_float(unsigned short h)
{
    unsigned e = (h >> 10) & 31u, f = h & 1023u;
    float v = e ? ldexpf((float)(f | 1024u), (int)e - 25) : ldexpf((float)f, -24);
    return (h & 0x8000u) ? -v : v;
}

/* a texture of the device's read back (staging): the caller unmaps and releases it; NULL if it could not be read */
static ID3D11Texture2D *read_back(ID3D11Texture2D *src, D3D11_MAPPED_SUBRESOURCE *m)
{
    D3D11_TEXTURE2D_DESC d;
    ID3D11Texture2D *rd = NULL;
    ID3D11Texture2D_GetDesc(src, &d);
    d.BindFlags = 0, d.MiscFlags = 0, d.Usage = D3D11_USAGE_STAGING, d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    if (FAILED(ID3D11Device_CreateTexture2D(g_gfx.dev, &d, NULL, &rd))) return NULL;
    ID3D11DeviceContext_CopyResource(g_gfx.ctx, (ID3D11Resource *)rd, (ID3D11Resource *)src);
    if (FAILED(ID3D11DeviceContext_Map(g_gfx.ctx, (ID3D11Resource *)rd, 0, D3D11_MAP_READ, 0, m))) {
        ID3D11Texture2D_Release(rd);
        return NULL;
    }
    return rd;
}

/* the frame's own values (native: how much of it is over paper white, and how far) */
static void check_frame(unsigned at)
{
    D3D11_TEXTURE2D_DESC d;
    D3D11_MAPPED_SUBRESOURCE m;
    ID3D11Texture2D *rd;
    unsigned x, y, n = 0, over = 0, over2 = 0;
    float top = 0.0f, sum = 0.0f;
    ID3D11Texture2D_GetDesc(g_gfx.frame, &d);
    if (d.Format != DXGI_FORMAT_R16G16B16A16_FLOAT || !(rd = read_back(g_gfx.frame, &m))) return;
    for (y = 0; y < d.Height; y += 3)
        for (x = 0; x < d.Width; x += 3) {
            const unsigned short *p = (const unsigned short *)((const unsigned char *)m.pData + (size_t)y * m.RowPitch) + (size_t)x * 4u;
            float v = fmaxf(half_float(p[0]), fmaxf(half_float(p[1]), half_float(p[2])));
            top = fmaxf(top, v);
            sum += v, n++, over += v > 1.0f, over2 += v > 2.0f;
        }
    ID3D11DeviceContext_Unmap(g_gfx.ctx, (ID3D11Resource *)rd, 0);
    ID3D11Texture2D_Release(rd);
    port_log("gfx: HDR check at blank %u: the frame (native, 1 = paper white): mean of the brightest channel %.3f, largest %.3f; %.2f%% over 1, %.2f%% over 2\n",
             at, n ? (double)(sum / (float)n) : 0.0, (double)top, n ? 100.0 * over / n : 0.0, n ? 100.0 * over2 / n : 0.0);
}

/* Headless with --hdr on: the path taken (the frame made FP16 for a native console) and, at the chosen blanks, the pass into a stand-in FP16
 * target and its output in nits */
void gfx_hdr_check(void)
{
    D3D11_TEXTURE2D_DESC d;
    D3D11_MAPPED_SUBRESOURCE m;
    ID3D11Texture2D *rd;
    static unsigned next, done;
    static const char *list;
    unsigned at = port_vblank_count(), x, y, n = 0;
    float top = 0.0f, sum = 0.0f;
    const char *dump;
    FILE *out = NULL;
    if (g_gfx.swap || !g_gfx.frame || !gfx_hdr_wanted()) return;
    if (!g_on) {   /* the first headless frame with the option on: as a display with Windows' HDR would have it */
        g_on = 1;
        if (!gfx_resize(g_gfx.out_w, g_gfx.out_h)) { g_on = 0; return; }
        say_state();
        list = getenv("PORT_HDR_CHECK_AT");
        next = list && *list ? (unsigned)strtoul(list, NULL, 10) : 600u;
        return;
    }
    if (done || at < next) return;
    if (list && (list = strchr(list, ','))) next = (unsigned)strtoul(++list, NULL, 10);
    else done = 1;
    if (g_native) check_frame(at);
    memset(&d, 0, sizeof d);
    d.Width = g_gfx.frame_w + g_gfx.frame_x, d.Height = g_gfx.frame_h + g_gfx.frame_y, d.MipLevels = d.ArraySize = 1;
    d.Format = DXGI_FORMAT_R16G16B16A16_FLOAT, d.SampleDesc.Count = 1, d.BindFlags = D3D11_BIND_RENDER_TARGET;
    if (!g_check && (FAILED(ID3D11Device_CreateTexture2D(g_gfx.dev, &d, NULL, &g_check)) ||
                     FAILED(ID3D11Device_CreateRenderTargetView(g_gfx.dev, (ID3D11Resource *)g_check, NULL, &g_check_rtv)))) {
        port_log("gfx: HDR check: no stand-in target\n");
        done = 1;
        return;
    }
    if (!draw_pass(g_check_rtv) || !(rd = read_back(g_check, &m))) {
        port_log("gfx: HDR check: the pass could not be drawn\n");
        return;
    }
    if ((dump = getenv("PORT_HDR_CHECK_DUMP")) != NULL && *dump) {
        char path[1024];
        unsigned hd[3] = {0x43524448u, g_gfx.frame_w, g_gfx.frame_h};   /* "HDRC" */
        snprintf(path, sizeof path, "%s_%u.bin", dump, at);
        if (!fopen_s(&out, path, "wb") && out) fwrite(hd, sizeof hd, 1, out);
    }
    for (y = g_gfx.frame_y; y < d.Height; y++)
        for (x = g_gfx.frame_x; x < d.Width; x++) {
            const unsigned short *p = (const unsigned short *)((const unsigned char *)m.pData + (size_t)y * m.RowPitch) + (size_t)x * 4u;
            float v[3] = {half_float(p[0]) * 80.0f, half_float(p[1]) * 80.0f, half_float(p[2]) * 80.0f};
            float nits = 0.2126f * v[0] + 0.7152f * v[1] + 0.0722f * v[2];
            if (out) fwrite(v, sizeof v, 1, out);
            top = fmaxf(top, nits), sum += nits, n++;
        }
    if (out) fclose(out);
    port_log("gfx: HDR check at blank %u: the frame through the HDR pass (%s, peak %.0f, paper white %.0f): mean %.1f nits, brightest %.1f nits over %u pixels%s\n", at,
             g_native ? "native" : "expanded", (double)g_peak, (double)g_paper, n ? (double)(sum / (float)n) : 0.0, (double)top, n, out ? ", written" : "");
    ID3D11DeviceContext_Unmap(g_gfx.ctx, (ID3D11Resource *)rd, 0);
    ID3D11Texture2D_Release(rd);
}

void gfx_hdr_release(void)
{
    if (g_srv) ID3D11ShaderResourceView_Release(g_srv);
    g_srv = NULL, g_srv_of = NULL;
}
