/* PAC-MAN and the Ghostly Adventures 2: the launcher. A window where the settings are chosen before play; Play saves them, makes the shaders first if that
 * is on, and starts pmga2.exe, which also starts by itself with the settings saved here. In a release that has not been set up yet it first asks for the
 * player's own copy of the Xbox 360 game (launcher_setup.cpp). The parts are listed in launcher.h.
 *
 * The user, 2026-12-06: "Create a launcher for the game where graphics settings can be configured prior to play"; 2026-12-24: "overhaul the game's
 * launcher to have a more modernized interface; and a dark mode if dark mode is enabled in Windows. Allow the launcher to be controlled with a
 * controller."
 *
 * Built by build_launcher.py (MSVC, only Windows' own libraries) into pmga2_Launcher.exe at the project's top. Without a window, for checks:
 *   pmga2_Launcher.exe --selftest OUT.txt          the settings file, the actions and virtual controllers; writes what it found
 *   pmga2_Launcher.exe --snapshot OUT.png [--theme light|dark|contrast] [--size WxH] [--scale N] [--settings FILE] [--input mouse|keys|pad]
 *                    [--mouse X,Y] [--preparing N/M] [--setup ask|key|bad|running] [--browse FILE] [--do "DOWN RIGHT OK ..."]
 *                                                the window drawn into a picture, after those actions; it starts and saves nothing
 *   pmga2_Launcher.exe --window-check OUT.txt      the window made but never shown, and sent keys, the mouse and new sizes
 *   pmga2_Launcher.exe --precompile-check OUT.txt  runs the shader pass as Play does and writes each count it read
 *   pmga2_Launcher.exe --options OUT.json         the table of settings, for the settings in recomplauncher.json (scripts/build_release.py)
 *   pmga2_Launcher.exe --setup-check OUT.txt COPY [KEYFILE]  sets the game up as the setup page does and writes what it read
 * A check reads no keyboard, mouse or real controller.
 *
 * Nearest existing: pmga2.exe itself (starts the game, no settings) and the game's own PC Settings (the same settings, once it runs). */
#include "launcher.h"
#include "hid_silent.h"
#include <dwmapi.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <windowsx.h>
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "dwmapi.lib")

enum { WM_COMPILE_SEEN = WM_APP + 1, WM_COMPILE_DONE, WM_SETUP_SEEN, WM_SETUP_DONE };
enum { TIMER_PAD = 1 };
static HWND s_wnd;
static int s_stopped;   /* the shader pass was stopped by the player */
static const float k_w = 1080, k_h = 720, k_min_w = 860, k_min_h = 560;

static float dip(int v) { return static_cast<float>(v) * 96.0f / static_cast<float>(GetDpiForWindow(s_wnd)); }

static void colours(void)   /* the window's and its title bar's */
{
    BOOL dark;
    COLORREF bar, ink;
    int theme = theme_of_windows();
    theme_set(theme);
    dark = theme == THEME_DARK, bar = theme == THEME_CONTRAST ? 0xffffffffu : theme_caption(0), ink = theme == THEME_CONTRAST ? 0xffffffffu : theme_caption(1);
    DwmSetWindowAttribute(s_wnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof dark);
    DwmSetWindowAttribute(s_wnd, 35 /* DWMWA_CAPTION_COLOR */, &bar, sizeof bar);   /* Windows 11; older ones refuse it */
    DwmSetWindowAttribute(s_wnd, 36 /* DWMWA_TEXT_COLOR */, &ink, sizeof ink);
}

static int s_pads_open;
static void controllers(void)   /* opened by the timer, once every USB device has answered or a second has passed: the window does not wait */
{
    s_pads_open = 0;
    hid_silent_check();
    SetTimer(s_wnd, TIMER_PAD, 10, nullptr);
}

/* ---- Play ---- */
static void compile_seen(long done, long total, void *) { PostMessageW(s_wnd, WM_COMPILE_SEEN, static_cast<WPARAM>(done), static_cast<LPARAM>(total)); }
static DWORD WINAPI compile_thread(LPVOID)
{
    PostMessageW(s_wnd, WM_COMPILE_DONE, static_cast<WPARAM>(compile_run(compile_seen, nullptr)), 0);
    return 0;
}
static void start(void)
{
    wchar_t why[160];
    if (g_ui.test) { ui_note(L"started", 0); return; }
    KillTimer(s_wnd, TIMER_PAD);
    pad_close();   /* the controller is the game's from here on */
    if (game_start(why, 160)) DestroyWindow(s_wnd);
    else ui_note(why, 1), controllers();
}
static void play(void)
{
    HANDLE th;
    if (g_ui.test || !value_of(option_named("precompile-shaders"))) {
        start();
        return;
    }
    s_stopped = 0;
    g_ui.compiling = 1, g_ui.done = g_ui.total = 0, g_ui.zone = ZONE_BAR, g_ui.bar = BAR_PLAY, g_ui.list = -1;
    ui_note(L"", 0);
    if ((th = CreateThread(nullptr, 0, compile_thread, nullptr, 0, nullptr)) != nullptr) CloseHandle(th);
    else g_ui.compiling = 0, start();
}
static void compile_done(void)
{
    g_ui.compiling = 0;
    if (s_stopped) ui_note(L"Stopped. What was made is kept for the next time.", 0);
    else start();   /* also when the pass failed (data\logs\shaders.log): the game makes its shaders itself */
}

/* ---- the first setup ---- */
static struct { wchar_t copy[MAX_PATH], key_file[MAX_PATH], why[300]; char key[33]; int key_wrong; } s_job;   /* the setup's thread's own */
static void setup_seen(float done, const wchar_t *text, void *)
{
    PostMessageW(s_wnd, WM_SETUP_SEEN, static_cast<WPARAM>(done * 10000), reinterpret_cast<LPARAM>(_wcsdup(text)));
}
static DWORD WINAPI setup_thread(LPVOID)
{
    int code = prepare_run(s_job.copy, s_job.key[0] ? s_job.key : nullptr, s_job.key_file, setup_seen, nullptr, &s_job.key_wrong, s_job.why, 300);
    SecureZeroMemory(s_job.key, sizeof s_job.key);
    if (code) prepare_clean();
    PostMessageW(s_wnd, WM_SETUP_DONE, static_cast<WPARAM>(code), 0);
    return 0;
}
static void setup_start(void)
{
    HANDLE th;
    if (g_ui.test) return;
    wcscpy_s(s_job.copy, g_setup.copy), wcscpy_s(s_job.key_file, g_setup.key_file), memcpy(s_job.key, g_setup.key, sizeof s_job.key);
    s_stopped = 0;
    g_setup.running = 1, g_setup.done = 0, g_setup.at = SET_GO, g_setup.text[0] = 0;
    setup_say(L"");
    if ((th = CreateThread(nullptr, 0, setup_thread, nullptr, 0, nullptr)) != nullptr) CloseHandle(th);
    else g_setup.running = 0, setup_say(L"The setup could not be started.");
}
static void setup_done(int code)
{
    g_setup.running = 0;
    if (!code) {
        setup_key_drop();
        ui_init(g_ui.w, g_ui.h);   /* the settings, with Play focused */
        ui_note(L"The game is set up. Press Play.", 0);
    } else if (s_stopped) setup_say(L"Stopped. Nothing was kept.");
    else {
        setup_say(s_job.why);
        if (s_job.key_wrong) setup_key_drop(), g_setup.needs_key = 1, g_setup.at = SET_KEY;
    }
}
static void pick(int what)   /* Windows' own dialog for a file or a folder */
{
    static const COMDLG_FILTERSPEC iso[] = {{L"Xbox 360 disc image, or default.xex", L"*.iso;default.xex"}, {L"All files", L"*.*"}}, key[] = {{L"All files", L"*.*"}};
    IFileOpenDialog *d = nullptr;
    IShellItem *it = nullptr;
    PWSTR path = nullptr;
    FILEOPENDIALOGOPTIONS o = 0;
    if (g_ui.test || FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&d)))) return;
    d->GetOptions(&o);
    d->SetOptions(o | FOS_FORCEFILESYSTEM | FOS_DONTADDTORECENT | (what == DO_PICK_FOLDER ? FOS_PICKFOLDERS : FOS_FILEMUSTEXIST));
    d->SetTitle(what == DO_PICK_ISO ? L"Your copy of the game's disc (.iso)" : what == DO_PICK_FOLDER ? L"The folder with the game's default.xex" : L"A file with the Xbox 360 retail key");
    if (what == DO_PICK_ISO) d->SetFileTypes(2, iso);
    if (what == DO_PICK_KEY) d->SetFileTypes(1, key);
    if (SUCCEEDED(d->Show(s_wnd)) && SUCCEEDED(d->GetResult(&it)) && SUCCEEDED(it->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
        if (wcslen(path) >= MAX_PATH) setup_say(L"That path is too long. Move the copy to a shorter one.");
        else if (what == DO_PICK_KEY) setup_key_file(path);
        else setup_copy(path);
    }
    if (path) CoTaskMemFree(path);
    if (it) it->Release();
    d->Release();
    InvalidateRect(s_wnd, nullptr, FALSE);
}
static void paste(void)
{
    HANDLE h;
    const wchar_t *t;
    if (g_ui.test || !OpenClipboard(s_wnd)) return;
    if ((h = GetClipboardData(CF_UNICODETEXT)) != nullptr && (t = static_cast<const wchar_t *>(GlobalLock(h))) != nullptr) setup_paste(t), GlobalUnlock(h);
    CloseClipboard();
}

/* ---- the window ---- */
static void do_it(int todo)
{
    if (todo == DO_CLOSE) DestroyWindow(s_wnd);
    else if (todo == DO_PLAY) play();
    else if (todo == DO_STOP) s_stopped = 1, run_stop();
    else if (todo == DO_PICK_ISO || todo == DO_PICK_FOLDER || todo == DO_PICK_KEY) pick(todo);
    else if (todo == DO_PASTE) paste();
    else if (todo == DO_SETUP) setup_start();
}
static void act(int action, int repeats, int input)
{
    int todo;
    g_ui.input = input;
    todo = ui_action(action, repeats);
    InvalidateRect(s_wnd, nullptr, FALSE);
    do_it(todo);
}
static void mouse(int down, int moved, LPARAM lp)
{
    float x = dip(GET_X_LPARAM(lp)), y = dip(GET_Y_LPARAM(lp));
    int todo;
    static float was_x = -1, was_y = -1;
    int still = was_x < 0 || (x == was_x && y == was_y);
    was_x = x, was_y = y;
    if (!down && still) return;   /* Windows says it moved when a window comes up under it: the focus and the hints stay a pad's */
    g_ui.input = BY_MOUSE;
    todo = ui_mouse(down, moved, x, y);
    InvalidateRect(s_wnd, nullptr, FALSE);
    do_it(todo);
}

static int key(WPARAM k)   /* a key's action */
{
    int ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0;
    switch (k) {
    case VK_UP: return ACT_UP;
    case VK_DOWN: return ACT_DOWN;
    case VK_LEFT: return ACT_LEFT;
    case VK_RIGHT: return ACT_RIGHT;
    case VK_RETURN: case VK_SPACE: return ACT_OK;
    case VK_ESCAPE: return ACT_BACK;
    case VK_PRIOR: return ACT_PREV_PAGE;
    case VK_NEXT: return ACT_NEXT_PAGE;
    case VK_TAB: return ctrl ? (shift ? ACT_PREV_PAGE : ACT_NEXT_PAGE) : shift ? ACT_PREV : ACT_NEXT;
    case 'P': return ctrl ? ACT_PLAY : ACT_NONE;
    case 'S': return ctrl && !g_ui.setup ? ACT_SAVE : ACT_NONE;
    }
    return ACT_NONE;
}

static LRESULT CALLBACK wnd_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_COMPILE_SEEN:
        g_ui.done = static_cast<long>(wp), g_ui.total = static_cast<long>(lp);
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    case WM_COMPILE_DONE:
        compile_done();
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    case WM_SETUP_SEEN: {
        wchar_t *text = reinterpret_cast<wchar_t *>(lp);
        g_setup.done = static_cast<float>(wp) / 10000;
        if (text) wcsncpy_s(g_setup.text, 160, text, _TRUNCATE);
        free(text);
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    }
    case WM_SETUP_DONE:
        setup_done(static_cast<int>(wp));
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    case WM_DROPFILES: {   /* the copy dropped on the window */
        wchar_t p[MAX_PATH];
        HDROP d = reinterpret_cast<HDROP>(wp);
        if (g_ui.setup && !g_setup.running && DragQueryFileW(d, 0, nullptr, 0) < MAX_PATH && DragQueryFileW(d, 0, p, MAX_PATH)) setup_copy(p);
        DragFinish(d);
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    }
    case WM_TIMER: {
        static char was[128];
        if (!s_pads_open) {
            if (hid_silent_check() < 0) return 0;
            s_pads_open = 1;
            if (!pad_open(0)) {
                KillTimer(h, TIMER_PAD);
                return 0;
            }
        }
        int repeats, a = pad_poll(GetForegroundWindow() == h, &repeats);   /* only while this window is in front */
        if (a) act(a, repeats, BY_PAD);
        else if (strncmp(was, pad_name(), sizeof was - 1)) InvalidateRect(h, nullptr, FALSE);   /* one plugged in, or out */
        strncpy_s(was, sizeof was, pad_name(), _TRUNCATE);
        return 0;
    }
    case WM_KEYDOWN: {
        if (g_ui.setup && wp == 'V' && GetKeyState(VK_CONTROL) < 0) {
            paste();
            InvalidateRect(h, nullptr, FALSE);
            return 0;
        }
        int a = key(wp);
        if (a) act(a, (lp >> 30 & 1) ? LOWORD(lp) + 1 : 0, BY_KEYS);
        return 0;
    }
    case WM_SYSCHAR:   /* Alt+P and Alt+S, as the old window had */
        if (wp == L'p' || wp == L's') {
            act(wp == L'p' ? ACT_PLAY : ACT_SAVE, 0, BY_KEYS);
            return 0;
        }
        break;
    case WM_CHAR:
        if (ui_char(static_cast<wchar_t>(wp))) g_ui.input = BY_KEYS, InvalidateRect(h, nullptr, FALSE);
        return 0;
    case WM_MOUSEMOVE: {
        TRACKMOUSEEVENT t = {sizeof t, TME_LEAVE, h, 0};
        TrackMouseEvent(&t);
        mouse(0, 1, lp);
        return 0;
    }
    case WM_LBUTTONDOWN:
        SetCapture(h);
        mouse(1, 0, lp);
        return 0;
    case WM_LBUTTONUP:
        if (GetCapture() == h) ReleaseCapture();
        mouse(-1, 0, lp);
        return 0;
    case WM_CAPTURECHANGED:
        g_ui.drag = -1;
        return 0;
    case WM_MOUSELEAVE:
        g_ui.mx = g_ui.my = -1;
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    case WM_MOUSEWHEEL:
        g_ui.input = BY_MOUSE;
        ui_wheel(static_cast<float>(GET_WHEEL_DELTA_WPARAM(wp)) / WHEEL_DELTA);
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    case WM_SIZE:
        if (wp == SIZE_MINIMIZED) return 0;
        g_ui.w = dip(LOWORD(lp)), g_ui.h = dip(HIWORD(lp)), g_ui.list = -1;
        ui_wheel(0);
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    case WM_GETMINMAXINFO: {
        UINT dpi = GetDpiForWindow(h);
        RECT r = {0, 0, MulDiv(static_cast<int>(k_min_w), static_cast<int>(dpi), 96), MulDiv(static_cast<int>(k_min_h), static_cast<int>(dpi), 96)};
        AdjustWindowRectExForDpi(&r, WS_OVERLAPPEDWINDOW, FALSE, 0, dpi);
        reinterpret_cast<MINMAXINFO *>(lp)->ptMinTrackSize = {r.right - r.left, r.bottom - r.top};
        return 0;
    }
    case WM_DPICHANGED: {
        const RECT *r = reinterpret_cast<const RECT *>(lp);
        SetWindowPos(h, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_SETTINGCHANGE: case WM_SYSCOLORCHANGE: case WM_THEMECHANGED:   /* dark mode turned on or off while this is open */
        if (s_wnd) colours(), InvalidateRect(h, nullptr, FALSE);
        break;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT:
        if (!draw_window(h)) draw_window_lost();
        ValidateRect(h, nullptr);
        return 0;
    case WM_DESTROY:
        KillTimer(h, TIMER_PAD);
        if (g_ui.compiling || g_setup.running) run_stop();   /* our own run, stopped with the launcher; the next setup clears what it left */
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static int make_window(HINSTANCE inst)   /* made, placed and coloured, not shown */
{
    WNDCLASSEXW wc = {sizeof wc};
    POINT at;
    UINT dpi;
    MONITORINFO mi = {sizeof mi};
    int w, h;
    if (!draw_open()) return 1;
    ui_init(k_w, k_h);
    wc.lpfnWndProc = wnd_proc, wc.hInstance = inst, wc.hCursor = LoadCursorW(nullptr, IDC_ARROW), wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1)), wc.lpszClassName = L"Pmga2Launcher";
    RegisterClassExW(&wc);
    GetCursorPos(&at);
    GetMonitorInfoW(MonitorFromPoint(at, MONITOR_DEFAULTTOPRIMARY), &mi);
    s_wnd = CreateWindowExW(0, wc.lpszClassName, TITLE, WS_OVERLAPPEDWINDOW, mi.rcWork.left, mi.rcWork.top, 100, 100, nullptr, nullptr, inst, nullptr);
    if (!s_wnd) return 1;
    dpi = GetDpiForWindow(s_wnd);
    RECT r = {0, 0, MulDiv(static_cast<int>(k_w), static_cast<int>(dpi), 96), MulDiv(static_cast<int>(k_h), static_cast<int>(dpi), 96)};
    AdjustWindowRectExForDpi(&r, WS_OVERLAPPEDWINDOW, FALSE, 0, dpi);
    w = min(r.right - r.left, mi.rcWork.right - mi.rcWork.left), h = min(r.bottom - r.top, mi.rcWork.bottom - mi.rcWork.top);
    SetWindowPos(s_wnd, nullptr, mi.rcWork.left + (mi.rcWork.right - mi.rcWork.left - w) / 2, mi.rcWork.top + (mi.rcWork.bottom - mi.rcWork.top - h) / 2, w, h, SWP_NOZORDER);
    colours();
    return 0;
}
static int run(HINSTANCE inst, int show)
{
    MSG m;
    if (make_window(inst)) return 1;
    ShowWindow(s_wnd, show);
    UpdateWindow(s_wnd);
    controllers();
    if (game_needs_setup()) setup_begin(), DragAcceptFiles(s_wnd, TRUE), InvalidateRect(s_wnd, nullptr, FALSE);
    while (GetMessageW(&m, nullptr, 0, 0) > 0) TranslateMessage(&m), DispatchMessageW(&m);
    pad_close();
    draw_close();
    return 0;
}

/* ---- the checks without a window ---- */
static const wchar_t *option_arg(int argc, wchar_t **argv, const wchar_t *name)
{
    for (int i = 1; i + 1 < argc; i++)
        if (!wcscmp(argv[i], name)) return argv[i + 1];
    return nullptr;
}
static int snapshot(const wchar_t *out, int argc, wchar_t **argv)
{
    const wchar_t *v;
    wchar_t path[MAX_PATH], word[32];
    float w = k_w, h = k_h, scale = 1, x, y;
    int ok;
    if ((v = option_arg(argc, argv, L"--settings")) != nullptr) wcscpy_s(path, MAX_PATH, v);
    else game_settings_path(path, MAX_PATH);
    settings_load(path);
    if ((v = option_arg(argc, argv, L"--size")) != nullptr) swscanf_s(v, L"%fx%f", &w, &h);
    if ((v = option_arg(argc, argv, L"--scale")) != nullptr) scale = static_cast<float>(_wtof(v));
    if (!draw_open()) return 2;
    ui_init(w, h);
    g_ui.test = 1;
    v = option_arg(argc, argv, L"--theme");
    theme_set(!v ? theme_of_windows() : !wcscmp(v, L"dark") ? THEME_DARK : !wcscmp(v, L"contrast") ? THEME_CONTRAST : THEME_LIGHT);
    if ((v = option_arg(argc, argv, L"--input")) != nullptr) g_ui.input = !wcscmp(v, L"pad") ? BY_PAD : !wcscmp(v, L"mouse") ? BY_MOUSE : BY_KEYS;
    if ((v = option_arg(argc, argv, L"--setup")) != nullptr) {
        setup_begin();
        if (wcscmp(v, L"ask")) setup_copy(L"D:\\Games\\PAC-MAN and the Ghostly Adventures 2.iso");
        if (!wcscmp(v, L"key")) for (int i = 0; i < 12; i++) setup_char(L'0');
        if (!wcscmp(v, L"bad")) setup_say(L"That key does not open this copy. It has to be the Xbox 360 retail key: 32 hexadecimal digits.");
        if (!wcscmp(v, L"running")) g_setup.running = 1, g_setup.done = 0.42f, wcscpy_s(g_setup.text, L"Copying the game's files");
    }
    if ((v = option_arg(argc, argv, L"--browse")) != nullptr) browse_open(BROWSE_GAME, v);
    for (v = option_arg(argc, argv, L"--do"); v && *v;) {
        size_t n = wcscspn(v, L" ");
        wcsncpy_s(word, 32, v, n);
        for (int a = 1; a < ACT_COUNT; a++) {
            wchar_t name[32];
            MultiByteToWideChar(CP_UTF8, 0, k_act_name[a], -1, name, 32);
            if (!wcscmp(word, name)) ui_action(a, 0);
        }
        v += n + (v[n] == L' ');
    }
    if ((v = option_arg(argc, argv, L"--mouse")) != nullptr && swscanf_s(v, L"%f,%f", &x, &y) == 2) g_ui.mx = x, g_ui.my = y;
    if ((v = option_arg(argc, argv, L"--preparing")) != nullptr) g_ui.compiling = swscanf_s(v, L"%ld/%ld", &g_ui.done, &g_ui.total) == 2, g_ui.zone = ZONE_BAR, g_ui.bar = BAR_PLAY;
    ok = draw_picture(out, w, h, scale);
    draw_close();
    return ok ? 0 : 3;
}
static int selftest(const wchar_t *out)
{
    wchar_t cmd[4 * MAX_PATH + 256];
    FILE *o = nullptr;
    int bad;
    if (_wfopen_s(&o, out, L"w") || !o) return 2;
    bad = settings_selftest(o);
    bad += ui_selftest(o);
    bad += setup_selftest(o);
    bad += browse_selftest(o);
    bad += pad_selftest(o);
    game_command(cmd, sizeof cmd / sizeof cmd[0]);
    fprintf(o, "start: %ls\nmissing: %ls\n%s\n", cmd, game_missing() ? game_missing() : L"nothing", bad ? "FAILED" : "passed");
    fclose(o);
    return bad ? 1 : 0;
}
/* The window itself, made and never shown: its messages sent, its picture drawn by its own paint */
static int window_check(HINSTANCE inst, const wchar_t *out)
{
    FILE *o = nullptr;
    int bad = 0;
    if (_wfopen_s(&o, out, L"w") || !o) return 2;
    settings_load(L"");
    if (make_window(inst)) return fclose(o), 3;
    g_ui.test = 1;
#define CHECK(what) do { if (!(what)) bad++, fprintf(o, "FAULT: %s\n", #what); } while (0)
#define SAY(msg, wp, lp) SendMessageW(s_wnd, msg, static_cast<WPARAM>(wp), static_cast<LPARAM>(lp))
#define AT(x, y) MAKELPARAM(MulDiv(static_cast<int>(x), dpi, 96), MulDiv(static_cast<int>(y), dpi, 96))
    int dpi = static_cast<int>(GetDpiForWindow(s_wnd));
    Box b;
    RECT r;
    GetClientRect(s_wnd, &r);
    fprintf(o, "client %ld x %ld at %d dpi, %.0f x %.0f; visible %d\n", r.right, r.bottom, dpi, g_ui.w, g_ui.h, IsWindowVisible(s_wnd));
    CHECK(!IsWindowVisible(s_wnd) && g_ui.w >= k_min_w - 1 && g_ui.h >= k_min_h - 1);
    CHECK(draw_window(s_wnd));
    SAY(WM_MOUSEMOVE, 0, AT(500, 300));
    CHECK(g_ui.input == BY_KEYS);   /* the first is only where it is */
    for (int i = 0; i < 3; i++) SAY(WM_KEYDOWN, VK_LEFT, 1);
    CHECK(g_ui.zone == ZONE_NAV);
    SAY(WM_KEYDOWN, VK_DOWN, 1), SAY(WM_KEYDOWN, VK_RETURN, 1);
    CHECK(g_ui.page == PAGE_GRAPHICS && g_ui.zone == ZONE_ROWS);
    ui_nav_box(PAGE_HDR, &b), SAY(WM_LBUTTONDOWN, 0, AT(b.x + 9, b.y + 9)), SAY(WM_LBUTTONUP, 0, AT(b.x + 9, b.y + 9));
    CHECK(g_ui.page == PAGE_HDR && g_ui.input == BY_MOUSE);
    ui_value_box(0, &b), SAY(WM_LBUTTONDOWN, 0, AT(b.x + 9, b.y + 9)), SAY(WM_LBUTTONUP, 0, AT(b.x + 9, b.y + 9));
    CHECK(value_of(option_named("hdr")) == 1);
    ui_value_box(1, &b), SAY(WM_LBUTTONDOWN, 0, AT(b.x + 20, b.y + 19)), SAY(WM_MOUSEMOVE, MK_LBUTTON, AT(b.x + b.w, b.y + 60)), SAY(WM_LBUTTONUP, 0, AT(b.x + b.w, b.y + 60));
    CHECK(value_of(option_named("hdr-peak-nits")) == 10000 && g_ui.drag < 0);
    SAY(WM_CHAR, L'5', 1), SAY(WM_CHAR, L'0', 1), SAY(WM_CHAR, L'0', 1), SAY(WM_KEYDOWN, VK_RETURN, 1);
    CHECK(value_of(option_named("hdr-peak-nits")) == 500);
    SAY(WM_KEYDOWN, VK_PRIOR, 1);
    CHECK(g_ui.page == PAGE_GRAPHICS);
    SAY(WM_MOUSEWHEEL, MAKEWPARAM(0, -WHEEL_DELTA), 0);
    CHECK(g_ui.scroll > 0);
    SAY(WM_SETTINGCHANGE, 0, reinterpret_cast<LPARAM>(L"ImmersiveColorSet"));
    SetWindowPos(s_wnd, nullptr, 0, 0, MulDiv(1500, dpi, 96), MulDiv(800, dpi, 96), SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    CHECK(g_ui.w > 1400 && draw_window(s_wnd));
    SetWindowPos(s_wnd, nullptr, 0, 0, 50, 50, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    CHECK(g_ui.w >= k_min_w - 1 && g_ui.h >= k_min_h - 1 && draw_window(s_wnd));
    if (!game_missing()) SAY(WM_SYSCHAR, L'p', 1);
    CHECK(game_missing() || !wcscmp(g_ui.note, L"started"));
    CHECK(!IsWindowVisible(s_wnd));
    DestroyWindow(s_wnd);
    draw_close();
    fprintf(o, "%s\n", bad ? "FAILED" : "passed");
    fclose(o);
    return bad ? 1 : 0;
}
static void compile_written(long done, long total, void *ctx) { fprintf(static_cast<FILE *>(ctx), "seen: %ld of %ld\n", done, total); }
static void setup_written(float done, const wchar_t *text, void *ctx) { fwprintf(static_cast<FILE *>(ctx), L"seen: %.3f %s\n", done, text); }
static int setup_check(const wchar_t *out, const wchar_t *copy, const wchar_t *key_file)
{
    FILE *o = nullptr, *f = nullptr;
    wchar_t why[300] = L"";
    char text[256] = "";
    wchar_t wide[256] = L"";
    int what, key_wrong = 0, code;
    if (_wfopen_s(&o, out, L"w, ccs=UTF-8") || !o) return 2;
    fwprintf(o, L"needs setup: %d\n", game_needs_setup());
    g_ui.w = k_w, g_ui.h = k_h;
    setup_begin();
    what = prepare_check(copy, why, 300);
    fwprintf(o, L"copy: %d %s\n", what, why);
    setup_copy(copy);
    if (key_file && !_wfopen_s(&f, key_file, L"rb") && f) {   /* its text as if it had been pasted */
        size_t n = fread(text, 1, sizeof text - 1, f);
        for (size_t i = 0; i < n; i++) wide[i] = static_cast<wchar_t>(text[i]);
        fclose(f);
        fwprintf(o, L"pasted: %d\n", setup_paste(wide));
        SecureZeroMemory(text, sizeof text), SecureZeroMemory(wide, sizeof wide);
    }
    code = prepare_run(g_setup.copy, g_setup.key[0] ? g_setup.key : nullptr, nullptr, setup_written, o, &key_wrong, why, 300);
    setup_key_drop();
    fwprintf(o, L"exit %d, key wrong %d, %s\nneeds setup: %d\n", code, key_wrong, why, game_needs_setup());
    fclose(o);
    return code;
}
static int options_write(const wchar_t *out)
{
    FILE *o = nullptr;
    if (_wfopen_s(&o, out, L"w, ccs=UTF-8") || !o) return 2;
    for (int i = 0; i < k_options; i++) {
        const Option *p = &k_option[i];
        fwprintf(o, L"%s{\"page\": \"%s\", \"kind\": %d, \"key\": \"%hs\", \"name\": \"%s\", \"about\": \"%s\", \"def\": %d, \"lo\": %d, \"hi\": %d, \"step\": %d, \"unit\": \"%s\", "
                    L"\"needs\": \"%hs\", \"needs_values\": %u, \"values\": [", i ? L",\n " : L"[", k_page_name[p->page], p->kind, p->key, p->name, p->about ? p->about : L"",
                 p->def, p->lo, p->hi, p->step, p->unit ? p->unit : L"", p->needs ? p->needs : "", p->needs_values);
        for (int v = 0; p->word && v < p->n; v++) fwprintf(o, L"%s[\"%hs\", \"%s\"]", v ? L", " : L"", p->word[v], p->label[v]);
        fwprintf(o, L"]}");
    }
    fwprintf(o, L"]\n");
    fclose(o);
    return 0;
}
static int precompile_check(const wchar_t *out)
{
    FILE *o = nullptr;
    int code;
    ULONGLONG t0 = GetTickCount64();
    if (_wfopen_s(&o, out, L"w") || !o) return 2;
    code = compile_run(compile_written, o);
    fprintf(o, "exit %d after %llu ms\n", code, GetTickCount64() - t0);
    fclose(o);
    return code ? 1 : 0;
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int show)
{
    int argc;
    wchar_t **argv = CommandLineToArgvW(GetCommandLineW(), &argc), *slash, root[MAX_PATH], path[MAX_PATH];
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    GetModuleFileNameW(nullptr, root, MAX_PATH);
    if ((slash = wcsrchr(root, L'\\')) != nullptr) *slash = 0;
    game_find(root);
    if (argc >= 3 && !wcscmp(argv[1], L"--selftest")) return selftest(argv[2]);
    if (argc >= 3 && !wcscmp(argv[1], L"--precompile-check")) return precompile_check(argv[2]);
    if (argc >= 3 && !wcscmp(argv[1], L"--options")) return options_write(argv[2]);
    if (argc >= 4 && !wcscmp(argv[1], L"--setup-check")) return setup_check(argv[2], argv[3], argc > 4 ? argv[4] : nullptr);
    if (argc >= 3 && !wcscmp(argv[1], L"--window-check")) return window_check(inst, argv[2]);
    if (argc >= 3 && !wcscmp(argv[1], L"--snapshot")) return snapshot(argv[2], argc, argv);
    if (argc >= 2 && !wcsncmp(argv[1], L"--", 2)) return 2;   /* a check without its file: never a window */
    game_settings_path(path, MAX_PATH);
    settings_load(path);
    return run(inst, show);
}
