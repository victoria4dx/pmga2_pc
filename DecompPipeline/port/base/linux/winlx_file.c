/* Windows file calls for the Linux build (include/windows.h). A path may use either slash, start with \\?\ or hold names whose letters differ from the
 * disk's only in case: a name that is not there as written is looked for so, one folder at a time, as the game's own names need (its code writes them
 * in other letters than the disc). Names are UTF-8; the wide forms are converted.
 * Nearest existing: std::filesystem in the base's C++ files - no name of another case and no search pattern. */
#include <windows.h>
#include <unistd.h>
#include <dirent.h>
#include <fcntl.h>
#include <fnmatch.h>
#include "winlx.h"

typedef struct { int kind, refs, fd; char *gone; } FileObj;   /* the first two as WlObj's (winlx_sync.c); gone: removed when closed */
typedef struct { int kind, refs; DIR *d; char dir[WL_PATH], pat[520]; } FindObj;

static int access_there(const char *p) { struct stat st; return !lstat(p, &st); }

DWORD wl_error(void)
{
    static const struct { int e; DWORD w; } k[] = {{ENOENT, ERROR_FILE_NOT_FOUND}, {ENOTDIR, ERROR_PATH_NOT_FOUND}, {EACCES, ERROR_ACCESS_DENIED}, {EPERM, ERROR_ACCESS_DENIED},
        {EROFS, ERROR_ACCESS_DENIED}, {EISDIR, ERROR_ACCESS_DENIED}, {EEXIST, ERROR_ALREADY_EXISTS}, {ENOSPC, ERROR_DISK_FULL}, {EDQUOT, ERROR_DISK_FULL}, {ENOTEMPTY, ERROR_DIR_NOT_EMPTY}, {EBADF, ERROR_INVALID_HANDLE}};
    DWORD w = ERROR_INVALID_PARAMETER;
    for (size_t i = 0; i < _countof(k); i++)
        if (k[i].e == errno) w = k[i].w;
    SetLastError(w);
    return w;
}

/* The name `want` in `dir`, whatever its letters' case, into want itself */
static int other_case(const char *dir, char *want)
{
    DIR *d = opendir(*dir ? dir : "/");
    struct dirent *e;
    int found = 0;
    while (d && !found && (e = readdir(d)) != NULL)
        if (!strcasecmp(e->d_name, want) && strlen(e->d_name) == strlen(want)) strcpy(want, e->d_name), found = 1;
    if (d) closedir(d);
    return found;
}

/* path as Linux has it. A last name that is nowhere stays as written: it may be about to be made */
const char *wl_real(const char *path, char out[WL_PATH])
{
    size_t n = 0;
    struct stat st;
    if (!strncmp(path, "\\\\?\\", 4)) path += 4;
    for (; *path && n + 1 < WL_PATH; path++) {
        char c = *path == '\\' ? '/' : *path;
        if (c == '/' && n > 0 && out[n - 1] == '/') continue;
        out[n++] = c;
    }
    out[n] = 0;
    while (n > 1 && out[n - 1] == '/') out[--n] = 0;
    if (!n || !lstat(out, &st) || errno != ENOENT) return out;
    for (char *p = out + (out[0] == '/'); *p;) { /* each name in turn */
        char *end = strchr(p, '/'), was = end ? *end : 0;
        if (end) *end = 0;
        if (lstat(out, &st) && errno == ENOENT) {
            char dir[WL_PATH], name[520];
            size_t at = (size_t)(p - out);
            if (strlen(p) >= sizeof name) return out;
            memcpy(dir, out, at), dir[at] = 0;
            if (!at) strcpy(dir, ".");
            strcpy(name, p);
            if (!other_case(dir, name)) { if (end) *end = was; return out; }
            memcpy(p, name, strlen(name));
        }
        if (!end) break;
        *end = was, p = end + 1;
    }
    return out;
}

char *wl_narrow(const wchar_t *w, char out[WL_PATH]) { return WideCharToMultiByte(CP_UTF8, 0, w, -1, out, WL_PATH, NULL, NULL) ? out : (out[0] = 0, out); }

FILE *wl_fopen(const char *path, const char *mode)
{
    char m[8];
    size_t n = 0;
    for (; *mode && *mode != ',' && n < 6; mode++) /* no text mode and no ", ccs=": bytes are bytes */
        if (strchr("rwa+bx", *mode)) m[n++] = *mode;
    m[n++] = 'e', m[n] = 0;
#undef fopen
    return fopen(WL_REAL(path), m);
}
FILE *wl_wfopen(const wchar_t *path, const wchar_t *mode)
{
    char m[16];
    size_t i = 0;
    for (; mode[i] && i < 15; i++) m[i] = (char)mode[i];
    m[i] = 0;
    return wl_fopen(WL_NARROW(path), m);
}

static FILETIME filetime(struct timespec t)
{
    uint64_t v = ((uint64_t)t.tv_sec + 11644473600ull) * 10000000ull + (uint64_t)t.tv_nsec / 100;
    FILETIME f = {(DWORD)v, (DWORD)(v >> 32)};
    return f;
}

static DWORD attributes(const struct stat *st) { return S_ISDIR(st->st_mode) ? FILE_ATTRIBUTE_DIRECTORY : (st->st_mode & 0222) ? FILE_ATTRIBUTE_ARCHIVE : FILE_ATTRIBUTE_READONLY; }
#define FILL(d, st) \
    ((d)->dwFileAttributes = attributes(st), (d)->ftCreationTime = filetime((st)->st_mtim), (d)->ftLastAccessTime = filetime((st)->st_atim), \
     (d)->ftLastWriteTime = filetime((st)->st_mtim), (d)->nFileSizeHigh = S_ISDIR((st)->st_mode) ? 0 : (DWORD)((uint64_t)(st)->st_size >> 32), \
     (d)->nFileSizeLow = S_ISDIR((st)->st_mode) ? 0 : (DWORD)(st)->st_size)

HANDLE CreateFileA(const char *path, DWORD access, DWORD share, void *sa, DWORD how, DWORD flags, HANDLE like)
{
    char at[WL_PATH];
    int o = (access & GENERIC_WRITE) ? (access & GENERIC_READ) ? O_RDWR : O_WRONLY : O_RDONLY, fd;
    FileObj *f;
    struct stat st;
    (void)share, (void)sa, (void)like;
    if (how == CREATE_NEW) o |= O_CREAT | O_EXCL;
    else if (how == CREATE_ALWAYS) o |= O_CREAT | O_TRUNC;
    else if (how == OPEN_ALWAYS) o |= O_CREAT;
    else if (how == TRUNCATE_EXISTING) o |= O_TRUNC;
    wl_real(path, at);
    int was = how == CREATE_ALWAYS || how == OPEN_ALWAYS ? access_there(at) : 0;
    if ((fd = open(at, o | O_CLOEXEC, 0644)) < 0) return wl_error(), INVALID_HANDLE_VALUE;
    if (!fstat(fd, &st) && S_ISDIR(st.st_mode) && !(flags & FILE_FLAG_BACKUP_SEMANTICS)) return close(fd), SetLastError(ERROR_ACCESS_DENIED), INVALID_HANDLE_VALUE;
    if (!(f = (FileObj *)calloc(1, sizeof *f))) return close(fd), INVALID_HANDLE_VALUE;
    f->kind = WL_FILE, f->refs = 1, f->fd = fd;
    if (flags & FILE_FLAG_DELETE_ON_CLOSE) f->gone = strdup(at);
    SetLastError(was ? ERROR_ALREADY_EXISTS : 0);
    return f;
}
HANDLE CreateFileW(const wchar_t *path, DWORD access, DWORD share, void *sa, DWORD how, DWORD flags, HANDLE like) { return CreateFileA(WL_NARROW(path), access, share, sa, how, flags, like); }

#define FD(h) (((FileObj *)(h))->fd)
#define IS_FILE(h) (wl_is((h), WL_FILE) || (SetLastError(ERROR_INVALID_HANDLE), 0))
BOOL wl_file_close(HANDLE h)
{
    FileObj *f = (FileObj *)h;
    close(f->fd);
    if (f->gone) unlink(f->gone), free(f->gone);
    f->kind = 0, free(f);
    return TRUE;
}

BOOL ReadFile(HANDLE h, LPVOID b, DWORD n, DWORD *got, OVERLAPPED *o)
{
    DWORD k = 0;
    ssize_t r = 0;
    int64_t at = o ? (int64_t)((uint64_t)o->OffsetHigh << 32 | o->Offset) : 0;
    if (got) *got = 0;
    if (!IS_FILE(h)) return FALSE;
    while (k < n && ((r = o ? pread(FD(h), (char *)b + k, n - k, at + k) : read(FD(h), (char *)b + k, n - k)) > 0 || (r < 0 && errno == EINTR)))
        if (r > 0) k += (DWORD)r;
    if (got) *got = k;
    return r < 0 ? wl_error(), FALSE : TRUE;
}

BOOL WriteFile(HANDLE h, LPCVOID b, DWORD n, DWORD *put, OVERLAPPED *o)
{
    DWORD k = 0;
    ssize_t r = 0;
    (void)o;
    if (put) *put = 0;
    if (!IS_FILE(h)) return FALSE;
    while (k < n && ((r = write(FD(h), (const char *)b + k, n - k)) > 0 || (r < 0 && errno == EINTR)))
        if (r > 0) k += (DWORD)r;
    if (put) *put = k;
    return k < n ? wl_error(), FALSE : TRUE;
}

BOOL SetFilePointerEx(HANDLE h, LARGE_INTEGER to, LARGE_INTEGER *now, DWORD from)
{
    off_t r;
    if (!IS_FILE(h)) return FALSE;
    r = lseek(FD(h), to.QuadPart, from == FILE_BEGIN ? SEEK_SET : from == FILE_CURRENT ? SEEK_CUR : SEEK_END);
    if (r < 0) return wl_error(), FALSE;
    if (now) now->QuadPart = r;
    return TRUE;
}
BOOL GetFileSizeEx(HANDLE h, LARGE_INTEGER *n)
{
    struct stat st;
    if (!IS_FILE(h) || fstat(FD(h), &st)) return FALSE;
    return n->QuadPart = st.st_size, TRUE;
}
BOOL SetEndOfFile(HANDLE h) { return IS_FILE(h) && !ftruncate(FD(h), lseek(FD(h), 0, SEEK_CUR)); }
BOOL FlushFileBuffers(HANDLE h) { return IS_FILE(h) && !fsync(FD(h)); }

BOOL GetFileInformationByHandle(HANDLE h, BY_HANDLE_FILE_INFORMATION *i)
{
    struct stat st;
    if (!IS_FILE(h) || fstat(FD(h), &st)) return FALSE;
    memset(i, 0, sizeof *i);
    FILL(i, &st);
    i->dwVolumeSerialNumber = (DWORD)st.st_dev, i->nNumberOfLinks = (DWORD)st.st_nlink;
    i->nFileIndexHigh = (DWORD)((uint64_t)st.st_ino >> 32), i->nFileIndexLow = (DWORD)st.st_ino;
    return TRUE;
}

DWORD GetFileAttributesA(const char *path)
{
    struct stat st;
    return *path && !stat(WL_REAL(path), &st) ? attributes(&st) : (wl_error(), INVALID_FILE_ATTRIBUTES);
}
DWORD GetFileAttributesW(const wchar_t *path) { return GetFileAttributesA(WL_NARROW(path)); }
BOOL GetFileAttributesExA(const char *path, GET_FILEEX_INFO_LEVELS l, void *out)
{
    struct stat st;
    (void)l;
    if (!*path || stat(WL_REAL(path), &st)) return wl_error(), FALSE;
    FILL((WIN32_FILE_ATTRIBUTE_DATA *)out, &st);
    return TRUE;
}
BOOL GetFileAttributesExW(const wchar_t *path, GET_FILEEX_INFO_LEVELS l, void *out) { return GetFileAttributesExA(WL_NARROW(path), l, out); }
BOOL SetFileAttributesW(const wchar_t *path, DWORD a) { return chmod(WL_REAL(WL_NARROW(path)), a & FILE_ATTRIBUTE_READONLY ? 0444 : 0644) == 0; }

#define DONE(call) (!(call) ? TRUE : (wl_error(), FALSE))
BOOL CreateDirectoryA(const char *path, void *sa) { return (void)sa, DONE(mkdir(WL_REAL(path), 0755)); }
BOOL CreateDirectoryW(const wchar_t *path, void *sa) { return CreateDirectoryA(WL_NARROW(path), sa); }
BOOL RemoveDirectoryA(const char *path) { return DONE(rmdir(WL_REAL(path))); }
BOOL RemoveDirectoryW(const wchar_t *path) { return RemoveDirectoryA(WL_NARROW(path)); }
BOOL DeleteFileA(const char *path) { return DONE(unlink(WL_REAL(path))); }
BOOL DeleteFileW(const wchar_t *path) { return DeleteFileA(WL_NARROW(path)); }
BOOL MoveFileExA(const char *from, const char *to, DWORD flags)
{
    char a[WL_PATH], b[WL_PATH];
    wl_real(from, a), wl_real(to, b);
    if (!(flags & MOVEFILE_REPLACE_EXISTING) && access_there(b)) return SetLastError(ERROR_ALREADY_EXISTS), FALSE;
    return DONE(rename(a, b));
}
BOOL MoveFileW(const wchar_t *from, const wchar_t *to) { return MoveFileExA(WL_NARROW(from), WL_NARROW(to), 0); }
BOOL CopyFileA(const char *from, const char *to, BOOL fail_if_there)
{
    char b[65536];
    size_t n;
    FILE *f = wl_fopen(from, "rb"), *t = f && !(fail_if_there && GetFileAttributesA(to) != INVALID_FILE_ATTRIBUTES) ? wl_fopen(to, "wb") : NULL;
    int ok = f && t;
    while (ok && (n = fread(b, 1, sizeof b, f)) > 0) ok = fwrite(b, 1, n, t) == n;
    ok = ok && !ferror(f);
    if (f) fclose(f);
    if (t) ok = !fclose(t) && ok;
    return ok;
}

/* ---- searching a folder */
BOOL FindNextFileA(HANDLE h, WIN32_FIND_DATAA *d)
{
    FindObj *f = (FindObj *)h;
    struct dirent *e;
    if (!wl_is(h, WL_FIND)) return FALSE;
    while ((e = readdir(f->d)) != NULL) {
        char p[WL_PATH + 260];
        struct stat st;
        if (fnmatch(f->pat, e->d_name, FNM_CASEFOLD | FNM_NOESCAPE) || strlen(e->d_name) >= sizeof d->cFileName) continue;
        snprintf(p, sizeof p, "%s/%s", f->dir, e->d_name);
        if (lstat(p, &st)) continue;
        memset(d, 0, sizeof *d);
        if (S_ISLNK(st.st_mode) && stat(p, &st)) continue; /* a link to nothing */
        FILL(d, &st);
        strcpy(d->cFileName, e->d_name);
        return TRUE;
    }
    return SetLastError(ERROR_NO_MORE_FILES), FALSE;
}

HANDLE FindFirstFileA(const char *pattern, WIN32_FIND_DATAA *d)
{
    FindObj *f = (FindObj *)calloc(1, sizeof *f);
    char at[WL_PATH], *name;
    size_t n = 0;
    if (!f) return INVALID_HANDLE_VALUE;
    if (!strncmp(pattern, "\\\\?\\", 4)) pattern += 4;
    for (; pattern[n] && n + 1 < WL_PATH; n++) at[n] = pattern[n] == '\\' ? '/' : pattern[n];
    at[n] = 0;
    name = strrchr(at, '/');
    snprintf(f->pat, sizeof f->pat, "%s", name ? name + 1 : at);
    if (!strcmp(f->pat, "*.*")) strcpy(f->pat, "*");
    if (name) name[name == at] = 0;
    else strcpy(at, ".");
    wl_real(at, f->dir);
    f->kind = WL_FIND, f->refs = 1;
    if (!(f->d = opendir(f->dir))) return wl_error(), free(f), INVALID_HANDLE_VALUE;
    if (FindNextFileA(f, d)) return f;
    FindClose(f);
    return SetLastError(ERROR_FILE_NOT_FOUND), INVALID_HANDLE_VALUE;
}

static void widen(const WIN32_FIND_DATAA *a, WIN32_FIND_DATAW *w)
{
    memset(w, 0, sizeof *w);
    memcpy(w, a, offsetof(WIN32_FIND_DATAA, cFileName));
    MultiByteToWideChar(CP_UTF8, 0, a->cFileName, -1, w->cFileName, 260);
}
BOOL FindNextFileW(HANDLE h, WIN32_FIND_DATAW *d) { WIN32_FIND_DATAA a; return FindNextFileA(h, &a) ? (widen(&a, d), TRUE) : FALSE; }
HANDLE FindFirstFileW(const wchar_t *pattern, WIN32_FIND_DATAW *d)
{
    WIN32_FIND_DATAA a;
    HANDLE h = FindFirstFileA(WL_NARROW(pattern), &a);
    if (h != INVALID_HANDLE_VALUE) widen(&a, d);
    return h;
}
BOOL FindClose(HANDLE h)
{
    FindObj *f = (FindObj *)h;
    if (!wl_is(h, WL_FIND)) return FALSE;
    closedir(f->d), f->kind = 0, free(f);
    return TRUE;
}
