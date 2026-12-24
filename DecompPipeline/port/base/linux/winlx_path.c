/* Windows file calls for the Linux build, the names, folders and disk room (include/windows.h): the rest of winlx_file.c.
 * Nearest existing: winlx_file.c - split for length only. */
#include <windows.h>
#include <unistd.h>
#include <sys/statvfs.h>
#include "winlx.h"

int MultiByteToWideChar(UINT cp, DWORD flags, const char *s, int n, wchar_t *w, int cap)
{
    const unsigned char *p = (const unsigned char *)s, *end = p + (n < 0 ? strlen(s) + 1 : (size_t)n);
    int k = 0;
    (void)cp, (void)flags;
    while (p < end) {
        uint32_t c = *p++;
        int more = c >= 0xf0 && c < 0xf8 ? 3 : c >= 0xe0 ? 2 : c >= 0xc0 ? 1 : 0;
        if (c >= 0x80 && (!more || c >= 0xf8)) c = 0xfffd, more = 0;
        else if (more) c &= 0x3fu >> more;
        for (; more; more--) {
            if (p >= end || (*p & 0xc0) != 0x80) { c = 0xfffd; break; }
            c = c << 6 | (*p++ & 0x3fu);
        }
        if (cap) {
            if (k >= cap) return SetLastError(ERROR_INSUFFICIENT_BUFFER), 0;
            w[k] = (wchar_t)c;
        }
        k++;
    }
    return k;
}

int WideCharToMultiByte(UINT cp, DWORD flags, const wchar_t *w, int n, char *s, int cap, const char *def, BOOL *used)
{
    size_t len = n < 0 ? wcslen(w) + 1 : (size_t)n;
    int k = 0;
    (void)cp, (void)flags, (void)def;
    if (used) *used = FALSE;
    for (size_t i = 0; i < len; i++) {
        uint32_t c = (uint32_t)w[i];
        char b[4];
        int m = c < 0x80 ? 1 : c < 0x800 ? 2 : c < 0x10000 ? 3 : 4;
        if (m == 1) b[0] = (char)c;
        else {
            for (int j = m - 1; j; j--, c >>= 6) b[j] = (char)(0x80 | (c & 0x3f));
            b[0] = (char)(0xf00u >> m | c);
        }
        if (cap) {
            if (k + m > cap) return SetLastError(ERROR_INSUFFICIENT_BUFFER), 0;
            memcpy(s + k, b, (size_t)m);
        }
        k += m;
    }
    return k;
}

/* ---- names and room */
DWORD GetFullPathNameA(const char *path, DWORD cap, char *out, char **name)
{
    char at[WL_PATH], all[WL_PATH * 2], *w = all, *p, *save = NULL;
    size_t n;
    if (name) *name = NULL;
    wl_real(path, at);
    if (at[0] != '/' && getcwd(all, WL_PATH)) n = strlen(all), all[n] = '/', strcpy(all + n + 1, at);
    else strcpy(all, at);
    strcpy(at, "");
    for (p = strtok_r(w, "/", &save), n = 0; p; p = strtok_r(NULL, "/", &save)) { /* . and .. taken out */
        if (!strcmp(p, ".")) continue;
        if (!strcmp(p, "..")) { while (n && at[--n] != '/') {} at[n] = 0; continue; }
        n += (size_t)snprintf(at + n, sizeof at - n, "/%s", p);
        if (n >= sizeof at) return 0;
    }
    if (!n) at[0] = '/', at[1] = 0, n = 1;
    if (n >= cap) return (DWORD)n + 1;
    strcpy(out, at);
    return (DWORD)n;
}
DWORD GetFullPathNameW(const wchar_t *path, DWORD cap, wchar_t *out, wchar_t **name) /* with the other slash, which its callers look for */
{
    char a[WL_PATH];
    int n;
    if (name) *name = NULL;
    if (!GetFullPathNameA(WL_NARROW(path), sizeof a, a, NULL)) return 0;
    for (char *p = a; *p; p++) if (*p == '/') *p = '\\';
    n = MultiByteToWideChar(CP_UTF8, 0, a, -1, NULL, 0);
    if ((DWORD)n > cap) return (DWORD)n;
    return (DWORD)MultiByteToWideChar(CP_UTF8, 0, a, -1, out, (int)cap) - 1;
}

BOOL GetVolumePathNameA(const char *path, char *root, DWORD cap) /* the folder the file is in: any path of the same disk will do */
{
    char a[WL_PATH], *s;
    if (!GetFullPathNameA(path, sizeof a, a, NULL)) return FALSE;
    if ((s = strrchr(a, '/')) != NULL) s[s == a] = 0;
    return strlen(a) < cap ? (strcpy(root, a), TRUE) : FALSE;
}
BOOL GetVolumeInformationA(const char *root, char *name, DWORD n, DWORD *serial, DWORD *longest, DWORD *flags, char *fs, DWORD m)
{
    struct stat st;
    if (stat(WL_REAL(root), &st)) return wl_error(), FALSE;
    if (name && n) *name = 0;
    if (fs && m) *fs = 0;
    if (serial) *serial = (DWORD)st.st_dev;
    if (longest) *longest = 255;
    if (flags) *flags = 0;
    return TRUE;
}
BOOL GetDiskFreeSpaceExA(const char *path, ULARGE_INTEGER *avail, ULARGE_INTEGER *total, ULARGE_INTEGER *free_all)
{
    struct statvfs v;
    if (statvfs(WL_REAL(path), &v)) return wl_error(), FALSE;
    if (avail) avail->QuadPart = (uint64_t)v.f_bavail * v.f_frsize;
    if (total) total->QuadPart = (uint64_t)v.f_blocks * v.f_frsize;
    if (free_all) free_all->QuadPart = (uint64_t)v.f_bfree * v.f_frsize;
    return TRUE;
}
BOOL GetDiskFreeSpaceExW(const wchar_t *path, ULARGE_INTEGER *avail, ULARGE_INTEGER *total, ULARGE_INTEGER *free_all) { return GetDiskFreeSpaceExA(WL_NARROW(path), avail, total, free_all); }
BOOL GetDiskFreeSpaceA(const char *root, DWORD *per_unit, DWORD *per_sector, DWORD *free_units, DWORD *units)
{
    ULARGE_INTEGER a, t;
    if (!GetDiskFreeSpaceExA(root, &a, &t, NULL)) return FALSE;
    *per_unit = 8, *per_sector = 512;
    *free_units = a.QuadPart / 4096 > 0xffffffffu ? 0xffffffffu : (DWORD)(a.QuadPart / 4096);
    *units = t.QuadPart / 4096 > 0xffffffffu ? 0xffffffffu : (DWORD)(t.QuadPart / 4096);
    return TRUE;
}
