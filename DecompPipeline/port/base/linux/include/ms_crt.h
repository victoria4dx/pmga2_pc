/* Included before every kit file of the Linux build: Microsoft's C library calls on the ones Linux has (ms_crt.c, winlx.c). Files are opened through
 * wl_fopen, which takes either slash and finds a name whose letters differ only in case, as Windows does. */
#pragma once
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <wchar.h>
#include <wctype.h>
#define __int64 long long
#define __int32 int
#define _TRUNCATE ((size_t)-1)
#define _MAX_PATH 260
#define lstrcpyA strcpy
#define _cdecl
#define __cdecl
#define __fastcall
#define __vectorcall
#define _strdup strdup
#define _stricmp strcasecmp
#define _strnicmp strncasecmp
#define _wcsicmp wcscasecmp
#define _wcsnicmp wcsncasecmp
#define _atoi64(s) strtoll((s), NULL, 10)
#define _strtoui64 strtoull
#define _strtoi64 strtoll
#define _wtoi(s) ((int)wcstol((s), NULL, 10))
#define _fseeki64 fseeko
#define _ftelli64 ftello
#define _fileno fileno
#define _isnan(x) __builtin_isnan(x)
#define _finite(x) __builtin_isfinite(x)
#define _stat64 stat
#define _countof(a) (sizeof(a) / sizeof((a)[0]))
#define _SH_DENYNO 0
#define _SH_DENYWR 1
#define fopen(p, m) wl_fopen((p), (m))
#define _fsopen(p, m, s) wl_fopen((p), (m))
#define sscanf_s sscanf
#define fscanf_s fscanf
#define strtok_s strtok_r
#define wcstok_s wcstok
#define ms_static static inline __attribute__((unused))
#ifdef __cplusplus
extern "C" {
#endif
typedef int errno_t;
FILE *wl_fopen(const char *path, const char *mode);
FILE *wl_wfopen(const wchar_t *path, const wchar_t *mode);
int ms_vwide(wchar_t *out, size_t cap, const wchar_t *fmt, va_list ap); /* Microsoft's meaning of %s and %S in a wide format */
int swprintf_s(wchar_t *out, size_t cap, const wchar_t *fmt, ...);
int _vsnwprintf_s(wchar_t *out, size_t cap, size_t count, const wchar_t *fmt, va_list ap);
int ms_vsprintf_s(char *out, size_t cap, const char *fmt, va_list ap);
int ms_sprintf_s(char *out, size_t cap, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
int _snprintf_s(char *out, size_t cap, size_t count, const char *fmt, ...) __attribute__((format(printf, 4, 5)));
int _vsnprintf_s(char *out, size_t cap, size_t count, const char *fmt, va_list ap);
errno_t ms_strncpy_s(char *d, size_t cap, const char *s, size_t n);
errno_t ms_strncat_s(char *d, size_t cap, const char *s, size_t n);
errno_t wcsncpy_s(wchar_t *d, size_t cap, const wchar_t *s, size_t n);
errno_t wcscat_s(wchar_t *d, size_t cap, const wchar_t *s);
#ifdef __cplusplus
}
#endif
ms_static errno_t fopen_s(FILE **f, const char *p, const char *m) { return (*f = wl_fopen(p, m)) ? 0 : errno ? errno : ENOENT; }
ms_static errno_t _wfopen_s(FILE **f, const wchar_t *p, const wchar_t *m) { return (*f = wl_wfopen(p, m)) ? 0 : errno ? errno : ENOENT; }
ms_static errno_t freopen_s(FILE **f, const char *p, const char *m, FILE *o) { return (void)p, (void)m, *f = o, 0; }
ms_static errno_t wcscpy_s(wchar_t *d, size_t cap, const wchar_t *s) { return wcsncpy_s(d, cap, s, _TRUNCATE); }
ms_static errno_t localtime_s(struct tm *t, const time_t *s) { return localtime_r(s, t) ? 0 : EINVAL; }
ms_static errno_t gmtime_s(struct tm *t, const time_t *s) { return gmtime_r(s, t) ? 0 : EINVAL; }
ms_static errno_t _dupenv_s(char **v, size_t *n, const char *name)
{
    const char *e = getenv(name);
    *v = e ? strdup(e) : NULL;
    if (n) *n = e ? strlen(e) + 1 : 0;
    return 0;
}
ms_static errno_t getenv_s(size_t *n, char *d, size_t cap, const char *name)
{
    const char *e = getenv(name);
    size_t k = e ? strlen(e) + 1 : 0;
    if (n) *n = k;
    if (d && cap) d[0] = 0;
    if (k && d && k <= cap) memcpy(d, e, k);
    return k > cap && d ? ERANGE : 0;
}
#ifdef __cplusplus
extern "C++" {
namespace std { using ::wl_fopen; }
template <size_t N, class... A> int sprintf_s(char (&d)[N], const char *fmt, A... a) { return ms_sprintf_s(d, N, fmt, a...); }
template <class... A> int sprintf_s(char *d, size_t n, const char *fmt, A... a) { return ms_sprintf_s(d, n, fmt, a...); }
template <size_t N, class... A> int swprintf_s(wchar_t (&d)[N], const wchar_t *fmt, A... a) { return swprintf_s(d, N, fmt, a...); }
template <size_t N> errno_t strcpy_s(char (&d)[N], const char *s) { return ms_strncpy_s(d, N, s, _TRUNCATE); }
template <size_t N> errno_t strcat_s(char (&d)[N], const char *s) { return ms_strncat_s(d, N, s, _TRUNCATE); }
template <size_t N> errno_t strncpy_s(char (&d)[N], const char *s, size_t n) { return ms_strncpy_s(d, N, s, n); }
template <size_t N> errno_t wcscpy_s(wchar_t (&d)[N], const wchar_t *s) { return wcsncpy_s(d, N, s, _TRUNCATE); }
inline errno_t strcpy_s(char *d, size_t n, const char *s) { return ms_strncpy_s(d, n, s, _TRUNCATE); }
inline errno_t strcat_s(char *d, size_t n, const char *s) { return ms_strncat_s(d, n, s, _TRUNCATE); }
inline errno_t strncpy_s(char *d, size_t cap, const char *s, size_t n) { return ms_strncpy_s(d, cap, s, n); }
inline errno_t strncat_s(char *d, size_t cap, const char *s, size_t n) { return ms_strncat_s(d, cap, s, n); }
inline int vsprintf_s(char *d, size_t n, const char *f, va_list ap) { return ms_vsprintf_s(d, n, f, ap); }
}
#define __forceinline inline __attribute__((always_inline))
#else
#define min(a, b) ((a) < (b) ? (a) : (b))
#define max(a, b) ((a) > (b) ? (a) : (b))
#define sprintf_s ms_sprintf_s
#define vsprintf_s ms_vsprintf_s
#define vsnprintf_s _vsnprintf_s
#define strncpy_s ms_strncpy_s
#define strncat_s ms_strncat_s
#define strcpy_s(d, n, s) ms_strncpy_s((d), (n), (s), _TRUNCATE)
#define strcat_s(d, n, s) ms_strncat_s((d), (n), (s), _TRUNCATE)
#endif
