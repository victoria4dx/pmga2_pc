/* The first start on Linux without RecompLauncher: the player's own copy of the game asked for in a window, and its key when it is encrypted, then
 * xb_setup.c's --prepare run on a thread and its lines shown. Everything is reached with a controller, the keyboard or the mouse: lists, and the sixteen
 * digits as buttons. SDL draws it (its own small letters), as Direct3D starts only with the game.
 *
 * The user, 2026-12-24: "fix setup being only able to be done with a M/K" and "make a build that should work for Linux".
 * Nearest existing: the port's launcher (launcher_setup.cpp, launcher_browse.cpp) - Windows' Direct2D, registry and dialogs throughout. */
#include <windows.h>
extern "C" {
#include "xb_setup.h"
#include "hid_silent.h"
}
#include "xb_game.h"
#if defined(__linux__) && defined(XB_START_ENTRY)
#include <SDL3/SDL.h>
#include <sys/mman.h>
#include <unistd.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <string>
#include <vector>
namespace fs = std::filesystem;

namespace {
enum Act { NONE, UP, DOWN, LEFT, RIGHT, OK, BACK, PAGE_UP, PAGE_DOWN, PASTE };
enum Page { HOME, FILES, KEY, WORK };
enum Row { ROW_COPY, ROW_KEY, ROW_KEYFILE, ROW_GO, ROW_QUIT, ROWS };
struct Item { std::string name; fs::path path; int kind; }; // 0 up, 1 a folder, 2 a file
constexpr float W = 1280, H = 720;
constexpr int LINES = 13;

SDL_Renderer *g_r;
int g_page, g_row, g_at, g_scroll, g_digit, g_for_key, g_result = -1;
bool g_copy_ok, g_needs_key;
std::string g_copy, g_key, g_key_file, g_bad;
fs::path g_dir;
std::vector<Item> g_items;
std::vector<std::pair<SDL_FRect, int>> g_hit; // what the mouse can press, as drawn
std::mutex g_mx;       // the worker's words
std::string g_doing, g_why;
float g_done;
const wchar_t *g_data;

std::string utf8(const wchar_t *w)
{
    char s[4800];
    WideCharToMultiByte(CP_UTF8, 0, w, -1, s, sizeof s, nullptr, nullptr);
    return s;
}
std::wstring wide(const std::string &s)
{
    std::vector<wchar_t> w(s.size() + 1);
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), static_cast<int>(w.size()));
    return w.data();
}

/* ---- xb_setup.c, asked */
void hear(const wchar_t *line)
{
    std::string s = utf8(line);
    std::lock_guard<std::mutex> lk(g_mx);
    if (!s.compare(0, 9, "progress ")) {
        size_t sp = s.find(' ', 9);
        g_done = std::strtof(s.c_str() + 9, nullptr);
        if (sp != std::string::npos) g_doing = s.substr(sp + 1);
    } else if (!s.compare(0, 12, "wrong-input ")) {
        size_t sp = s.find(' ', 12);
        g_why = sp == std::string::npos ? s : s.substr(sp + 1);
    } else g_why = s;
}
int prepare(bool check) // the exit code; the key by a file that is only in memory
{
    std::wstring copy = L"--game=" + wide(g_copy), key;
    int fd = -1;
    if (!g_key_file.empty()) key = L"--key=" + wide(g_key_file);
    else if (g_key.size() == 32 && (fd = memfd_create("key", MFD_CLOEXEC)) >= 0 && write(fd, g_key.data(), 32) == 32) key = L"--key=/proc/self/fd/" + std::to_wstring(fd);
    std::vector<std::wstring> a{L"pmga2", L"--prepare", copy};
    if (!key.empty()) a.push_back(key);
    if (check) a.push_back(L"--check");
    std::vector<wchar_t *> v;
    for (auto &x : a) v.push_back(x.data());
    int code = xs_prepare(static_cast<int>(v.size()), v.data(), g_data);
    if (fd >= 0) close(fd);
    return code;
}
int SDLCALL work(void *) { return prepare(false); }

void copy_chosen(const std::string &path)
{
    g_copy = path, g_key.clear(), g_key_file.clear(), g_bad.clear(), g_why.clear();
    g_copy_ok = prepare(true) == 0;
    g_needs_key = g_copy_ok && g_why == "copy needs-key";
    if (!g_copy_ok) g_bad = g_why;
    g_why.clear();
    g_row = !g_copy_ok ? ROW_COPY : g_needs_key ? ROW_KEY : ROW_GO;
}
bool ready() { return g_copy_ok && (!g_needs_key || g_key.size() == 32 || !g_key_file.empty()); }

/* ---- the files */
std::string lower(std::string s) { for (char &c : s) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32); return s; }
void place(const std::string &name, const fs::path &p)
{
    std::error_code e;
    if (fs::is_directory(p, e)) g_items.push_back({name, p, 1});
}
void list(const fs::path &dir) // "" is where a list starts: the player's folders and the drives
{
    std::error_code e;
    g_items.clear(), g_at = g_scroll = 0, g_dir = dir;
    if (dir.empty()) {
        if (const char *home = getenv("HOME")) place("Home", home), place("Downloads", fs::path(home) / "Downloads");
        for (const char *root : {"/run/media", "/media", "/mnt"})
            for (fs::directory_iterator it(root, fs::directory_options::skip_permission_denied, e), end; !e && it != end; it.increment(e)) {
                std::error_code in; // /run/media/USER/CARD
                bool any = false;
                if (std::strcmp(root, "/mnt"))
                    for (fs::directory_iterator k(it->path(), fs::directory_options::skip_permission_denied, in); !in && k != end; k.increment(in))
                        if (it->path().filename() == fs::path(getenv("USER") ? getenv("USER") : "deck")) place("Drive: " + k->path().filename().string(), k->path()), any = true;
                if (!any) place("Drive: " + it->path().filename().string(), it->path());
            }
        place("The whole system", "/");
        return;
    }
    g_items.push_back({"Up a folder", {}, 0});
    for (fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, e), end; !e && it != end; it.increment(e)) {
        std::error_code in;
        std::string name = it->path().filename().string(), low = lower(name);
        if (name.empty() || name[0] == '.') continue;
        if (it->is_directory(in)) g_items.push_back({name, it->path(), 1});
        else if (in || !it->is_regular_file(in)) continue;
        else if (g_for_key ? it->file_size(in) <= 65536 && !in : low == "default.xex" || (low.size() > 4 && !low.compare(low.size() - 4, 4, ".iso"))) g_items.push_back({name, it->path(), 2});
    }
    std::sort(g_items.begin() + 1, g_items.end(), [](const Item &a, const Item &b) { return a.kind != b.kind ? a.kind > b.kind : lower(a.name) < lower(b.name); }); // what can be chosen first
    g_at = g_items.size() > 1;
}
void list_up()
{
    fs::path was = g_dir;
    list(was == was.root_path() ? fs::path() : was.parent_path());
    for (size_t i = 0; i < g_items.size(); i++)
        if (g_items[i].path == was) g_at = static_cast<int>(i);
}
void files_open(int for_key)
{
    std::error_code e;
    fs::path from = g_copy.empty() ? fs::path() : fs::path(g_copy).parent_path();
    g_for_key = for_key, g_page = FILES;
    list(!from.empty() && fs::is_directory(from, e) ? from : fs::path());
}
void files_do(Act a)
{
    int n = static_cast<int>(g_items.size());
    if (a == UP) g_at--;
    if (a == DOWN) g_at++;
    if (a == PAGE_UP) g_at -= LINES - 1;
    if (a == PAGE_DOWN) g_at += LINES - 1;
    g_at = std::max(0, std::min(g_at, n - 1));
    if (a == BACK || a == LEFT) {
        if (!g_dir.empty()) list_up();
        else if (a == BACK) g_page = HOME;
    }
    if (a == OK && n) {
        Item it = g_items[static_cast<size_t>(g_at)];
        if (it.kind == 0) list_up();
        else if (it.kind == 1) list(it.path);
        else {
            g_page = HOME;
            if (g_for_key) g_key.clear(), g_key_file = it.path.string(), g_bad.clear(), g_row = ROW_GO;
            else copy_chosen(it.path.string());
        }
    }
    g_scroll = std::max(std::min(g_scroll, g_at), g_at - LINES + 1);
}

/* ---- the key, digit by digit */
bool is_hex(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
void key_char(char c)
{
    g_key_file.clear(), g_bad.clear();
    if (c == '\b') { if (!g_key.empty()) g_key.pop_back(); }
    else if (is_hex(c) && g_key.size() < 32) g_key += c;
}
void key_paste()
{
    char *t = SDL_GetClipboardText();
    std::string all;
    for (const char *p = t; p && *p; p++) {
        if (is_hex(*p)) all += *p;
        else if (*p == '=' || *p == ':') all.clear();
    }
    SDL_free(t);
    if (all.size() == 32) g_key = all, g_key_file.clear(), g_bad.clear();
    else g_bad = "There is no key in the clipboard. It is 32 digits: 0 to 9 and A to F.";
}
void key_do(Act a) // 0..15 the digits, 16 delete, 17 done
{
    int row = g_digit < 8 ? 0 : g_digit < 16 ? 1 : 2, col = row < 2 ? g_digit % 8 : g_digit == 16 ? 0 : 4;
    if (a == LEFT || a == RIGHT) g_digit = row == 2 ? 33 - g_digit : row * 8 + (col + (a == LEFT ? 7 : 1)) % 8;
    if (a == UP || a == DOWN) row = (row + (a == UP ? 2 : 1)) % 3, g_digit = row == 2 ? (col < 4 ? 16 : 17) : row * 8 + col;
    if (a == PASTE) key_paste();
    if (a == OK && g_digit < 16) key_char("0123456789ABCDEF"[g_digit]);
    if (a == OK && g_digit == 16) key_char('\b');
    if ((a == OK && g_digit == 17) || a == BACK || (a != NONE && g_key.size() == 32)) g_page = HOME, g_row = ready() ? ROW_GO : ROW_KEY;
}

bool usable(int row) { return row == ROW_KEY || row == ROW_KEYFILE ? g_needs_key : true; }
void home_do(Act a)
{
    if (a == UP || a == DOWN)
        do g_row = (g_row + (a == UP ? ROWS - 1 : 1)) % ROWS; while (!usable(g_row));
    if (a == BACK) g_row = ROW_QUIT;
    if (a == PASTE && g_needs_key) key_paste();
    if (a != OK) return;
    if (g_row == ROW_COPY) files_open(0);
    if (g_row == ROW_KEY) g_page = KEY, g_digit = 0;
    if (g_row == ROW_KEYFILE) files_open(1);
    if (g_row == ROW_QUIT) g_result = 0;
    if (g_row == ROW_GO) {
        if (ready()) g_bad.clear(), g_page = WORK;
        else g_bad = g_copy_ok ? "This copy is encrypted: the Xbox 360 retail key is needed too, 32 digits." : g_bad.empty() ? "Choose your copy of the game first." : g_bad;
    }
}

/* ---- drawing */
void ink(Uint32 c) { SDL_SetRenderDrawColor(g_r, static_cast<Uint8>(c >> 16), static_cast<Uint8>(c >> 8), static_cast<Uint8>(c), 255); }
void text(float x, float y, float k, Uint32 c, const std::string &s)
{
    SDL_SetRenderScale(g_r, k, k), ink(c);
    SDL_RenderDebugText(g_r, x / k, y / k, s.c_str());
    SDL_SetRenderScale(g_r, 1, 1);
}
std::string fit(const std::string &s, size_t n) { return s.size() <= n ? s : "..." + s.substr(s.size() - n + 3); }
void wrapped(float x, float y, Uint32 c, std::string s, size_t n)
{
    for (; !s.empty(); y += 24) {
        size_t cut = s.size() <= n ? s.size() : s.rfind(' ', n);
        if (cut == std::string::npos || !cut) cut = n;
        text(x, y, 2, c, s.substr(0, cut));
        s.erase(0, cut + 1);
    }
}
void button(SDL_FRect b, const std::string &s, bool on, bool dim, int hit)
{
    ink(on ? 0x2f6fed : 0x22252c), SDL_RenderFillRect(g_r, &b);
    text(b.x + 18, b.y + (b.h - 16) / 2, 2, on ? 0xffffff : dim ? 0x7a808c : 0xe6e8ec, s);
    g_hit.push_back({b, hit});
}
void draw()
{
    ink(0x14161a), SDL_RenderClear(g_r);
    g_hit.clear();
    text(48, 36, 3, 0xffffff, utf8(XB_START_NAME));
    if (g_page == HOME) {
        const std::string name[ROWS] = {g_copy.empty() ? "Choose your copy of the game" : "Your copy: " + fit(g_copy, 58), "Type the Xbox 360 retail key" + (g_key.empty() ? "" : ": " + std::to_string(g_key.size()) + " of 32 digits"),
                                        g_key_file.empty() ? "Or choose a file that holds the key" : "The key's file: " + fit(g_key_file, 52), "Set up and play", "Quit"};
        wrapped(48, 88, 0xb4b9c4, "The first start needs your own copy of the Xbox 360 game: its disc image (.iso), or the default.xex in a folder with all of its files. It is only read; about 4.4 GB is made from it.", 72);
        for (int i = 0, y = 190; i < ROWS; i++)
            if (usable(i)) button({48, static_cast<float>(y), W - 96, 52}, name[i], g_row == i, i == ROW_GO && !ready(), i), y += 62;
        wrapped(48, 530, 0xff8c7a, g_bad, 72);
    } else if (g_page == FILES) {
        text(48, 88, 2, 0xb4b9c4, g_dir.empty() ? "Where is it?" : fit(g_dir.string(), 72));
        for (int i = g_scroll; i < static_cast<int>(g_items.size()) && i < g_scroll + LINES; i++) {
            const Item &it = g_items[static_cast<size_t>(i)];
            button({48, 124 + 40.0f * static_cast<float>(i - g_scroll), W - 96, 38}, (it.kind == 1 ? "[ ] " : it.kind == 0 ? "<-  " : "    ") + it.name.substr(0, 66), g_at == i, false, i);
        }
        if (g_items.size() < 2 && !g_dir.empty()) text(48, 200, 2, 0x7a808c, g_for_key ? "No small file here." : "No .iso or default.xex here.");
    } else if (g_page == KEY) {
        std::string shown = g_key + std::string(32 - g_key.size(), '-');
        wrapped(48, 88, 0xb4b9c4, "The Xbox 360 retail key, 32 digits: 0 to 9 and A to F. It is used once and kept nowhere.", 72);
        text(48, 160, 4, 0xffffff, shown);
        for (int i = 0; i < 16; i++) button({48 + 148.0f * static_cast<float>(i % 8), 230 + 80.0f * static_cast<float>(i / 8), 138, 70}, std::string("     ").substr(0, 3) + "0123456789ABCDEF"[i], g_digit == i, false, i);
        button({48, 390, 582, 60}, "Delete", g_digit == 16, false, 16), button({640, 390, 582, 60}, "Done", g_digit == 17, false, 17);
        wrapped(48, 480, 0xff8c7a, g_bad, 72);
    } else {
        std::lock_guard<std::mutex> lk(g_mx);
        SDL_FRect all{48, 330, W - 96, 28}, part{48, 330, (W - 96) * g_done, 28};
        text(48, 280, 2, 0xe6e8ec, g_doing.empty() ? "Starting" : g_doing);
        ink(0x22252c), SDL_RenderFillRect(g_r, &all), ink(0x2f6fed), SDL_RenderFillRect(g_r, &part);
        text(48, 380, 2, 0xb4b9c4, std::to_string(static_cast<int>(g_done * 100)) + " %   The game starts by itself afterwards.");
    }
    text(48, H - 40, 2, 0x7a808c, g_page == WORK ? "Close the window to stop." : g_page == KEY ? "Move, choose, back; or type it, or Ctrl+V" : "A / Enter: choose     B / Esc: back     LB, RB: a page");
    SDL_RenderPresent(g_r);
}

/* ---- input */
Act from_key(const SDL_KeyboardEvent &k)
{
    if (k.key == SDLK_V && (k.mod & SDL_KMOD_CTRL)) return PASTE;
    switch (k.key) {
    case SDLK_UP: return UP;
    case SDLK_DOWN: return DOWN;
    case SDLK_LEFT: return LEFT;
    case SDLK_RIGHT: return RIGHT;
    case SDLK_RETURN: case SDLK_KP_ENTER: case SDLK_SPACE: return OK;
    case SDLK_ESCAPE: return BACK;
    case SDLK_PAGEUP: return PAGE_UP;
    case SDLK_PAGEDOWN: return PAGE_DOWN;
    default: return NONE;
    }
}
Act from_button(int b)
{
    static const struct { int b; Act a; } k[] = {{SDL_GAMEPAD_BUTTON_DPAD_UP, UP}, {SDL_GAMEPAD_BUTTON_DPAD_DOWN, DOWN}, {SDL_GAMEPAD_BUTTON_DPAD_LEFT, LEFT}, {SDL_GAMEPAD_BUTTON_DPAD_RIGHT, RIGHT},
        {SDL_GAMEPAD_BUTTON_SOUTH, OK}, {SDL_GAMEPAD_BUTTON_START, OK}, {SDL_GAMEPAD_BUTTON_EAST, BACK}, {SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, PAGE_UP}, {SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, PAGE_DOWN}};
    for (auto &x : k) if (x.b == b) return x.a;
    return NONE;
}
void act(Act a)
{
    if (g_page == HOME) home_do(a);
    else if (g_page == FILES) files_do(a);
    else if (g_page == KEY) key_do(a);
}
Act held() // a direction kept down on a controller: the pad or the stick
{
    int n = 0;
    Act a = NONE;
    SDL_JoystickID *all = SDL_GetGamepads(&n);
    for (int i = 0; i < n && !a; i++) {
        SDL_Gamepad *g = SDL_GetGamepadFromID(all[i]);
        if (!g && !(g = SDL_OpenGamepad(all[i]))) continue;
        for (int b : {SDL_GAMEPAD_BUTTON_DPAD_UP, SDL_GAMEPAD_BUTTON_DPAD_DOWN, SDL_GAMEPAD_BUTTON_DPAD_LEFT, SDL_GAMEPAD_BUTTON_DPAD_RIGHT})
            if (SDL_GetGamepadButton(g, static_cast<SDL_GamepadButton>(b))) a = from_button(b);
        int x = SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_LEFTX), y = SDL_GetGamepadAxis(g, SDL_GAMEPAD_AXIS_LEFTY);
        if (!a && std::max(std::abs(x), std::abs(y)) > 18000) a = std::abs(x) > std::abs(y) ? (x < 0 ? LEFT : RIGHT) : y < 0 ? UP : DOWN;
    }
    SDL_free(all);
    return a;
}
} // namespace

int xs_setup_screen(const wchar_t *data)
{
    SDL_Window *w = nullptr;
    SDL_Thread *worker = nullptr;
    Act was = NONE;
    Uint64 next = 0;
    g_data = data;
    int answer;
    while ((answer = hid_silent_check()) < 0) SDL_Delay(2);
    if (!answer) SDL_SetHint(SDL_HINT_JOYSTICK_DIRECTINPUT, "0"); // it would wait for a device that does not answer
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD) || !SDL_CreateWindowAndRenderer("Set up", 1280, 720, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY, &w, &g_r)) {
        std::fprintf(stderr, "No window for the setup: %s\n", SDL_GetError());
        return SDL_Quit(), 0;
    }
    SDL_SetRenderLogicalPresentation(g_r, 1280, 720, SDL_LOGICAL_PRESENTATION_LETTERBOX);
    SDL_SetRenderVSync(g_r, 1);
    SDL_StartTextInput(w);
    xs_hear = hear;
    while (g_result < 0) {
        SDL_Event e;
        for (bool any = SDL_WaitEventTimeout(&e, 16); any; any = SDL_PollEvent(&e)) {
            SDL_ConvertEventToRenderCoordinates(g_r, &e);
            if (e.type == SDL_EVENT_QUIT || e.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) g_result = 0;
            if (e.type == SDL_EVENT_KEY_DOWN && g_page == KEY && e.key.key == SDLK_BACKSPACE) key_char('\b');
            else if (e.type == SDL_EVENT_KEY_DOWN && !(e.key.repeat && (e.key.key == SDLK_RETURN || e.key.key == SDLK_ESCAPE))) act(from_key(e.key));
            if (e.type == SDL_EVENT_TEXT_INPUT && g_page == KEY) for (const char *p = e.text.text; *p; p++) if (is_hex(*p)) key_char(*p);
            if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && e.gbutton.button > SDL_GAMEPAD_BUTTON_EAST && (e.gbutton.button < SDL_GAMEPAD_BUTTON_DPAD_UP)) act(from_button(e.gbutton.button));
            else if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && e.gbutton.button <= SDL_GAMEPAD_BUTTON_EAST) act(from_button(e.gbutton.button));
            if (e.type == SDL_EVENT_MOUSE_WHEEL && g_page == FILES) files_do(e.wheel.y > 0 ? UP : DOWN);
            if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN)
                for (auto &[b, id] : std::vector<std::pair<SDL_FRect, int>>(g_hit))
                    if (e.button.x >= b.x && e.button.x < b.x + b.w && e.button.y >= b.y && e.button.y < b.y + b.h) (g_page == HOME ? g_row : g_page == FILES ? g_at : g_digit) = id, act(OK);
        }
        Act now = held(); // at once, then again after 0.4 s, 12 a second
        if (now && (now != was || SDL_GetTicks() >= next)) act(now), next = SDL_GetTicks() + (now != was ? 400 : 80);
        was = now;
        if (g_page == WORK && !worker) g_done = 0, g_why.clear(), worker = SDL_CreateThread(work, "setup", nullptr);
        if (worker && SDL_GetThreadState(worker) == SDL_THREAD_COMPLETE) {
            int code = 1;
            SDL_WaitThread(worker, &code), worker = nullptr;
            if (!code) g_result = 1;
            else g_page = HOME, g_bad = g_why.empty() ? "The setup did not finish." : g_why, g_row = ROW_COPY;
        }
        draw();
    }
    SecureZeroMemory(g_key.data(), g_key.size());
    if (worker) std::fflush(stdout), _exit(4); // stopped part way: the next start removes what it had made
    xs_hear = nullptr;
    SDL_DestroyRenderer(g_r), SDL_DestroyWindow(w), SDL_Quit();
    return g_result;
}
#endif
