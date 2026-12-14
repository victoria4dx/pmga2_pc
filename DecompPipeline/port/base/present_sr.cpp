// Leia SR (Simulated Reality) displays for every port: Display > 3D output > Leia SR display (the user, 2026-12-07: "support for Leia Simulated
// Reality displays (i.e. Samsung Odyssey 3D or Acer SpatialLabs)"). The kit draws the eyes side by side into the frame (present_stereo.c); here that
// frame is woven into the back buffer for the display's lens and the viewer's tracked eyes, the way the 3DGameBridge ReShade add-on the user named
// does it for a game's side-by-side output (github.com/JoeyAnthony/3DGameBridgeProjects).
//
// Nothing of Leia's SDK is built in: the SR platform the display's owner installed (SpatialLabs' "SR Platform", Leia's "LeiaSR Platform") is loaded
// when the choice is made, from its bin folder on PATH (its installer puts it there) or its usual places, and its own exports are called:
//   SimulatedRealityCore.dll      newSRContext(), initializeSRContext(context), deleteSRContext(context)   (C)
//   SimulatedRealityDisplays.dll  createSwitchableLensHint(context), lensEnableHint(hint), lensDisableHint(hint)   (C)
//   SimulatedRealityDirectX.dll   SR::PredictingDX11Weaver(context, device, device context, width, height, window), its destructor,
//                                 DX11WeaverBase::setInputFrameBuffer(view) and DX11WeaverBase::weave(width, height)   (C++, x64 only)
// The C functions' arguments were read from their code (each a call or two into the classes); a C++ member is called with the object first, as the
// x64 convention passes it. The weaver's object is the platform's to fill, in 64 KB kept here. Each call is guarded: an exception (the SR service not
// running: ServerNotAvailableException) or a fault leaves 3D output side by side as it is, logged once.
//
// Each frame (present.c show_inner): the frame (side by side; through the HDR pass first when HDR output is on) is put in a texture of the back
// buffer's size, the weaver takes it as its input and draws the woven picture into the back buffer. The lens is asked for 3D while the choice is on
// and for 2D when it is turned off. Headless with --stereo leia, gfx_stereo_check loads the platform and makes its context once, logged, and asks
// nothing of the lens.
//
// Nearest existing: present_hdr.c (the other pass between the frame and the back buffer) - this one needs C++ for the platform's exceptions.
#include <windows.h>
#include <d3d11.h>
#include <stdio.h>
#include <wchar.h>
#include "present.h"
#include "host.h"

namespace {

#if defined(_M_X64)
using NewContext = void *(*)();
using ContextCall = void (*)(void *);
using NewHint = void *(*)(void *);
using HintCall = void (*)(void *);
using WeaverMake = void *(*)(void *self, void *context, ID3D11Device *, ID3D11DeviceContext *, unsigned, unsigned, HWND);
using WeaverFree = void (*)(void *self);
using WeaverInput = void (*)(void *self, ID3D11ShaderResourceView *);
using WeaverWeave = void (*)(void *self, unsigned, unsigned);

struct Sr {
    HMODULE core, displays, directx;
    NewContext new_context;
    ContextCall init_context, delete_context;
    NewHint new_hint;
    HintCall lens_on, lens_off;
    WeaverMake weaver_make;
    WeaverFree weaver_free;
    WeaverInput weaver_input;
    WeaverWeave weaver_weave;
    void *context, *hint, *weaver;
    unsigned weaver_w, weaver_h, woven;
    int loaded, failed, initialized, lens;
    wchar_t dir[MAX_PATH];
    ID3D11Texture2D *in_tex;
    ID3D11RenderTargetView *in_rtv;
    ID3D11ShaderResourceView *in_srv;
    unsigned in_w, in_h;
    DXGI_FORMAT in_fmt;
};
Sr g_sr;
alignas(64) unsigned char g_weaver_mem[64 * 1024];   // the weaver object (the platform's class; its size is not ours to know)

bool has_core(const wchar_t *dir)
{
    wchar_t p[MAX_PATH];
    if (!dir || !*dir || swprintf(p, MAX_PATH, L"%ls\\SimulatedRealityCore.dll", dir) < 0) return false;
    DWORD a = GetFileAttributesW(p);
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

// the platform's bin folder: an entry of PATH that holds it, else its usual places
bool find_dir(wchar_t *out)
{
    static wchar_t path[32768];
    DWORD n = GetEnvironmentVariableW(L"PATH", path, 32768);
    for (wchar_t *ctx = nullptr, *e = n && n < 32768 ? wcstok_s(path, L";", &ctx) : nullptr; e; e = wcstok_s(nullptr, L";", &ctx)) {
        size_t len = wcslen(e);
        while (len && (e[len - 1] == L'\\' || e[len - 1] == L'/')) e[--len] = 0;
        if (has_core(e) && len < MAX_PATH) return wcscpy_s(out, MAX_PATH, e) == 0;
    }
    wchar_t pf[MAX_PATH];
    if (!GetEnvironmentVariableW(L"ProgramFiles", pf, MAX_PATH)) wcscpy_s(pf, MAX_PATH, L"C:\\Program Files");
    const wchar_t *known[] = {L"%ls\\Acer\\SpatialLabs\\Platform\\bin", L"%ls\\LeiaSR\\Platform\\bin", L"%ls\\Leia\\LeiaSR Platform\\bin",
                              L"%ls\\Simulated Reality\\Platform\\bin"};
    for (const wchar_t *k : known) {
        wchar_t d[MAX_PATH];
        if (swprintf(d, MAX_PATH, k, pf) >= 0 && has_core(d)) return wcscpy_s(out, MAX_PATH, d) == 0;
    }
    return false;
}

HMODULE load(const wchar_t *dir, const wchar_t *name)
{
    wchar_t p[MAX_PATH];
    if (swprintf(p, MAX_PATH, L"%ls\\%ls", dir, name) < 0) return nullptr;
    return LoadLibraryExW(p, nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
}

template <class F> bool sym(HMODULE m, const char *name, F &f)
{
    f = m ? reinterpret_cast<F>(GetProcAddress(m, name)) : nullptr;
    if (!f) port_log("gfx: Leia SR: %s not found in the SR platform\n", name);
    return f != nullptr;
}

bool load_platform()
{
    if (g_sr.loaded) return true;
    if (g_sr.failed) return false;
    g_sr.failed = 1;
    if (!find_dir(g_sr.dir)) {
        port_log("gfx: Leia SR: no SR platform found (SimulatedRealityCore.dll on PATH or in Program Files): 3D output stays side by side\n");
        return false;
    }
    g_sr.core = load(g_sr.dir, L"SimulatedRealityCore.dll");
    g_sr.displays = load(g_sr.dir, L"SimulatedRealityDisplays.dll");
    g_sr.directx = load(g_sr.dir, L"SimulatedRealityDirectX.dll");
    if (!g_sr.core || !g_sr.displays || !g_sr.directx) {
        port_log("gfx: Leia SR: the SR platform in %ls did not load (error %lu): 3D output stays side by side\n", g_sr.dir, GetLastError());
        return false;
    }
    bool ok = sym(g_sr.core, "newSRContext", g_sr.new_context) & sym(g_sr.core, "initializeSRContext", g_sr.init_context) &
              sym(g_sr.core, "deleteSRContext", g_sr.delete_context) & sym(g_sr.displays, "createSwitchableLensHint", g_sr.new_hint) &
              sym(g_sr.displays, "lensEnableHint", g_sr.lens_on) & sym(g_sr.displays, "lensDisableHint", g_sr.lens_off) &
              sym(g_sr.directx, "??0PredictingDX11Weaver@SR@@QEAA@AEAVSRContext@1@PEAUID3D11Device@@PEAUID3D11DeviceContext@@IIPEAUHWND__@@@Z", g_sr.weaver_make) &
              sym(g_sr.directx, "??1PredictingDX11Weaver@SR@@QEAA@XZ", g_sr.weaver_free) &
              sym(g_sr.directx, "?setInputFrameBuffer@DX11WeaverBase@SR@@QEAAXPEAUID3D11ShaderResourceView@@@Z", g_sr.weaver_input) &
              sym(g_sr.directx, "?weave@DX11WeaverBase@SR@@QEAAXII@Z", g_sr.weaver_weave);
    if (!ok) return false;
    port_log("gfx: Leia SR: the SR platform loaded from %ls\n", g_sr.dir);
    g_sr.failed = 0, g_sr.loaded = 1;
    return true;
}

// The platform's calls, each guarded twice: a C++ exception (catch) inside a structured-exception frame (a fault)
enum Step { MAKE_CONTEXT, MAKE_HINT, MAKE_WEAVER, INITIALIZE, LENS_ON, LENS_OFF, FREE_WEAVER, GIVE_INPUT, WEAVE, FREE_CONTEXT };
struct Call {
    Step step;
    ID3D11ShaderResourceView *srv;
    unsigned w, h;
    HWND hwnd;
    bool threw;
};

void run_step(Call *c)
{
    try {
        switch (c->step) {
        case MAKE_CONTEXT: g_sr.context = g_sr.new_context(); break;
        case MAKE_HINT: g_sr.hint = g_sr.new_hint(g_sr.context); break;
        case MAKE_WEAVER:
            memset(g_weaver_mem, 0, sizeof g_weaver_mem);
            g_sr.weaver = g_sr.weaver_make(g_weaver_mem, g_sr.context, g_gfx.dev, g_gfx.ctx, c->w, c->h, c->hwnd) ? g_weaver_mem : nullptr;
            break;
        case INITIALIZE: g_sr.init_context(g_sr.context); break;
        case LENS_ON: g_sr.lens_on(g_sr.hint); break;
        case LENS_OFF: g_sr.lens_off(g_sr.hint); break;
        case FREE_WEAVER: g_sr.weaver_free(g_weaver_mem); break;
        case GIVE_INPUT: g_sr.weaver_input(g_weaver_mem, c->srv); break;
        case WEAVE: g_sr.weaver_weave(g_weaver_mem, c->w, c->h); break;
        case FREE_CONTEXT: g_sr.delete_context(g_sr.context); break;
        }
    } catch (...) {
        c->threw = true;
    }
}

bool guarded(Call *c)
{
    __try {
        run_step(c);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        c->threw = true;
    }
    return !c->threw;
}

bool step(Step s, const char *what, unsigned w = 0, unsigned h = 0, ID3D11ShaderResourceView *srv = nullptr)
{
    Call c = {s, srv, w, h, static_cast<HWND>(host_window_hwnd()), false};
    if (guarded(&c)) return true;
    port_log("gfx: Leia SR: %s failed (the SR service not running, or no SR display): 3D output stays side by side\n", what);
    g_sr.failed = 1;
    return false;
}

void release_input()
{
    if (g_sr.in_srv) g_sr.in_srv->Release();
    if (g_sr.in_rtv) g_sr.in_rtv->Release();
    if (g_sr.in_tex) g_sr.in_tex->Release();
    g_sr.in_srv = nullptr, g_sr.in_rtv = nullptr, g_sr.in_tex = nullptr, g_sr.in_w = g_sr.in_h = 0;
}

// the weaver's input: a texture of the back buffer's size and format, the frame in it where the back buffer would show it
bool make_input(unsigned w, unsigned h, DXGI_FORMAT f)
{
    if (g_sr.in_tex && g_sr.in_w == w && g_sr.in_h == h && g_sr.in_fmt == f) return true;
    release_input();
    D3D11_TEXTURE2D_DESC d = {};
    d.Width = w, d.Height = h, d.MipLevels = 1, d.ArraySize = 1, d.Format = f, d.SampleDesc.Count = 1;
    d.Usage = D3D11_USAGE_DEFAULT, d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    if (FAILED(g_gfx.dev->CreateTexture2D(&d, nullptr, &g_sr.in_tex)) || FAILED(g_gfx.dev->CreateRenderTargetView(g_sr.in_tex, nullptr, &g_sr.in_rtv)) ||
        FAILED(g_gfx.dev->CreateShaderResourceView(g_sr.in_tex, nullptr, &g_sr.in_srv))) {
        release_input();
        return false;
    }
    g_sr.in_w = w, g_sr.in_h = h, g_sr.in_fmt = f;
    return true;
}

// the context, the lens hint and a weaver of the back buffer's size (made again when that changes)
bool ready(unsigned w, unsigned h)
{
    if (!load_platform() || g_sr.failed) return false;
    if (!g_sr.context && (!step(MAKE_CONTEXT, "making the SR context") || !g_sr.context)) return g_sr.failed = 1, false;
    if (!g_sr.hint && (!step(MAKE_HINT, "making the lens hint") || !g_sr.hint)) return g_sr.failed = 1, false;
    if (g_sr.weaver && (g_sr.weaver_w != w || g_sr.weaver_h != h)) step(FREE_WEAVER, "freeing the weaver"), g_sr.weaver = nullptr;
    if (!g_sr.weaver) {
        if (!step(MAKE_WEAVER, "making the weaver", w, h) || !g_sr.weaver) return g_sr.failed = 1, false;
        g_sr.weaver_w = w, g_sr.weaver_h = h;
        port_log("gfx: Leia SR: weaving %ux%u\n", w, h);
    }
    if (!g_sr.initialized) {
        if (!step(INITIALIZE, "initialising the SR context")) return false;
        g_sr.initialized = 1;
    }
    if (!g_sr.lens && step(LENS_ON, "asking the lens for 3D")) g_sr.lens = 1;
    return true;
}
#endif

} // namespace

extern "C" int gfx_stereo_weave(ID3D11RenderTargetView *back)
{
#if defined(_M_X64)
    if (gfx_stereo_mode() != 3) {
        if (g_sr.lens && step(LENS_OFF, "asking the lens for 2D")) g_sr.lens = 0;
        return 0;
    }
    if (!back || !g_gfx.frame || g_sr.failed) return 0;
    ID3D11Resource *res = nullptr;
    D3D11_TEXTURE2D_DESC bd = {};
    back->GetResource(&res);
    if (!res) return 0;
    static_cast<ID3D11Texture2D *>(res)->GetDesc(&bd);
    if (!ready(bd.Width, bd.Height) || !make_input(bd.Width, bd.Height, bd.Format)) {
        res->Release();
        return 0;
    }
    const float black[4] = {0, 0, 0, 1};
    g_gfx.ctx->ClearRenderTargetView(g_sr.in_rtv, black);
    if (!gfx_hdr_draw(g_sr.in_rtv)) g_gfx.ctx->CopySubresourceRegion(g_sr.in_tex, 0, g_gfx.frame_x, g_gfx.frame_y, 0, g_gfx.frame, 0, nullptr);
    D3D11_VIEWPORT vp = {0.0f, 0.0f, static_cast<float>(bd.Width), static_cast<float>(bd.Height), 0.0f, 1.0f};
    ID3D11ShaderResourceView *none = nullptr;
    g_gfx.ctx->OMSetRenderTargets(1, &back, nullptr);
    g_gfx.ctx->RSSetViewports(1, &vp);
    bool ok = step(GIVE_INPUT, "giving the weaver the frame", 0, 0, g_sr.in_srv) && step(WEAVE, "weaving", bd.Width, bd.Height);
    g_gfx.ctx->PSSetShaderResources(0, 1, &none);
    res->Release();
    if (ok && !g_sr.woven++) port_log("gfx: Leia SR: the first frame woven (%ux%u, %s)\n", bd.Width, bd.Height, gfx_hdr_on() ? "HDR" : "SDR");
    return ok;
#else
    (void)back;
    return 0;
#endif
}

extern "C" void gfx_stereo_check(void)
{
#if defined(_M_X64)
    static int done;
    if (done || !g_gfx.headless || gfx_stereo_mode() != 3) return;
    done = 1;
    if (!load_platform()) return;
    if (step(MAKE_CONTEXT, "making the SR context") && g_sr.context) {
        port_log("gfx: Leia SR check: the SR context was made (headless: no weaver, the lens left alone)\n");
        step(FREE_CONTEXT, "freeing the SR context");
        g_sr.context = nullptr;
    }
#else
    static int said;
    if (!said++ && g_gfx.headless && gfx_stereo_mode() == 3) port_log("gfx: Leia SR: the SR platform's weaver is 64-bit only\n");
#endif
}
