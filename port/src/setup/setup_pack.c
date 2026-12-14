/* The port's own files (pmga2.exe, its DLLs, the launcher, licences) packed onto the end of the setup program, so the setup is one file.
 * Layout after the program's own bytes: each file compressed with Windows' LZMS (compressapi.h, Cabinet.dll: nothing to ship), then an
 * index (per file: a UTF-16 name, offset, packed and unpacked sizes, SHA-256 of the unpacked bytes), then a 48-byte trailer (the index's
 * offset, size and count, the SHA-1 of the game image this pmga2.exe was translated from, this game's default.xex key, "PMGA2PK2").
 * build_setup.py runs --pack.
 * Nearest existing: none in DecompPipeline or the project packs files into an exe; a zip would need a decoder in the setup or a library. */
#include "setup_pack.h"
#include <bcrypt.h>
#include <compressapi.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define MAGIC "PMGA2PK2"
#pragma pack(push, 1)
typedef struct { unsigned long long index_off; unsigned index_size, count; unsigned char image_sha1[20], title_key[16], has_key, pad[3]; char magic[8]; } Trailer;
#pragma pack(pop)

int sha_of(LPCWSTR alg, const void *data, size_t n, unsigned char *out, ULONG outn)
{
    BCRYPT_ALG_HANDLE a;
    BCRYPT_HASH_HANDLE h;
    int ok = 0;
    if (BCryptOpenAlgorithmProvider(&a, alg, NULL, 0) < 0) return 0;
    if (BCryptCreateHash(a, &h, NULL, 0, NULL, 0, 0) >= 0) {
        const unsigned char *p = (const unsigned char *)data;
        ok = 1;
        while (n && ok) {   /* in pieces: BCryptHashData takes a ULONG */
            ULONG k = n > (1u << 30) ? (1u << 30) : (ULONG)n;
            ok = BCryptHashData(h, (PUCHAR)p, k, 0) >= 0, p += k, n -= k;
        }
        ok = ok && BCryptFinishHash(h, out, outn, 0) >= 0;
        BCryptDestroyHash(h);
    }
    BCryptCloseAlgorithmProvider(a, 0);
    return ok;
}

static unsigned char *read_all(const wchar_t *path, size_t *n)
{
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    LARGE_INTEGER sz;
    unsigned char *b = NULL;
    DWORD got;
    size_t done = 0;
    if (f == INVALID_HANDLE_VALUE) return NULL;
    if (GetFileSizeEx(f, &sz) && (b = (unsigned char *)malloc((size_t)sz.QuadPart + 1)) != NULL)
        while (done < (size_t)sz.QuadPart && ReadFile(f, b + done, (DWORD)min((size_t)sz.QuadPart - done, 1u << 30), &got, NULL) && got) done += got;
    CloseHandle(f);
    if (b && done != (size_t)sz.QuadPart) free(b), b = NULL;
    *n = done;
    return b;
}

static int write_all(HANDLE f, const void *p, size_t n)
{
    DWORD put;
    while (n) {
        DWORD k = n > (1u << 30) ? (1u << 30) : (DWORD)n;
        if (!WriteFile(f, p, k, &put, NULL) || put != k) return 0;
        p = (const char *)p + k, n -= k;
    }
    return 1;
}

int pack_write(const wchar_t *out, const wchar_t *sha1_hex, int n, wchar_t **pairs, FILE *log)
{
    wchar_t self[MAX_PATH];
    size_t sn, ilen = 0, icap = 1 << 16;
    unsigned char *stub, *index = (unsigned char *)malloc(icap);
    unsigned long long at;
    COMPRESSOR_HANDLE c;
    HANDLE f;
    Trailer t;
    memset(&t, 0, sizeof t);
    GetModuleFileNameW(NULL, self, MAX_PATH);
    if (!index || !(stub = read_all(self, &sn)) || wcslen(sha1_hex) != 40) return fprintf(log, "pack: no stub or a bad image SHA-1\n"), 1;
    for (int i = 0; i < 20; i++) swscanf_s(sha1_hex + 2 * i, L"%2hhx", &t.image_sha1[i]);
    {
        wchar_t k[64];
        if (GetEnvironmentVariableW(L"PMGA2_TITLE_KEY", k, 64) == 32) {
            for (int i = 0; i < 16; i++) swscanf_s(k + 2 * i, L"%2hhx", &t.title_key[i]);
            t.has_key = 1;
        }
        SecureZeroMemory(k, sizeof k);
    }
    if (!CreateCompressor(COMPRESS_ALGORITHM_LZMS, NULL, &c)) return fprintf(log, "pack: no LZMS compressor\n"), 1;
    f = CreateFileW(out, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (f == INVALID_HANDLE_VALUE || !write_all(f, stub, sn)) return fprintf(log, "pack: cannot write %ls\n", out), 1;
    at = sn;
    for (int i = 0; i < n; i++) {
        wchar_t *eq = wcschr(pairs[i], L'=');
        size_t un, cn = 0;
        unsigned char *u, *cb, sha[32];
        unsigned short nl;
        if (!eq || (nl = (unsigned short)(eq - pairs[i])) >= 128 || !(u = read_all(eq + 1, &un))) return fprintf(log, "pack: cannot read %ls\n", pairs[i]), CloseHandle(f), 1;
        sha_of(BCRYPT_SHA256_ALGORITHM, u, un, sha, 32);
        Compress(c, u, un, NULL, 0, &cn);
        if (!(cb = (unsigned char *)malloc(cn ? cn : 1)) || !Compress(c, u, un, cb, cn, &cn) || !write_all(f, cb, cn))
            return fprintf(log, "pack: cannot pack %ls (%lu)\n", pairs[i], GetLastError()), CloseHandle(f), 1;
        if (ilen + 2 + nl * 2 + 56 > icap) index = (unsigned char *)realloc(index, icap *= 2);
        memcpy(index + ilen, &nl, 2), memcpy(index + ilen + 2, pairs[i], nl * 2u), ilen += 2 + nl * 2u;
        memcpy(index + ilen, &at, 8), memcpy(index + ilen + 8, &cn, 8), memcpy(index + ilen + 16, &un, 8), memcpy(index + ilen + 24, sha, 32), ilen += 56;
        fprintf(log, "pack: %.*ls %zu -> %zu bytes\n", (int)nl, pairs[i], un, cn);
        at += cn, t.count++;
        free(u), free(cb);
    }
    t.index_off = at, t.index_size = (unsigned)ilen;
    memcpy(t.magic, MAGIC, 8);
    if (!write_all(f, index, ilen) || !write_all(f, &t, sizeof t)) return fprintf(log, "pack: cannot write the index\n"), CloseHandle(f), 1;
    CloseHandle(f), CloseCompressor(c);
    fprintf(log, "pack: wrote %ls: %u files, %llu bytes, %s\n", out, t.count, at + ilen + sizeof t, t.has_key ? "with the title key" : "no title key");
    return 0;
}

int pack_open(Pack *p, wchar_t *why, size_t cap)
{
    wchar_t self[MAX_PATH];
    LARGE_INTEGER sz, li;
    Trailer t;
    DWORD got;
    unsigned char *ix;
    size_t o = 0;
    memset(p, 0, sizeof *p);
    GetModuleFileNameW(NULL, self, MAX_PATH);
    p->h = CreateFileW(self, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (p->h == INVALID_HANDLE_VALUE || !GetFileSizeEx(p->h, &sz) || sz.QuadPart < (LONGLONG)sizeof t) return swprintf_s(why, cap, L"The setup program cannot read itself."), 0;
    li.QuadPart = sz.QuadPart - (LONGLONG)sizeof t;
    if (!SetFilePointerEx(p->h, li, NULL, FILE_BEGIN) || !ReadFile(p->h, &t, sizeof t, &got, NULL) || got != sizeof t || memcmp(t.magic, MAGIC, 8) ||
        t.index_off + t.index_size + sizeof t != (unsigned long long)sz.QuadPart || t.index_size > (16u << 20))
        return swprintf_s(why, cap, L"This setup program carries no game files (a bare build, or a damaged download)."), 0;
    ix = (unsigned char *)malloc(t.index_size), p->e = (PackEntry *)calloc(t.count ? t.count : 1, sizeof *p->e);
    li.QuadPart = (LONGLONG)t.index_off;
    if (!ix || !p->e || !SetFilePointerEx(p->h, li, NULL, FILE_BEGIN) || !ReadFile(p->h, ix, t.index_size, &got, NULL) || got != t.index_size)
        return free(ix), swprintf_s(why, cap, L"The setup program is damaged."), 0;
    for (unsigned i = 0; i < t.count; i++) {
        unsigned short nl;
        if (o + 2 > t.index_size) break;
        memcpy(&nl, ix + o, 2);
        if (nl >= 128 || o + 2 + nl * 2u + 56 > t.index_size) break;
        memcpy(p->e[i].name, ix + o + 2, nl * 2u), p->e[i].name[nl] = 0, o += 2 + nl * 2u;
        memcpy(&p->e[i].off, ix + o, 8), memcpy(&p->e[i].csize, ix + o + 8, 8), memcpy(&p->e[i].usize, ix + o + 16, 8), memcpy(p->e[i].sha256, ix + o + 24, 32), o += 56;
        if (wcsstr(p->e[i].name, L"..") || p->e[i].name[0] == L'\\' || wcschr(p->e[i].name, L':')) break;
        p->usize += p->e[i].usize, p->n++;
    }
    free(ix);
    memcpy(p->image_sha1, t.image_sha1, 20), memcpy(p->title_key, t.title_key, 16), p->has_key = t.has_key;
    if (p->n != t.count) return swprintf_s(why, cap, L"The setup program is damaged."), 0;
    return 1;
}

unsigned char *pack_read(Pack *p, unsigned i, wchar_t *why, size_t cap)
{
    unsigned char *cb = (unsigned char *)malloc((size_t)p->e[i].csize + 1), *u = (unsigned char *)malloc((size_t)p->e[i].usize + 1), sha[32];
    DECOMPRESSOR_HANDLE d;
    LARGE_INTEGER li;
    DWORD got;
    size_t done = 0, un = 0;
    li.QuadPart = (LONGLONG)p->e[i].off;
    if (!cb || !u) return free(cb), free(u), swprintf_s(why, cap, L"Out of memory."), NULL;
    SetFilePointerEx(p->h, li, NULL, FILE_BEGIN);
    while (done < p->e[i].csize && ReadFile(p->h, cb + done, (DWORD)min((size_t)p->e[i].csize - done, 1u << 30), &got, NULL) && got) done += got;
    if (done == p->e[i].csize && CreateDecompressor(COMPRESS_ALGORITHM_LZMS, NULL, &d)) {
        if (!Decompress(d, cb, done, u, (size_t)p->e[i].usize, &un)) un = (size_t)-1;
        CloseDecompressor(d);
    }
    free(cb);
    if (un != p->e[i].usize || !sha_of(BCRYPT_SHA256_ALGORITHM, u, un, sha, 32) || memcmp(sha, p->e[i].sha256, 32))
        return free(u), swprintf_s(why, cap, L"The setup program is damaged (%ls did not unpack correctly). Download it again.", p->e[i].name), NULL;
    return u;
}

void pack_close(Pack *p)
{
    if (p->h && p->h != INVALID_HANDLE_VALUE) CloseHandle(p->h);
    free(p->e);
    memset(p, 0, sizeof *p);
}
