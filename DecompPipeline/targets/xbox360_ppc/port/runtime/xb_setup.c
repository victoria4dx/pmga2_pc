/* --prepare: the player's own copy of the game made into what the port plays from, without a window. A release holds nothing of the game's data; this
 * makes, in the data folder, everything it needs, so afterwards the copy can be put away:
 *   game\image.bin   the game's code as the kit loads it, from the copy's default.xex
 *   game\files\      every file of the copy, as on the disc
 *   game\setup.txt   what was made from what, each file's size with it: written last, so a folder without it was never finished
 *
 *   pmga2.exe --prepare --game=COPY [--key=FILE] [--data-directory DIR]
 *     COPY   the disc image (.iso), the folder with default.xex, or that file
 *     FILE   a text file with the Xbox 360 retail key (or a 16-byte one), only for a copy whose default.xex is encrypted; - reads it from the standard
 *            input. It is used once and kept nowhere, and there is no way to give the key itself on the command line, which other programs can read
 *   --prepare without --game: ends well when everything is there already (a new release needs nothing made again)
 *   --prepare --check: only looks at the copy, and says "copy ok", "copy needs-key" or what is wrong
 *   --prepare --clean: removes what a stopped run left
 *
 * It prints "progress 0.42 Copying the game's files" as it goes, and for a file that will not do "wrong-input game WHY" or "wrong-input key WHY"
 * (RecompLauncher's setup step, https://github.com/elripalda/RecompLauncher docs/DEVELOPERS.md "prepare"; the port's own launcher reads the same lines).
 * Exit codes: 0 made or already there; 4 the copy is missing, unreadable or needs the key; 5 another game or version; 1 anything else.
 * Everything is made in game.part and renamed at the end, so a run that is stopped or fails leaves the last good one as it was.
 *
 * The user, 2026-12-24: "Require the user to supply their own copy of the Xbox 360 game, then build the necessary files for this PC version of the game from
 * the user's own supplied files. Prompt the user to supply their own copy of the game, either already decrypted files, or their copy of the encrypted
 * .iso. If they supply an encrypted .iso, require them to supply the Xbox 360 retail key."
 * Nearest existing: port/base/install.c (--setup-only) - it copies a .cue or .gdi with its tracks and knows no key, progress or files inside a disc. */
#include "xb_setup.h"
#include "xb_game.h"
#ifdef XB_START_ENTRY
#include <bcrypt.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include "exit_codes.h"

#define MARK "port setup 1 " XB_START_IMAGE_SHA1   /* setup.txt's first line: the shape of the folder, and the code it was made with */
#define PART (8u << 20)

void (*xs_hear)(const wchar_t *line);
void xs_say(const wchar_t *fmt, ...)
{
    wchar_t w[1600];
    char s[4800];
    int n;
    va_list ap;
    va_start(ap, fmt);
    _vsnwprintf_s(w, 1600, _TRUNCATE, fmt, ap);
    va_end(ap);
    if (xs_hear) xs_hear(w);
    n = WideCharToMultiByte(CP_UTF8, 0, w, -1, s, sizeof s, NULL, NULL);
    if (n > 1) fwrite(s, 1, (size_t)n - 1, stdout), fputc('\n', stdout), fflush(stdout);
}
static int wrong(const wchar_t *input, const wchar_t *why, int code) { return xs_say(L"wrong-input %s %s", input, why), code; }
static int failed(const wchar_t *why) { return xs_say(L"%s", why), PORT_EXIT_FAILED; }
static void progress(double at, const wchar_t *what)
{
    static ULONGLONG last;
    static const wchar_t *was;
    ULONGLONG now = GetTickCount64();
    if (what == was && now - last < 200) return;
    last = now, was = what;
    xs_say(L"progress %.3f %s", at < 0 ? 0 : at > 0.999 ? 0.999 : at, what);
}

int xs_path(wchar_t *out, const wchar_t *path)
{
    wchar_t p[XS_PATH];
    DWORD n;
    size_t k;
    if (!wcsncmp(path, L"\\\\?\\", 4)) return wcsncpy_s(out, XS_PATH, path, _TRUNCATE) == 0;
    n = GetFullPathNameW(path, XS_PATH, p, NULL);
    if (!n || n >= XS_PATH - 8) return 0;
    for (k = wcslen(p); k > 3 && p[k - 1] == L'\\';) p[--k] = 0;
    return swprintf_s(out, XS_PATH, p[0] == L'\\' && p[1] == L'\\' ? L"\\\\?\\UNC\\%s" : L"\\\\?\\%s", p[0] == L'\\' && p[1] == L'\\' ? p + 2 : p) > 0;
}
static int there(const wchar_t *p) { return GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES; }

/* A folder of ours with everything in it; a link inside is removed, not followed */
static void remove_tree(const wchar_t *dir)
{
    wchar_t p[XS_PATH + 530];
    WIN32_FIND_DATAW fd;
    HANDLE f;
    swprintf_s(p, XS_PATH + 530, L"%s\\*", dir);
    if ((f = FindFirstFileW(p, &fd)) != INVALID_HANDLE_VALUE) {
        do {
            if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..") || swprintf_s(p, XS_PATH + 530, L"%s\\%s", dir, fd.cFileName) < 0) continue;
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && !(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) remove_tree(p);
            else if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) RemoveDirectoryW(p);
            else SetFileAttributesW(p, FILE_ATTRIBUTE_NORMAL), DeleteFileW(p);
        } while (FindNextFileW(f, &fd));
        FindClose(f);
    }
    RemoveDirectoryW(dir);
}

/* ---- what is there already ---- */
static FILE *mark_open(const wchar_t *game)
{
    wchar_t p[XS_PATH + 32];
    char line[128];
    FILE *f = NULL;
    swprintf_s(p, XS_PATH + 32, L"%s\\setup.txt", game);
    if (_wfopen_s(&f, p, L"rb") || !f) return NULL;
    if (!fgets(line, sizeof line, f) || strncmp(line, MARK, sizeof MARK - 1)) return fclose(f), NULL;
    return f;
}
int xs_ready(const wchar_t *data)   /* quick, at every start: the last file written is there, and the code */
{
    wchar_t game[XS_PATH + 32], p[XS_PATH + 32];
    FILE *f;
    if (!xs_path(game, data)) return 0;
    wcscat_s(game, XS_PATH + 32, L"\\game");
    if (!(f = mark_open(game))) return 0;
    fclose(f);
    swprintf_s(p, XS_PATH + 32, L"%s\\image.bin", game);
    return there(p);
}
static int whole(const wchar_t *game)   /* every file setup.txt lists, at its size */
{
    FILE *f = mark_open(game);
    char line[2048];
    int ok = f != NULL;
    while (ok && fgets(line, sizeof line, f)) {
        char *tab = strchr(line, '\t');
        wchar_t rel[600], p[XS_PATH + 640];
        WIN32_FILE_ATTRIBUTE_DATA a;
        if (!tab) continue;
        tab[1 + strcspn(tab + 1, "\r\n")] = 0;
        MultiByteToWideChar(CP_UTF8, 0, tab + 1, -1, rel, 600);
        swprintf_s(p, XS_PATH + 640, L"%s\\%s", game, rel);
        ok = GetFileAttributesExW(p, GetFileExInfoStandard, &a) && ((unsigned long long)a.nFileSizeHigh << 32 | a.nFileSizeLow) == _strtoui64(line, NULL, 10);
    }
    if (f) fclose(f);
    return ok;
}

/* ---- the copy ---- */
static int same_image(const unsigned char *img, size_t n)
{
    BCRYPT_ALG_HANDLE a;
    unsigned char sha[20];
    char hex[41];
    int ok;
    if (BCryptOpenAlgorithmProvider(&a, BCRYPT_SHA1_ALGORITHM, NULL, 0) < 0) return 0;
    ok = BCryptHash(a, NULL, 0, (PUCHAR)img, (ULONG)n, sha, 20) >= 0;
    BCryptCloseAlgorithmProvider(a, 0);
    for (int i = 0; i < 20; i++) sprintf_s(hex + 2 * i, 3, "%02x", sha[i]);
    return ok && !strcmp(hex, XB_START_IMAGE_SHA1);
}
static int keys_from(const wchar_t *file, XsKey *keys, int cap)   /* how many; -1: the file cannot be read */
{
    unsigned char *b = (unsigned char *)malloc(1u << 20);
    wchar_t p[XS_PATH];
    FILE *f = NULL;
    size_t n;
    int found = -1;
    if (!wcscmp(file, L"-")) f = stdin;
    else if (!xs_path(p, file) || _wfopen_s(&f, p, L"rb")) f = NULL;
    if (b && f) {
        n = fread(b, 1, 1u << 20, f);
        found = xs_keys(b, n, keys, cap);
        SecureZeroMemory(b, 1u << 20);
    }
    if (f && f != stdin) fclose(f);
    free(b);
    return found;
}
static int all_there(const XsSource *s, wchar_t *why, size_t cap)   /* the game's files, by count and size; the console's update on the disc is not one */
{
    unsigned long long bytes = 0;
    int n = 0;
    for (int i = 0; i < s->n; i++)
        if (!s->e[i].dir && _wcsnicmp(s->e[i].path, L"$SystemUpdate", 13) && _wcsicmp(s->e[i].path, L"default.xex")) n++, bytes += s->e[i].size;
    if (n >= XB_START_FILES && bytes >= XB_START_BYTES) return 1;
    return swprintf_s(why, cap, L"This copy is not complete: it holds %d of the game's %d files (%.2f of %.2f GB).", n, XB_START_FILES, (double)bytes / 1e9, (double)XB_START_BYTES / 1e9), 0;
}
/* The game's code out of the copy, checked to be the one this program was made from; else NULL, said, and *code the exit code */
static unsigned char *image_of(XsSource *s, const wchar_t *key, int check, size_t *n, int *code)
{
    enum { KEYS = 256 };
    const XsEntry *e = xs_find(s, L"default.xex");
    XsKey *keys = (XsKey *)calloc(KEYS, sizeof *keys);
    unsigned char *x = NULL, *img = NULL;
    wchar_t why[300];
    int what = XS_BAD, n_keys = 0;
    unsigned id;
    *code = PORT_EXIT_DISC;
    if (!e || e->size > (256u << 20) || !keys || !(x = (unsigned char *)malloc((size_t)e->size + 1)) || !xs_read(s, e, 0, x, (DWORD)e->size)) {
        wrong(L"game", !e ? L"This disc has no default.xex: it is not an Xbox 360 game." : L"The game's default.xex could not be read from this copy (a damaged copy?).", 0);
        goto out;
    }
    if ((id = xs_title_id(x, (size_t)e->size)) != XB_START_TITLE_ID) {
        swprintf_s(why, 300, L"This is another game (title ID %08X). This port needs " XB_START_NAME L" for Xbox 360 (title ID %08X).", id, XB_START_TITLE_ID);
        wrong(L"game", why, 0);
        *code = PORT_EXIT_OTHER_GAME;
        goto out;
    }
    if (!all_there(s, why, 300)) {
        wrong(L"game", why, 0);
        goto out;
    }
    if (key && (n_keys = keys_from(key, keys, KEYS)) <= 0) {
        wrong(L"key", n_keys < 0 ? L"The key file could not be read." : L"There is no key in that. The Xbox 360 retail key is 32 hexadecimal digits.", 0);
        goto out;
    }
    img = xs_image(x, (size_t)e->size, keys, n_keys, n, &what, why, 300);
    if (!img && what == XS_NEEDS_KEY && check) xs_say(L"copy needs-key"), *code = PORT_EXIT_OK;
    else if (!img && what == XS_NEEDS_KEY && s->h == INVALID_HANDLE_VALUE && GetEnvironmentVariableW(L"RECOMPLAUNCHER", NULL, 0))   /* it asks for a key only with an .iso */
        wrong(L"game", L"This folder's default.xex is encrypted. Choose the disc image (.iso) with your Xbox 360 retail key, or a decrypted folder.", 0);
    else if (!img) wrong(what == XS_NEEDS_KEY || what == XS_WRONG_KEY ? L"key" : L"game", why, 0);
    else if (!same_image(img, *n)) {
        wrong(L"game", L"This is another version of the game than the one this port was made from.", 0);
        free(img), img = NULL;
        *code = PORT_EXIT_OTHER_GAME;
    } else if (check) xs_say(L"copy ok"), *code = PORT_EXIT_OK;
out:
    if (keys) SecureZeroMemory(keys, KEYS * sizeof *keys);
    free(keys), free(x);
    return img;
}

/* ---- the files ---- */
static HANDLE make(const wchar_t *dir, const wchar_t *rel)
{
    wchar_t p[XS_PATH + 560];
    swprintf_s(p, XS_PATH + 560, L"%s\\%s", dir, rel);
    return CreateFileW(p, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
}
static int put(HANDLE f, const void *b, DWORD n)
{
    DWORD w;
    return f != INVALID_HANDLE_VALUE && WriteFile(f, b, n, &w, NULL) && w == n;
}
static int cannot_write(void)
{
    wchar_t why[200];
    DWORD e = GetLastError();
    if (e == ERROR_DISK_FULL || e == ERROR_HANDLE_DISK_FULL) return failed(L"The drive is full. Free some space and set up again.");
    swprintf_s(why, 200, L"The game's files could not be written (error %lu). Is the folder one you can write to?", e);
    return failed(why);
}
static int copy_files(XsSource *s, const wchar_t *part, FILE *list)
{
    unsigned char *buf = (unsigned char *)malloc(PART);
    unsigned long long done = 0;
    int code = buf ? 0 : failed(L"Out of memory.");
    for (int i = 0; i < s->n && !code; i++) {
        const XsEntry *e = &s->e[i];
        wchar_t rel[540], p[XS_PATH + 560], why[700];
        char name[1700];
        HANDLE f;
        swprintf_s(rel, 540, L"files\\%s", e->path);
        if (e->dir) {
            swprintf_s(p, XS_PATH + 560, L"%s\\%s", part, rel);
            if (!CreateDirectoryW(p, NULL) && GetLastError() != ERROR_ALREADY_EXISTS) code = cannot_write();
            continue;
        }
        f = make(part, rel);
        if (f == INVALID_HANDLE_VALUE) code = cannot_write();
        for (unsigned long long at = 0; at < e->size && !code;) {
            DWORD k = (DWORD)min(e->size - at, PART);
            if (!xs_read(s, e, at, buf, k)) {
                swprintf_s(why, 700, L"%s could not be read from this copy (a damaged copy?).", e->path);
                code = wrong(L"game", why, PORT_EXIT_DISC);
            } else if (!put(f, buf, k)) code = cannot_write();
            at += k, done += k;
            progress(0.02 + 0.97 * (double)done / (double)(s->bytes + 1), L"Copying the game's files");
        }
        if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
        WideCharToMultiByte(CP_UTF8, 0, rel, -1, name, sizeof name, NULL, NULL);
        fprintf(list, "%llu\t%s\n", e->size, name);
    }
    free(buf);
    return code;
}
static int fits(const XsSource *s, const wchar_t *data, const wchar_t *part)   /* the game opens its files by names of at most MAX_PATH bytes */
{
    size_t top, longest = 0;
    ULARGE_INTEGER room;
    wchar_t why[300];
    for (int i = 0; i < s->n; i++) longest = max(longest, wcslen(s->e[i].path));
    top = (size_t)WideCharToMultiByte(CP_UTF8, 0, wcsncmp(part, L"\\\\?\\", 4) ? part : part + 4, -1, NULL, 0, NULL, NULL);
    if (top + 7 + longest >= MAX_PATH - 8) return failed(L"The folder's path is too long. Use a folder with a shorter path."), 0;
    if (GetDiskFreeSpaceExW(data, &room, NULL, NULL) && room.QuadPart < s->bytes + (256ull << 20)) {
        swprintf_s(why, 300, L"Not enough free space: %.1f GB is needed on this drive and %.1f GB is free.", (double)(s->bytes + (256ull << 20)) / 1e9, (double)room.QuadPart / 1e9);
        return failed(why), 0;
    }
    return 1;
}

static int build(XsSource *s, unsigned char *img, size_t in, const wchar_t *data, const wchar_t *game, const wchar_t *part, const wchar_t *old)
{
    wchar_t p[XS_PATH + 32];
    FILE *list = NULL;
    HANDLE f;
    int code, ok;
    if (!fits(s, data, part)) return PORT_EXIT_FAILED;
    swprintf_s(p, XS_PATH + 32, L"%s\\files", part);
    if (!CreateDirectoryW(part, NULL) || !CreateDirectoryW(p, NULL)) return cannot_write();
    progress(0.01, L"Making the game's code");
    f = make(part, L"image.bin");
    ok = put(f, img, (DWORD)in);
    if (!ok) code = cannot_write();
    if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
    if (!ok) return code;
    swprintf_s(p, XS_PATH + 32, L"%s\\setup.txt.new", part);
    if (_wfopen_s(&list, p, L"wb") || !list) return failed(L"The game's files could not be written.");
    fprintf(list, MARK "\n%zu\timage.bin\n", in);
    code = copy_files(s, part, list);
    ok = !ferror(list);
    if (fclose(list) || !ok) code = code ? code : failed(L"The game's files could not be written.");
    if (code) return code;
    {
        wchar_t q[XS_PATH + 32];
        swprintf_s(q, XS_PATH + 32, L"%s\\setup.txt", part);
        if (!MoveFileW(p, q)) return cannot_write();
    }
    if (there(game) && !MoveFileW(game, old)) return failed(L"The game's folder is in use. Close the game and set up again.");
    if (!MoveFileW(part, game)) return there(old) ? MoveFileW(old, game) : 0, cannot_write();
    remove_tree(old);
    return 0;
}

/* settings.txt with every setting written out: those it does not have yet are added at its end with their default and what they are; a line of the
 * player's, and one of theirs put behind a #, stays as it is */
#if defined(XB_SETTINGS_TEXT)
#include "xb_settings_text.h"
static int has_key(const char *text, const char *key)
{
    size_t n = strlen(key);
    for (const char *p = text; (p = strstr(p, key)) != NULL; p += n) {
        const char *b = p, *e = p + n;
        while (b > text && (b[-1] == ' ' || b[-1] == '\t')) b--;
        while (*e == ' ' || *e == '\t') e++;
        if ((b == text || b[-1] == '\n') && *e == '=') return 1;
    }
    return 0;
}
static void settings_whole(const wchar_t *data)
{
    enum { MOST = 1 << 20 };
    wchar_t p[XS_PATH + 32];
    char *text = (char *)calloc(1, MOST + 1);
    size_t n = 0;
    FILE *f = NULL;
    const char *page = "";
    swprintf_s(p, XS_PATH + 32, L"%s\\settings.txt", data);
    if (text && !_wfopen_s(&f, p, L"rb") && f) n = fread(text, 1, MOST, f), fclose(f);
    if (!text || n == MOST || _wfopen_s(&f, p, L"ab") || !f) { free(text); return; }
    if (!n) fputs("# The PC version's settings: a key and its value on each line. The launcher, the in-game PC Settings and RecompLauncher change them too.\r\n", f);
    else if (text[n - 1] != '\n') fputs("\r\n", f);
    for (size_t i = 0; i < sizeof k_settings_text / sizeof *k_settings_text; i++) {
        if (k_settings_text[i].page[0]) page = k_settings_text[i].page + 1;
        if (has_key(text, k_settings_text[i].key)) continue;
        if (page[0]) fprintf(f, "\r\n%s\r\n", page), page = "";
        fprintf(f, "# %s\r\n%s=%s\r\n", k_settings_text[i].about, k_settings_text[i].key, k_settings_text[i].value);
    }
    fclose(f), free(text);
}
#else
static void settings_whole(const wchar_t *data) { (void)data; }
#endif

static const wchar_t *arg_of(int argc, wchar_t **argv, const wchar_t *name)   /* --name=V or --name V */
{
    size_t n = wcslen(name);
    for (int i = 1; i < argc; i++) {
        if (!wcsncmp(argv[i], name, n) && argv[i][n] == L'=') return argv[i][n + 1] ? argv[i] + n + 1 : NULL;
        if (!wcscmp(argv[i], name) && i + 1 < argc && wcsncmp(argv[i + 1], L"--", 2)) return argv[i + 1];
    }
    return NULL;
}

int xs_prepare(int argc, wchar_t **argv, const wchar_t *data_dir)
{
    wchar_t data[XS_PATH], game[XS_PATH + 32], part[XS_PATH + 32], old[XS_PATH + 32], lock[XS_PATH + 32], why[300];
    const wchar_t *copy = arg_of(argc, argv, L"--game"), *key = arg_of(argc, argv, L"--key");
    int check = 0, clean = 0, code = 0;
    unsigned char *img = NULL;
    size_t in = 0;
    XsSource s;
    HANDLE held;
    for (int i = 1; i < argc; i++) check |= !wcscmp(argv[i], L"--check"), clean |= !wcscmp(argv[i], L"--clean");
    if (!check) {
        CreateDirectoryW(data_dir, NULL);
        if (!xs_path(data, data_dir) || !there(data)) return failed(L"The data folder could not be made. Is the port in a folder you can write to?");
        swprintf_s(game, XS_PATH + 32, L"%s\\game", data), swprintf_s(part, XS_PATH + 32, L"%s\\game.part", data);
        swprintf_s(old, XS_PATH + 32, L"%s\\game.old", data), swprintf_s(lock, XS_PATH + 32, L"%s\\setup.lock", data);
        /* held as long as this runs, however it ends */
        held = CreateFileW(lock, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, NULL);
        if (held == INVALID_HANDLE_VALUE) return failed(GetLastError() == ERROR_SHARING_VIOLATION ? L"The setup is already running." : L"The data folder cannot be written to.");
        if (there(old) && !there(game)) MoveFileW(old, game);   /* what a run stopped part way left */
        remove_tree(old), remove_tree(part);
        if (clean) return CloseHandle(held), 0;
        progress(0, L"Checking the files");
        if (whole(game)) return settings_whole(data), CloseHandle(held), xs_say(L"progress 1 Already built"), 0;
    }
    if (!copy) code = failed(L"The game is not set up. Give your copy of the Xbox 360 game: its disc image (.iso), or the folder with its default.xex.");
    else if (!xs_open(&s, copy, why, 300)) code = wrong(L"game", why, PORT_EXIT_DISC);
    else {
        if (!check) progress(0, L"Checking your copy of the game");
        if ((img = image_of(&s, key, check, &in, &code)) != NULL && !check) {
            code = build(&s, img, in, data, game, part, old);
            if (code) remove_tree(part);
            else settings_whole(data), xs_say(L"progress 1 Ready to play");
        }
        xs_close(&s);
        free(img);
    }
    if (!check) CloseHandle(held);
    return code;
}
#endif
