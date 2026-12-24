/* The first start: the player's own copy of the Xbox 360 game asked for, and its key when the copy is encrypted. The work itself is pmga2.exe's
 * (--prepare; launcher_game.c runs it); here is what is chosen, where the page's parts stand and what an action does. launcher_draw.cpp draws it.
 *
 * The user, 2026-12-24: "Prompt the user to supply their own copy of the game, either already decrypted files, or their copy of the encrypted .iso. If they
 * supply an encrypted .iso, require them to supply the Xbox 360 retail key."
 * Nearest existing: launcher_ui.cpp - the settings' pages: rows of values, none of them a file or a secret. */
#include "launcher.h"
#include <string.h>
#include <wchar.h>

Setup g_setup;

static int go_usable(void) { return g_setup.copy[0] && g_setup.copy_ok && (!g_setup.needs_key || strlen(g_setup.key) == 32 || g_setup.key_file[0]); }
int setup_usable(int part)
{
    if (g_setup.running) return part == SET_CLOSE || part == SET_GO;   /* SET_GO: stop */
    if (part >= SET_KEY && part <= SET_KEYFILE) return g_setup.needs_key;
    return part == SET_GO ? go_usable() : 1;
}
void setup_box(int part, Box *b)
{
    Box v;
    float x, w;
    ui_view_box(&v);
    x = v.x + 32, w = v.w - 64 < 860 ? v.w - 64 : 860;
    if (part == SET_CLOSE) { ui_bar_box(BAR_SAVE, b); return; }
    if (part == SET_GO) { ui_bar_box(BAR_PLAY, b); return; }
    if (part <= SET_FOLDER) b->w = (w - 16) / 2, b->h = 84, b->y = 134, b->x = x + (part == SET_FOLDER ? b->w + 16 : 0);
    else {
        b->y = 338, b->h = 40;
        b->w = part == SET_KEY ? w - 252 : part == SET_PASTE ? 96.0f : 132.0f;
        b->x = part == SET_KEY ? x : part == SET_PASTE ? x + w - 240 : x + w - 132;
    }
}

void setup_digit_box(int i, Box *b)
{
    Box v;
    float x, w;
    ui_view_box(&v);
    x = v.x + 32, w = v.w - 64 < 560 ? v.w - 64 : 560;
    b->h = 52, b->y = 176 + 60 * (float)(i < 16 ? i / 8 : 2);
    b->w = i < 16 ? (w - 7 * 8) / 8 : (w - 8) / 2;
    b->x = x + (b->w + 8) * (float)(i < 16 ? i % 8 : i - 16);
}
static const float k_line = 44;
static void list_box(Box *b)
{
    ui_view_box(b);
    b->h = b->y + b->h - 132, b->y = 124;
}
void setup_item_box(int i, Box *b)
{
    Box v;
    list_box(&v);
    b->x = v.x + 24, b->w = v.w - 48, b->h = k_line, b->y = v.y + k_line * (float)i - g_browse.scroll;
}
static void list_show(int follow)   /* the scroll held, and the marked line in view */
{
    Box v;
    float most, y = k_line * (float)g_browse.at;
    list_box(&v);
    most = k_line * (float)g_browse.n - v.h;
    if (follow && g_browse.scroll > y - k_line) g_browse.scroll = y - k_line;
    if (follow && g_browse.scroll < y + 2 * k_line - v.h) g_browse.scroll = y + 2 * k_line - v.h;
    if (g_browse.scroll > most) g_browse.scroll = most;
    if (g_browse.scroll < 0) g_browse.scroll = 0;
}
void setup_wheel(float by) { if (g_browse.open) g_browse.scroll -= by * k_line * 2, list_show(0); }

void setup_begin(void)
{
    memset(&g_setup, 0, sizeof g_setup);
    g_ui.setup = 1;
}
void setup_say(const wchar_t *why) { wcsncpy_s(g_setup.bad, 300, why, _TRUNCATE); }
void setup_key_drop(void)
{
    SecureZeroMemory(g_setup.key, sizeof g_setup.key);
    g_setup.key_file[0] = 0;
}
void setup_copy(const wchar_t *path)   /* a disc image or a folder chosen: looked at, and the key asked for when it needs one */
{
    int what;
    wchar_t why[300] = L"";
    setup_key_drop();
    wcsncpy_s(g_setup.copy, MAX_PATH, path, _TRUNCATE);
    g_setup.copy_ok = g_setup.needs_key = 0;
    setup_say(L"");
    what = g_ui.test ? COPY_NEEDS_KEY : prepare_check(path, why, 300);
    if (what == COPY_BAD) { setup_say(why); return; }
    g_setup.copy_ok = 1, g_setup.needs_key = what == COPY_NEEDS_KEY;
    g_setup.at = g_setup.needs_key ? SET_KEY : SET_GO;
}
void setup_key_file(const wchar_t *path)
{
    setup_key_drop();
    wcsncpy_s(g_setup.key_file, MAX_PATH, path, _TRUNCATE);
    setup_say(L"");
    g_setup.at = SET_GO;
}
static int hex(wchar_t c) { return (c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'f') || (c >= L'A' && c <= L'F'); }
int setup_paste(const wchar_t *text)   /* the key somewhere in a text: 32 digits in a run, or all there are, with spaces between or not */
{
    int run = 0, all = 0;
    char one[33] = "", every[33] = "";
    const wchar_t *p = text;
    if (!g_setup.needs_key || g_setup.running) return 0;
    for (;; p++) {
        if (hex(*p)) {
            if (run < 32) one[run] = (char)*p;
            if (all < 32) every[all] = (char)*p;
            run++, all++;
            continue;
        }
        if (run == 32) break;
        run = 0;
        if (*p == L'=' || *p == L':') all = 0;
        if (!*p) break;
    }
    setup_key_drop();
    if (run == 32 || all == 32) memcpy(g_setup.key, run == 32 ? one : every, 32);
    SecureZeroMemory(one, sizeof one), SecureZeroMemory(every, sizeof every);
    g_setup.at = g_setup.key[0] ? SET_GO : SET_KEY;
    setup_say(g_setup.key[0] ? L"" : L"There is no key in the clipboard. It is 32 digits: 0 to 9 and A to F.");
    return g_setup.key[0] != 0;
}
int setup_char(wchar_t c)
{
    size_t n = strlen(g_setup.key);
    if (!g_setup.needs_key || g_setup.running || !(hex(c) || c == 8)) return 0;
    g_setup.key_file[0] = 0, g_setup.at = SET_KEY;
    if (c == 8) { if (n) g_setup.key[n - 1] = 0; }
    else if (n < 32) g_setup.key[n] = (char)c, g_setup.key[n + 1] = 0;
    setup_say(L"");
    return 1;
}

static int in_list(int act)
{
    wchar_t path[MAX_PATH];
    int key = g_browse.what == BROWSE_KEY;
    if (browse_action(act, path)) { if (key) setup_key_file(path); else setup_copy(path); }
    else list_show(1);
    return DO_NOTHING;
}
static int digit(int i)
{
    g_setup.digit = i;
    if (i < 16) setup_char(L"0123456789ABCDEF"[i]);
    if (i == KEYPAD_DELETE) setup_char(8);
    if (i == KEYPAD_DONE || strlen(g_setup.key) == 32) g_setup.keypad = 0, g_setup.at = go_usable() ? SET_GO : SET_KEY;
    return DO_NOTHING;
}
static int press(int part)
{
    static const int does[SET_PARTS] = {DO_PICK_ISO, DO_PICK_FOLDER, DO_NOTHING, DO_PASTE, DO_PICK_KEY, DO_CLOSE, DO_SETUP};
    if (part == SET_GO && g_setup.running) return DO_STOP;
    if (part == SET_KEY && go_usable()) return DO_SETUP;
    if (g_ui.input == BY_PAD && (part == SET_ISO || part == SET_FOLDER || part == SET_KEYFILE)) {   /* Windows' own file window takes no controller */
        browse_open(part == SET_KEYFILE ? BROWSE_KEY : BROWSE_GAME, g_setup.copy);
        return DO_NOTHING;
    }
    if (g_ui.input == BY_PAD && part == SET_KEY) { g_setup.keypad = 1; return DO_NOTHING; }
    if (part == SET_GO && !go_usable()) {
        if (!g_setup.copy_ok) { if (!g_setup.bad[0]) setup_say(L"Choose your copy of the game first."); }
        else setup_say(L"This copy is encrypted: the Xbox 360 retail key is needed too, 32 digits.");
        return DO_NOTHING;
    }
    return does[part];
}
int setup_action(int act, int repeats)
{
    static const int row[SET_PARTS] = {0, 0, 1, 1, 1, 2, 2}, first[3] = {SET_ISO, SET_KEY, SET_GO};
    int at = g_setup.at, r = row[at];
    if (g_browse.open) return repeats && (act == ACT_OK || act == ACT_BACK) ? DO_NOTHING : in_list(act);
    if (g_setup.keypad) {
        if (act == ACT_OK) return repeats ? DO_NOTHING : digit(g_setup.digit);
        if (act == ACT_BACK) g_setup.keypad = repeats ? 1 : 0;
        g_setup.digit = keypad_action(g_setup.digit, act);
        return DO_NOTHING;
    }
    if (act == ACT_PLAY && !repeats) return g_setup.running ? DO_NOTHING : press(SET_GO);
    if (act == ACT_OK) return repeats ? DO_NOTHING : press(at);
    if (act == ACT_BACK && !repeats) {
        if (g_setup.running) return DO_STOP;
        g_setup.at = SET_CLOSE;
    }
    if (g_setup.running) {
        if (act == ACT_LEFT || act == ACT_RIGHT || act == ACT_NEXT || act == ACT_PREV) g_setup.at = at == SET_GO ? SET_CLOSE : SET_GO;
        return DO_NOTHING;
    }
    if (act == ACT_LEFT && at > 0 && row[at - 1] == r) g_setup.at--;
    if (act == ACT_RIGHT && at < SET_PARTS - 1 && row[at + 1] == r) g_setup.at++;
    if (act == ACT_UP || act == ACT_DOWN) {
        int to = r + (act == ACT_UP ? -1 : 1);
        if (to == 1 && !g_setup.needs_key) to += act == ACT_UP ? -1 : 1;
        if (to >= 0 && to <= 2) g_setup.at = first[to];
    }
    if (act == ACT_NEXT || act == ACT_PREV)
        do g_setup.at = (g_setup.at + (act == ACT_NEXT ? 1 : SET_PARTS - 1)) % SET_PARTS;
        while (g_setup.at >= SET_KEY && g_setup.at <= SET_KEYFILE && !g_setup.needs_key);
    return DO_NOTHING;
}
int setup_mouse(int down, float x, float y)
{
    Box b;
    if (down <= 0) return DO_NOTHING;
    if (g_browse.open) {
        list_box(&b);
        for (int i = 0, in = box_has(&b, x, y); in && i < g_browse.n; i++) {
            setup_item_box(i, &b);
            if (box_has(&b, x, y)) return g_browse.at = i, in_list(ACT_OK);
        }
        return DO_NOTHING;
    }
    for (int i = 0; g_setup.keypad && i <= KEYPAD_DONE; i++) {
        setup_digit_box(i, &b);
        if (box_has(&b, x, y)) return digit(i);
    }
    if (g_setup.keypad) return DO_NOTHING;
    for (int i = 0; i < SET_PARTS; i++) {
        setup_box(i, &b);
        if (!box_has(&b, x, y) || (!setup_usable(i) && i != SET_GO)) continue;
        g_setup.at = i;
        return i == SET_KEY ? DO_NOTHING : press(i);
    }
    return DO_NOTHING;
}

/* The check: the page with a controller's few actions, the keyboard and the mouse; nothing is read or made */
int setup_selftest(FILE *o)
{
    int bad = 0;
#define CHECK(what) do { if (!(what)) bad++, fprintf(o, "FAULT: %s (at %d)\n", #what, g_setup.at); } while (0)
    ui_init(860, 560);
    g_ui.test = 1;
    setup_begin();
    CHECK(ui_action(ACT_OK, 0) == DO_PICK_ISO);
    ui_action(ACT_RIGHT, 0);
    CHECK(ui_action(ACT_OK, 0) == DO_PICK_FOLDER);
    ui_action(ACT_DOWN, 0);
    CHECK(g_setup.at == SET_GO && ui_action(ACT_OK, 0) == DO_NOTHING && g_setup.bad[0]);
    CHECK(!ui_char(L'A') && !setup_paste(L"00112233445566778899aabbccddeeff"));
    setup_copy(L"C:\\a copy.iso");
    CHECK(g_setup.at == SET_KEY && g_setup.needs_key && ui_action(ACT_PLAY, 0) == DO_NOTHING);
    for (int i = 0; i < 40; i++) ui_char(L'A');
    CHECK(strlen(g_setup.key) == 32 && !ui_char(L'x') && ui_action(ACT_OK, 0) == DO_SETUP);
    ui_char(8);
    CHECK(strlen(g_setup.key) == 31 && ui_action(ACT_OK, 0) == DO_NOTHING);
    CHECK(setup_paste(L"Retail key: 00 11 22 33 44 55 66 77 88 99 AA BB CC DD EE FF\r\n") && g_setup.key[31] == 'F' && g_setup.at == SET_GO);
    CHECK(setup_paste(L"[keys]\nother=abc\nretail=00112233445566778899aabbccddeeff\n") && !strncmp(g_setup.key, "0011", 4));
    CHECK(!setup_paste(L"hello") && !g_setup.key[0]);
    setup_key_file(L"C:\\key.txt");
    CHECK(ui_action(ACT_PLAY, 0) == DO_SETUP);
    ui_action(ACT_UP, 0);
    CHECK(g_setup.at == SET_KEY);
    ui_action(ACT_RIGHT, 0);
    CHECK(ui_action(ACT_OK, 0) == DO_PASTE);
    ui_action(ACT_RIGHT, 0);
    CHECK(ui_action(ACT_OK, 0) == DO_PICK_KEY);
    for (int i = 0; i < SET_PARTS; i++) {
        Box b, c;
        setup_box(i, &b);
        CHECK(b.x >= 248 && b.x + b.w <= g_ui.w && b.y + b.h <= g_ui.h && b.w > 60);
        for (int k = 0; k < i; k++) {
            setup_box(k, &c);
            CHECK(b.x >= c.x + c.w || c.x >= b.x + b.w || b.y >= c.y + c.h || c.y >= b.y + b.h);
        }
        ui_mouse(1, 0, b.x + 5, b.y + 5);
        CHECK(g_setup.at == i);
    }
    g_ui.input = BY_PAD;   /* the whole of it with a controller: the list of files, and the key digit by digit */
    setup_begin(), g_ui.input = BY_PAD;
    CHECK(ui_action(ACT_OK, 0) == DO_NOTHING && g_browse.open && g_browse.n > 0);
    for (int i = 0; i < 40 && g_browse.open; i++) ui_action(ACT_BACK, 0);
    CHECK(!g_browse.open && g_setup.at == SET_ISO);
    setup_copy(L"C:\\a copy.iso");
    CHECK(ui_action(ACT_OK, 0) == DO_NOTHING && g_setup.keypad);
    for (int i = 0; i < 32; i++) {   /* 0, 1, ... 7, 0: along the first row */
        ui_action(ACT_OK, 0);
        if (g_setup.keypad) ui_action(ACT_RIGHT, 0);
    }
    CHECK(!g_setup.keypad && !strcmp(g_setup.key, "01234567012345670123456701234567") && g_setup.at == SET_GO && ui_action(ACT_OK, 0) == DO_SETUP);
    for (int i = 0; i <= KEYPAD_DONE; i++) {
        Box b, v;
        setup_digit_box(i, &b), ui_view_box(&v);
        CHECK(b.x >= v.x && b.x + b.w <= v.x + v.w && b.y + b.h <= v.y + v.h);
    }
    g_setup.running = 1;
    CHECK(ui_action(ACT_BACK, 0) == DO_STOP && !ui_char(L'1'));
    ui_init(860, 560);
    setup_key_drop();
    fprintf(o, "setup page: each part reached and pressed, a key typed and pasted\n");
#undef CHECK
    return bad;
}
