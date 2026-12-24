/* The launcher's picture, with Direct2D and DirectWrite: sharp at any scaling, and the same into the window or into a PNG for a check that shows
 * nothing. Light or dark as Windows is set for apps (Settings > Personalisation > Colours), or Windows' own colours with a contrast theme on.
 *
 * Nearest existing: the first launcher and setup program (in git before 2026-12-24), of common controls, which have no dark colours. */
#include "launcher.h"
#include <d2d1.h>
#include <dwrite.h>
#include <math.h>
#include <string.h>
#include <wchar.h>
#include <wincodec.h>
#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")
#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "ole32.lib")

template <class T> static void drop(T *&p)
{
    if (p) p->Release();
    p = nullptr;
}

/* ---- the colours ---- */
struct Theme {
    unsigned side, side_ink, side_dim, wall, pick, pick_ink;     /* the side bar: its text, the maze's walls, the page chosen */
    unsigned bg, ink, dim, line, field, edge, accent, on_accent, bad;
};
static const Theme k_light = {0x1b2bb5, 0xffffff, 0xc9d0ff, 0x5a6cff, 0xffd81f, 0x15151a, 0xffffff, 0x14151c, 0x585d6e, 0xe6e8f0, 0xf1f3f9, 0xcfd4e2, 0x2a3fe0, 0xffffff, 0xb8202a};
static const Theme k_dark = {0x090b1c, 0xffffff, 0xa3abdc, 0x3148f0, 0xffd81f, 0x15151a, 0x13151e, 0xf1f2f7, 0xa6abbd, 0x252938, 0x1f2330, 0x3b4157, 0xffd81f, 0x15151a, 0xff9a9a};
static Theme s_t = k_light;
enum { PAC = 0xffe11a, PELLET = 0xffe9c9 };

static unsigned sys(int which)
{
    COLORREF c = GetSysColor(which);
    return (unsigned)GetRValue(c) << 16 | (unsigned)GetGValue(c) << 8 | GetBValue(c);
}
int theme_of_windows(void)
{
    HIGHCONTRASTW hc = {sizeof hc, 0, nullptr};
    DWORD light = 1, n = sizeof light;
    if (SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof hc, &hc, 0) && (hc.dwFlags & HCF_HIGHCONTRASTON)) return THEME_CONTRAST;
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &n);
    return light ? THEME_LIGHT : THEME_DARK;
}
void theme_set(int theme)
{
    s_t = theme == THEME_DARK ? k_dark : k_light;
    if (theme != THEME_CONTRAST) return;
    s_t.side = s_t.bg = s_t.field = sys(COLOR_WINDOW);
    s_t.side_ink = s_t.side_dim = s_t.ink = s_t.dim = s_t.wall = s_t.line = s_t.edge = s_t.bad = sys(COLOR_WINDOWTEXT);
    s_t.pick = s_t.accent = sys(COLOR_HIGHLIGHT), s_t.pick_ink = s_t.on_accent = sys(COLOR_HIGHLIGHTTEXT);
}
COLORREF theme_caption(int text)
{
    unsigned c = text ? s_t.side_ink : s_t.side;
    return RGB(c >> 16 & 255, c >> 8 & 255, c & 255);
}

/* ---- the drawing kit ---- */
static ID2D1Factory *s_d2d;
static IDWriteFactory *s_dw;
static ID2D1HwndRenderTarget *s_win;
static ID2D1RenderTarget *s_rt;          /* the target drawn to now */
static ID2D1SolidColorBrush *s_brush;    /* its one brush */
static ID2D1StrokeStyle *s_round;
static const wchar_t *s_text_font = L"Segoe UI", *s_big_font = L"Segoe UI";

int draw_open(void)
{
    IDWriteFontCollection *all = nullptr;
    UINT32 at;
    BOOL has = FALSE;
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &s_d2d))) return 0;
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown **>(&s_dw)))) return 0;
    if (SUCCEEDED(s_dw->GetSystemFontCollection(&all))) {   /* Windows 11's own, where there is one */
        if (SUCCEEDED(all->FindFamilyName(L"Segoe UI Variable Text", &at, &has)) && has) s_text_font = L"Segoe UI Variable Text";
        if (SUCCEEDED(all->FindFamilyName(L"Segoe UI Variable Display", &at, &has)) && has) s_big_font = L"Segoe UI Variable Display";
        all->Release();
    }
    s_d2d->CreateStrokeStyle(D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND), nullptr, 0, &s_round);
    return 1;
}
void draw_window_lost(void) { drop(s_win); }

static ID2D1SolidColorBrush *ink(unsigned rgb, float a = 1)
{
    s_brush->SetColor(D2D1::ColorF(rgb, a));
    return s_brush;
}
static D2D1_RECT_F rect(const Box &b) { return D2D1::RectF(b.x, b.y, b.x + b.w, b.y + b.h); }
static Box grown(Box b, float by) { return {b.x - by, b.y - by, b.w + 2 * by, b.h + 2 * by}; }
static void fill(const Box &b, float r, unsigned rgb, float a = 1) { s_rt->FillRoundedRectangle(D2D1::RoundedRect(rect(b), r, r), ink(rgb, a)); }
static void outline(const Box &b, float r, unsigned rgb, float w = 1, float a = 1) { s_rt->DrawRoundedRectangle(D2D1::RoundedRect(rect(b), r, r), ink(rgb, a), w); }
static void line(float x0, float y0, float x1, float y1, unsigned rgb, float w, float a = 1) { s_rt->DrawLine({x0, y0}, {x1, y1}, ink(rgb, a), w, s_round); }
static void disc(float x, float y, float r, unsigned rgb, float a = 1) { s_rt->FillEllipse(D2D1::Ellipse({x, y}, r, r), ink(rgb, a)); }

enum { LEFT, RIGHT, CENTRE };
enum { REGULAR = 400, SEMI = 600, BLACK = 900 };
static IDWriteTextFormat *format(float size, int weight, int align)
{
    static struct { float size; int weight, align; IDWriteTextFormat *f; } k[24];
    static int n;
    for (int i = 0; i < n; i++)
        if (k[i].size == size && k[i].weight == weight && k[i].align == align) return k[i].f;
    IDWriteTextFormat *f = nullptr;
    IDWriteInlineObject *dots = nullptr;
    DWRITE_TRIMMING trim = {DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
    if (FAILED(s_dw->CreateTextFormat(size >= 20 ? s_big_font : s_text_font, nullptr, static_cast<DWRITE_FONT_WEIGHT>(weight), DWRITE_FONT_STYLE_NORMAL,
                                      DWRITE_FONT_STRETCH_NORMAL, size, L"en-us", &f))) return nullptr;
    f->SetTextAlignment(align == RIGHT ? DWRITE_TEXT_ALIGNMENT_TRAILING : align == CENTRE ? DWRITE_TEXT_ALIGNMENT_CENTER : DWRITE_TEXT_ALIGNMENT_LEADING);
    f->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    f->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    if (SUCCEEDED(s_dw->CreateEllipsisTrimmingSign(f, &dots))) f->SetTrimming(&trim, dots), dots->Release();
    if (n < 24) k[n++] = {size, weight, align, f};
    return f;
}
static void text(const Box &b, const wchar_t *s, float size, int weight, unsigned rgb, int align = LEFT, float a = 1)   /* one line, in the middle of the box's height */
{
    IDWriteTextFormat *f = format(size, weight, align);
    if (f && s && *s) s_rt->DrawTextW(s, static_cast<UINT32>(wcslen(s)), f, rect(b), ink(rgb, a), D2D1_DRAW_TEXT_OPTIONS_CLIP);
}
static void para(const Box &b, const wchar_t *s, float size, unsigned rgb)   /* as many lines as it needs, from the box's top */
{
    IDWriteTextLayout *l = nullptr;
    IDWriteTextFormat *f = format(size, REGULAR, LEFT);
    if (!f || FAILED(s_dw->CreateTextLayout(s, static_cast<UINT32>(wcslen(s)), f, b.w, b.h, &l))) return;
    l->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
    l->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
    s_rt->DrawTextLayout({b.x, b.y}, l, ink(rgb), D2D1_DRAW_TEXT_OPTIONS_CLIP);
    l->Release();
}
static float width(const wchar_t *s, float size, int weight)
{
    IDWriteTextLayout *l = nullptr;
    DWRITE_TEXT_METRICS m = {};
    IDWriteTextFormat *f = format(size, weight, LEFT);
    if (!f || FAILED(s_dw->CreateTextLayout(s, static_cast<UINT32>(wcslen(s)), f, 4000, 100, &l))) return 0;
    l->GetMetrics(&m);
    l->Release();
    return m.width;
}
static void arrow(float x, float y, float r, int way, unsigned rgb, float a)   /* a chevron: way 0 left, 1 right, 2 down */
{
    if (way == 2) line(x - r, y - r / 2, x, y + r / 2, rgb, 1.8f, a), line(x, y + r / 2, x + r, y - r / 2, rgb, 1.8f, a);
    else {
        float d = way ? r / 2 : -r / 2;
        line(x - d, y - r, x + d, y, rgb, 1.8f, a), line(x + d, y, x - d, y + r, rgb, 1.8f, a);
    }
}

/* ---- the maze: Pac-Man, the pellets before him and a ghost ---- */
static void pacman(float x, float y, float r, float mouth)   /* mouth: half its angle */
{
    ID2D1PathGeometry *g = nullptr;
    ID2D1GeometrySink *s = nullptr;
    if (FAILED(s_d2d->CreatePathGeometry(&g))) return;
    if (SUCCEEDED(g->Open(&s))) {
        s->BeginFigure({x - r * 0.12f, y}, D2D1_FIGURE_BEGIN_FILLED);
        s->AddLine({x + r * cosf(mouth), y - r * sinf(mouth)});
        s->AddArc(D2D1::ArcSegment({x + r * cosf(mouth), y + r * sinf(mouth)}, {r, r}, 0, D2D1_SWEEP_DIRECTION_COUNTER_CLOCKWISE, D2D1_ARC_SIZE_LARGE));
        s->EndFigure(D2D1_FIGURE_END_CLOSED);
        s->Close();
        s->Release();
        s_rt->FillGeometry(g, ink(PAC));
    }
    g->Release();
}
static void ghost(float x, float y, float r, unsigned rgb)   /* looking right, at what it follows */
{
    ID2D1PathGeometry *g = nullptr;
    ID2D1GeometrySink *s = nullptr;
    if (FAILED(s_d2d->CreatePathGeometry(&g))) return;
    if (SUCCEEDED(g->Open(&s))) {
        float foot = y + r, w = 2 * r / 3;
        s->BeginFigure({x - r, foot}, D2D1_FIGURE_BEGIN_FILLED);
        s->AddLine({x - r, y});
        s->AddArc(D2D1::ArcSegment({x + r, y}, {r, r}, 0, D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
        s->AddLine({x + r, foot});
        for (int i = 0; i < 3; i++) {   /* the hem's three waves */
            float at = x + r - w * static_cast<float>(i);
            s->AddQuadraticBezier(D2D1::QuadraticBezierSegment({at - w / 2, foot - r * 0.55f}, {at - w, foot}));
        }
        s->EndFigure(D2D1_FIGURE_END_CLOSED);
        s->Close();
        s->Release();
        s_rt->FillGeometry(g, ink(rgb));
    }
    g->Release();
    for (int e = -1; e <= 1; e += 2) {
        float ex = x + r * (0.14f + 0.36f * static_cast<float>(e));
        s_rt->FillEllipse(D2D1::Ellipse({ex, y - r * 0.12f}, r * 0.25f, r * 0.32f), ink(0xffffff));
        disc(ex + r * 0.1f, y - r * 0.08f, r * 0.14f, 0x2236c8);
    }
}
static void wall(const Box &b) { outline(b, 12, s_t.wall, 2.5f), outline(grown(b, -5), 8, s_t.wall, 1.2f, 0.65f); }
static void maze(float w, float top, float bottom)
{
    float y = bottom - 66;
    if (bottom - top < 110) return;
    s_rt->PushAxisAlignedClip(D2D1::RectF(0, 0, w, bottom), D2D1_ANTIALIAS_MODE_ALIASED);
    wall({-20, y - 58, 92, 34}), wall({92, y - 58, 74, 34}), wall({186, y - 58, 43, 34});
    wall({-20, y + 25, 130, 60}), wall({130, y + 25, 99, 60});
    pacman(98, y, 15, 0.6f);
    ghost(42, y, 14, 0xff4b4b);
    for (float x = 132; x < w - 8; x += 22) disc(x, y, x > 214 && x < 226 ? 6.5f : 2.8f, PELLET);
    s_rt->PopAxisAlignedClip();
}

/* ---- the parts of the window ---- */
static int hot(const Box &b) { return g_ui.input == BY_MOUSE && box_has(&b, g_ui.mx, g_ui.my); }

static void side_bar(void)
{
    Box b;
    float w;
    ui_view_box(&b);
    w = b.x;
    s_rt->FillRectangle(D2D1::RectF(0, 0, w, g_ui.h), ink(s_t.side));
    text({24, 24, w - 30, 44}, L"PAC-MAN", 38, BLACK, s_t.side_ink);
    text({25, 68, w - 30, 22}, L"and the Ghostly Adventures 2", 14.5f, SEMI, s_t.side_dim);
    for (int i = 0; i < PAGES; i++) {
        int on = i == g_ui.page && !g_ui.setup;
        ui_nav_box(i, &b);
        if (on) fill(b, 10, s_t.pick);
        else if (hot(b) && !g_ui.setup) fill(b, 10, s_t.side_ink, 0.12f);
        if (on && g_ui.zone == ZONE_NAV && g_ui.input != BY_MOUSE) outline(grown(b, 3), 13, s_t.side_ink, 2);
        text({b.x + 16, b.y, b.w - 24, b.h}, k_page_name[i], 15.5f, on ? SEMI : REGULAR, on ? s_t.pick_ink : s_t.side_ink, LEFT, g_ui.setup || (g_ui.compiling && !on) ? 0.45f : 1.0f);
    }
    maze(w, b.y + b.h, g_ui.h);
}

static void slider(const Box &v, int o, unsigned colour, float a)
{
    const Option *p = &k_option[o];
    int typing = g_ui.typed >= 0 && g_ui.typed_for == o, now = value_of(o);
    float x0 = v.x + 8, len = v.w - 86 - 16, y = v.y + v.h / 2, at = x0 + len * static_cast<float>(now - p->lo) / static_cast<float>(p->hi - p->lo);
    wchar_t t[32];
    Box n = {v.x + v.w - 80, v.y + 4, 80, v.h - 8};
    line(x0, y, x0 + len, y, s_t.edge, 5, a);
    if (at > x0) line(x0, y, at, y, colour, 5, a);
    disc(at, y, 9, colour, a), disc(at, y, 4, s_t.bg, a);
    if (typing) swprintf_s(t, 32, L"%d|", g_ui.typed), outline(n, 6, colour, 1.5f);
    else value_text(o, now, t, 32);
    text({n.x, n.y, n.w - 4, n.h}, t, 14.5f, SEMI, s_t.ink, RIGHT, a);
}
static void rows(void)
{
    Box view, r, v;
    int list[64], n = ui_rows(g_ui.page, list, 64);
    ui_view_box(&view);
    s_rt->PushAxisAlignedClip(rect(view), D2D1_ANTIALIAS_MODE_ALIASED);
    for (int i = 0; i < n; i++) {
        int o = list[i], usable = option_usable(o), focused = g_ui.zone == ZONE_ROWS && g_ui.row == i && g_ui.input != BY_MOUSE, kind = k_option[o].kind, now = value_of(o);
        float a = usable ? 1.0f : 0.38f, right;
        wchar_t t[96];
        ui_row_box(i, &r), ui_value_box(i, &v);
        if (r.y + r.h < view.y || r.y > view.y + view.h) continue;
        if (focused || (usable && hot(r) && hot(view) && g_ui.list < 0)) fill({r.x, r.y + 2, r.w, r.h - 4}, 10, s_t.field);
        else if (i + 1 < n) line(r.x + 12, r.y + r.h, r.x + r.w - 12, r.y + r.h, s_t.line, 1);
        if (focused) outline({r.x + 1, r.y + 3, r.w - 2, r.h - 6}, 9, s_t.accent, 2);
        right = v.x - r.x - 24;
        if (k_option[o].about) {
            text({r.x + 12, r.y + 9, right, 22}, k_option[o].name, 15.5f, SEMI, s_t.ink, LEFT, a);
            text({r.x + 12, r.y + 30, right, 20}, k_option[o].about, 13, REGULAR, s_t.dim, LEFT, a);
        } else text({r.x + 12, r.y, right, r.h}, k_option[o].name, 15.5f, SEMI, s_t.ink, LEFT, a);
        if (kind == KIND_CHECK) {
            float knob = v.h / 2 - 4;
            if (now) fill(v, v.h / 2, s_t.accent, a);
            else fill(v, v.h / 2, s_t.field, a), outline(grown(v, -0.75f), v.h / 2, s_t.dim, 1.5f, a);
            disc(now ? v.x + v.w - v.h / 2 : v.x + v.h / 2, v.y + v.h / 2, now ? knob : knob - 1.5f, now ? s_t.on_accent : s_t.dim, a);
            text({v.x - 48, v.y, 38, v.h}, now ? L"On" : L"Off", 13.5f, REGULAR, s_t.dim, RIGHT, a);
        } else if (kind == KIND_NUMBER) slider(v, o, s_t.accent, a);
        else {
            value_text(o, now, t, 96);
            fill(v, 8, focused || hot(r) ? s_t.bg : s_t.field, a), outline(grown(v, -0.5f), 8, s_t.edge, 1, a);
            if (focused) {   /* left and right change it: an arrow where there is a value to go to */
                arrow(v.x + 16, v.y + v.h / 2, 5, 0, s_t.accent, now > 0 ? 1.0f : 0.25f), arrow(v.x + v.w - 16, v.y + v.h / 2, 5, 1, s_t.accent, now < value_count(o) - 1 ? 1.0f : 0.25f);
                text({v.x + 28, v.y, v.w - 56, v.h}, t, 14.5f, REGULAR, s_t.ink, CENTRE, a);
            } else {
                text({v.x + 14, v.y, v.w - 44, v.h}, t, 14.5f, REGULAR, s_t.ink, LEFT, a);
                arrow(v.x + v.w - 18, v.y + v.h / 2, 5, 2, s_t.dim, a);
            }
        }
    }
    s_rt->PopAxisAlignedClip();
    if (ui_scroll_max() > 0) {   /* how far down the page */
        float h = view.h * view.h / (view.h + ui_scroll_max());
        fill({g_ui.w - 8, view.y + (view.h - h) * g_ui.scroll / ui_scroll_max(), 4, h}, 2, s_t.dim, 0.5f);
    }
}
static void open_list(void)
{
    Box b, i;
    wchar_t t[96];
    int n = value_count(g_ui.list), now = value_of(g_ui.list);
    ui_list_box(&b);
    for (int k = 3; k > 0; k--) fill(grown({b.x, b.y + 3, b.w, b.h}, static_cast<float>(k) * 2), 12, 0x000000, 0.08f);
    fill(b, 10, s_t.bg), outline(b, 10, s_t.edge, 1);
    s_rt->PushAxisAlignedClip(rect(grown(b, -5)), D2D1_ANTIALIAS_MODE_ALIASED);
    for (int k = 0; k < n; k++) {
        int at = k == g_ui.list_at;
        ui_list_item(k, &i);
        if (at) fill({i.x, i.y + 1, i.w, i.h - 2}, 7, s_t.accent);
        value_text(g_ui.list, k, t, 96);
        text({i.x + 12, i.y, i.w - 40, i.h}, t, 14.5f, k == now ? SEMI : REGULAR, at ? s_t.on_accent : s_t.ink);
        if (k == now) {
            float x = i.x + i.w - 24, y = i.y + i.h / 2;
            line(x, y, x + 4, y + 4, at ? s_t.on_accent : s_t.accent, 2), line(x + 4, y + 4, x + 12, y - 5, at ? s_t.on_accent : s_t.accent, 2);
        }
    }
    s_rt->PopAxisAlignedClip();
}

static float sign(float x, float y, const wchar_t *s, int key)   /* a button's or a key's sign; the width it took */
{
    float w = 22;
    if (key || wcslen(s) > 1) {
        w = width(s, 13, SEMI) + 14;
        fill({x, y - 11, w, 22}, key ? 5.0f : 11.0f, s_t.field), outline({x, y - 11, w, 22}, key ? 5.0f : 11.0f, s_t.edge, 1);
        text({x, y - 11, w, 22}, s, 13, SEMI, s_t.ink, CENTRE);
        return w;
    }
    disc(x + 11, y, 11, s_t.ink);
    if (pad_signs() == PAD_PLAYSTATION) {   /* cross, circle, square */
        if (*s == L'A') line(x + 7, y - 4, x + 15, y + 4, s_t.bg, 1.8f), line(x + 15, y - 4, x + 7, y + 4, s_t.bg, 1.8f);
        else if (*s == L'B') s_rt->DrawEllipse(D2D1::Ellipse({x + 11, y}, 5, 5), ink(s_t.bg), 1.8f);
        else outline({x + 6.5f, y - 4.5f, 9, 9}, 0.5f, s_t.bg, 1.8f);
    } else text({x, y - 11, 22, 21}, s, 13, SEMI, s_t.bg, CENTRE);
    return w;
}
static void hints(float x, float y, float right)
{
    static const struct { const wchar_t *sign, *does; } pads[2][4] = {{{L"A", L"Select"}, {L"B", L"Back"}, {L"LB RB", L"Page"}, {L"Menu", L"Play"}},
                                                                    {{L"A", L"Select"}, {L"B", L"Back"}, {L"L1 R1", L"Page"}, {L"Options", L"Play"}}},
                                                        keys[4] = {{L"Enter", L"Select"}, {L"Esc", L"Back"}, {L"Page Up Down", L"Page"}, {L"Ctrl P", L"Play"}};
    int pad = g_ui.input == BY_PAD, busy = g_ui.compiling || g_setup.running;
    if (g_ui.input == BY_MOUSE) return;
    for (int i = 0; i < (busy || g_ui.setup ? 2 : 4); i++) {
        const wchar_t *s = pad ? pads[pad_signs() == PAD_PLAYSTATION][i].sign : keys[i].sign, *does = busy && i == 1 ? L"Stop" : i == 1 && g_ui.setup && g_browse.open && g_browse.dir[0] ? L"Up a folder" : keys[i].does;
        float w = width(does, 13.5f, REGULAR), need = 60 + w + static_cast<float>(wcslen(s)) * 6;
        if (x + need > right) return;
        x += sign(x, y, s, !pad) + 7;
        text({x, y - 11, w + 4, 21}, does, 13.5f, REGULAR, s_t.dim);
        x += w + 16;
    }
}
static void foot(void)
{
    static const wchar_t *const name[BARS] = {L"Close", L"Save", L"Play"};
    Box b, v;
    const wchar_t *note = g_ui.note[0] ? g_ui.note : g_ui.compiling ? L"" : game_missing() ? game_missing() : settings_changed() ? L"Changes are saved when you play" : L"";
    int bad = g_ui.note[0] ? g_ui.note_bad : !g_ui.compiling && game_missing() != nullptr;
    ui_view_box(&v);
    float top = v.y + v.h, x = v.x + 32, right;
    line(v.x, top, g_ui.w, top, s_t.line, 1);
    for (int i = 0; i < BARS; i++) {
        int main_one = i == BAR_PLAY, usable = main_one ? !game_missing() : i == BAR_CLOSE || !g_ui.compiling;
        float a = usable ? 1.0f : 0.4f;
        ui_bar_box(i, &b);
        if (main_one) fill(b, 12, s_t.accent, a);
        else fill(b, 12, s_t.field, a), outline(grown(b, -0.5f), 12, s_t.edge, 1, a);
        if (usable && hot(b)) fill(b, 12, main_one ? s_t.on_accent : s_t.ink, 0.1f);
        if (g_ui.zone == ZONE_BAR && g_ui.bar == i && g_ui.input != BY_MOUSE) outline(grown(b, 4), 15, s_t.accent, 2);
        text(b, main_one && g_ui.compiling ? L"Stop" : name[i], main_one ? 19.0f : 15.0f, SEMI, main_one ? s_t.on_accent : s_t.ink, CENTRE, a);
    }
    ui_bar_box(BAR_CLOSE, &b);
    right = b.x - 16;
    if (!*note) hints(x, top + (g_ui.h - top) / 2, right);
    else {
        text({x, top + 18, right - x, 24}, note, 14, SEMI, bad ? s_t.bad : s_t.dim);
        hints(x, top + 60, right);
    }
}
static void preparing(const wchar_t *title, const wchar_t *about, const wchar_t *t, float done, int bite)   /* a long job: Pac-Man through its pellets */
{
    Box v;
    float x0, len, y, at;
    ui_view_box(&v);
    x0 = v.x + 40, len = v.w - 88, y = v.y + v.h * 0.5f, at = x0 + len * done;
    text({v.x + 32, 28, v.w - 64, 42}, title, 30, SEMI, s_t.ink);
    text({v.x + 32, v.y - 6, v.w - 64, 24}, about, 15, REGULAR, s_t.dim);
    fill({x0 - 24, y - 34, len + 56, 68}, 18, 0x090b1c), outline({x0 - 24, y - 34, len + 56, 68}, 18, 0x3148f0, 2.5f), outline({x0 - 18, y - 28, len + 44, 56}, 13, 0x3148f0, 1.2f, 0.65f);
    for (float x = x0 + 4; x <= x0 + len; x += 24)
        if (x > at + 14) disc(x, y, 3.4f, PELLET);
    pacman(at, y, 17, bite & 1 ? 0.62f : 0.22f);
    text({v.x + 32, y + 46, v.w - 64, 28}, t, 18, SEMI, s_t.ink, CENTRE);
}

static void folder_sign(float x, float y, int kind, unsigned colour)   /* a folder, a drive or a file, or an arrow up */
{
    if (kind == ITEM_UP) { line(x + 9, y - 6, x + 9, y + 7, colour, 1.8f), line(x + 4, y - 1, x + 9, y - 6, colour, 1.8f), line(x + 14, y - 1, x + 9, y - 6, colour, 1.8f); return; }
    if (kind == ITEM_FILE) { outline({x + 3, y - 8, 12, 16}, 2, colour, 1.6f), line(x + 6, y - 2, x + 12, y - 2, colour, 1.2f), line(x + 6, y + 2, x + 12, y + 2, colour, 1.2f); return; }
    if (kind == ITEM_PLACE) { outline({x, y - 5, 18, 10}, 3, colour, 1.6f), disc(x + 13, y, 1.6f, colour); return; }
    fill({x, y - 7, 8, 5}, 1.5f, colour), fill({x, y - 5, 18, 12}, 2, colour);
}
static void browse_page(void)
{
    Box v, b;
    ui_view_box(&v);
    float x = v.x + 32, w = v.w - 64;
    int n = 0;
    text({x, 28, w, 42}, g_browse.what == BROWSE_KEY ? L"Choose the key's file" : L"Choose your copy", 30, SEMI, s_t.ink);
    text({x, 74, w, 22}, g_browse.dir[0] ? g_browse.dir : g_browse.what == BROWSE_KEY ? L"A text file with the Xbox 360 retail key in it" : L"The disc image (.iso), or default.xex in a decrypted folder", 14.5f, REGULAR, s_t.dim);
    s_rt->PushAxisAlignedClip(rect({v.x, 124, v.w, v.y + v.h - 132}), D2D1_ANTIALIAS_MODE_ALIASED);
    for (int i = 0; i < g_browse.n; i++) {
        wchar_t t[MAX_PATH];
        int at = i == g_browse.at && g_ui.input != BY_MOUSE, kind = browse_item(i, t, MAX_PATH);
        n += kind == ITEM_FILE || kind == ITEM_FOLDER;
        setup_item_box(i, &b);
        if (b.y + b.h < 124 || b.y > v.y + v.h) continue;
        if (at) fill({b.x, b.y + 2, b.w, b.h - 4}, 9, s_t.accent);
        else if (hot(b)) fill({b.x, b.y + 2, b.w, b.h - 4}, 9, s_t.field);
        folder_sign(b.x + 14, b.y + b.h / 2, kind, at ? s_t.on_accent : kind == ITEM_FILE ? s_t.accent : s_t.dim);
        text({b.x + 46, b.y, b.w - 60, b.h}, t, 15.5f, kind == ITEM_FILE ? SEMI : REGULAR, at ? s_t.on_accent : s_t.ink);
    }
    s_rt->PopAxisAlignedClip();
    if (g_browse.dir[0] && !n) text({x, 184, w, 24}, g_browse.bad ? L"This folder cannot be opened." : L"There is nothing to choose in this folder.", 15, REGULAR, s_t.dim);
}
static void keypad_page(void)
{
    static const wchar_t *const name[2] = {L"Delete", L"Done"};
    Box v, b;
    wchar_t t[64];
    ui_view_box(&v);
    float x = v.x + 32, w = v.w - 64;
    int n = static_cast<int>(strlen(g_setup.key));
    text({x, 28, w, 42}, L"Xbox 360 retail key", 30, SEMI, s_t.ink);
    text({x, 74, w, 22}, L"32 digits. They are not shown, and the key is not kept.", 14.5f, REGULAR, s_t.dim);
    for (int k = 0; k < 32; k++) disc(x + 7 + static_cast<float>(k) * 14 + static_cast<float>(k / 4) * 8, 134, k < n ? 5.0f : 2.5f, k < n ? s_t.accent : s_t.dim);
    for (int i = 0; i <= KEYPAD_DONE; i++) {
        int at = g_setup.digit == i;
        setup_digit_box(i, &b);
        fill(b, 10, at ? s_t.accent : s_t.field), outline(grown(b, -0.5f), 10, s_t.edge, 1);
        if (!at && hot(b)) fill(b, 10, s_t.ink, 0.06f);
        swprintf_s(t, 64, L"%c", L"0123456789ABCDEF"[i & 15]);
        text(b, i < 16 ? t : name[i - 16], i < 16 ? 20.0f : 16.0f, SEMI, at ? s_t.on_accent : s_t.ink, CENTRE);
    }
    swprintf_s(t, 64, L"%d of 32", n);
    text({x, 360, w, 24}, t, 15, SEMI, s_t.dim);
}

static void setup_page(void)
{
    static const struct { const wchar_t *name, *about; } card[2] = {{L"Disc image (.iso)", L"Your copy of the game's disc"}, {L"Folder", L"An extracted copy, with its default.xex"}};
    static const wchar_t *const k_small[2] = {L"Paste", L"From a file..."};
    Box v, b;
    ui_view_box(&v);
    float x = v.x + 32, w = v.w - 64 < 860 ? v.w - 64 : 860;
    text({x, 28, w, 42}, L"Set up the game", 30, SEMI, s_t.ink);
    para({x, 78, w, 48}, L"This PC version plays from your own copy of the Xbox 360 game. Choose it once: what the game needs is copied to this folder (4.4 GB), and your copy is not changed.", 15, s_t.dim);
    for (int i = SET_ISO; i <= SET_KEYFILE; i++) {
        int on = g_setup.at == i && g_ui.input != BY_MOUSE;
        if (i >= SET_KEY && !g_setup.needs_key) break;
        setup_box(i, &b);
        fill(b, 10, s_t.field);
        if (hot(b) && i != SET_KEY) fill(b, 10, s_t.ink, 0.06f);
        outline(grown(b, -0.5f), 10, s_t.edge, 1);
        if (on) outline(grown(b, 3), 13, s_t.accent, 2);
        if (i <= SET_FOLDER) {
            text({b.x + 18, b.y + 18, b.w - 30, 24}, card[i].name, 17, SEMI, s_t.ink);
            text({b.x + 18, b.y + 44, b.w - 30, 22}, card[i].about, 13.5f, REGULAR, s_t.dim);
        } else if (i > SET_KEY) text(b, k_small[i - SET_PASTE], 15, SEMI, s_t.ink, CENTRE);
        else {   /* the key: never shown, only how much of it there is */
            int n = static_cast<int>(strlen(g_setup.key));
            wchar_t t[96] = L"32 digits, 0 to 9 and A to F";
            if (g_setup.key_file[0]) swprintf_s(t, 96, L"From %.80s", wcsrchr(g_setup.key_file, L'\\') ? wcsrchr(g_setup.key_file, L'\\') + 1 : g_setup.key_file);
            else if (n) swprintf_s(t, 96, n == 32 ? L"32 digits: complete" : L"%d of 32", n);
            for (int k = 0; k < n && b.w > 420; k++) disc(b.x + 18 + static_cast<float>(k) * 7.5f + static_cast<float>(k / 4) * 3, b.y + b.h / 2, 2.6f, s_t.ink);
            text({b.x + 14, b.y, b.w - 28, b.h}, t, 14.5f, REGULAR, n || g_setup.key_file[0] ? s_t.ink : s_t.dim, n ? RIGHT : LEFT);
        }
    }
    if (g_setup.copy[0]) {
        text({x, 230, w, 22}, L"Your copy", 13.5f, SEMI, s_t.dim);
        text({x, 250, w, 22}, g_setup.copy, 14.5f, REGULAR, s_t.ink);
    }
    if (g_setup.needs_key) {
        text({x, 288, w, 24}, L"Xbox 360 retail key", 17, SEMI, s_t.ink);
        text({x, 311, w, 20}, L"This copy is encrypted. The key opens it and is not kept.", 13.5f, REGULAR, s_t.dim);
    }
    if (g_setup.bad[0]) para({x, g_setup.needs_key ? 392.0f : 288.0f, w, 72}, g_setup.bad, 15, s_t.bad);
}
static void setup_foot(void)
{
    Box b, v;
    ui_view_box(&v);
    float top = v.y + v.h;
    line(v.x, top, g_ui.w, top, s_t.line, 1);
    for (int i = SET_CLOSE; i <= SET_GO && !g_browse.open && !g_setup.keypad; i++) {
        float a = setup_usable(i) ? 1.0f : 0.4f;
        setup_box(i, &b);
        fill(b, 12, i == SET_GO ? s_t.accent : s_t.field, a);
        if (i == SET_CLOSE) outline(grown(b, -0.5f), 12, s_t.edge, 1);
        if (setup_usable(i) && hot(b)) fill(b, 12, i == SET_GO ? s_t.on_accent : s_t.ink, 0.1f);
        if (g_setup.at == i && g_ui.input != BY_MOUSE) outline(grown(b, 4), 15, s_t.accent, 2);
        text(b, i == SET_CLOSE ? L"Close" : g_setup.running ? L"Stop" : L"Set up", i == SET_GO ? 19.0f : 15.0f, SEMI, i == SET_GO ? s_t.on_accent : s_t.ink, CENTRE, a);
    }
    setup_box(SET_CLOSE, &b);
    hints(v.x + 32, top + (g_ui.h - top) / 2, b.x - 16);
}

static void everything(void)
{
    Box v;
    wchar_t t[200];
    ui_view_box(&v);
    s_rt->Clear(D2D1::ColorF(s_t.bg));
    s_rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    if (g_ui.setup && g_setup.running) {
        swprintf_s(t, 200, L"%s   %.0f%%", g_setup.text, g_setup.done * 100);
        preparing(L"Setting up", L"This is done once.", t, g_setup.done, static_cast<int>(g_setup.done * 100));
    } else if (g_ui.setup && g_browse.open) browse_page();
    else if (g_ui.setup && g_setup.keypad) keypad_page();
    else if (g_ui.setup) setup_page();
    else if (g_ui.compiling) {
        if (g_ui.total > 0) swprintf_s(t, 200, L"%ld of %ld", g_ui.done, g_ui.total);
        else wcscpy_s(t, 200, L"Starting");
        preparing(L"Preparing shaders", L"The game starts as soon as this is done.", t, g_ui.total > 0 ? static_cast<float>(g_ui.done) / static_cast<float>(g_ui.total) : 0, static_cast<int>(g_ui.done));
    } else {
        text({v.x + 32, 28, v.w * 0.5f, 42}, k_page_name[g_ui.page], 30, SEMI, s_t.ink);
        if (g_ui.page == PAGE_PAD) {   /* what is plugged in, said where it matters */
            wchar_t n[128] = L"No controller connected";
            if (*pad_name()) MultiByteToWideChar(CP_UTF8, 0, pad_name(), -1, n, 128);
            text({v.x + v.w * 0.4f, 34, v.w * 0.6f - 32, 34}, n, 14, REGULAR, s_t.dim, RIGHT);
        }
        rows();
    }
    side_bar();
    if (g_ui.setup) setup_foot();
    else foot();
    if (g_ui.list >= 0) open_list();
}

int draw_window(HWND h)
{
    RECT r;
    HRESULT hr;
    UINT dpi = GetDpiForWindow(h);
    GetClientRect(h, &r);
    D2D1_SIZE_U size = D2D1::SizeU(static_cast<UINT32>(r.right), static_cast<UINT32>(r.bottom));
    if (!r.right || !r.bottom) return 1;
    if (!s_win && FAILED(s_d2d->CreateHwndRenderTarget(D2D1::RenderTargetProperties(), D2D1::HwndRenderTargetProperties(h, size), &s_win))) return 0;
    if (s_win->GetPixelSize().width != size.width || s_win->GetPixelSize().height != size.height) s_win->Resize(size);
    s_win->SetDpi(static_cast<float>(dpi), static_cast<float>(dpi));
    s_rt = s_win;
    if (FAILED(s_rt->CreateSolidColorBrush(D2D1::ColorF(0), &s_brush))) return 0;
    s_rt->BeginDraw();
    everything();
    hr = s_rt->EndDraw();
    drop(s_brush);
    if (hr == D2DERR_RECREATE_TARGET) drop(s_win), InvalidateRect(h, nullptr, FALSE);
    return 1;
}

int draw_picture(const wchar_t *png, float w, float h, float scale)
{
    IWICImagingFactory *wic = nullptr;
    IWICBitmap *bmp = nullptr;
    IWICStream *file = nullptr;
    IWICBitmapEncoder *enc = nullptr;
    IWICBitmapFrameEncode *frame = nullptr;
    ID2D1RenderTarget *rt = nullptr;
    WICPixelFormatGUID pf = GUID_WICPixelFormat32bppPBGRA;
    UINT pw = static_cast<UINT>(w * scale), ph = static_cast<UINT>(h * scale);
    int ok = SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic))) &&
             SUCCEEDED(wic->CreateBitmap(pw, ph, pf, WICBitmapCacheOnLoad, &bmp)) &&
             SUCCEEDED(s_d2d->CreateWicBitmapRenderTarget(bmp, D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT, D2D1::PixelFormat(), 96 * scale, 96 * scale), &rt));
    if (ok) {
        s_rt = rt;
        ok = SUCCEEDED(rt->CreateSolidColorBrush(D2D1::ColorF(0), &s_brush));
        rt->BeginDraw();
        if (ok) everything();
        ok = SUCCEEDED(rt->EndDraw()) && ok;
        drop(s_brush);
    }
    ok = ok && SUCCEEDED(wic->CreateStream(&file)) && SUCCEEDED(file->InitializeFromFilename(png, GENERIC_WRITE)) &&
         SUCCEEDED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc)) && SUCCEEDED(enc->Initialize(file, WICBitmapEncoderNoCache)) &&
         SUCCEEDED(enc->CreateNewFrame(&frame, nullptr)) && SUCCEEDED(frame->Initialize(nullptr)) && SUCCEEDED(frame->SetSize(pw, ph)) &&
         SUCCEEDED(frame->SetPixelFormat(&pf)) && SUCCEEDED(frame->WriteSource(bmp, nullptr)) && SUCCEEDED(frame->Commit()) && SUCCEEDED(enc->Commit());
    s_rt = nullptr;
    drop(rt), drop(frame), drop(enc), drop(file), drop(bmp), drop(wic);
    return ok;
}

void draw_close(void)
{
    drop(s_win), drop(s_round), drop(s_dw), drop(s_d2d);
    CoUninitialize();
}
