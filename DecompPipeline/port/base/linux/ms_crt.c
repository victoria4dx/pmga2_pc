/* Microsoft's C library calls for the Linux build (include/ms_crt.h): formats and bounded copies. A text too long for its room is cut where the
 * original would end the run; a wide format's %s and %S mean what Microsoft's do (wide, then narrow), the reverse of the C standard's.
 * Nearest existing: none - the kit had only the original library. */
#include "ms_crt.h"

int ms_vwide(wchar_t *out, size_t cap, const wchar_t *fmt, va_list ap)
{
    wchar_t f[1024];
    size_t n = 0;
    int r;
    while (*fmt && n + 3 < 1024) {
        if (*fmt != L'%') { f[n++] = *fmt++; continue; }
        f[n++] = *fmt++;
        if (*fmt == L'%') { f[n++] = *fmt++; continue; }
        while (*fmt && wcschr(L"-+ #0123456789.*", *fmt) && n + 3 < 1024) f[n++] = *fmt++;
        if (*fmt == L'h' && (fmt[1] == L's' || fmt[1] == L'c')) fmt++, f[n++] = *fmt++;
        else if (*fmt == L's' || *fmt == L'c') f[n++] = L'l', f[n++] = *fmt++;
        else if (*fmt == L'S') f[n++] = L's', fmt++;
    }
    f[n] = 0;
    if (!cap) return -1;
    r = vswprintf(out, cap, f, ap);
    if (r < 0) out[cap - 1] = 0;
    return r;
}

int swprintf_s(wchar_t *out, size_t cap, const wchar_t *fmt, ...)
{
    va_list ap;
    int r;
    va_start(ap, fmt);
    r = ms_vwide(out, cap, fmt, ap);
    va_end(ap);
    return r;
}

int _vsnwprintf_s(wchar_t *out, size_t cap, size_t count, const wchar_t *fmt, va_list ap)
{
    return ms_vwide(out, count != _TRUNCATE && count + 1 < cap ? count + 1 : cap, fmt, ap);
}

int ms_vsprintf_s(char *out, size_t cap, const char *fmt, va_list ap)
{
    int r = vsnprintf(out, cap, fmt, ap);
    return r >= 0 && (size_t)r >= cap ? cap ? (int)cap - 1 : -1 : r;
}

int ms_sprintf_s(char *out, size_t cap, const char *fmt, ...)
{
    va_list ap;
    int r;
    va_start(ap, fmt);
    r = ms_vsprintf_s(out, cap, fmt, ap);
    va_end(ap);
    return r;
}

int _vsnprintf_s(char *out, size_t cap, size_t count, const char *fmt, va_list ap)
{
    size_t room = count != _TRUNCATE && count + 1 < cap ? count + 1 : cap;
    int r = vsnprintf(out, room, fmt, ap);
    return r >= 0 && (size_t)r >= room ? -1 : r;
}

int _snprintf_s(char *out, size_t cap, size_t count, const char *fmt, ...)
{
    va_list ap;
    int r;
    va_start(ap, fmt);
    r = _vsnprintf_s(out, cap, count, fmt, ap);
    va_end(ap);
    return r;
}

errno_t ms_strncpy_s(char *d, size_t cap, const char *s, size_t n)
{
    size_t k = s ? strnlen(s, n < cap ? n : cap) : 0;
    if (!d || !cap) return EINVAL;
    if (k >= cap) k = cap - 1;
    memmove(d, s ? s : "", k);
    d[k] = 0;
    return s && n > k && s[k] ? ERANGE : 0;
}

errno_t ms_strncat_s(char *d, size_t cap, const char *s, size_t n)
{
    size_t at = strnlen(d, cap);
    return at >= cap ? EINVAL : ms_strncpy_s(d + at, cap - at, s, n);
}

errno_t wcsncpy_s(wchar_t *d, size_t cap, const wchar_t *s, size_t n)
{
    size_t k = s ? wcsnlen(s, n < cap ? n : cap) : 0;
    if (!d || !cap) return EINVAL;
    if (k >= cap) k = cap - 1;
    wmemmove(d, s ? s : L"", k);
    d[k] = 0;
    return s && n > k && s[k] ? ERANGE : 0;
}

errno_t wcscat_s(wchar_t *d, size_t cap, const wchar_t *s)
{
    size_t at = wcsnlen(d, cap);
    return at >= cap ? EINVAL : wcsncpy_s(d + at, cap - at, s, _TRUNCATE);
}
