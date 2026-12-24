/* Choosing the player's copy, and typing its key, with a controller: the drives and folders as a list, and the sixteen digits as buttons. Windows' own
 * file window (launcher.cpp pick) stays for the mouse and the keyboard; a controller cannot use it. The Linux build has a
 * setup screen of its own with such a list (DecompPipeline xb_setup_screen.cpp).
 *
 * The user, 2026-12-24: "fix setup being only able to be done with a M/K."
 * Nearest existing: launcher_setup.cpp - the page these open over; it knows what was chosen, not how. */
#include "launcher.h"
#include <algorithm>
#include <cwctype>
#include <filesystem>
#include <string>
#include <vector>
#include <cstdlib>
#include <cstring>
#include <cwchar>
namespace fs = std::filesystem;

Browse g_browse;
struct Item { std::wstring name; fs::path path; int kind; };
static std::vector<Item> s_items;

static void place(const std::wstring &name, const fs::path &p)
{
    std::error_code e;
    if (!p.empty() && fs::is_directory(p, e)) s_items.push_back({name, p, ITEM_PLACE});
}
static void places(void)   /* where a list starts: the player's folders and the drives */
{
    wchar_t home[MAX_PATH] = L"";
    size_t n = 0;
    _wgetenv_s(&n, home, MAX_PATH, L"USERPROFILE");
    if (home[0]) place(L"Downloads", fs::path(home) / L"Downloads"), place(L"Documents", fs::path(home) / L"Documents"), place(L"Desktop", fs::path(home) / L"Desktop");
    DWORD drives = GetLogicalDrives();
    for (int i = 0; i < 26; i++) {
        wchar_t d[4] = {static_cast<wchar_t>(L'A' + i), L':', L'\\', 0};
        if (drives >> i & 1 && GetDriveTypeW(d) != DRIVE_NO_ROOT_DIR) place(std::wstring(L"Drive ") + d[0] + L":", d);
    }
}
static std::wstring lower(std::wstring s)
{
    for (wchar_t &c : s) c = static_cast<wchar_t>(std::towlower(c));
    return s;
}
static int wanted(const fs::directory_entry &d)   /* a file this list is for */
{
    std::error_code e;
    std::wstring name = lower(d.path().filename().wstring()), ext = lower(d.path().extension().wstring());
    if (g_browse.what == BROWSE_GAME) return ext == L".iso" || name == L"default.xex";
    return d.file_size(e) <= 65536 && !e && ext != L".exe" && ext != L".dll" && ext != L".lnk";   /* a key's file is small */
}
static void list(const fs::path &dir)   /* the folder's own folders, then its files; "" the places */
{
    std::error_code e;
    s_items.clear();
    g_browse.at = 0, g_browse.scroll = 0, g_browse.bad = 0;
    wcsncpy_s(g_browse.dir, MAX_PATH, dir.wstring().c_str(), _TRUNCATE);
    if (dir.empty()) places();
    else {
        s_items.push_back({L"Up a folder", {}, ITEM_UP});
        fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, e);
        g_browse.bad = e ? 1 : 0;
        for (; !e && it != fs::directory_iterator(); it.increment(e)) {
            std::error_code in;
            std::wstring name = it->path().filename().wstring();
            if (name.empty() || name[0] == L'.' || name[0] == L'$' || it->path().wstring().size() >= MAX_PATH) continue;
            DWORD a = GetFileAttributesW(it->path().c_str());
            if (a != INVALID_FILE_ATTRIBUTES && a & FILE_ATTRIBUTE_HIDDEN) continue;
            if (it->is_directory(in)) s_items.push_back({name, it->path(), ITEM_FOLDER});
            else if (!in && it->is_regular_file(in) && wanted(*it)) s_items.push_back({name, it->path(), ITEM_FILE});
        }
        std::sort(s_items.begin() + 1, s_items.end(), [](const Item &a, const Item &b) { return a.kind != b.kind ? a.kind == ITEM_FILE : lower(a.name) < lower(b.name); });   /* what can be chosen first */
        if (s_items.size() > 1) g_browse.at = 1;
    }
    g_browse.n = static_cast<int>(s_items.size());
}
static void up(void)
{
    fs::path was = g_browse.dir, to = was.parent_path();
    list(to == was ? fs::path() : to);
    for (int i = 0; i < g_browse.n; i++)
        if (s_items[static_cast<size_t>(i)].path == was) g_browse.at = i;
}
void browse_open(int what, const wchar_t *near_file)
{
    std::error_code e;
    fs::path from = near_file && *near_file ? fs::path(near_file).parent_path() : fs::path();
    g_browse.open = 1, g_browse.what = what;
    list(fs::is_directory(from, e) ? from : fs::path());
}
int browse_item(int i, wchar_t *name, size_t cap)
{
    if (i < 0 || i >= g_browse.n) return -1;
    wcsncpy_s(name, cap, s_items[static_cast<size_t>(i)].name.c_str(), _TRUNCATE);
    return s_items[static_cast<size_t>(i)].kind;
}
int browse_action(int act, wchar_t *picked)   /* 1: a file chosen, its path in picked[MAX_PATH] */
{
    int last = g_browse.n - 1;
    if (act == ACT_UP || act == ACT_PREV) g_browse.at--;
    if (act == ACT_DOWN || act == ACT_NEXT) g_browse.at++;
    if (act == ACT_PREV_PAGE || act == ACT_NEXT_PAGE) g_browse.at += act == ACT_NEXT_PAGE ? 8 : -8;
    g_browse.at = g_browse.at > last ? last : g_browse.at;
    g_browse.at = g_browse.at < 0 ? 0 : g_browse.at;
    if (act == ACT_BACK || (act == ACT_LEFT && g_browse.dir[0])) {
        if (g_browse.dir[0]) up();
        else g_browse.open = 0;
    }
    if (act == ACT_OK && g_browse.n) {
        Item one = s_items[static_cast<size_t>(g_browse.at)];
        if (one.kind == ITEM_UP) up();
        else if (one.kind != ITEM_FILE) list(one.path);
        else return wcsncpy_s(picked, MAX_PATH, one.path.wstring().c_str(), _TRUNCATE), g_browse.open = 0, 1;
    }
    return 0;
}

/* ---- the digits ---- */
int keypad_action(int at, int act)   /* 0..15 the digits, KEYPAD_DELETE, KEYPAD_DONE: where to go */
{
    int row = at < 8 ? 0 : at < 16 ? 1 : 2, col = at & 7;
    if (row < 2) {
        if (act == ACT_LEFT) return row * 8 + (col + 7) % 8;
        if (act == ACT_RIGHT) return row * 8 + (col + 1) % 8;
        if (act == ACT_UP) return row ? col : col < 4 ? KEYPAD_DELETE : KEYPAD_DONE;
        if (act == ACT_DOWN) return row ? (col < 4 ? KEYPAD_DELETE : KEYPAD_DONE) : 8 + col;
        return at;
    }
    if (act == ACT_LEFT || act == ACT_RIGHT) return at == KEYPAD_DELETE ? KEYPAD_DONE : KEYPAD_DELETE;
    if (act == ACT_UP) return at == KEYPAD_DELETE ? 10 : 13;
    if (act == ACT_DOWN) return at == KEYPAD_DELETE ? 2 : 5;
    return at;
}

/* The check: a folder made for it, walked through with a controller's few actions */
int browse_selftest(FILE *o)
{
    int bad = 0;
    wchar_t got[MAX_PATH] = L"", name[64];
    std::error_code e;
    fs::path top = fs::temp_directory_path(e) / L"pmga2 browse \x30B2";
#define CHECK(what) do { if (!(what)) bad++, fprintf(o, "FAULT: %s (browse at %d of %d)\n", #what, g_browse.at, g_browse.n); } while (0)
    fs::remove_all(top, e);
    fs::create_directories(top / L"b folder", e), fs::create_directories(top / L"A folder" / L"in", e);
    for (const wchar_t *f : {L"game.ISO", L"notes.txt", L"default.xex", L"A folder/deep.iso"}) {
        FILE *t = nullptr;
        if (!_wfopen_s(&t, (top / f).wstring().c_str(), L"wb") && t) fputs("x", t), fclose(t);
    }
    browse_open(BROWSE_GAME, (top / L"game.ISO").wstring().c_str());
    CHECK(g_browse.open && g_browse.n == 5 && g_browse.at == 1);
    CHECK(browse_item(1, name, 64) == ITEM_FILE && !wcscmp(name, L"default.xex") && browse_item(2, name, 64) == ITEM_FILE && browse_item(3, name, 64) == ITEM_FOLDER && !wcscmp(name, L"A folder"));
    browse_action(ACT_DOWN, got), browse_action(ACT_DOWN, got);
    CHECK(!browse_action(ACT_OK, got) && g_browse.n == 3);
    browse_action(ACT_BACK, got);
    CHECK(g_browse.at == 3 && browse_action(ACT_UP, got) == 0 && browse_action(ACT_OK, got) == 1 && fs::equivalent(got, top / L"game.ISO", e) && !g_browse.open);
    browse_open(BROWSE_KEY, (top / L"game.ISO").wstring().c_str());
    CHECK(g_browse.n == 6);
    for (int i = 0; i < 40 && g_browse.open; i++) browse_action(ACT_BACK, got);
    CHECK(!g_browse.open);
    browse_open(BROWSE_GAME, L"");
    CHECK(g_browse.n > 0 && browse_item(0, name, 64) == ITEM_PLACE);
    g_browse.open = 0;
    for (int from = 0; from <= KEYPAD_DONE; from++) {   /* each digit and button in reach of the others */
        unsigned seen = 1u << from;
        for (int k = 0; k < 12; k++)
            for (int i = 0; i <= KEYPAD_DONE; i++)
                if (seen >> i & 1)
                    for (int a = ACT_UP; a <= ACT_RIGHT; a++) seen |= 1u << keypad_action(i, a);
        CHECK(seen == (1u << (KEYPAD_DONE + 1)) - 1);
    }
    fs::remove_all(top, e);
    fprintf(o, "file list: folders, files, up and out; the digits all in reach\n");
#undef CHECK
    return bad;
}
