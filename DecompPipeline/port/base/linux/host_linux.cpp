// The Linux build's stand-ins for the host files that are Windows' own (build_linux.py LEFT_OUT): the title bar and its menus, the notice window, online
// play, resume, the crash report, RenHDrum. Two of them do their work here in another way: the notice (host_notice: an achievement unlocked, the 3D
// depth) and the frame-rate counter are drawn into the frame, at the picture's top, as Linux has no window of Windows' to lay over the game's.
// Everything the title bar's menus offer is in the game's own PC Settings menu too, so nothing here opens one.
// Nearest existing: host_notice.cpp, host_counter.cpp - layered and owner-drawn windows drawn with GDI.
#include <windows.h>
#include <SDL3/SDL.h>
#include <d3d11_1.h>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>
#include "base.h"
#include "console.h"
#include "host.h"
#include "host_internal.hpp"
#include "level_edit.h"

namespace {

struct Line { // one line of text, a texture made from it when it changes
    std::string text, made;
    ID3D11Texture2D *tex = nullptr;
    UINT w = 0, h = 0;
    DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
    int scale = 0;
};
std::mutex g_mx;
Line g_note, g_fps;
Uint64 g_until; // SDL_GetTicks: the notice's end

// SDL's own 8 x 8 letters as rows of dots: the runs of each row as rectangles, scaled, on a bar
std::vector<D3D11_RECT> runs(const std::string &t, int k, int pad)
{
    std::vector<D3D11_RECT> out;
    int w = static_cast<int>(t.size()) * 8;
    SDL_Surface *s = SDL_CreateSurface(w, 8, SDL_PIXELFORMAT_XRGB8888);
    SDL_Renderer *r = s ? SDL_CreateSoftwareRenderer(s) : nullptr;
    if (r) {
        SDL_SetRenderDrawColor(r, 0, 0, 0, 255), SDL_RenderClear(r);
        SDL_SetRenderDrawColor(r, 255, 255, 255, 255), SDL_RenderDebugText(r, 0, 0, t.c_str());
        SDL_RenderPresent(r);
        for (int y = 0; y < 8; y++) {
            const Uint32 *row = reinterpret_cast<const Uint32 *>(static_cast<const Uint8 *>(s->pixels) + y * s->pitch);
            for (int x = 0, from = -1; x <= w; x++) {
                bool on = x < w && (row[x] & 0xffffffu) != 0;
                if (on && from < 0) from = x;
                if (!on && from >= 0) out.push_back({pad + from * k, pad + y * k, pad + x * k, pad + (y + 1) * k}), from = -1;
            }
        }
        SDL_DestroyRenderer(r);
    }
    SDL_DestroySurface(s);
    return out;
}

void drop(Line &l) { if (l.tex) l.tex->Release(); l.tex = nullptr, l.made.clear(); }

void draw(Line &l, ID3D11Device *dev, ID3D11DeviceContext *ctx, ID3D11Resource *back, const D3D11_TEXTURE2D_DESC &bd, bool middle)
{
    int k = static_cast<int>(bd.Height / 400u), pad;
    if (k < 1) k = 1;
    pad = 5 * k;
    if (!l.tex || l.made != l.text || l.format != bd.Format || l.scale != k) {
        ID3D11DeviceContext1 *c1 = nullptr;
        ID3D11RenderTargetView *rtv = nullptr;
        const FLOAT bg[4] = {0.05f, 0.055f, 0.065f, 1}, fg[4] = {0.9f, 0.91f, 0.92f, 1}, mark[4] = {0.35f, 0.54f, 1, 1};
        drop(l);
        D3D11_TEXTURE2D_DESC d{};
        d.Width = l.w = static_cast<UINT>(static_cast<int>(l.text.size()) * 8 * k + 2 * pad), d.Height = l.h = static_cast<UINT>(8 * k + 2 * pad);
        d.MipLevels = d.ArraySize = 1, d.Format = bd.Format, d.SampleDesc.Count = 1, d.BindFlags = D3D11_BIND_RENDER_TARGET;
        if (SUCCEEDED(dev->CreateTexture2D(&d, nullptr, &l.tex)) && SUCCEEDED(dev->CreateRenderTargetView(l.tex, nullptr, &rtv)) &&
            SUCCEEDED(ctx->QueryInterface(__uuidof(ID3D11DeviceContext1), reinterpret_cast<void **>(&c1)))) {
            std::vector<D3D11_RECT> r = runs(l.text, k, pad);
            const D3D11_RECT bar{0, 0, k, static_cast<LONG>(l.h)};
            ctx->ClearRenderTargetView(rtv, bg);
            c1->ClearView(rtv, mark, &bar, 1);
            if (!r.empty()) c1->ClearView(rtv, fg, r.data(), static_cast<UINT>(r.size()));
        }
        if (c1) c1->Release();
        if (rtv) rtv->Release();
        l.made = l.text, l.format = bd.Format, l.scale = k;
    }
    if (!l.tex || l.w > bd.Width || l.h > bd.Height) return;
    ctx->CopySubresourceRegion(back, 0, middle ? (bd.Width - l.w) / 2 : static_cast<UINT>(2 * k), middle ? bd.Height / 12 : static_cast<UINT>(2 * k), 0, l.tex, 0, nullptr);
}

} // namespace

// present.c, over each finished frame, on the thread that shows it, in the device lock
extern "C" void host_linux_over(ID3D11Device *dev, ID3D11DeviceContext *ctx, ID3D11Resource *back)
{
    std::lock_guard<std::mutex> lk(g_mx);
    if (!g_note.text.empty() && SDL_GetTicks() >= g_until) g_note.text.clear(), drop(g_note);
    if (g_fps.text.empty()) drop(g_fps);
    if (g_note.text.empty() && g_fps.text.empty()) return;
    D3D11_TEXTURE2D_DESC bd;
    static_cast<ID3D11Texture2D *>(back)->GetDesc(&bd);
    if (!g_fps.text.empty()) draw(g_fps, dev, ctx, back, bd, false);
    if (!g_note.text.empty()) draw(g_note, dev, ctx, back, bd, true);
}
extern "C" void host_linux_over_release(void) { std::lock_guard<std::mutex> lk(g_mx); drop(g_note), drop(g_fps); }

extern "C" void host_linux_offscreen(void) // a run without a window
{
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "offscreen");
    if (!SDL_Init(SDL_INIT_VIDEO)) port_log("gfx: SDL's off-screen video: %s\n", SDL_GetError());
}
extern "C" void host_linux_no_vulkan(void)
{
    if (host_window_hwnd()) MessageBoxW(nullptr, L"The graphics could not start. This game needs a driver with Vulkan 1.4: Mesa 25.1 or later, or NVIDIA 575 or later.", L"Vulkan is needed", MB_ICONERROR);
}

extern "C" void host_notice(const char *utf8)
{
    if (!utf8 || !*utf8 || !host_window_hwnd()) return;
    std::lock_guard<std::mutex> lk(g_mx);
    g_note.text = utf8, g_until = SDL_GetTicks() + 4000;
    if (g_note.text.size() > 110) g_note.text.resize(110);
}

int WINAPI MessageBoxW(HWND, const wchar_t *text, const wchar_t *title, UINT flags)
{
    char t[2048], h[256];
    WideCharToMultiByte(CP_UTF8, 0, text, -1, t, sizeof t, nullptr, nullptr);
    WideCharToMultiByte(CP_UTF8, 0, title, -1, h, sizeof h, nullptr, nullptr);
    std::fprintf(stderr, "%s: %s\n", h, t);
    SDL_ShowSimpleMessageBox((flags & 0x70u) == MB_ICONINFORMATION ? SDL_MESSAGEBOX_INFORMATION : SDL_MESSAGEBOX_ERROR, h, t, nullptr);
    return 1;
}

namespace host {
void counter_show(bool on, double shown_fps, double game_hz, unsigned target_hz)
{
    char t[64] = "";
    if (on) std::snprintf(t, sizeof t, "%.0f fps  game %.0f/%u", shown_fps, game_hz, target_hz);
    std::lock_guard<std::mutex> lk(g_mx);
    g_fps.text = t;
}
void bar_event(const void *) {}
int bar_option(const char *arg, const char *value) { return value && !std::strcmp(arg, "--menu-bar") ? 2 : 0; }
void bar_poll() {}
bool bar_size(void *, int, int) { return false; }
void menu_attach(void *) { resolution_menu(); /* the saved full-screen mode */ }
void menu_show(bool) {}
bool menu_long(const PortMenuItem &) { return false; }
void modal_pump(void (*poll)()) { poll(); } // no menu or drag of SDL's holds its events here
const char *online_locked() { return nullptr; }
void resume_wait() {}
void crash_install(bool) {} // xb_main.c's handler writes what it knows to the log; the system keeps the dump
unsigned long start_again(void *, const std::vector<std::wstring> &, const std::vector<std::wstring> &, const char *) { return 0; }
} // namespace host

extern "C" {
int g_work_on; // work_count.c's: it hooks the Windows program's own imports
u64 g_work_now[64];
const char *host_online_locked(void) { return nullptr; }
void host_app_identity(const char *name) { SDL_SetAppMetadata(name, nullptr, "io.github.victoria4dx.pmga2_pc"); }
void host_audio_name(const char *name) { SDL_SetHint(SDL_HINT_AUDIO_DEVICE_APP_ICON_NAME, name); }
void host_phangrade_start(void) {}
int host_text_drain(char *, int) { return 0; } // no game here opens a text field yet
void host_text_input(const char *) {}
void host_text_key(int, int) {}
void host_text_put(const char *, int) {}
void host_text_sync(void *) {}
int level_edit_wanted(void) { return 0; }
int level_edit_option(const char *, const char *) { return 0; }
void level_edit_run(void *, void (*)(const void *)) {}
int pad_virtual_option(const char *, const char *) { return 0; }
void pad_virtual_tick(void) {}
int hd_attach(void *) { return 0; } // SDL's own rumble and trigger rumble stay (haptics.c)
void hd_detach(void *) {}
int hd_drives(void *) { return 0; }
void hd_motors(void *, float, float) {}
void hd_event(int, float, float) {}
void hd_trigger(int, int, float) {}
void hd_trigger_strength(int) {}
void hd_quiet(int) {}
void hd_close(void) {}
void gfx_stereo_check(void) {} // a Leia SR display's library is Windows'
ID3D11RenderTargetView *gfx_stereo_views(void) { return nullptr; }
int gfx_stereo_weave(ID3D11RenderTargetView *) { return 0; }
}
