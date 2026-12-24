/* The launcher's state: which page is shown, what is focused, where everything stands, and what an action does. An action is one of a few
 * (launcher.h ACT_*), whether a key, a controller's button or a check made it, so all three go the same way. Nothing here draws.
 *
 * The window: the pages in a side bar, the chosen page's rows beside it, and Close, Save and Play along the bottom. Up and down go through the
 * rows and on to the buttons, left and right change a value, back goes to the side bar. A choice opened (OK) is a list over the rows.
 *
 * Nearest existing: DecompPipeline port/base/host_menu.cpp - the settings as a Win32 menu bar, which a controller cannot open. */
#include "launcher.h"
#include <math.h>
#include <string.h>
#include <wchar.h>

Ui g_ui;
const char *const k_act_name[ACT_COUNT] = {"NONE", "UP", "DOWN", "LEFT", "RIGHT", "OK", "BACK", "PREV_PAGE", "NEXT_PAGE", "PLAY", "SAVE", "NEXT", "PREV"};

enum { MAX_ROWS = 32 };
static const float k_side = 248, k_pad = 32, k_head = 84, k_foot = 88, k_row_h = 60, k_item = 38;

static float low(float a, float b) { return a < b ? a : b; }
static float high(float a, float b) { return a > b ? a : b; }
static float held(float v, float lo, float hi) { return low(high(v, lo), high(lo, hi)); }
int box_has(const Box *b, float x, float y) { return x >= b->x && y >= b->y && x < b->x + b->w && y < b->y + b->h; }

/* ---- where things stand ---- */
int ui_rows(int page, int *out, int cap)
{
    int n = 0;
    for (int i = 0; i < k_options && n < cap; i++)
        if (k_option[i].page == page) out[n++] = i;
    return n;
}
static int option_at(int place)
{
    int rows[MAX_ROWS], n = ui_rows(g_ui.page, rows, MAX_ROWS);
    return place >= 0 && place < n ? rows[place] : -1;
}
static int row_count(void)
{
    int rows[MAX_ROWS];
    return ui_rows(g_ui.page, rows, MAX_ROWS);
}
static int place_of(int option)
{
    int rows[MAX_ROWS], n = ui_rows(g_ui.page, rows, MAX_ROWS);
    for (int i = 0; i < n; i++)
        if (rows[i] == option) return i;
    return -1;
}

void ui_nav_box(int page, Box *b) { b->x = 12, b->y = 128 + 46.0f * (float)page, b->w = k_side - 24, b->h = 42; }
void ui_view_box(Box *b) { b->x = k_side, b->y = k_head, b->w = g_ui.w - k_side, b->h = g_ui.h - k_head - k_foot; }
float ui_scroll_max(void)
{
    Box v;
    ui_view_box(&v);
    return high(0, k_row_h * (float)row_count() + 12 - v.h);
}
void ui_row_box(int place, Box *b)
{
    float w = low(g_ui.w - k_side - 2 * (k_pad - 12), 860);
    b->x = k_side + k_pad - 12, b->y = k_head + k_row_h * (float)place - g_ui.scroll, b->w = w, b->h = k_row_h;
}
void ui_value_box(int place, Box *b)   /* a choice's or a slider's field; a switch */
{
    int o = option_at(place);
    Box r;
    ui_row_box(place, &r);
    b->w = o >= 0 && k_option[o].kind == KIND_CHECK ? 46.0f : held(r.w * 0.42f, 220, 290);
    b->h = o >= 0 && k_option[o].kind == KIND_CHECK ? 26.0f : 38.0f;
    b->x = r.x + r.w - 12 - b->w, b->y = r.y + (r.h - b->h) / 2;
}
void ui_bar_box(int bar, Box *b)
{
    static const float w[BARS] = {96, 96, 168};
    float x = g_ui.w - k_pad;
    for (int i = BARS - 1; i >= bar; i--) x -= w[i] + (i < BARS - 1 ? 12.0f : 0.0f);
    b->x = x, b->w = w[bar], b->h = 48, b->y = g_ui.h - k_foot + (k_foot - b->h) / 2;
}
void ui_list_box(Box *b)   /* below its field, or above it where there is no room; never over the window's edge */
{
    Box v;
    float top = 12, bottom = g_ui.h - 12, want = k_item * (float)value_count(g_ui.list) + 12;
    ui_value_box(place_of(g_ui.list), &v);
    b->x = v.x, b->w = v.w, b->h = low(want, bottom - top);
    b->y = held(v.y + v.h + 4 + b->h <= bottom ? v.y + v.h + 4 : v.y - 4 - b->h >= top ? v.y - 4 - b->h : v.y, top, bottom - b->h);
}
void ui_list_item(int i, Box *b)
{
    ui_list_box(b);
    b->x += 6, b->w -= 12, b->y += 6 + k_item * (float)i - g_ui.list_scroll, b->h = k_item;
}

/* ---- the focus ---- */
static void row_show(void)   /* the focused row in view, a little of its neighbours with it */
{
    Box v;
    float y = k_row_h * (float)g_ui.row;
    ui_view_box(&v);
    g_ui.scroll = held(g_ui.scroll, y + k_row_h * 1.5f - v.h, y - k_row_h * 0.5f);
    g_ui.scroll = held(g_ui.scroll, 0, ui_scroll_max());
}
static void list_show(void)
{
    Box b;
    float y = k_item * (float)g_ui.list_at;
    ui_list_box(&b);
    g_ui.list_scroll = held(held(g_ui.list_scroll, y + k_item - (b.h - 12), y), 0, high(0, k_item * (float)value_count(g_ui.list) + 12 - b.h));
}
static int row_next(int from, int by)   /* the next row that can be used, or -1 */
{
    int n = row_count();
    for (int i = from + by; i >= 0 && i < n; i += by)
        if (option_usable(option_at(i))) return i;
    return -1;
}
static void typed_drop(void) { g_ui.typed = -1; }
static void row_to(int place)
{
    typed_drop();
    g_ui.zone = ZONE_ROWS, g_ui.row = place;
    row_show();
}
static void page_to(int page)
{
    typed_drop();
    g_ui.list = g_ui.drag = -1;
    g_ui.page = (page + PAGES) % PAGES, g_ui.scroll = 0, g_ui.row = row_next(-1, 1);
}

void ui_init(float w, float h)
{
    memset(&g_ui, 0, sizeof g_ui);
    g_ui.w = w, g_ui.h = h, g_ui.mx = g_ui.my = -1, g_ui.input = BY_KEYS;
    g_ui.zone = ZONE_BAR, g_ui.bar = BAR_PLAY;
    page_to(PAGE_DISPLAY);
}
void ui_note(const wchar_t *text, int bad)
{
    wcsncpy_s(g_ui.note, 200, text, _TRUNCATE);
    g_ui.note_bad = bad;
}

/* ---- what an action does ---- */
static void change(int o, int v)
{
    typed_drop();
    if (value_of(o) == v) return;
    value_set(o, v);
    ui_note(L"", 0);
}
static void step(int o, int by, int repeats)
{
    const Option *p = &k_option[o];
    if (p->kind == KIND_NUMBER) {   /* held: faster and faster, on round numbers */
        int s = p->step * (repeats > 40 ? 10 : repeats > 15 ? 5 : 1), v = value_of(o);
        change(o, by > 0 ? min((v / s + 1) * s, p->hi) : max(((v + s - 1) / s - 1) * s, p->lo));
    } else {
        int v = value_of(o) + by;
        if (v >= 0 && v < value_count(o)) change(o, v);   /* the ends hold */
    }
}
static void choose(int o)
{
    if (k_option[o].kind == KIND_CHECK) change(o, !value_of(o));
    else if (k_option[o].kind != KIND_NUMBER) {
        g_ui.list = o, g_ui.list_at = value_of(o), g_ui.list_scroll = 0;
        list_show();
    }
}
static int press(int bar)
{
    if (bar == BAR_CLOSE) return DO_CLOSE;
    if (g_ui.compiling) return bar == BAR_PLAY ? DO_STOP : DO_NOTHING;
    if (bar == BAR_PLAY && game_missing()) {
        ui_note(game_missing(), 1);
        return DO_NOTHING;
    }
    wchar_t path[MAX_PATH];
    game_settings_path(path, MAX_PATH);
    if (!g_ui.test && !settings_save(path)) {
        ui_note(L"The settings could not be saved in the data folder.", 1);
        return DO_NOTHING;
    }
    if (bar == BAR_PLAY) return DO_PLAY;
    ui_note(L"Saved.", 0);
    return DO_NOTHING;
}

static int in_list(int act)
{
    int n = value_count(g_ui.list);
    if (act == ACT_UP && g_ui.list_at > 0) g_ui.list_at--;
    else if (act == ACT_DOWN && g_ui.list_at < n - 1) g_ui.list_at++;
    else if (act == ACT_PREV_PAGE) g_ui.list_at = max(0, g_ui.list_at - 8);
    else if (act == ACT_NEXT_PAGE) g_ui.list_at = min(n - 1, g_ui.list_at + 8);
    else if (act == ACT_OK) {
        change(g_ui.list, g_ui.list_at);
        g_ui.list = -1;
        return DO_NOTHING;
    } else if (act == ACT_BACK || act == ACT_LEFT || act == ACT_NEXT || act == ACT_PREV) {
        g_ui.list = -1;
        return DO_NOTHING;
    }
    list_show();
    return DO_NOTHING;
}

int ui_action(int act, int repeats)
{
    int to, o;
    if (act == ACT_NONE) return DO_NOTHING;
    if (g_ui.setup) return setup_action(act, repeats);
    if (g_ui.compiling) {   /* the shader pass: stop it, or close */
        if (act == ACT_LEFT || act == ACT_RIGHT || act == ACT_NEXT || act == ACT_PREV) g_ui.zone = ZONE_BAR, g_ui.bar = g_ui.bar == BAR_CLOSE ? BAR_PLAY : BAR_CLOSE;
        return act == ACT_BACK ? DO_STOP : act == ACT_OK ? press(g_ui.bar) : DO_NOTHING;
    }
    if (g_ui.list >= 0 && act != ACT_PLAY && act != ACT_SAVE) return in_list(act);
    g_ui.list = -1;
    if (repeats && (act == ACT_OK || act == ACT_BACK || act == ACT_PLAY || act == ACT_SAVE)) return DO_NOTHING;
    if (g_ui.typed >= 0 && act == ACT_BACK) { typed_drop(); return DO_NOTHING; }
    if (g_ui.typed >= 0 && act != ACT_BACK) {   /* a number typed: taken when anything is pressed */
        int v = g_ui.typed;
        change(g_ui.typed_for, v);
        if (act == ACT_OK) return DO_NOTHING;
    }
    switch (act) {
    case ACT_PLAY: return press(BAR_PLAY);
    case ACT_SAVE: return press(BAR_SAVE);
    case ACT_PREV_PAGE: page_to(g_ui.page - 1); return DO_NOTHING;
    case ACT_NEXT_PAGE: page_to(g_ui.page + 1); return DO_NOTHING;
    case ACT_NEXT:      /* Tab: the side bar, each row, each button, round */
        if (g_ui.zone == ZONE_NAV) row_to(row_next(-1, 1));
        else if (g_ui.zone == ZONE_ROWS && (to = row_next(g_ui.row, 1)) >= 0) row_to(to);
        else if (g_ui.zone == ZONE_ROWS) g_ui.zone = ZONE_BAR, g_ui.bar = BAR_CLOSE;
        else if (g_ui.bar < BAR_PLAY) g_ui.bar++;
        else g_ui.zone = ZONE_NAV;
        return DO_NOTHING;
    case ACT_PREV:
        if (g_ui.zone == ZONE_NAV) g_ui.zone = ZONE_BAR, g_ui.bar = BAR_PLAY;
        else if (g_ui.zone == ZONE_ROWS && (to = row_next(g_ui.row, -1)) >= 0) row_to(to);
        else if (g_ui.zone == ZONE_ROWS) g_ui.zone = ZONE_NAV;
        else if (g_ui.bar > BAR_CLOSE) g_ui.bar--;
        else row_to(row_next(row_count(), -1));
        return DO_NOTHING;
    }
    if (g_ui.zone == ZONE_NAV) {
        if (act == ACT_UP && g_ui.page > 0) page_to(g_ui.page - 1);
        else if (act == ACT_DOWN && g_ui.page < PAGES - 1) page_to(g_ui.page + 1);
        else if (act == ACT_DOWN && !repeats) g_ui.zone = ZONE_BAR, g_ui.bar = BAR_PLAY;
        else if (act == ACT_OK || act == ACT_RIGHT) row_to(row_next(-1, 1));
        else if (act == ACT_BACK) g_ui.zone = ZONE_BAR, g_ui.bar = BAR_CLOSE;
        return DO_NOTHING;
    }
    if (g_ui.zone == ZONE_BAR) {
        if (act == ACT_LEFT && g_ui.bar > BAR_CLOSE) g_ui.bar--;
        else if (act == ACT_LEFT || act == ACT_BACK) g_ui.zone = ZONE_NAV;
        else if (act == ACT_RIGHT && g_ui.bar < BAR_PLAY) g_ui.bar++;
        else if (act == ACT_UP) row_to(row_next(row_count(), -1));
        else if (act == ACT_OK) return press(g_ui.bar);
        return DO_NOTHING;
    }
    o = option_at(g_ui.row);
    if (act == ACT_UP || act == ACT_DOWN) {
        if ((to = row_next(g_ui.row, act == ACT_DOWN ? 1 : -1)) >= 0) row_to(to);
        else if (act == ACT_DOWN && !repeats) g_ui.zone = ZONE_BAR, g_ui.bar = BAR_PLAY;
        else if (act == ACT_UP) g_ui.scroll = 0;
    } else if (act == ACT_BACK) g_ui.zone = ZONE_NAV;
    else if (o >= 0 && act == ACT_OK) choose(o);
    else if (o >= 0) step(o, act == ACT_RIGHT ? 1 : -1, repeats);
    return DO_NOTHING;
}

int ui_char(wchar_t c)   /* a number typed at a slider: shown as it grows, taken with Enter or the next move */
{
    if (g_ui.setup) return setup_char(c);
    int o = g_ui.zone == ZONE_ROWS && g_ui.list < 0 ? option_at(g_ui.row) : -1;
    if (o < 0 || k_option[o].kind != KIND_NUMBER || g_ui.compiling || !((c >= L'0' && c <= L'9') || c == 8)) return 0;
    if (c == 8) g_ui.typed = g_ui.typed >= 10 ? g_ui.typed / 10 : -1;
    else if (g_ui.typed < 10000) g_ui.typed = (g_ui.typed < 0 ? 0 : g_ui.typed * 10) + (c - L'0');
    g_ui.typed_for = o;
    return 1;
}

/* ---- the mouse ---- */
static void slide(int o, float x)
{
    const Option *p = &k_option[o];
    Box v;
    float at;
    ui_value_box(place_of(o), &v);
    at = held((x - v.x - 8) / (v.w - 86 - 16), 0, 1);   /* launcher_draw.cpp's track */
    change(o, p->lo + (int)(at * (float)(p->hi - p->lo) / (float)p->step + 0.5f) * p->step);
}
int ui_mouse(int down, int moved, float x, float y)
{
    Box b, view;
    g_ui.mx = x, g_ui.my = y;
    if (g_ui.setup) return setup_mouse(down, x, y);
    if (down < 0) g_ui.drag = -1;
    if (g_ui.drag >= 0 && moved) slide(g_ui.drag, x);
    if (g_ui.list >= 0) {
        for (int i = 0; i < value_count(g_ui.list); i++) {
            ui_list_item(i, &b);
            if (box_has(&b, x, y) && moved) g_ui.list_at = i;
            if (box_has(&b, x, y) && down > 0) return in_list((g_ui.list_at = i, ACT_OK));
        }
        ui_list_box(&b);
        if (down > 0 && !box_has(&b, x, y)) g_ui.list = -1;
        return DO_NOTHING;
    }
    if (down <= 0) return DO_NOTHING;
    if (g_ui.typed >= 0) change(g_ui.typed_for, g_ui.typed);
    for (int i = 0; i < BARS; i++) {
        ui_bar_box(i, &b);
        if (!box_has(&b, x, y)) continue;
        g_ui.zone = ZONE_BAR, g_ui.bar = i;
        return press(i);
    }
    if (g_ui.compiling) return DO_NOTHING;
    for (int i = 0; i < PAGES; i++) {
        ui_nav_box(i, &b);
        if (box_has(&b, x, y)) page_to(i), g_ui.zone = ZONE_NAV;
    }
    ui_view_box(&view);
    for (int i = 0, n = box_has(&view, x, y) ? row_count() : 0; i < n; i++) {
        int o = option_at(i);
        ui_row_box(i, &b);
        if (!box_has(&b, x, y) || !option_usable(o)) continue;
        typed_drop();
        g_ui.zone = ZONE_ROWS, g_ui.row = i;   /* not scrolled under the pointer */
        ui_value_box(i, &b);
        if (k_option[o].kind == KIND_CHECK) choose(o);
        else if (box_has(&b, x, y) && k_option[o].kind == KIND_NUMBER) g_ui.drag = o, slide(o, x);
        else if (box_has(&b, x, y)) choose(o);
        break;
    }
    return DO_NOTHING;
}
void ui_wheel(float by)
{
    Box b;
    if (g_ui.setup) { setup_wheel(by); return; }
    if (g_ui.list >= 0) ui_list_box(&b), g_ui.list_scroll = held(g_ui.list_scroll - by * k_item * 3, 0, high(0, k_item * (float)value_count(g_ui.list) + 12 - b.h));
    else g_ui.scroll = held(g_ui.scroll - by * k_row_h, 0, ui_scroll_max());
}

/* ---- the check: every page and row reached, changed and left with the few actions a controller has ---- */
int ui_selftest(FILE *o)
{
    int bad = 0, seen = 0;
#define CHECK(what) do { if (!(what)) bad++, fprintf(o, "FAULT: %s (page %d zone %d row %d bar %d)\n", #what, g_ui.page, g_ui.zone, g_ui.row, g_ui.bar); } while (0)
    settings_load(L"");
    for (int pass = 0; pass < 2; pass++) {
        ui_init(pass ? 860.0f : 1080.0f, pass ? 540.0f : 720.0f);
        g_ui.test = 1;
        CHECK(g_ui.zone == ZONE_BAR && g_ui.bar == BAR_PLAY);
        ui_action(ACT_LEFT, 0), ui_action(ACT_LEFT, 0), ui_action(ACT_LEFT, 0);
        CHECK(g_ui.zone == ZONE_NAV);
        value_set(option_named("hdr"), 1), value_set(option_named("stereo"), 3), value_set(option_named("frame-rate"), 3), value_set(option_named("speakers"), 3);   /* every row of use */
        for (int page = 0; page < PAGES; page++) {
            int rows[MAX_ROWS], n = ui_rows(page, rows, MAX_ROWS);
            CHECK(g_ui.page == page && g_ui.zone == ZONE_NAV);
            ui_action(ACT_OK, 0);
            for (int i = 0; i < n; i++) {
                Box r, v;
                int was = value_of(rows[i]), k = k_option[rows[i]].kind;
                ui_row_box(i, &r), ui_view_box(&v);
                CHECK(g_ui.zone == ZONE_ROWS && g_ui.row == i);
                CHECK(r.y >= v.y - 1 && r.y + r.h <= v.y + v.h + 1);   /* in view */
                if (pass == 0 && k != KIND_RESOLUTION && k != KIND_DISPLAY) {
                    ui_action(ACT_RIGHT, 0);
                    if (value_of(rows[i]) == was) ui_action(ACT_LEFT, 0);
                    CHECK(value_of(rows[i]) != was);
                    value_set(rows[i], was);
                }
                if (k == KIND_CHOICE) {   /* its list: opened, the first chosen, opened, left */
                    Box l;
                    ui_action(ACT_OK, 0);
                    CHECK(g_ui.list == rows[i]);
                    ui_list_box(&l);
                    CHECK(l.y >= 0 && l.y + l.h <= g_ui.h && l.x + l.w <= g_ui.w);
                    for (int a = 0; a < 12; a++) ui_action(ACT_UP, a);
                    ui_action(ACT_OK, 0);
                    CHECK(g_ui.list < 0 && value_of(rows[i]) == 0);
                    value_set(rows[i], was);
                    ui_action(ACT_OK, 0), ui_action(ACT_DOWN, 0), ui_action(ACT_BACK, 0);
                    CHECK(g_ui.list < 0 && value_of(rows[i]) == was && g_ui.zone == ZONE_ROWS);
                }
                seen++;
                ui_action(ACT_DOWN, 0);
            }
            CHECK(g_ui.zone == ZONE_BAR && g_ui.bar == BAR_PLAY);
            ui_action(ACT_UP, 0);
            CHECK(g_ui.zone == ZONE_ROWS && g_ui.row == n - 1);
            ui_action(ACT_BACK, 0), ui_action(ACT_DOWN, 0);
        }
    }
    CHECK(seen == 2 * k_options);
    page_to(PAGE_HDR), row_to(1);
    ui_char(L'9'), ui_char(L'0'), ui_char(L'0'), ui_action(ACT_OK, 0);
    CHECK(value_of(option_named("hdr-peak-nits")) == 900);
    ui_char(L'7'), ui_action(ACT_BACK, 0);
    CHECK(value_of(option_named("hdr-peak-nits")) == 900 && g_ui.zone == ZONE_ROWS);
    for (int i = 0; i < 200; i++) ui_action(ACT_RIGHT, i);
    CHECK(value_of(option_named("hdr-peak-nits")) == 10000);
    for (int i = 0; i < 200; i++) ui_action(ACT_LEFT, i);
    CHECK(value_of(option_named("hdr-peak-nits")) == 100);
    CHECK(ui_action(ACT_BACK, 0) == DO_NOTHING && ui_action(ACT_BACK, 0) == DO_NOTHING && ui_action(ACT_OK, 0) == DO_CLOSE);
    g_ui.compiling = 1;
    CHECK(ui_action(ACT_BACK, 0) == DO_STOP && ui_action(ACT_PLAY, 0) == DO_NOTHING);
    g_ui.compiling = 0;
    fprintf(o, "actions: %d rows on %d pages reached, changed and left, at two window sizes\n", seen / 2, PAGES);
    return bad;
}
