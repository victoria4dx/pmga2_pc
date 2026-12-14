/* pmga2_setup: makes a portable install of the PC version of PAC-MAN and the Ghostly Adventures 2 from the user's own copy of the game.
 *
 * The user, 2026-12-11: "Create a setup file named: pmga2_setup_v1.0-windows-x86_64.exe. Have a file select dialog for the user to provide
 * their own copy of the game, then have the installer produce a portable installation of the PC version to a folder that the user selects.
 * Use the user's provided game files only to make the install." One window: the game (a disc image .iso, or default.xex of an extracted
 * copy), the install folder, optionally the user's own FFmpeg folder for the music and voices, Install. setup_install.c does the work on a
 * thread of its own; the port's files are packed on the end of this exe (setup_pack.c). Without a window, for checks:
 *   setup.exe --install GAME DIR [--ffmpeg DIR] --log OUT.txt     the same install, progress written to OUT.txt, exit 0 when installed
 *   setup.exe --snapshot OUT.bmp                                  the window drawn into a picture without being shown
 *   setup.exe --pack OUT.exe IMAGE_SHA1 NAME=FILE...              build_setup.py's packing (setup_pack.c), its report in OUT.exe.txt
 * Nearest existing: port/src/launcher/launcher.c - the same kind of window (fonts, DPI, snapshot) for the settings; it starts the game. */
#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <stdio.h>
#include <wchar.h>
#include "setup_install.h"
#include "setup_pack.h"

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "cabinet.lib")

enum { ID_GAME = 100, ID_GAME_BROWSE, ID_DIR, ID_DIR_BROWSE, ID_FF, ID_FF_BROWSE, ID_INSTALL, ID_CLOSE, ID_BAR, ID_STATUS };
enum { WM_SEEN = WM_APP + 1, WM_DONE };
static HWND g_wnd, g_game, g_dir, g_ff, g_bar, g_status, g_install, g_close;
static HFONT g_font, g_bold;
static UINT g_dpi = 96;
static volatile LONG g_cancel;
static int g_busy, g_done;
static wchar_t g_src[MAX_PATH], g_to[MAX_PATH], g_ffd[MAX_PATH], g_why[1024];
static int px(int v) { return MulDiv(v, (int)g_dpi, 96); }

static HWND control(const wchar_t *cls, const wchar_t *text, DWORD style, int x, int y, int w, int h, int id, HFONT font)
{
    HWND c = CreateWindowExW(!wcscmp(cls, L"EDIT") ? WS_EX_CLIENTEDGE : 0, cls, text, WS_CHILD | WS_VISIBLE | style, px(x), px(y), px(w), px(h), g_wnd,
                             (HMENU)(INT_PTR)id, GetModuleHandleW(NULL), NULL);
    SendMessageW(c, WM_SETFONT, (WPARAM)font, TRUE);
    return c;
}

/* The file dialog (pick a file) or the folder dialog: the Windows one, with the path chosen written into out */
static int ask(HWND owner, int folder, const wchar_t *title, wchar_t *out)
{
    IFileOpenDialog *d;
    IShellItem *it;
    PWSTR p;
    DWORD o;
    int ok = 0;
    if (FAILED(CoCreateInstance(&CLSID_FileOpenDialog, NULL, CLSCTX_INPROC_SERVER, &IID_IFileOpenDialog, (void **)&d))) return 0;
    d->lpVtbl->GetOptions(d, &o);
    d->lpVtbl->SetOptions(d, o | FOS_FORCEFILESYSTEM | (folder ? FOS_PICKFOLDERS : FOS_FILEMUSTEXIST));
    d->lpVtbl->SetTitle(d, title);
    if (!folder) {
        static const COMDLG_FILTERSPEC f[] = {{L"Xbox 360 game (disc image or default.xex)", L"*.iso;default.xex"}, {L"All files", L"*.*"}};
        d->lpVtbl->SetFileTypes(d, 2, f);
    }
    if (SUCCEEDED(d->lpVtbl->Show(d, owner)) && SUCCEEDED(d->lpVtbl->GetResult(d, &it))) {
        if (SUCCEEDED(it->lpVtbl->GetDisplayName(it, SIGDN_FILESYSPATH, &p))) wcsncpy_s(out, MAX_PATH, p, _TRUNCATE), CoTaskMemFree(p), ok = 1;
        it->lpVtbl->Release(it);
    }
    d->lpVtbl->Release(d);
    return ok;
}

static void seen(void *ctx, int permille, const wchar_t *line)
{
    (void)ctx;
    PostMessageW(g_wnd, WM_SEEN, (WPARAM)permille, line ? (LPARAM)_wcsdup(line) : 0);
}

static DWORD WINAPI worker(void *arg)
{
    InstallJob j = {g_src, g_to, g_ffd, seen, NULL, &g_cancel};
    (void)arg;
    PostMessageW(g_wnd, WM_DONE, (WPARAM)install_run(&j, g_why, 1024), 0);
    return 0;
}

static void start_install(void)
{
    wchar_t dir[MAX_PATH], sub[MAX_PATH];
    GetWindowTextW(g_game, g_src, MAX_PATH), GetWindowTextW(g_dir, dir, MAX_PATH), GetWindowTextW(g_ff, g_ffd, MAX_PATH);
    if (!g_src[0] || GetFileAttributesW(g_src) == INVALID_FILE_ATTRIBUTES) {
        MessageBoxW(g_wnd, setup_has_key() ? L"Choose your copy of the game first: its disc image (.iso), or default.xex in a folder of its extracted files."
                                           : L"Choose your copy of the game first: default.xex (decrypted) in a folder of its extracted files.", L"Setup", MB_ICONINFORMATION);
        return;
    }
    if (!dir[0]) { MessageBoxW(g_wnd, L"Choose the folder to install into.", L"Setup", MB_ICONINFORMATION); return; }
    if (!folder_empty(dir)) {   /* a folder with things in it: offer a new one inside it */
        wchar_t q[MAX_PATH + 200];
        swprintf_s(sub, MAX_PATH, L"%s%spmga2", dir, dir[wcslen(dir) - 1] == L'\\' ? L"" : L"\\");
        swprintf_s(q, MAX_PATH + 200, L"%s is not empty.\n\nInstall into a new folder inside it instead?\n\n%s", dir, sub);
        if (!folder_empty(sub) || MessageBoxW(g_wnd, q, L"Setup", MB_YESNO | MB_ICONQUESTION) != IDYES) return;
        wcscpy_s(dir, MAX_PATH, sub), SetWindowTextW(g_dir, dir);
    }
    wcscpy_s(g_to, MAX_PATH, dir);
    g_cancel = 0, g_busy = 1;
    EnableWindow(g_install, FALSE);
    for (int id = ID_GAME; id <= ID_FF_BROWSE; id++) EnableWindow(GetDlgItem(g_wnd, id), FALSE);
    SetWindowTextW(g_close, L"Cancel");
    CloseHandle(CreateThread(NULL, 0, worker, NULL, 0, NULL));
}

static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    wchar_t p[MAX_PATH];
    switch (m) {
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case ID_GAME_BROWSE:
            if (ask(w, 0, L"Your copy of PAC-MAN and the Ghostly Adventures 2 (Xbox 360)", p)) SetWindowTextW(g_game, p);
            return 0;
        case ID_DIR_BROWSE:
            if (ask(w, 1, L"The folder to install the PC version into", p)) SetWindowTextW(g_dir, p);
            return 0;
        case ID_FF_BROWSE:
            if (ask(w, 1, L"Your FFmpeg folder (with avcodec-62.dll)", p)) SetWindowTextW(g_ff, p);
            return 0;
        case ID_INSTALL:
            if (g_done) {   /* Start the launcher */
                swprintf_s(p, MAX_PATH, L"%s\\pmgaLauncher.exe", g_to);
                ShellExecuteW(w, L"open", p, NULL, g_to, SW_SHOWNORMAL);
                DestroyWindow(w);
            } else if (!g_busy) start_install();
            return 0;
        case ID_CLOSE:
        case IDCANCEL:
            if (g_busy) InterlockedExchange(&g_cancel, 1), SetWindowTextW(g_status, L"Cancelling: removing what was written...");
            else DestroyWindow(w);
            return 0;
        }
        break;
    case WM_SEEN:
        SendMessageW(g_bar, PBM_SETPOS, wp, 0);
        if (lp) SetWindowTextW(g_status, (wchar_t *)lp), free((void *)lp);
        return 0;
    case WM_DONE:
        g_busy = 0;
        if (wp == 0) {
            g_done = 1;
            SendMessageW(g_bar, PBM_SETPOS, 1000, 0);
            swprintf_s(p, MAX_PATH, L"Installed in %s", g_to);
            SetWindowTextW(g_status, p);
            SetWindowTextW(g_install, L"Start the launcher"), EnableWindow(g_install, TRUE);
            SetWindowTextW(g_close, L"Close");
        } else {
            SendMessageW(g_bar, PBM_SETPOS, 0, 0);
            SetWindowTextW(g_status, g_why);
            if (!g_cancel) MessageBoxW(w, g_why, L"Setup", MB_ICONWARNING);
            EnableWindow(g_install, TRUE), SetWindowTextW(g_close, L"Close");
            for (int id = ID_GAME; id <= ID_FF_BROWSE; id++) EnableWindow(GetDlgItem(w, id), TRUE);
        }
        return 0;
    case WM_CLOSE:
        SendMessageW(w, WM_COMMAND, ID_CLOSE, 0);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    case WM_CTLCOLORSTATIC:
        SetBkColor((HDC)wp, GetSysColor(COLOR_WINDOW));
        return (LRESULT)GetSysColorBrush(COLOR_WINDOW);
    }
    return DefWindowProcW(w, m, wp, lp);
}

static int make_window(HINSTANCE inst)
{
    WNDCLASSEXW wc;
    NONCLIENTMETRICSW nm;
    RECT r = {0, 0, 0, 0};
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    wchar_t t[MAX_PATH], line[300];
    unsigned long long need = install_need();
    g_dpi = GetDpiForSystem();
    memset(&nm, 0, sizeof nm), nm.cbSize = sizeof nm;
    SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof nm, &nm, 0, g_dpi);
    g_font = CreateFontIndirectW(&nm.lfMessageFont);
    nm.lfMessageFont.lfWeight = FW_BOLD, nm.lfMessageFont.lfHeight = nm.lfMessageFont.lfHeight * 13 / 10;
    g_bold = CreateFontIndirectW(&nm.lfMessageFont);
    memset(&wc, 0, sizeof wc);
    wc.cbSize = sizeof wc, wc.lpfnWndProc = proc, wc.hInstance = inst, wc.lpszClassName = L"pmga2_setup";
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW), wc.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
    RegisterClassExW(&wc);
    r.right = px(600), r.bottom = px(392);
    AdjustWindowRectExForDpi(&r, style, FALSE, 0, g_dpi);
    g_wnd = CreateWindowExW(0, wc.lpszClassName, L"PAC-MAN and the Ghostly Adventures 2 - PC version setup", style, CW_USEDEFAULT, CW_USEDEFAULT,
                            r.right - r.left, r.bottom - r.top, NULL, NULL, inst, NULL);
    if (!g_wnd) return 0;
    control(L"STATIC", L"PAC-MAN and the Ghostly Adventures 2 - PC version", SS_LEFT, 20, 16, 560, 26, 0, g_bold);
    control(L"STATIC", L"This setup makes a portable copy of the PC version from your own copy of the Xbox 360 game. The game's files are not "
                       L"included: they come from the copy you choose.", SS_LEFT, 20, 48, 560, 36, 0, g_font);
    control(L"STATIC", setup_has_key() ? L"Your copy of the game: its disc image (.iso), or default.xex in a folder of its extracted files"
                                       : L"Your copy of the game: default.xex (decrypted) in a folder of its extracted files", SS_LEFT, 20, 98, 560, 18, 0, g_font);
    g_game = control(L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, 20, 118, 460, 24, ID_GAME, g_font);
    control(L"BUTTON", L"Browse...", BS_PUSHBUTTON | WS_TABSTOP, 490, 117, 90, 26, ID_GAME_BROWSE, g_font);
    control(L"STATIC", L"Install to (an empty or new folder; it can be moved later)", SS_LEFT, 20, 156, 560, 18, 0, g_font);
    swprintf_s(t, MAX_PATH, L"%c:\\Games\\pmga2", GetEnvironmentVariableW(L"SystemDrive", line, 300) ? line[0] : L'C');
    g_dir = control(L"EDIT", t, ES_AUTOHSCROLL | WS_TABSTOP, 20, 176, 460, 24, ID_DIR, g_font);
    control(L"BUTTON", L"Browse...", BS_PUSHBUTTON | WS_TABSTOP, 490, 175, 90, 26, ID_DIR_BROWSE, g_font);
    control(L"STATIC", L"Optional: your FFmpeg folder (avcodec-62.dll), for the game's music and voices; without it they are silent", SS_LEFT, 20, 214, 560, 18, 0, g_font);
    t[0] = 0, ffmpeg_on_path(t, MAX_PATH);
    g_ff = control(L"EDIT", t, ES_AUTOHSCROLL | WS_TABSTOP, 20, 234, 460, 24, ID_FF, g_font);
    control(L"BUTTON", L"Browse...", BS_PUSHBUTTON | WS_TABSTOP, 490, 233, 90, 26, ID_FF_BROWSE, g_font);
    g_bar = control(PROGRESS_CLASSW, L"", 0, 20, 278, 560, 18, ID_BAR, g_font);
    SendMessageW(g_bar, PBM_SETRANGE32, 0, 1000);
    if (need) swprintf_s(line, 300, L"Needs about %.1f GB of free space.", (double)need / 1e9);
    else swprintf_s(line, 300, L"This setup program carries no game files (a bare build).");
    g_status = control(L"STATIC", line, SS_LEFT | SS_ENDELLIPSIS, 20, 302, 560, 36, ID_STATUS, g_font);
    g_install = control(L"BUTTON", L"Install", BS_DEFPUSHBUTTON | WS_TABSTOP, 360, 348, 120, 30, ID_INSTALL, g_font);
    g_close = control(L"BUTTON", L"Close", BS_PUSHBUTTON | WS_TABSTOP, 490, 348, 90, 30, ID_CLOSE, g_font);
    if (!need) EnableWindow(g_install, FALSE);
    return 1;
}

static int write_bmp(HDC dc, HBITMAP bmp, int w, int h, const wchar_t *out)
{
    BITMAPINFOHEADER bi = {sizeof bi, w, -h, 1, 24, BI_RGB, 0, 0, 0, 0, 0};
    int stride = (w * 3 + 3) & ~3;
    BITMAPFILEHEADER fh = {0x4D42, 0, 0, 0, sizeof fh + sizeof bi};
    unsigned char *px_ = (unsigned char *)malloc((size_t)stride * h);
    FILE *f = NULL;
    int ok = 0;
    if (!px_) return 0;
    fh.bfSize = fh.bfOffBits + (DWORD)(stride * h);
    if (GetDIBits(dc, bmp, 0, (UINT)h, px_, (BITMAPINFO *)&bi, DIB_RGB_COLORS) && !_wfopen_s(&f, out, L"wb") && f)
        ok = fwrite(&fh, sizeof fh, 1, f) == 1 && fwrite(&bi, sizeof bi, 1, f) == 1 && fwrite(px_, (size_t)stride * h, 1, f) == 1, fclose(f);
    free(px_);
    return ok;
}

static int snapshot(HINSTANCE inst, const wchar_t *out)
{
    RECT r;
    HDC screen, dc;
    HBITMAP bmp, old;
    int ok;
    if (!make_window(inst)) return 2;
    GetWindowRect(g_wnd, &r);
    screen = GetDC(NULL), dc = CreateCompatibleDC(screen);
    bmp = CreateCompatibleBitmap(screen, r.right - r.left, r.bottom - r.top), old = (HBITMAP)SelectObject(dc, bmp);
    PatBlt(dc, 0, 0, r.right - r.left, r.bottom - r.top, WHITENESS);
    SendMessageW(g_wnd, WM_PRINT, (WPARAM)dc, PRF_NONCLIENT | PRF_CLIENT | PRF_ERASEBKGND | PRF_CHILDREN | PRF_OWNED);
    SelectObject(dc, old);
    ok = write_bmp(dc, bmp, r.right - r.left, r.bottom - r.top, out);
    DeleteObject(bmp), DeleteDC(dc), ReleaseDC(NULL, screen), DestroyWindow(g_wnd);
    return ok ? 0 : 1;
}

static void seen_log(void *ctx, int permille, const wchar_t *line)
{
    static int last = -1;
    if (line || permille / 50 != last) fprintf((FILE *)ctx, "%5.1f%% %ls\n", permille / 10.0, line ? line : L""), fflush((FILE *)ctx), last = permille / 50;
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, PWSTR cmdline, int show)
{
    int argc;
    wchar_t **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    MSG msg;
    (void)prev, (void)cmdline;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if (argc >= 4 && !wcscmp(argv[1], L"--pack")) {
        FILE *log = NULL;
        wchar_t lp[MAX_PATH];
        int r;
        swprintf_s(lp, MAX_PATH, L"%s.txt", argv[2]);   /* what was packed, beside the output */
        if (_wfopen_s(&log, lp, L"w") || !log) return 2;
        r = pack_write(argv[2], argv[3], argc - 4, argv + 4, log);
        fclose(log);
        return r;
    }
    if (argc >= 4 && !wcscmp(argv[1], L"--install")) {
        const wchar_t *ff = L"", *lp = NULL;
        FILE *log = NULL;
        wchar_t why[1024];
        int r;
        for (int i = 4; i + 1 < argc; i++) {
            if (!wcscmp(argv[i], L"--ffmpeg")) ff = argv[++i];
            else if (!wcscmp(argv[i], L"--log")) lp = argv[++i];
        }
        if (!lp || _wfopen_s(&log, lp, L"w") || !log) return 2;
        {
            InstallJob j = {argv[2], argv[3], ff, seen_log, log, &g_cancel};
            r = install_run(&j, why, 1024);
        }
        fprintf(log, r ? "failed: %ls\n" : "installed\n", why);
        fclose(log);
        return r;
    }
    {
        INITCOMMONCONTROLSEX icc = {sizeof icc, ICC_STANDARD_CLASSES | ICC_PROGRESS_CLASS};
        InitCommonControlsEx(&icc);
    }
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    if (argc >= 3 && !wcscmp(argv[1], L"--snapshot")) return snapshot(inst, argv[2]);
    if (!make_window(inst)) return 1;
    ShowWindow(g_wnd, show);
    while (GetMessageW(&msg, NULL, 0, 0) > 0)
        if (!IsDialogMessageW(g_wnd, &msg)) TranslateMessage(&msg), DispatchMessageW(&msg);
    return 0;
}
