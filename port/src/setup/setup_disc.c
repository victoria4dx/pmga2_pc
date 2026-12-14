/* The user's copy of the game for the setup program: an Xbox 360 disc image (XDVDFS) or an extracted folder, and default.xex turned into
 * the image the port loads. Ported from DecompPipeline's own readers, targets/xbox360_ppc/tools/xiso.py (the disc) and xex.py (extract:
 * the image and its imports resolved), so the bytes are the same as the project's decomp\image.bin; setup.c checks them by SHA-1.
 * Names on a disc are checked before they become paths: none may climb out of the install folder or hold a character Windows refuses.
 * Nearest existing: DecompPipeline/port/base/install.c - it copies a Dreamcast disc's files into the data folder; it cannot read XDVDFS
 * or an XEX, and the setup program has no Python to run xiso.py and xex.py. */
#include "setup_disc.h"
#include <bcrypt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define SECTOR 2048ull
static const unsigned long long k_parts[] = {0, 0x18300000ull, 0x0FD90000ull, 0x02080000ull};   /* bare XISO, XGD1, XGD2, XGD3 */

static int add(Source *s, const wchar_t *path, unsigned long long size, unsigned long long off, int dir)
{
    if (s->n == s->cap) {
        int cap = s->cap ? s->cap * 2 : 1024;
        SrcEntry *e = (SrcEntry *)realloc(s->e, (size_t)cap * sizeof *e);
        if (!e) return 0;
        s->e = e, s->cap = cap;
    }
    wcsncpy_s(s->e[s->n].path, 520, path, _TRUNCATE);
    s->e[s->n].size = size, s->e[s->n].off = off, s->e[s->n].dir = dir, s->n++;
    if (!dir) s->bytes += size;
    return 1;
}

static int read_abs(HANDLE h, unsigned long long off, void *buf, DWORD n)
{
    LARGE_INTEGER li;
    DWORD got = 0;
    li.QuadPart = (LONGLONG)off;
    return SetFilePointerEx(h, li, NULL, FILE_BEGIN) && ReadFile(h, buf, n, &got, NULL) && got == n;
}

static int safe_name(const char *p, int n)
{
    if (n <= 0 || (n == 1 && p[0] == '.') || (n == 2 && p[0] == '.' && p[1] == '.')) return 0;
    for (int i = 0; i < n; i++)
        if ((unsigned char)p[i] < 32 || (unsigned char)p[i] > 126 || strchr("\\/:*?\"<>|", p[i])) return 0;
    return 1;
}

/* One directory's binary tree, depth first; its subdirectories after their own entry (xiso.py's entries()) */
static int walk(Source *s, unsigned long long sector, unsigned long long size, const wchar_t *prefix, int depth, wchar_t *why, size_t cap)
{
    unsigned char *t;
    unsigned char *seen;
    unsigned *stack;
    int sp = 0, ok = 1;
    if (!size) return 1;
    if (size > (64u << 20) || depth > 32) return swprintf_s(why, cap, L"The disc's folder tree is damaged."), 0;
    t = (unsigned char *)malloc((size_t)size), seen = (unsigned char *)calloc((size_t)size / 4 + 1, 1), stack = (unsigned *)malloc(((size_t)size / 4 + 2) * sizeof *stack);
    if (!t || !seen || !stack) { free(t), free(seen), free(stack); return swprintf_s(why, cap, L"Out of memory."), 0; }
    if (!read_abs(s->h, s->base + sector * SECTOR, t, (DWORD)size)) { ok = 0, swprintf_s(why, cap, L"The disc image could not be read."); goto done; }
    stack[sp++] = 0;
    while (sp && ok) {
        unsigned off = stack[--sp], left, right, start, length, attr, nlen;
        wchar_t path[520];
        if (off + 14 > size || seen[off / 4]) continue;
        seen[off / 4] = 1;
        left = t[off] | t[off + 1] << 8, right = t[off + 2] | t[off + 3] << 8;
        if (left == 0xFFFF) continue;   /* sector padding */
        start = t[off + 4] | t[off + 5] << 8 | t[off + 6] << 16 | (unsigned)t[off + 7] << 24;
        length = t[off + 8] | t[off + 9] << 8 | t[off + 10] << 16 | (unsigned)t[off + 11] << 24;
        attr = t[off + 12], nlen = t[off + 13];
        if (off + 14 + nlen > size || !safe_name((const char *)t + off + 14, (int)nlen)) { ok = 0, swprintf_s(why, cap, L"The disc holds a file name that cannot be used."); break; }
        swprintf_s(path, 520, L"%s%.*hs", prefix, (int)nlen, (const char *)t + off + 14);
        if (!add(s, path, attr & 0x10 ? 0 : length, s->base + start * SECTOR, (attr & 0x10) != 0)) { ok = 0, swprintf_s(why, cap, L"Out of memory."); break; }
        if (attr & 0x10) {
            wcscat_s(path, 520, L"\\");
            ok = walk(s, start, length, path, depth + 1, why, cap);
        }
        if (right) stack[sp++] = 4 * right;
        if (left) stack[sp++] = 4 * left;
    }
done:
    free(t), free(seen), free(stack);
    return ok;
}

static int walk_folder(Source *s, const wchar_t *rel, int depth, wchar_t *why, size_t cap)
{
    wchar_t pat[MAX_PATH * 2];
    WIN32_FIND_DATAW fd;
    HANDLE f;
    int ok = 1;
    if (depth > 32) return 1;
    swprintf_s(pat, MAX_PATH * 2, L"%s\\%s%s*", s->top, rel, rel[0] ? L"\\" : L"");
    if ((f = FindFirstFileW(pat, &fd)) == INVALID_HANDLE_VALUE) return 1;
    do {
        wchar_t p[520];
        if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..") || (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) continue;
        swprintf_s(p, 520, L"%s%s%s", rel, rel[0] ? L"\\" : L"", fd.cFileName);
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ok = add(s, p, 0, 0, 1) && walk_folder(s, p, depth + 1, why, cap);
        else ok = add(s, p, (unsigned long long)fd.nFileSizeHigh << 32 | fd.nFileSizeLow, 0, 0);
    } while (ok && FindNextFileW(f, &fd));
    FindClose(f);
    if (!ok && !why[0]) swprintf_s(why, cap, L"Out of memory.");
    return ok;
}

int src_open(Source *s, const wchar_t *path, wchar_t *why, size_t cap)
{
    const wchar_t *slash = wcsrchr(path, L'\\');
    memset(s, 0, sizeof *s);
    s->h = INVALID_HANDLE_VALUE, why[0] = 0;
    if (slash && !_wcsicmp(slash + 1, L"default.xex")) {   /* an extracted copy: everything in default.xex's folder */
        wcsncpy_s(s->top, MAX_PATH, path, (size_t)(slash - path));
        if (!walk_folder(s, L"", 0, why, cap)) return src_close(s), 0;
        return 1;
    }
    s->h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    if (s->h == INVALID_HANDLE_VALUE) return swprintf_s(why, cap, L"The file could not be opened (Windows error %lu).", GetLastError()), 0;
    for (int i = 0; i < 4; i++) {
        unsigned char vd[2048];
        if (read_abs(s->h, k_parts[i] + 32 * SECTOR, vd, sizeof vd) && !memcmp(vd, "MICROSOFT*XBOX*MEDIA", 20) && !memcmp(vd + 0x7EC, "MICROSOFT*XBOX*MEDIA", 20)) {
            unsigned rs = vd[20] | vd[21] << 8 | vd[22] << 16 | (unsigned)vd[23] << 24, rz = vd[24] | vd[25] << 8 | vd[26] << 16 | (unsigned)vd[27] << 24;
            s->base = k_parts[i];
            if (!walk(s, rs, rz, L"", 0, why, cap)) return src_close(s), 0;
            return 1;
        }
    }
    swprintf_s(why, cap, L"This is not an Xbox 360 disc image (no XDVDFS volume found).");
    return src_close(s), 0;
}

void src_close(Source *s)
{
    if (s->h != INVALID_HANDLE_VALUE) CloseHandle(s->h);
    free(s->e);
    s->h = INVALID_HANDLE_VALUE, s->e = NULL, s->n = s->cap = 0;
}

int src_read(Source *s, const SrcEntry *e, unsigned long long at, void *buf, DWORD n)
{
    if (at + n > e->size) return 0;
    if (s->h != INVALID_HANDLE_VALUE) return read_abs(s->h, e->off + at, buf, n);
    {
        wchar_t p[MAX_PATH * 2];
        HANDLE f;
        int ok;
        static wchar_t open_path[MAX_PATH * 2];
        static HANDLE open_h = INVALID_HANDLE_VALUE;   /* the file being copied stays open between chunks */
        swprintf_s(p, MAX_PATH * 2, L"%s\\%s", s->top, e->path);
        if (open_h == INVALID_HANDLE_VALUE || wcscmp(open_path, p)) {
            if (open_h != INVALID_HANDLE_VALUE) CloseHandle(open_h);
            open_h = CreateFileW(p, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
            wcscpy_s(open_path, MAX_PATH * 2, p);
        }
        f = open_h;
        ok = f != INVALID_HANDLE_VALUE && read_abs(f, at, buf, n);
        if (at + n == e->size && open_h != INVALID_HANDLE_VALUE) CloseHandle(open_h), open_h = INVALID_HANDLE_VALUE, open_path[0] = 0;
        return ok;
    }
}

const SrcEntry *src_find(const Source *s, const wchar_t *name)
{
    for (int i = 0; i < s->n; i++)
        if (!s->e[i].dir && !_wcsicmp(s->e[i].path, name)) return &s->e[i];
    return NULL;
}

/* ---- default.xex (xex.py) ---- */
static unsigned be32(const unsigned char *p) { return (unsigned)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static unsigned be16(const unsigned char *p) { return (unsigned)p[0] << 8 | p[1]; }

#define H_FILE_FORMAT 0x000003FFu
#define H_DELTA_PATCH 0x000005FFu
#define H_IMPORT_LIBRARIES 0x000103FFu
#define KERNEL_VARS 0x7FFF8000u

typedef struct { unsigned ord, slot, thunk; } Imp;

/* An encrypted payload decrypted with the title key (xex.py payload(): AES-128-CBC, IV zero, whole blocks only), as a copy of the file
 * with the payload replaced; NULL when it cannot be */
static unsigned char *decrypt(const unsigned char *x, size_t n, unsigned pe, const unsigned char *key)
{
    BCRYPT_ALG_HANDLE a;
    BCRYPT_KEY_HANDLE k;
    unsigned char *out = (unsigned char *)malloc(n), iv[16] = {0};
    ULONG got = 0, len = (ULONG)((n - pe) & ~(size_t)15);
    int ok = 0;
    if (!out || BCryptOpenAlgorithmProvider(&a, BCRYPT_AES_ALGORITHM, NULL, 0) < 0) return free(out), NULL;
    if (BCryptSetProperty(a, BCRYPT_CHAINING_MODE, (PUCHAR)BCRYPT_CHAIN_MODE_CBC, sizeof BCRYPT_CHAIN_MODE_CBC, 0) >= 0 &&
        BCryptGenerateSymmetricKey(a, &k, NULL, 0, (PUCHAR)key, 16, 0) >= 0) {
        memcpy(out, x, n);
        ok = BCryptDecrypt(k, (PUCHAR)x + pe, len, NULL, iv, 16, out + pe, len, &got, 0) >= 0 && got == len;
        BCryptDestroyKey(k);
    }
    BCryptCloseAlgorithmProvider(a, 0);
    if (!ok) free(out), out = NULL;
    return out;
}

unsigned char *xex_image(const unsigned char *x, size_t n, const unsigned char *key, size_t *out_n, wchar_t *why, size_t cap)
{
    unsigned char *plain = NULL;
    unsigned pe, sec, count, ff = 0, imp = 0, isize, base, enc, comp, k = 0;
    unsigned char *img;
    size_t pos, at = 0;
    if (n < 0x18 || memcmp(x, "XEX2", 4)) return swprintf_s(why, cap, L"default.xex is not an Xbox 360 executable."), NULL;
    pe = be32(x + 8), sec = be32(x + 0x10), count = be32(x + 0x14);
    if (0x18 + (size_t)count * 8 > n || (size_t)sec + 0x184 > n || pe > n) return swprintf_s(why, cap, L"default.xex is damaged."), NULL;
    for (unsigned i = 0; i < count; i++) {
        unsigned hk = be32(x + 0x18 + 8 * i), val = be32(x + 0x1C + 8 * i);
        if (hk == H_DELTA_PATCH) return swprintf_s(why, cap, L"default.xex is an update patch, not the game."), NULL;
        if (hk == H_FILE_FORMAT) ff = val;
        if (hk == H_IMPORT_LIBRARIES) imp = val;
    }
    isize = be32(x + sec + 4), base = be32(x + sec + 0x110);
    if (!ff || (size_t)ff + 8 > n || isize == 0 || isize > (256u << 20)) return swprintf_s(why, cap, L"default.xex is damaged."), NULL;
    enc = be16(x + ff + 4), comp = be16(x + ff + 6);
    if (enc == 1 && !key) return swprintf_s(why, cap, L"This default.xex is encrypted, and this setup was built without the key for it. Use an extracted copy whose default.xex is decrypted."), NULL;
    if (enc > 1 || (comp != 0 && comp != 1)) return swprintf_s(why, cap, L"This default.xex is packed in a way this setup does not read (another version of the game?)."), NULL;
    if (enc == 1) {
        if (!(plain = decrypt(x, n, pe, key))) return swprintf_s(why, cap, L"default.xex could not be decrypted."), NULL;
        x = plain, n = pe + ((n - pe) & ~(size_t)15);   /* the payload's whole blocks, as xex.py keeps them */
    }
    if (!(img = (unsigned char *)calloc(isize, 1))) return free(plain), swprintf_s(why, cap, L"Out of memory."), NULL;
    pos = pe;
    if (comp == 0) memcpy(img, x + pe, n - pe < isize ? n - pe : isize);
    else
        for (unsigned o = ff + 8, end = ff + be32(x + ff); o + 8 <= end && o + 8 <= n; o += 8) {   /* runs of data, then runs of zeros */
            unsigned dsz = be32(x + o), zsz = be32(x + o + 4);
            if (pos + dsz > n) { free(img); free(plain); return swprintf_s(why, cap, L"default.xex is cut short (a damaged copy?)."), NULL; }
            if (at < isize) memcpy(img + at, x + pos, at + dsz <= isize ? dsz : isize - at);
            pos += dsz, at += (size_t)dsz + zsz;
        }
    if (img[0] != 'M' || img[1] != 'Z') { free(img); free(plain); return swprintf_s(why, cap, L"default.xex did not unpack to a program (a damaged copy?)."), NULL; }
    if (imp && (size_t)imp + 12 <= n) {   /* imports: variables get kernel blocks, functions their thunks (resolve_imports) */
        const unsigned char *b = x + imp;
        unsigned total = be32(b), strsz = be32(b + 4), libs = be32(b + 8), o = 12 + strsz;
        for (unsigned l = 0; l < libs && o + 0x28 <= total && imp + total <= n; l++) {
            unsigned size = be32(b + o), nr = be16(b + o + 0x26), ni = 0;
            Imp *e = (Imp *)calloc(nr ? nr : 1, sizeof *e);
            if (!e || o + 0x28 + 4 * nr > total) { free(e); free(img); free(plain); return swprintf_s(why, cap, L"default.xex's import table is damaged."), NULL; }
            for (unsigned r = 0; r < nr; r++) {
                unsigned addr = be32(b + o + 0x28 + 4 * r), v, kind, ord, j;
                if (addr < base || addr - base + 4 > isize) { free(e); free(img); free(plain); return swprintf_s(why, cap, L"default.xex's import table is damaged."), NULL; }
                v = be32(img + addr - base), kind = v >> 24, ord = v & 0xFFFF;
                for (j = 0; j < ni && e[j].ord != ord; j++) {}
                if (j == ni) e[ni].ord = ord, e[ni].slot = e[ni].thunk = 0, ni++;
                if (kind == 0) e[j].slot = addr;
                else if (kind == 1) e[j].thunk = addr;
                else { free(e); free(img); free(plain); return swprintf_s(why, cap, L"default.xex's import table is damaged."), NULL; }
            }
            for (unsigned j = 0; j < ni; j++) {
                unsigned v;
                if (!e[j].slot) continue;
                v = e[j].thunk ? e[j].thunk : KERNEL_VARS + 0x100u * k++;
                img[e[j].slot - base] = (unsigned char)(v >> 24), img[e[j].slot - base + 1] = (unsigned char)(v >> 16);
                img[e[j].slot - base + 2] = (unsigned char)(v >> 8), img[e[j].slot - base + 3] = (unsigned char)v;
            }
            free(e);
            o += size ? size : total;
        }
    }
    free(plain);
    *out_n = isize;
    return img;
}
