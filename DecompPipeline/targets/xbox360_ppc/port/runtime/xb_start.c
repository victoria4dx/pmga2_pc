/* A start with nothing on its command line: the player double-clicks the game's exe, or a launcher starts it. This finds what Start Game.bat used to give
 * (--image, --entry, --game-dir, --data-directory), and hands --prepare to xb_setup.c. The settings are the data folder's settings.txt, which the base
 * reads for every play run.
 *
 * The data folder holds everything the port writes. It is the first of: --data-directory; RECOMPLAUNCHER_DATA (RecompLauncher's place for it); recompdata
 * beside the exe, when that launcher set the game up there; data beside the exe. In the project itself (the exe in port\build\x360) it is the project's own
 * data\, with decomp\image.bin and game-data\ as the game.
 * On Linux (a read-only AppImage) the port's own places are data beside the AppImage, when the player made that folder, else pmga2_pc in
 * $XDG_DATA_HOME or ~/.local/share; and with no game set up yet the setup screen (xb_setup_screen.cpp) opens here.
 * With no game set up yet the port's launcher, which asks for the player's copy, is started instead; --no-setup (what a launcher that sets the game
 * up itself passes) or --headless ends the run with code 4. A run given --image is left alone: it is what every check and tool does.
 * Nearest existing: port/base/host_main.cpp's --assets - a launcher's folder with a disc image in it, and always given on the command line. */
#include "xb_setup.h"
#include "console.h"
#include "xb_game.h"
#ifndef XB_START_ENTRY
int xb_start(int argc, char **argv, PortStart *s) { return (void)argc, (void)argv, (void)s, 1; }
#else
#include <shellapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include "exit_codes.h"

static int is_there(const wchar_t *p) { return GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES; }

static void give(PortStart *s, const char *name, const wchar_t *path)
{
    char *v = (char *)malloc(3 * MAX_PATH);
    if (!v || s->n + 2 > PORT_START_ARGS || !WideCharToMultiByte(CP_ACP, 0, path, -1, v, 3 * MAX_PATH, NULL, NULL)) return;
#ifdef __linux__
    for (char *c = v; *c; c++) if (*c == '\\') *c = '/';
#endif
    s->add[s->n++] = name, s->add[s->n++] = v;   /* kept for the run */
}

#ifdef __linux__
static void own_data(wchar_t *data)   /* where a player's Linux keeps it, made when it is not there */
{
    wchar_t v[XS_PATH], *slash;
    data[0] = 0;
    if (GetEnvironmentVariableW(L"APPIMAGE", v, XS_PATH) && ((slash = wcsrchr(v, L'/')) || (slash = wcsrchr(v, L'\\')))) {
        *slash = 0;
        swprintf_s(data, XS_PATH, L"%s/data", v);
        if (is_there(data)) return;
    }
    if (GetEnvironmentVariableW(L"XDG_DATA_HOME", v, XS_PATH)) swprintf_s(data, XS_PATH, L"%s/pmga2_pc", v);
    else if (GetEnvironmentVariableW(L"HOME", v, XS_PATH)) swprintf_s(data, XS_PATH, L"%s/.local/share/pmga2_pc", v);
    else wcscpy_s(data, XS_PATH, L"pmga2_pc_data");
    for (wchar_t *c = data + 1; *c; c++)
        if (*c == L'/') *c = 0, CreateDirectoryW(data, NULL), *c = L'/';
}
#endif
static int set_up_first(const wchar_t *exe_dir, int quiet)   /* there is no game yet: the exit code */
{
    wchar_t cmd[XS_PATH + 64], file[XS_PATH];
    STARTUPINFOW si = {sizeof si};
    PROCESS_INFORMATION pi;
#ifdef __linux__
    xs_say(L"The game is not set up yet. Start it without --no-setup to choose your copy of the Xbox 360 game, or run --prepare with it.");
#else
    xs_say(L"The game is not set up yet. Run --prepare with your copy of the Xbox 360 game, or start " XB_START_LAUNCHER L".");
#endif
    if (quiet) return PORT_EXIT_DISC;
    swprintf_s(file, XS_PATH, L"%s\\" XB_START_LAUNCHER, exe_dir);
    swprintf_s(cmd, XS_PATH + 64, L"\"%s\"", file);
    if (is_there(file) && CreateProcessW(file, cmd, NULL, NULL, FALSE, 0, NULL, exe_dir, &si, &pi)) {
        AllowSetForegroundWindow(pi.dwProcessId);
        CloseHandle(pi.hThread), CloseHandle(pi.hProcess);
        return PORT_EXIT_OK;
    }
    MessageBoxW(NULL, L"The game is not set up yet, and " XB_START_LAUNCHER L", which does that, is not beside it. Unpack the whole download again.", XB_START_NAME, MB_ICONINFORMATION);
    return PORT_EXIT_DISC;
}

int xb_start(int argc, char **argv, PortStart *s)
{
    wchar_t exe[MAX_PATH], top[MAX_PATH] = L"", data[XS_PATH] = L"", p[XS_PATH], **w, *slash;
    int n = 0, prepare = 0, quiet = 0, project = 0, given = 0;
    (void)argc, (void)argv;
    if (!(w = CommandLineToArgvW(GetCommandLineW(), &n))) return 1;
    for (int i = 1; i < n; i++) {
        if (!wcscmp(w[i], L"--image") || !wcscmp(w[i], L"--compile-shaders") || !wcscmp(w[i], L"--setup-only") || !wcscmp(w[i], L"--verify-assets")) return LocalFree(w), 1;
        prepare |= !wcscmp(w[i], L"--prepare");
        quiet |= !wcscmp(w[i], L"--no-setup") || !wcscmp(w[i], L"--headless") || !wcscmp(w[i], L"--no-window");
        if (!wcscmp(w[i], L"--data-directory") && i + 1 < n) given = 1, wcsncpy_s(data, XS_PATH, w[i + 1], _TRUNCATE);
        else if (!wcsncmp(w[i], L"--data-directory=", 17)) wcsncpy_s(data, XS_PATH, w[i] + 17, _TRUNCATE);
    }
    if (prepare && !GetStdHandle(STD_OUTPUT_HANDLE) && AttachConsole(ATTACH_PARENT_PROCESS)) {   /* typed in a terminal */
        FILE *f;
        freopen_s(&f, "CONOUT$", "w", stdout);
    }
    n = prepare ? n : 0;
    if (!GetModuleFileNameW(NULL, exe, MAX_PATH) || !(slash = wcsrchr(exe, L'\\'))) return LocalFree(w), 1;
    *slash = 0;
    {
        size_t k = wcslen(exe), tail = wcslen(L"\\port\\build\\x360");
        if (k > tail && !_wcsicmp(exe + k - tail, L"\\port\\build\\x360")) {
            wcsncpy_s(top, MAX_PATH, exe, k - tail);
            swprintf_s(p, XS_PATH, L"%s\\decomp\\image.bin", top);
            project = is_there(p);
        }
    }
    if (!data[0] && !GetEnvironmentVariableW(L"RECOMPLAUNCHER_DATA", data, XS_PATH)) {
        swprintf_s(data, XS_PATH, L"%s\\recompdata", exe);
        if (project) swprintf_s(data, XS_PATH, L"%s\\data", top);
        else if (!xs_ready(data)) swprintf_s(data, XS_PATH, L"%s\\data", exe);
#ifdef __linux__
        if (!project) own_data(data);
#endif
    }
    if (prepare) return s->code = xs_prepare(n, w, data), LocalFree(w), 0;
    LocalFree(w);
    if (xs_ready(data)) {
        swprintf_s(p, XS_PATH, L"%s\\game\\image.bin", data), give(s, "--image", p);
        swprintf_s(p, XS_PATH, L"%s\\game\\files", data), give(s, "--game-dir", p);
    } else if (project) {
        swprintf_s(p, XS_PATH, L"%s\\decomp\\image.bin", top), give(s, "--image", p);
        swprintf_s(p, XS_PATH, L"%s\\game-data", top), give(s, "--game-dir", p);
    } else {
#ifdef __linux__
        if (!quiet && !xs_setup_screen(data)) return s->code = PORT_EXIT_OK, 0;
        if (!quiet && xs_ready(data)) return xb_start(argc, argv, s);
#endif
        return s->code = set_up_first(exe, quiet), 0;
    }
    s->add[s->n++] = "--entry", s->add[s->n++] = XB_START_ENTRY;
    if (!given) give(s, "--data-directory", data);
    return 1;
}
#endif
