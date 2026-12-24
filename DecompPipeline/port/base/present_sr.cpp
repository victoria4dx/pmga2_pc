// Leia SR (Simulated Reality) displays for every port: Display > 3D output > Leia SR display (the user, 2026-12-07: "support for Leia Simulated
// Reality displays (i.e. Samsung Odyssey 3D or Acer SpatialLabs)"). The kit draws the two eyes' pictures (present_stereo.c); here they are woven into
// the back buffer for the display's lens and the viewer's tracked eyes, the way the 3DGameBridge ReShade add-on the user named does it for a game's
// side-by-side output (github.com/JoeyAnthony/3DGameBridgeProjects).
//
// Nothing of Leia's SDK is built in: the SR platform the display's owner installed (SpatialLabs' "SR Platform", Leia's "LeiaSR Platform") is loaded
// when the choice is made (present_sr_find.cpp), and its own exports are called:
//   SimulatedRealityCore.dll      newSRContext(), initializeSRContext(context), deleteSRContext(context)   (C)
//   SimulatedRealityDisplays.dll  createSwitchableLensHint(context), lensEnableHint(hint), lensDisableHint(hint)   (C)
//   SimulatedRealityDirectX.dll   SR::PredictingDX11Weaver(context, device, device context, width, height, window), its destructor, and the plain
//                                 members of DX11WeaverBase: setInputFrameBuffer(view), weave(width, height) and the ones below   (C++, x64 only)
// A C++ member is called with the object first, as the x64 convention passes it. The weaver's object is the platform's to fill, in 64 KB kept here.
// Each call is guarded: an exception (the SR service not running: ServerNotAvailableException) or a fault leaves 3D output side by side as it is,
// logged once. That class is called deprecated, but the one that replaces it has no anti-crosstalk controls.
//
// Against ghosts (one eye seeing a little of the other's picture; the user, 2026-12-23: "implement anti-crosstalk features for LeiaSR"):
// - The weave is done in linear light (setShaderSRGBConversion): it takes away the light that leaks from the other eye's picture, and on
//   gamma-coded values that is the wrong amount. Not for HDR output, linear already.
// - The viewer's eyes are read as late as the platform can (enableLateLatching); the log says whether it is on.
// - The platform's own correction (setACTMode) and contrast (setContrast) are the player's: the options stereo-act and stereo-contrast.
// - A ghost lies as far from its picture as the two pictures lie apart, so the depth option holds the farthest scenery nearer (present_stereo.c).
// These are calls an older or newer platform may lack or refuse: that costs the one thing, not the weaving.
//
// Each frame (present.c show_inner): the console draws each eye's picture at the frame's full size into one texture twice as wide (gfx_stereo_views),
// the weaver takes it as its input and draws the woven picture into the back buffer; until 2026-12-23 the frame's own half-width pictures were
// stretched back, half the sharpness across. With HDR output on, or a frame over 8192 across, it is still that way (through the HDR pass first). The lens
// is asked for 3D while the choice is on and for 2D when it is turned off. Headless with --stereo leia: gfx_stereo_check.
//
// Nearest existing: present_hdr.c (the other pass between the frame and the back buffer) - this one needs C++ for the platform's exceptions.
#include <windows.h>
#include <d3d11.h>
#include <stdio.h>
#include "present.h"
#include "present_sr.hpp"
#include "host.h"

#if defined(_M_X64)
namespace {

struct Tex {
    ID3D11Texture2D *tex;
    ID3D11RenderTargetView *rtv;
    ID3D11ShaderResourceView *srv;
    unsigned w, h;
    DXGI_FORMAT fmt;
};
struct Weaving {
    void *context, *hint, *weaver;
    unsigned in_w, w, h, woven;
    int failed, initialized, lens, linear, act0, act, views_ok;
    float contrast0, contrast;
    HWND hwnd;
    Tex views, in;
};
Weaving g_sr;
SrPlatform *g_p;
alignas(64) unsigned char g_weaver_mem[64 * 1024];   // the weaver object (the platform's class; its size is not ours to know)

// The platform's calls, each guarded twice: a C++ exception (catch) inside a structured-exception frame (a fault)
using Fn = void (*)(void *);
bool caught(Fn fn, void *a)
{
    try {
        fn(a);
        return false;
    } catch (...) {
        return true;
    }
}
bool guarded(Fn fn, void *a)
{
    __try {
        return !caught(fn, a);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool step(const char *what, Fn fn, void *a = nullptr)
{
    if (guarded(fn, a)) return true;
    port_log("gfx: Leia SR: %s failed (the SR service not running, or no SR display): 3D output stays side by side\n", what);
    g_sr.failed = 1;
    return false;
}

// a call the platform may lack or refuse: the weaving goes on without it
bool extra(const void *has, const char *what, Fn fn, void *a = nullptr)
{
    if (has && guarded(fn, a)) return true;
    port_log("gfx: Leia SR: this platform %s %s\n", has ? "refused" : "has no", what);
    return false;
}

void release(Tex &t)
{
    if (t.srv) t.srv->Release();
    if (t.rtv) t.rtv->Release();
    if (t.tex) t.tex->Release();
    t = Tex{};
}

bool make(Tex &t, unsigned w, unsigned h, DXGI_FORMAT f)
{
    if (t.tex && t.w == w && t.h == h && t.fmt == f) return true;
    release(t);
    D3D11_TEXTURE2D_DESC d = {};
    d.Width = w, d.Height = h, d.MipLevels = 1, d.ArraySize = 1, d.Format = f, d.SampleDesc.Count = 1;
    d.Usage = D3D11_USAGE_DEFAULT, d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    if (FAILED(g_gfx.dev->CreateTexture2D(&d, nullptr, &t.tex)) || FAILED(g_gfx.dev->CreateRenderTargetView(t.tex, nullptr, &t.rtv)) ||
        FAILED(g_gfx.dev->CreateShaderResourceView(t.tex, nullptr, &t.srv))) {
        release(t);
        return false;
    }
    t.w = w, t.h = h, t.fmt = f;
    return true;
}

// the pictures' light: linear for the weave, unless they hold linear light already (HDR output's scRGB)
void set_linear(bool scrgb)
{
    bool conv = !scrgb;
    if (g_sr.linear == (scrgb ? 2 : 1)) return;
    g_sr.linear = scrgb ? 2 : 1;
    extra(reinterpret_cast<void *>(g_p->set_srgb), "weaving in linear light", [](void *a) { bool c = *static_cast<bool *>(a); g_p->set_srgb(g_weaver_mem, c, c); }, &conv);
}

// the player's anti-crosstalk and contrast, when they changed
void tune()
{
    int act = gfx_stereo_act() ? gfx_stereo_act() - 1 : g_sr.act0;
    float c = gfx_stereo_contrast() < 0.999f ? gfx_stereo_contrast() : g_sr.contrast0;
    if (act != g_sr.act && act >= 0) {
        g_sr.act = act;
        if (extra(reinterpret_cast<void *>(g_p->set_act), "an anti-crosstalk mode", [](void *a) { g_p->set_act(g_weaver_mem, *static_cast<int *>(a)); }, &act))
            port_log("gfx: Leia SR: anti-crosstalk %s\n", act == 0 ? "off" : act == 1 ? "static" : act == 2 ? "dynamic" : "as the display has it");
    }
    if (c != g_sr.contrast && c > 0.0f) {
        g_sr.contrast = c;
        if (extra(reinterpret_cast<void *>(g_p->set_contrast), "a contrast", [](void *a) { g_p->set_contrast(g_weaver_mem, *static_cast<float *>(a)); }, &c))
            port_log("gfx: Leia SR: contrast %.2f\n", static_cast<double>(c));
    }
}

// a new weaver's own settings read and logged, late latching asked for, the player's settings given
void settle()
{
    bool late = false;
    float f[2] = {-1.0f, -1.0f};
    unsigned long long us = 0;
    g_sr.act0 = g_sr.act = -1, g_sr.contrast0 = g_sr.contrast = 0.0f, g_sr.linear = 0;
    if (g_p->get_act && guarded([](void *a) { *static_cast<int *>(a) = g_p->get_act(g_weaver_mem); }, &g_sr.act0)) g_sr.act = g_sr.act0;
    if (g_p->get_contrast && guarded([](void *a) { *static_cast<float *>(a) = g_p->get_contrast(g_weaver_mem); }, &g_sr.contrast0)) g_sr.contrast = g_sr.contrast0;
    if (g_p->get_static) guarded([](void *a) { *static_cast<float *>(a) = g_p->get_static(g_weaver_mem); }, &f[0]);
    if (g_p->get_dynamic) guarded([](void *a) { *static_cast<float *>(a) = g_p->get_dynamic(g_weaver_mem); }, &f[1]);
    if (g_p->get_latency) guarded([](void *a) { *static_cast<unsigned long long *>(a) = g_p->get_latency(g_weaver_mem); }, &us);
    extra(reinterpret_cast<void *>(g_p->set_late), "late latching", [](void *) { g_p->set_late(g_weaver_mem, true); });
    if (g_p->get_late) guarded([](void *a) { *static_cast<bool *>(a) = g_p->get_late(g_weaver_mem); }, &late);
    port_log("gfx: Leia SR: weaving %ux%u from two pictures of %ux%u; the display's own settings: anti-crosstalk mode %d (static factor %.3f, dynamic %.3f), contrast %.2f, "
             "latency %llu us; late latching %s\n", g_sr.w, g_sr.h, g_sr.in_w / 2u, g_sr.h, g_sr.act0, static_cast<double>(f[0]), static_cast<double>(f[1]),
             static_cast<double>(g_sr.contrast0), us, late ? "on" : "off");
    tune();
}

bool make_weaver(unsigned in_w, unsigned w, unsigned h, HWND hwnd)
{
    if (!g_sr.context && (!step("making the SR context", [](void *) { g_sr.context = g_p->new_context(); }) || !g_sr.context)) return g_sr.failed = 1, false;
    if (g_sr.weaver && (g_sr.in_w != in_w || g_sr.w != w || g_sr.h != h)) step("freeing the weaver", [](void *) { g_p->weaver_free(g_weaver_mem); }), g_sr.weaver = nullptr;
    if (g_sr.weaver) return !g_sr.failed;
    g_sr.in_w = in_w, g_sr.w = w, g_sr.h = h, g_sr.hwnd = hwnd;
    memset(g_weaver_mem, 0, sizeof g_weaver_mem);
    if (!step("making the weaver", [](void *) {
            g_sr.weaver = g_p->weaver_make(g_weaver_mem, g_sr.context, g_gfx.dev, g_gfx.ctx, g_sr.in_w, g_sr.h, g_sr.hwnd) ? g_weaver_mem : nullptr;
        }) || !g_sr.weaver) return g_sr.failed = 1, false;
    return true;
}

// the context, the lens hint and a weaver for these sizes (made again when they change)
bool ready(unsigned in_w, unsigned w, unsigned h)
{
    if (g_sr.failed || !(g_p = sr_platform())) return false;
    bool fresh = !g_sr.weaver || g_sr.in_w != in_w || g_sr.w != w || g_sr.h != h;
    if (!make_weaver(in_w, w, h, static_cast<HWND>(host_window_hwnd()))) return false;
    if (!g_sr.hint && (!step("making the lens hint", [](void *) { g_sr.hint = g_p->new_hint(g_sr.context); }) || !g_sr.hint)) return g_sr.failed = 1, false;
    if (!g_sr.initialized) {   // after the weaver, as Leia's examples do: the eye tracker then streams to it
        if (!step("initialising the SR context", [](void *) { g_p->init_context(g_sr.context); })) return false;
        g_sr.initialized = 1;
    }
    if (fresh) settle();
    if (!g_sr.lens && step("asking the lens for 3D", [](void *) { g_p->lens_on(g_sr.hint); })) g_sr.lens = 1;
    return true;
}

bool weave_into(ID3D11RenderTargetView *rtv, ID3D11ShaderResourceView *in, unsigned w, unsigned h)
{
    D3D11_VIEWPORT vp = {0.0f, 0.0f, static_cast<float>(w), static_cast<float>(h), 0.0f, 1.0f};
    ID3D11ShaderResourceView *none = nullptr;
    g_gfx.ctx->OMSetRenderTargets(1, &rtv, nullptr);
    g_gfx.ctx->RSSetViewports(1, &vp);
    bool ok = step("giving the weaver the pictures", [](void *a) { g_p->weaver_input(g_weaver_mem, static_cast<ID3D11ShaderResourceView *>(a)); }, in) &&
              step("weaving", [](void *) { g_p->weaver_weave(g_weaver_mem, g_sr.w, g_sr.h); });
    g_gfx.ctx->PSSetShaderResources(0, 1, &none);
    return ok;
}

// a texture's mean byte (of its three colours), and its bytes in a file when dump names one
double mean_of(ID3D11Texture2D *t, const char *dump, const char *name)
{
    D3D11_TEXTURE2D_DESC d;
    D3D11_MAPPED_SUBRESOURCE m;
    ID3D11Texture2D *rd = nullptr;
    unsigned long long sum = 0;
    t->GetDesc(&d);
    d.Usage = D3D11_USAGE_STAGING, d.BindFlags = 0, d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    if (FAILED(g_gfx.dev->CreateTexture2D(&d, nullptr, &rd))) return -1.0;
    g_gfx.ctx->CopyResource(rd, t);
    if (SUCCEEDED(g_gfx.ctx->Map(rd, 0, D3D11_MAP_READ, 0, &m))) {
        FILE *f = nullptr;
        char p[1024];
        if (dump && *dump && snprintf(p, sizeof p, "%s_%s_%ux%u.rgba", dump, name, d.Width, d.Height) > 0 && fopen_s(&f, p, "wb")) f = nullptr;
        for (unsigned y = 0; y < d.Height; y++) {
            const unsigned char *r = static_cast<const unsigned char *>(m.pData) + static_cast<size_t>(y) * m.RowPitch;
            for (unsigned x = 0; x < d.Width; x++) sum += r[x * 4] + r[x * 4 + 1] + r[x * 4 + 2];
            if (f) fwrite(r, 4, d.Width, f);
        }
        if (f) fclose(f);
        g_gfx.ctx->Unmap(rd, 0);
    }
    rd->Release();
    return static_cast<double>(sum) / 3.0 / d.Width / d.Height;
}

} // namespace

extern "C" ID3D11RenderTargetView *gfx_stereo_views(void)
{
    g_sr.views_ok = 0;
    if (gfx_stereo_mode() != 3 || !g_gfx.frame || g_sr.failed || gfx_hdr_on() || g_gfx.frame_w > 8192u || !sr_platform()) return nullptr;
    if (!make(g_sr.views, 2u * g_gfx.frame_w, g_gfx.frame_h, gfx_hdr_frame_format())) return nullptr;
    g_sr.views_ok = 1;
    return g_sr.views.rtv;
}

extern "C" int gfx_stereo_weave(ID3D11RenderTargetView *back)
{
    if (gfx_stereo_mode() != 3) {
        if (g_sr.lens && step("asking the lens for 2D", [](void *) { g_p->lens_off(g_sr.hint); })) g_sr.lens = 0;
        return 0;
    }
    if (!back || !g_gfx.frame || g_sr.failed) return 0;
    ID3D11Resource *res = nullptr;
    D3D11_TEXTURE2D_DESC bd = {};
    back->GetResource(&res);
    if (!res) return 0;
    static_cast<ID3D11Texture2D *>(res)->GetDesc(&bd);
    res->Release();
    const unsigned w = bd.Width, h = bd.Height, fw = g_gfx.frame_w, fh = g_gfx.frame_h;
    const bool full = g_sr.views_ok && !gfx_hdr_on() && g_sr.views.w == 2u * fw && g_sr.views.h == fh && g_sr.views.fmt == bd.Format && w <= 8192u;
    ID3D11ShaderResourceView *in = g_sr.views.srv;   // the frame fills the back buffer: the console's own pictures
    if (!full || w != fw || h != fh) {
        const float black[4] = {0, 0, 0, 1};
        if (!make(g_sr.in, full ? 2u * w : w, h, bd.Format)) return 0;
        in = g_sr.in.srv;
        g_gfx.ctx->ClearRenderTargetView(g_sr.in.rtv, black);
        if (full) {   // each eye's picture where the back buffer would show it
            for (unsigned e = 0; e < 2; e++) {
                D3D11_BOX b = {e * fw, 0, 0, (e + 1) * fw, fh, 1};
                g_gfx.ctx->CopySubresourceRegion(g_sr.in.tex, 0, e * w + g_gfx.frame_x, g_gfx.frame_y, 0, g_sr.views.tex, 0, &b);
            }
        } else if (!gfx_hdr_draw(g_sr.in.rtv))
            g_gfx.ctx->CopySubresourceRegion(g_sr.in.tex, 0, g_gfx.frame_x, g_gfx.frame_y, 0, g_gfx.frame, 0, nullptr);
    }
    if (!ready(full ? 2u * w : w, w, h)) return 0;
    set_linear(bd.Format == DXGI_FORMAT_R16G16B16A16_FLOAT);
    tune();
    bool ok = weave_into(back, in, w, h);
    if (ok && !g_sr.woven++) port_log("gfx: Leia SR: the first frame woven (%ux%u, %s)\n", w, h, gfx_hdr_on() ? "HDR" : "SDR");
    return ok;
}

// Headless with --stereo leia: at the PORT_SR_CHECK_AT'th frame (default the first) the platform loaded, a context and a weaver made for a window that is
// never shown, its settings logged and the frame's two pictures woven off screen, on gamma-coded values and in linear light. The context is not
// initialised (no eye tracking begins) and the lens is not asked for anything. PORT_SR_CHECK_DUMP=PATH writes the pictures (raw RGBA)
extern "C" void gfx_stereo_check(void)
{
    static int done, frames;
    const char *at = getenv("PORT_SR_CHECK_AT"), *dump = getenv("PORT_SR_CHECK_DUMP");
    if (done || !g_gfx.headless || gfx_stereo_mode() != 3 || ++frames < (at ? atoi(at) : 1)) return;
    done = 1;
    if (!(g_p = sr_platform())) return;
    HWND hwnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"STATIC", L"", WS_POPUP, 0, 0, 64, 64, nullptr, nullptr, nullptr, nullptr);
    if (g_sr.views_ok && make(g_sr.in, g_gfx.frame_w, g_gfx.frame_h, g_sr.views.fmt) && make_weaver(g_sr.views.w, g_gfx.frame_w, g_gfx.frame_h, hwnd)) {
        settle();
        double in = mean_of(g_sr.views.tex, dump, "views"), out[2] = {-1.0, -1.0};
        for (int linear = 0; linear < 2; linear++) {
            bool c = linear != 0;
            if (linear) set_linear(false);
            else if (g_p->set_srgb) guarded([](void *a) { bool v = *static_cast<bool *>(a); g_p->set_srgb(g_weaver_mem, v, v); }, &c);
            if (weave_into(g_sr.in.rtv, g_sr.views.srv, g_sr.w, g_sr.h)) out[linear] = mean_of(g_sr.in.tex, dump, linear ? "linear" : "gamma");
        }
        port_log("gfx: Leia SR check: woven off screen: the pictures' mean %.2f of 255, woven on gamma-coded values %.2f, in linear light %.2f\n", in, out[0], out[1]);
        step("freeing the weaver", [](void *) { g_p->weaver_free(g_weaver_mem); }), g_sr.weaver = nullptr;
    }
    if (g_sr.context && step("freeing the SR context", [](void *) { g_p->delete_context(g_sr.context); })) port_log("gfx: Leia SR check: done (no eye tracking, the lens left alone)\n");
    g_sr.context = nullptr;
    if (hwnd) DestroyWindow(hwnd);
}
#else
extern "C" ID3D11RenderTargetView *gfx_stereo_views(void) { return nullptr; }
extern "C" int gfx_stereo_weave(ID3D11RenderTargetView *back) { return (void)back, 0; }
extern "C" void gfx_stereo_check(void)
{
    static int said;
    if (!said++ && g_gfx.headless && gfx_stereo_mode() == 3) port_log("gfx: Leia SR: the SR platform's weaver is 64-bit only\n");
}
#endif
