/* The install: checks the user's copy is this game, then writes a portable copy of the PC version into an empty folder:
 *   pmgaLauncher.exe, Start Game.bat, README.txt     the launcher (it finds bin\pmga2.exe: launcher.c pick_layout) and a plain start
 *   bin\    pmga2.exe, SDL3.dll, xma_decoder.dll, nvngx_dlss.dll, vcruntime140.dll (packed in the setup), image.bin (from the user's
 *           default.xex), and the user's own FFmpeg DLLs when they gave a folder (the game's music and voices; none are packed)
 *   game-data\   every file of the user's copy, as on the disc        data\   settings, saves and logs (empty at first)
 *   licenses\    the bundled DLLs' licences
 * Nothing of the game comes from the setup itself: image.bin and game-data come from the user's copy, and image.bin must have the SHA-1
 * of the image pmga2.exe was translated from (the pack's trailer), so another game or version is refused before anything is copied.
 * A failure or a cancel removes every file and folder this install made, in reverse order.
 * Nearest existing: DecompPipeline/port/base/install.c - the base's disc copy into a data folder for one port.exe; no Xbox 360 disc, no
 * packed files, no folder of its own to fill. */
#include "setup_install.h"
#include "setup_disc.h"
#include "setup_pack.h"
#include <bcrypt.h>
#include <shlobj.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

static const wchar_t *const k_ff[3] = {L"avcodec-62.dll", L"avutil-60.dll", L"swresample-6.dll"};

typedef struct {
    wchar_t root[MAX_PATH + 8];   /* \\?\ and the install folder */
    wchar_t **made;               /* every file and folder made, to remove on failure */
    int n, cap;
    const InstallJob *j;
    unsigned long long done, total;
} Ctx;

static void note(Ctx *c, const wchar_t *path)
{
    if (c->n == c->cap) {
        wchar_t **m = (wchar_t **)realloc(c->made, (size_t)(c->cap = c->cap ? c->cap * 2 : 4096) * sizeof *m);
        if (!m) return;
        c->made = m;
    }
    c->made[c->n++] = _wcsdup(path);
}

static void step(Ctx *c, unsigned long long add, const wchar_t *line)
{
    c->done += add;
    if (c->j->seen) c->j->seen(c->j->ctx, c->total ? (int)(c->done * 1000 / c->total) : 0, line);
}

static void full(const Ctx *c, const wchar_t *rel, wchar_t *out) { swprintf_s(out, 1100, L"%s\\%s", c->root, rel); }

/* Each folder of rel's path made (and noted) when missing */
static int dirs_for(Ctx *c, const wchar_t *rel, int last_too)
{
    wchar_t p[1100], *s;
    full(c, rel, p);
    for (s = p + wcslen(c->root) + 1; *s; s++) {
        if (*s != L'\\') continue;
        *s = 0;
        if (CreateDirectoryW(p, NULL)) note(c, p);
        else if (GetLastError() != ERROR_ALREADY_EXISTS) return 0;
        *s = L'\\';
    }
    if (last_too) {
        if (CreateDirectoryW(p, NULL)) note(c, p);
        else if (GetLastError() != ERROR_ALREADY_EXISTS) return 0;
    }
    return 1;
}

static HANDLE create(Ctx *c, const wchar_t *rel)
{
    wchar_t p[1100];
    HANDLE f;
    if (!dirs_for(c, rel, 0)) return INVALID_HANDLE_VALUE;
    full(c, rel, p);
    f = CreateFileW(p, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f != INVALID_HANDLE_VALUE) note(c, p);
    return f;
}

static int put(Ctx *c, const wchar_t *rel, const void *data, size_t n)
{
    HANDLE f = create(c, rel);
    DWORD w;
    int ok = f != INVALID_HANDLE_VALUE;
    while (ok && n) {
        DWORD k = n > (64u << 20) ? (64u << 20) : (DWORD)n;
        ok = WriteFile(f, data, k, &w, NULL) && w == k, data = (const char *)data + k, n -= k;
        step(c, k, NULL);
    }
    if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
    return ok;
}

static void undo(Ctx *c)
{
    for (int i = c->n - 1; i >= 0; i--) {
        DWORD a = GetFileAttributesW(c->made[i]);
        if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY)) RemoveDirectoryW(c->made[i]);
        else DeleteFileW(c->made[i]);
    }
}

int folder_empty(const wchar_t *dir)
{
    wchar_t pat[MAX_PATH + 4];
    WIN32_FIND_DATAW fd;
    HANDLE f;
    int empty = 1;
    swprintf_s(pat, MAX_PATH + 4, L"%s\\*", dir);
    if ((f = FindFirstFileW(pat, &fd)) == INVALID_HANDLE_VALUE) return 1;
    do empty = !wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..");
    while (empty && FindNextFileW(f, &fd));
    FindClose(f);
    return empty;
}

int ffmpeg_on_path(wchar_t *out, size_t cap)
{
    wchar_t p[MAX_PATH], *name;
    if (!SearchPathW(NULL, k_ff[0], NULL, MAX_PATH, p, &name)) return 0;
    *name = 0;
    for (int i = 1; i < 3; i++) {
        wchar_t q[MAX_PATH];
        swprintf_s(q, MAX_PATH, L"%s%s", p, k_ff[i]);
        if (GetFileAttributesW(q) == INVALID_FILE_ATTRIBUTES) return 0;
    }
    if (name > p) name[-1] = 0;
    wcsncpy_s(out, cap, p, _TRUNCATE);
    return 1;
}

unsigned long long install_need(void)
{
    Pack p;
    wchar_t why[256];
    unsigned long long n;
    if (!pack_open(&p, why, 256)) return 0;
    n = p.usize + (16ull << 20) + (4300ull << 20);   /* the port, the image, the game's files (4.1 GB on the disc) */
    pack_close(&p);
    return n;
}

static const char k_bat[] =
    "@echo off\r\n"
    "rem PAC-MAN and the Ghostly Adventures 2, PC version (a portable install made by pmga2_setup). pmgaLauncher.exe sets the graphics\r\n"
    "rem first; this starts the game straight away with the settings in data\\settings.txt. Arguments given to this file are passed on.\r\n"
    "cd /d \"%~dp0bin\"\r\n"
    "start \"PAC-MAN and the Ghostly Adventures 2\" /min \"%~dp0bin\\pmga2.exe\" --image \"%~dp0bin\\image.bin\" --entry 822f7078 --game-dir \"%~dp0game-data\" --data-directory \"%~dp0data\" %*\r\n";

int setup_has_key(void)   /* a public build has none (build_setup.py --no-key): it takes only a decrypted default.xex */
{
    static int has = -1;
    Pack p;
    wchar_t why[256];
    if (has < 0 && (has = pack_open(&p, why, 256)) != 0) has = p.has_key, pack_close(&p);
    return has;
}

static const char k_readme[] =
    "PAC-MAN and the Ghostly Adventures 2 - PC version (portable)\r\n\r\n"
    "Start pmgaLauncher.exe to choose the display, resolution and graphics, then press Play.\r\n"
    "Start Game.bat starts the game with the last settings.\r\n\r\n"
    "This folder can be moved or copied anywhere. Settings, saves and logs are kept in data\\.\r\n"
    "game-data\\ and bin\\image.bin were made from your own copy of the game by the setup program.\r\n"
    "Licences of the included libraries are in licenses\\.\r\n";

int install_run(const InstallJob *j, wchar_t *why, size_t cap)
{
    Ctx c;
    Pack pk;
    Source s;
    const SrcEntry *xe;
    unsigned char *x = NULL, *img = NULL, sha[20];
    size_t in = 0;
    wchar_t fullp[MAX_PATH];
    ULARGE_INTEGER freeb;
    unsigned long long ffbytes = 0;
    int ok = 0, have_ff = j->ffmpeg && j->ffmpeg[0];
    memset(&c, 0, sizeof c), c.j = j, why[0] = 0;
    if (!pack_open(&pk, why, cap)) return 1;
    if (!src_open(&s, j->src, why, cap)) return pack_close(&pk), 1;
    if (j->seen) j->seen(j->ctx, 0, L"Checking your copy of the game...");
    if (!(xe = src_find(&s, L"default.xex")) || xe->size > (256u << 20)) { swprintf_s(why, cap, L"Your copy has no default.xex at its top: it is not an Xbox 360 game disc."); goto out; }
    if (!(x = (unsigned char *)malloc((size_t)xe->size + 1)) || !src_read(&s, xe, 0, x, (DWORD)xe->size)) { swprintf_s(why, cap, L"default.xex could not be read from your copy."); goto out; }
    if (!(img = xex_image(x, (size_t)xe->size, pk.has_key ? pk.title_key : NULL, &in, why, cap))) goto out;
    if (!sha_of(BCRYPT_SHA1_ALGORITHM, img, in, sha, 20) || memcmp(sha, pk.image_sha1, 20)) {
        swprintf_s(why, cap, L"This copy is not PAC-MAN and the Ghostly Adventures 2 for Xbox 360, or it is another version of it than the one this PC version was made from.");
        goto out;
    }
    if (have_ff)
        for (int i = 0; i < 3; i++) {
            wchar_t q[MAX_PATH];
            WIN32_FILE_ATTRIBUTE_DATA a;
            swprintf_s(q, MAX_PATH, L"%s\\%s", j->ffmpeg, k_ff[i]);
            if (!GetFileAttributesExW(q, GetFileExInfoStandard, &a)) { swprintf_s(why, cap, L"The FFmpeg folder has no %s.", k_ff[i]); goto out; }
            ffbytes += (unsigned long long)a.nFileSizeHigh << 32 | a.nFileSizeLow;
        }
    if (!GetFullPathNameW(j->dir, MAX_PATH, fullp, NULL)) { swprintf_s(why, cap, L"The install folder's name is not usable."); goto out; }
    if (!folder_empty(fullp)) { swprintf_s(why, cap, L"The install folder is not empty. Choose an empty or new folder."); goto out; }
    if (SHCreateDirectoryExW(NULL, fullp, NULL) == ERROR_SUCCESS) note(&c, fullp);
    else if (GetFileAttributesW(fullp) == INVALID_FILE_ATTRIBUTES) { swprintf_s(why, cap, L"The install folder could not be made."); goto out; }
    swprintf_s(c.root, MAX_PATH + 8, fullp[0] == L'\\' && fullp[1] == L'\\' ? L"%s" : L"\\\\?\\%s", fullp);
    c.total = pk.usize + in + s.bytes + ffbytes;
    if (GetDiskFreeSpaceExW(fullp, &freeb, NULL, NULL) && freeb.QuadPart < c.total + (256ull << 20)) {
        swprintf_s(why, cap, L"Not enough free space: the install needs %.1f GB on that drive and %.1f GB is free.", (double)(c.total + (256ull << 20)) / 1e9, (double)freeb.QuadPart / 1e9);
        goto out;
    }
    for (unsigned i = 0; i < pk.n; i++) {   /* the port's own files */
        unsigned char *u;
        wchar_t line[200];
        swprintf_s(line, 200, L"Writing %s...", pk.e[i].name);
        step(&c, 0, line);
        if (!(u = pack_read(&pk, i, why, cap))) goto out;
        ok = put(&c, pk.e[i].name, u, (size_t)pk.e[i].usize);
        free(u);
        if (!ok) { swprintf_s(why, cap, L"%s could not be written (Windows error %lu).", pk.e[i].name, GetLastError()); goto out; }
        ok = 0;
        if (*j->cancel) goto out;
    }
    step(&c, 0, L"Writing the game's code (bin\\image.bin)...");
    if (!put(&c, L"bin\\image.bin", img, in)) { swprintf_s(why, cap, L"bin\\image.bin could not be written (Windows error %lu).", GetLastError()); goto out; }
    for (int i = 0; have_ff && i < 3; i++) {
        wchar_t q[MAX_PATH], rel[64];
        size_t n;
        unsigned char *b;
        HANDLE f;
        LARGE_INTEGER sz;
        DWORD got = 0;
        swprintf_s(q, MAX_PATH, L"%s\\%s", j->ffmpeg, k_ff[i]), swprintf_s(rel, 64, L"bin\\%s", k_ff[i]);
        step(&c, 0, L"Copying your FFmpeg...");
        f = CreateFileW(q, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
        if (f == INVALID_HANDLE_VALUE || !GetFileSizeEx(f, &sz) || !(b = (unsigned char *)malloc((size_t)(n = (size_t)sz.QuadPart) + 1)) ||
            !ReadFile(f, b, (DWORD)n, &got, NULL) || got != n) {
            if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
            swprintf_s(why, cap, L"%s could not be read.", q);
            goto out;
        }
        CloseHandle(f);
        ok = put(&c, rel, b, n);
        free(b);
        if (!ok) { swprintf_s(why, cap, L"%s could not be written.", rel); goto out; }
        ok = 0;
    }
    {   /* the game's files */
        unsigned char *buf = (unsigned char *)malloc(8u << 20);
        if (!buf) { swprintf_s(why, cap, L"Out of memory."); goto out; }
        for (int i = 0; i < s.n && !*j->cancel; i++) {
            wchar_t rel[600], line[600];
            HANDLE f;
            swprintf_s(rel, 600, L"game-data\\%s", s.e[i].path);
            if (s.e[i].dir) {
                if (!dirs_for(&c, rel, 1)) { swprintf_s(why, cap, L"%s could not be made.", rel); break; }
                continue;
            }
            swprintf_s(line, 600, L"Copying %s...", s.e[i].path);
            step(&c, 0, line);
            if ((f = create(&c, rel)) == INVALID_HANDLE_VALUE) { swprintf_s(why, cap, L"%s could not be written (Windows error %lu).", rel, GetLastError()); break; }
            for (unsigned long long at = 0; at < s.e[i].size && !why[0] && !*j->cancel;) {
                DWORD k = (DWORD)min(s.e[i].size - at, 8ull << 20), w;
                if (!src_read(&s, &s.e[i], at, buf, k)) swprintf_s(why, cap, L"%s could not be read from your copy (a damaged disc image?).", s.e[i].path);
                else if (!WriteFile(f, buf, k, &w, NULL) || w != k) swprintf_s(why, cap, L"%s could not be written (Windows error %lu).", rel, GetLastError());
                at += k;
                step(&c, k, NULL);
            }
            CloseHandle(f);
            if (why[0]) break;
        }
        free(buf);
        if (why[0] || *j->cancel) goto out;
    }
    if (!dirs_for(&c, L"data", 1) || !put(&c, L"Start Game.bat", k_bat, sizeof k_bat - 1) || !put(&c, L"README.txt", k_readme, sizeof k_readme - 1)) {
        swprintf_s(why, cap, L"The last files could not be written.");
        goto out;
    }
    step(&c, 0, L"Installed.");
    ok = 1;
out:
    if (!ok) {
        if (!why[0]) swprintf_s(why, cap, L"Cancelled.");
        undo(&c);
    }
    for (int i = 0; i < c.n; i++) free(c.made[i]);
    free(c.made), free(x), free(img);
    src_close(&s), pack_close(&pk);
    return ok ? 0 : 1;
}
