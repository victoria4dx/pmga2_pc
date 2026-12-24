/* The launcher's way to the game: where its files are, its start, the shader pass and the first setup, each done by pmga2.exe itself.
 *
 * Nearest existing: DecompPipeline targets/xbox360_ppc/port/runtime/xb_start.c - pmga2.exe finding its own files; this program has to find it first. */
#include "launcher.h"
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

/* setup.txt's first line, as pmga2.exe writes it (DecompPipeline targets/xbox360_ppc/port/runtime/xb_setup.c MARK): scripts/build_release.py checks
 * that both programs hold the same */
#define MARK "port setup 1 6400ed043200ab8cbf30c56011acdeb9dd358f7a"
/* Two layouts: a release's (pmga2.exe beside this) and the project's (port\build\x360\pmga2.exe, with decomp\image.bin and game-data). s_data is found by
 * the rule pmga2.exe has for itself (xb_start.c), and given to it all the same where it matters */
static wchar_t s_root[MAX_PATH], s_exe[MAX_PATH], s_data[MAX_PATH];
static int s_project;

static int exists(const wchar_t *p) { return GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES; }

static int ready(const wchar_t *data)
{
    wchar_t p[MAX_PATH];
    char line[128] = "";
    FILE *f = NULL;
    swprintf_s(p, MAX_PATH, L"%s\\game\\image.bin", data);
    if (!exists(p)) return 0;
    swprintf_s(p, MAX_PATH, L"%s\\game\\setup.txt", data);
    if (_wfopen_s(&f, p, L"rb") || !f) return 0;
    if (!fgets(line, sizeof line, f)) line[0] = 0;
    fclose(f);
    return !strncmp(line, MARK, sizeof MARK - 1);
}

void game_find(const wchar_t *root)
{
    wchar_t p[MAX_PATH];
    DWORD n;
    wcscpy_s(s_root, MAX_PATH, root), wcscpy_s(s_exe, MAX_PATH, root);
    swprintf_s(p, MAX_PATH, L"%s\\port\\build\\x360\\pmga2.exe", root);
    if (exists(p)) s_project = 1, *wcsrchr(p, L'\\') = 0, wcscpy_s(s_exe, MAX_PATH, p);
    n = GetEnvironmentVariableW(L"RECOMPLAUNCHER_DATA", s_data, MAX_PATH);
    if (n && n < MAX_PATH) return;
    swprintf_s(s_data, MAX_PATH, L"%s\\recompdata", root);
    if (s_project || !ready(s_data)) swprintf_s(s_data, MAX_PATH, L"%s\\data", root);
}

void game_file(const wchar_t *name, wchar_t *out, size_t cap) { swprintf_s(out, cap, L"%s\\%s", s_exe, name); }

const wchar_t *game_missing(void)
{
    wchar_t p[MAX_PATH];
    game_file(L"pmga2.exe", p, MAX_PATH);
    if (!exists(p)) return L"pmga2.exe is missing. Unpack the whole download again.";
    if (s_project) {
        swprintf_s(p, MAX_PATH, L"%s\\decomp\\image.bin", s_root);
        if (!exists(p)) return L"The game's code is missing: decomp\\image.bin.";
        swprintf_s(p, MAX_PATH, L"%s\\game-data", s_root);
        return exists(p) ? NULL : L"The game's files are missing: there is no game-data folder.";
    }
    return ready(s_data) ? NULL : L"The game is not set up yet.";
}
int game_needs_setup(void)
{
    wchar_t p[MAX_PATH];
    game_file(L"pmga2.exe", p, MAX_PATH);
    return !s_project && exists(p) && !ready(s_data);
}

void game_command(wchar_t *cmd, size_t cap) { swprintf_s(cmd, cap, L"\"%s\\pmga2.exe\"", s_exe); }   /* it finds the rest itself */

void game_settings_path(wchar_t *out, size_t cap)
{
    CreateDirectoryW(s_data, NULL);
    swprintf_s(out, cap, L"%s\\settings.txt", s_data);
}

int game_start(wchar_t *why, size_t cap)
{
    wchar_t cmd[MAX_PATH + 32];
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    game_command(cmd, sizeof cmd / sizeof cmd[0]);
    if (!CreateProcessW(NULL, cmd, NULL, NULL, FALSE, 0, NULL, s_exe, &si, &pi)) {
        swprintf_s(why, cap, L"The game did not start (Windows error %lu).", GetLastError());
        return 0;
    }
    AllowSetForegroundWindow(pi.dwProcessId);   /* its window comes to the front, whatever the player pressed Play with */
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return 1;
}

/* ---- pmga2.exe run without a window, its output read line by line ---- */
static SRWLOCK s_lock = SRWLOCK_INIT;
static HANDLE s_proc;

void run_stop(void)   /* our own run only */
{
    AcquireSRWLockExclusive(&s_lock);
    if (s_proc) TerminateProcess(s_proc, 1);
    ReleaseSRWLockExclusive(&s_lock);
}

typedef void (*Line)(const char *line, void *ctx);
static int run(const wchar_t *args, const char *input, Line seen, void *ctx)   /* its exit code, or -1 if it did not start */
{
    static wchar_t cmd[4 * MAX_PATH + 256];
    SECURITY_ATTRIBUTES sa = {sizeof sa, NULL, TRUE};
    HANDLE rd, wr, in_rd = NULL, in_wr = NULL;
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    char buf[4096], line[1200];
    size_t ln = 0;
    DWORD got, code = (DWORD)-1;
    if (!CreatePipe(&rd, &wr, &sa, 0)) return -1;
    if (!CreatePipe(&in_rd, &in_wr, &sa, 0)) return CloseHandle(rd), CloseHandle(wr), -1;
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0), SetHandleInformation(in_wr, HANDLE_FLAG_INHERIT, 0);
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = si.hStdError = wr;
    si.hStdInput = in_rd;
    swprintf_s(cmd, sizeof cmd / sizeof cmd[0], L"\"%s\\pmga2.exe\" %s", s_exe, args);
    if (!CreateProcessW(NULL, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS, NULL, s_exe, &si, &pi)) {
        CloseHandle(rd), CloseHandle(wr), CloseHandle(in_rd), CloseHandle(in_wr);
        return -1;
    }
    CloseHandle(wr), CloseHandle(in_rd);
    CloseHandle(pi.hThread);
    if (input) WriteFile(in_wr, input, (DWORD)strlen(input), &got, NULL);
    CloseHandle(in_wr);
    AcquireSRWLockExclusive(&s_lock);
    s_proc = pi.hProcess;
    ReleaseSRWLockExclusive(&s_lock);
    while (ReadFile(rd, buf, sizeof buf, &got, NULL) && got) {
        for (DWORD i = 0; i < got; i++) {
            if (buf[i] != '\n') {
                if (ln < sizeof line - 1 && buf[i] != '\r') line[ln++] = buf[i];
                continue;
            }
            line[ln] = 0, ln = 0;
            seen(line, ctx);
        }
    }
    CloseHandle(rd);
    WaitForSingleObject(pi.hProcess, INFINITE);
    GetExitCodeProcess(pi.hProcess, &code);
    AcquireSRWLockExclusive(&s_lock);
    s_proc = NULL;
    ReleaseSRWLockExclusive(&s_lock);
    CloseHandle(pi.hProcess);
    return (int)code;
}

/* ---- the shader pass: --compile-shaders, its "shaders: N of M" lines ---- */
typedef struct { CompileSeen seen; void *ctx; } Compile;
static void compile_line(const char *line, void *ctx)
{
    const Compile *c = (const Compile *)ctx;
    long n, m;
    if (sscanf_s(line, "shaders: %ld of %ld", &n, &m) == 2) c->seen(n, m, c->ctx);
}
int compile_run(CompileSeen seen, void *ctx)
{
    wchar_t args[MAX_PATH + 128], dir[MAX_PATH];
    Compile c;
    c.seen = seen, c.ctx = ctx;
    CreateDirectoryW(s_data, NULL);
    swprintf_s(dir, MAX_PATH, L"%s\\logs", s_data);
    CreateDirectoryW(dir, NULL);
    swprintf_s(args, MAX_PATH + 128, L"--compile-shaders 1 --headless --size 1280x720 --log \"%s\\shaders.log\"", dir);
    return run(args, NULL, compile_line, &c);
}

/* ---- the setup: --prepare, its "progress 0.42 TEXT" and "wrong-input WHAT WHY" lines ---- */
typedef struct { PrepareSeen seen; void *ctx; int what, key_wrong; wchar_t *why; size_t cap; } Prepare;
static void prepare_line(const char *line, void *ctx)
{
    Prepare *p = (Prepare *)ctx;
    wchar_t w[600];
    if (!MultiByteToWideChar(CP_UTF8, 0, line, -1, w, 600)) return;
    if (!strcmp(line, "copy ok")) p->what = COPY_OK;
    else if (!strcmp(line, "copy needs-key")) p->what = COPY_NEEDS_KEY;
    else if (!strncmp(line, "progress ", 9)) {
        wchar_t *text;
        float at = wcstof(w + 9, &text);
        if (p->seen) p->seen(at, *text == L' ' ? text + 1 : text, p->ctx);
    } else if (*line) {   /* the last one says why */
        p->key_wrong = !strncmp(line, "wrong-input key ", 16);
        wcsncpy_s(p->why, p->cap, p->key_wrong ? w + 16 : !strncmp(line, "wrong-input game ", 17) ? w + 17 : w, _TRUNCATE);
    }
}
static void bare(wchar_t *path)   /* C:\ in quotes would take the quote after it */
{
    size_t n = wcslen(path);
    if (n && path[n - 1] == L'\\') wcscat_s(path, MAX_PATH + 2, L"\\");
}
int prepare_check(const wchar_t *copy, wchar_t *why, size_t cap)
{
    wchar_t args[2 * MAX_PATH], c[MAX_PATH + 2];
    Prepare p = {0};
    int code;
    p.what = COPY_BAD, p.why = why, p.cap = cap, why[0] = 0;
    wcscpy_s(c, MAX_PATH + 2, copy), bare(c);
    swprintf_s(args, 2 * MAX_PATH, L"--prepare --check \"--game=%s\"", c);
    code = run(args, NULL, prepare_line, &p);
    if (p.what == COPY_BAD && !why[0]) swprintf_s(why, cap, L"The setup did not run (code %d).", code);
    return p.what;
}
int prepare_run(const wchar_t *copy, const char *key, const wchar_t *key_file, PrepareSeen seen, void *ctx, int *key_wrong, wchar_t *why, size_t cap)
{
    wchar_t args[4 * MAX_PATH], c[MAX_PATH + 2], k[MAX_PATH + 16] = L"";
    Prepare p = {0};
    int code;
    p.seen = seen, p.ctx = ctx, p.why = why, p.cap = cap, why[0] = 0;
    wcscpy_s(c, MAX_PATH + 2, copy), bare(c);
    if (key) wcscpy_s(k, MAX_PATH + 16, L" --key=-");
    else if (key_file && *key_file) swprintf_s(k, MAX_PATH + 16, L" \"--key=%s\"", key_file);
    swprintf_s(args, 4 * MAX_PATH, L"--prepare \"--game=%s\"%s \"--data-directory=%s\"", c, k, s_data);
    code = run(args, key, prepare_line, &p);
    *key_wrong = code && p.key_wrong;
    if (code && !why[0]) swprintf_s(why, cap, L"The setup stopped (code %d).", code);
    return code;
}
static void nothing(const char *line, void *ctx) { (void)line, (void)ctx; }
void prepare_clean(void)
{
    wchar_t args[MAX_PATH + 64];
    swprintf_s(args, MAX_PATH + 64, L"--prepare --clean \"--data-directory=%s\"", s_data);
    run(args, NULL, nothing, NULL);
}
