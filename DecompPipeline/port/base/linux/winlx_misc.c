/* Windows memory, time, faults and process calls for the Linux build (include/windows.h). A reserved range is mapped with no access and its pages are
 * opened when they are committed, with a bit kept for each, so asking whether an address can be read needs no look at the process's whole map. The write
 * watch has no equal on the kernels in use, so a reserve asking for it fails and the kit does without (XB_HASH_KEPT). A fault in the game's memory
 * reaches the kit's own handler, which writes the log's last lines.
 * Nearest existing: none - the kit called Windows. */
#include <windows.h>
#include <dlfcn.h>
#include <pthread.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <unistd.h>
#include <sys/resource.h>
#include <time.h>
#include <ucontext.h>
#include "winlx.h"

/* ---- memory */
#define PAGE 4096u
typedef struct Range { uint8_t *at; size_t size; uint64_t *open; struct Range *next; } Range;
static Range *g_ranges;
static pthread_mutex_t g_m = PTHREAD_MUTEX_INITIALIZER;

static Range *range_of(const void *p)
{
    Range *r = __atomic_load_n(&g_ranges, __ATOMIC_ACQUIRE);
    while (r && !((const uint8_t *)p >= r->at && (const uint8_t *)p < r->at + r->size)) r = r->next;
    return r;
}

LPVOID VirtualAlloc(LPVOID at, SIZE_T size, DWORD type, DWORD protect)
{
    Range *r;
    if (type & MEM_WRITE_WATCH) return NULL;
    if (type & MEM_RESERVE) {
        if (!(r = (Range *)calloc(1, sizeof *r))) return NULL;
        r->size = (size + PAGE - 1) & ~(size_t)(PAGE - 1);
        r->at = (uint8_t *)mmap(NULL, r->size + 0x10000u, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
        if (r->at == MAP_FAILED) return free(r), NULL;
        r->at = (uint8_t *)(((uintptr_t)r->at + 0xffffu) & ~(uintptr_t)0xffff); /* on a 64 KB line, as Windows gives it */
        r->open = (uint64_t *)calloc(r->size / PAGE / 64 + 1, 8);
        pthread_mutex_lock(&g_m);
        r->next = g_ranges, __atomic_store_n(&g_ranges, r, __ATOMIC_RELEASE);
        pthread_mutex_unlock(&g_m);
        at = r->at;
    }
    if (type & MEM_COMMIT) {
        uint8_t *lo = (uint8_t *)((uintptr_t)at & ~(uintptr_t)(PAGE - 1)), *hi = (uint8_t *)(((uintptr_t)at + size + PAGE - 1) & ~(uintptr_t)(PAGE - 1));
        if (!(r = range_of(at)) || hi > r->at + r->size || mprotect(lo, (size_t)(hi - lo), protect == PAGE_READONLY ? PROT_READ : PROT_READ | PROT_WRITE)) return NULL;
        for (size_t p = (size_t)(lo - r->at) / PAGE; p < (size_t)(hi - r->at) / PAGE; p++) __sync_fetch_and_or(&r->open[p / 64], 1ull << (p % 64));
    }
    return at;
}

BOOL VirtualFree(LPVOID at, SIZE_T size, DWORD type)
{
    Range *r = range_of(at);
    if (!r) return FALSE;
    if (type & MEM_RELEASE) at = r->at, size = r->size;
    for (size_t p = (size_t)((uint8_t *)at - r->at) / PAGE; p < ((size_t)((uint8_t *)at - r->at) + size + PAGE - 1) / PAGE; p++) __sync_fetch_and_and(&r->open[p / 64], ~(1ull << (p % 64)));
    return mmap(at, size, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_FIXED, -1, 0) != MAP_FAILED;
}

BOOL VirtualProtect(LPVOID at, SIZE_T size, DWORD protect, DWORD *old)
{
    uintptr_t lo = (uintptr_t)at & ~(uintptr_t)(PAGE - 1);
    if (old) *old = PAGE_READWRITE;
    return !mprotect((void *)lo, ((uintptr_t)at + size - lo + PAGE - 1) & ~(size_t)(PAGE - 1), protect == PAGE_NOACCESS ? PROT_NONE : protect == PAGE_READONLY ? PROT_READ : PROT_READ | PROT_WRITE);
}

SIZE_T VirtualQuery(LPCVOID at, MEMORY_BASIC_INFORMATION *m, SIZE_T size)
{
    const Range *r = range_of(at);
    memset(m, 0, size);
    if (r) {
        size_t p = (size_t)((const uint8_t *)at - r->at) / PAGE, q = p, end = r->size / PAGE;
        int on = r->open[p / 64] >> (p % 64) & 1;
        while (q < end && (int)(r->open[q / 64] >> (q % 64) & 1) == on)
            q += !(q % 64) && r->open[q / 64] == (on ? ~0ull : 0ull) ? 64 : 1;
        if (q > end) q = end;
        m->BaseAddress = r->at + p * PAGE, m->AllocationBase = r->at, m->RegionSize = (q - p) * PAGE;
        m->State = on ? MEM_COMMIT : MEM_RESERVE, m->Protect = on ? PAGE_READWRITE : 0;
        return sizeof *m;
    }
    { /* anything else of the process: its own list of maps, a slow look only the diagnostics take */
        FILE *f = wl_fopen("/proc/self/maps", "r");
        char line[512], w[8];
        unsigned long long lo, hi, was = 0, p = (unsigned long long)(uintptr_t)at;
        m->State = MEM_FREE, m->BaseAddress = (void *)((uintptr_t)at & ~(uintptr_t)(PAGE - 1)), m->RegionSize = PAGE;
        while (f && fgets(line, sizeof line, f) && sscanf(line, "%llx-%llx %7s", &lo, &hi, w) == 3) {
            if (p < lo) { m->RegionSize = lo - (p & ~(unsigned long long)(PAGE - 1)); break; }
            if (p < hi) {
                m->BaseAddress = m->AllocationBase = (void *)(uintptr_t)lo, m->RegionSize = hi - lo, m->State = MEM_COMMIT;
                m->Protect = w[1] == 'w' ? PAGE_READWRITE : w[0] == 'r' ? PAGE_READONLY : PAGE_NOACCESS;
                break;
            }
            was = hi;
        }
        (void)was;
        if (f) fclose(f);
    }
    return sizeof *m;
}

UINT GetWriteWatch(DWORD flags, PVOID at, SIZE_T size, PVOID *pages, ULONG_PTR *n, DWORD *gran) { return (void)flags, (void)at, (void)size, (void)pages, (void)gran, *n = 0, 1; }
HLOCAL LocalFree(HLOCAL h) { return free(h), NULL; }

/* ---- faults */
static PVECTORED_EXCEPTION_HANDLER g_fault;
static void on_signal(int sig, siginfo_t *si, void *uc)
{
    const greg_t *g = ((ucontext_t *)uc)->uc_mcontext.gregs;
    EXCEPTION_RECORD r = {EXCEPTION_ACCESS_VIOLATION, 0, (void *)g[REG_RIP], 2, {(ULONG_PTR)(g[REG_ERR] >> 1 & 1), (ULONG_PTR)si->si_addr}};
    CONTEXT c;
    EXCEPTION_POINTERS e = {&r, &c};
    static volatile int once;
    memset(&c, 0, sizeof c);
    c.Rip = (DWORD64)g[REG_RIP], c.Rsp = (DWORD64)g[REG_RSP], c.Rbp = (DWORD64)g[REG_RBP];
    if (!__sync_lock_test_and_set(&once, 1) && g_fault && sig == SIGSEGV && g_fault(&e) == EXCEPTION_CONTINUE_EXECUTION) { once = 0; return; }
    signal(sig, SIG_DFL); /* not the game's memory: the system's own report, when the instruction runs again */
}

PVOID AddVectoredExceptionHandler(ULONG first, PVECTORED_EXCEPTION_HANDLER fn)
{
    static uint8_t stack[256 << 10];
    stack_t s = {.ss_sp = stack, .ss_size = sizeof stack};
    struct sigaction a;
    (void)first;
    g_fault = fn;
    sigaltstack(&s, NULL);
    memset(&a, 0, sizeof a);
    a.sa_sigaction = on_signal, a.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigaction(SIGSEGV, &a, NULL), sigaction(SIGBUS, &a, NULL);
    return (PVOID)(uintptr_t)fn;
}

static PHANDLER_ROUTINE g_stop;
static void on_stop(int sig) { if (g_stop) g_stop(sig == SIGINT ? CTRL_C_EVENT : CTRL_CLOSE_EVENT); signal(sig, SIG_DFL), raise(sig); }
BOOL wl_on_stop(PHANDLER_ROUTINE fn) { return g_stop = fn, signal(SIGINT, on_stop), signal(SIGTERM, on_stop), signal(SIGHUP, on_stop), TRUE; }

/* ---- time: a performance count of 10 MHz, Windows' own on every PC of today */
BOOL QueryPerformanceCounter(LARGE_INTEGER *t) { return t->QuadPart = wl_now() / 100, TRUE; }
BOOL QueryPerformanceFrequency(LARGE_INTEGER *f) { return f->QuadPart = 10000000, TRUE; }
ULONGLONG GetTickCount64(void) { return (ULONGLONG)(wl_now() / 1000000); }
DWORD GetTickCount(void) { return (DWORD)GetTickCount64(); }
static SYSTEMTIME of_tm(const struct tm *t, long ns)
{
    SYSTEMTIME s = {(WORD)(t->tm_year + 1900), (WORD)(t->tm_mon + 1), (WORD)t->tm_wday, (WORD)t->tm_mday, (WORD)t->tm_hour, (WORD)t->tm_min, (WORD)t->tm_sec, (WORD)(ns / 1000000)};
    return s;
}
void GetLocalTime(SYSTEMTIME *t) { struct timespec n; struct tm m; clock_gettime(CLOCK_REALTIME, &n), localtime_r(&n.tv_sec, &m), *t = of_tm(&m, n.tv_nsec); }
void GetSystemTime(SYSTEMTIME *t) { struct timespec n; struct tm m; clock_gettime(CLOCK_REALTIME, &n), gmtime_r(&n.tv_sec, &m), *t = of_tm(&m, n.tv_nsec); }
static FILETIME of_ns(uint64_t v) { FILETIME f = {(DWORD)v, (DWORD)(v >> 32)}; return f; }
void GetSystemTimePreciseAsFileTime(FILETIME *t) { struct timespec n; clock_gettime(CLOCK_REALTIME, &n), *t = of_ns(((uint64_t)n.tv_sec + 11644473600ull) * 10000000ull + (uint64_t)n.tv_nsec / 100); }
void GetSystemTimeAsFileTime(FILETIME *t) { GetSystemTimePreciseAsFileTime(t); }
BOOL GetProcessTimes(HANDLE h, FILETIME *made, FILETIME *ended, FILETIME *kernel, FILETIME *user)
{
    struct rusage u;
    static uint64_t start;
    FILETIME f;
    (void)h;
    getrusage(RUSAGE_SELF, &u);
    if (!start) { /* now less the time since the start: /proc/self's own time of making */
        struct stat st;
        start = !stat("/proc/self", &st) ? ((uint64_t)st.st_ctim.tv_sec + 11644473600ull) * 10000000ull + (uint64_t)st.st_ctim.tv_nsec / 100 : (GetSystemTimePreciseAsFileTime(&f), (uint64_t)f.dwHighDateTime << 32 | f.dwLowDateTime);
    }
    *made = of_ns(start), *ended = of_ns(0);
    *kernel = of_ns((uint64_t)u.ru_stime.tv_sec * 10000000ull + (uint64_t)u.ru_stime.tv_usec * 10);
    *user = of_ns((uint64_t)u.ru_utime.tv_sec * 10000000ull + (uint64_t)u.ru_utime.tv_usec * 10);
    return TRUE;
}
BOOL QueryThreadCycleTime(HANDLE h, ULONG64 *cycles) { return (void)h, *cycles = 0, FALSE; }

/* ---- the process */
void GetSystemInfo(SYSTEM_INFO *i) { i->dwNumberOfProcessors = (DWORD)sysconf(_SC_NPROCESSORS_ONLN), i->dwPageSize = PAGE, i->dwActiveProcessorMask = i->dwNumberOfProcessors >= 64 ? ~(DWORD_PTR)0 : ((DWORD_PTR)1 << i->dwNumberOfProcessors) - 1; }
BOOL GetComputerNameA(char *s, DWORD *n) { return snprintf(s, *n, "linux"), *n = (DWORD)strlen(s), TRUE; }
DWORD GetEnvironmentVariableA(const char *name, char *s, DWORD cap)
{
    const char *e = getenv(name);
    if (!e) return SetLastError(203u), 0;
    if (strlen(e) >= cap) return (DWORD)strlen(e) + 1;
    return (DWORD)strlen(strcpy(s, e));
}
DWORD GetEnvironmentVariableW(const wchar_t *name, wchar_t *s, DWORD cap) /* the callers' paths use the other slash */
{
    const char *e = getenv(WL_NARROW(name));
    int n = e ? MultiByteToWideChar(CP_UTF8, 0, e, -1, NULL, 0) : 0;
    if (!n) return SetLastError(203u), 0;
    if ((DWORD)n > cap) return (DWORD)n;
    return (DWORD)MultiByteToWideChar(CP_UTF8, 0, e, -1, s, (int)cap) - 1;
}

const char *GetCommandLineA(void) /* its words with a space between: for the log and the scene dump */
{
    static char all[8192];
    FILE *f = all[0] ? NULL : wl_fopen("/proc/self/cmdline", "rb");
    size_t n = f ? fread(all, 1, sizeof all - 1, f) : 0;
    if (f) fclose(f);
    for (size_t i = 0; i + 1 < n; i++) if (!all[i]) all[i] = ' ';
    return all;
}
LPWSTR GetCommandLineW(void) { static wchar_t none[1]; return none; }
LPWSTR *CommandLineToArgvW(LPCWSTR line, int *n) /* this process's own arguments, whatever the line: its only use */
{
    FILE *f = wl_fopen("/proc/self/cmdline", "rb");
    static char all[65536];
    size_t len = f ? fread(all, 1, sizeof all - 1, f) : 0, room = sizeof(wchar_t *) * 1024;
    wchar_t **v = (wchar_t **)malloc(room + (len + 1) * sizeof(wchar_t)), *w = (wchar_t *)((char *)v + room);
    (void)line;
    if (f) fclose(f);
    *n = 0;
    if (!v) return NULL;
    for (char *p = all; p < all + len && *n < 1023; p += strlen(p) + 1) v[(*n)++] = w, w += MultiByteToWideChar(CP_UTF8, 0, p, -1, w, (int)(all + len - p) + 1);
    v[*n] = NULL;
    return v;
}

DWORD GetModuleFileNameA(HMODULE m, char *s, DWORD cap)
{
    ssize_t n = readlink("/proc/self/exe", s, cap ? cap - 1 : 0);
    (void)m;
    if (n <= 0) return 0;
    s[n] = 0;
    for (char *p = s; *p; p++) if (*p == '/') *p = '\\'; /* its callers look for the folder's slash */
    return (DWORD)n;
}
DWORD GetModuleFileNameW(HMODULE m, wchar_t *s, DWORD cap)
{
    char a[WL_PATH];
    return GetModuleFileNameA(m, a, sizeof a) ? (DWORD)MultiByteToWideChar(CP_UTF8, 0, a, -1, s, (int)cap) - 1 : 0;
}

/* ---- libraries: Direct3D's compiler is d3dcompile_lx.c's table, the system's one call the kit asks for is below, any other is a real library */
static const char k_d3dc, k_ntdll;
static struct { IMAGE_DOS_HEADER dos; IMAGE_NT_HEADERS nt; } k_self; /* what a caller reads of the program's image */
static ULONG to_dos(LONG status) /* RtlNtStatusToDosError, for what the kernel calls answer */
{
    static const struct { uint32_t s; ULONG e; } k[] = {{0, 0}, {0x103, 997}, {0x102, 1460}, {0x80000005, 234}, {0x80000006, 18}, {0xC0000008, 6}, {0xC000000D, 87}, {0xC000000F, 2}, {0xC0000011, 38},
        {0xC0000017, 8}, {0xC0000022, 5}, {0xC0000023, 122}, {0xC0000034, 2}, {0xC0000035, 183}, {0xC000003A, 3}, {0xC0000043, 32}, {0xC000007F, 112}, {0xC00000BA, 5}, {0xC0000101, 145}, {0xC0000103, 267}, {0xC0000225, 1168}};
    for (size_t i = 0; i < _countof(k); i++)
        if (k[i].s == (uint32_t)status) return k[i].e;
    return 317;
}
FARPROC wl_d3d_compiler(const char *name); /* d3dcompile_lx.c */

HMODULE LoadLibraryExA(const char *name, HANDLE f, DWORD flags)
{
    (void)f, (void)flags;
    if (strcasestr(name, "d3dcompiler")) return (HMODULE)&k_d3dc;
    char s[WL_PATH];
    size_t n = strlen(wl_real(name, s));
    if (n > 4 && !strcasecmp(s + n - 4, ".dll")) strcpy(s + n - 4, ".so"); /* xma_decoder.dll is xma_decoder.so here */
    return dlopen(s, RTLD_NOW | RTLD_LOCAL);
}
HMODULE LoadLibraryW(const wchar_t *name) { return LoadLibraryExA(WL_NARROW(name), NULL, 0); }
HMODULE GetModuleHandleA(const char *name)
{
    if (name && strcasestr(name, "ntdll")) return (HMODULE)&k_ntdll;
    if (!k_self.dos.e_lfanew) {
        struct stat st;
        k_self.nt.FileHeader.TimeDateStamp = !stat("/proc/self/exe", &st) ? (DWORD)st.st_mtim.tv_sec : 1u;
        k_self.nt.OptionalHeader.SizeOfImage = (DWORD)st.st_size;
        k_self.dos.e_lfanew = offsetof(__typeof__(k_self), nt);
    }
    return (HMODULE)&k_self;
}
HMODULE GetModuleHandleW(const wchar_t *name) { return GetModuleHandleA(name ? WL_NARROW(name) : NULL); }
FARPROC GetProcAddress(HMODULE m, const char *name)
{
    if (m == (HMODULE)&k_d3dc) return wl_d3d_compiler(name);
    if (m == (HMODULE)&k_ntdll) return strcmp(name, "RtlNtStatusToDosError") ? NULL : (FARPROC)(uintptr_t)to_dos;
    return !m || m == (HMODULE)&k_self ? NULL : (FARPROC)dlsym(m, name);
}
BOOL FreeLibrary(HMODULE m) { return m && m != (HMODULE)&k_d3dc && m != (HMODULE)&k_ntdll && m != (HMODULE)&k_self ? !dlclose(m) : TRUE; }

/* ---- before main: a stack as deep as the Windows build's, and DXVK told where it is (SDL's window) and to keep its files out of the current folder; a
 * player's own setting of any of them wins. Its shader cache goes with the port's data when a launcher says where that is */
__attribute__((constructor)) static void linux_start(void)
{
    struct rlimit r;
    const char *data = getenv("RECOMPLAUNCHER_DATA");
    char p[WL_PATH];
    if (!getrlimit(RLIMIT_STACK, &r) && r.rlim_cur != RLIM_INFINITY && r.rlim_cur < (64u << 20)) {
        r.rlim_cur = r.rlim_max == RLIM_INFINITY || r.rlim_max > (64u << 20) ? (64u << 20) : r.rlim_max;
        setrlimit(RLIMIT_STACK, &r);
    }
    setenv("DXVK_WSI_DRIVER", "SDL3", 0);
    setenv("DXVK_LOG_LEVEL", "error", 0), setenv("DXVK_LOG_PATH", "none", 0);
    setenv("DXVK_HDR", "1", 0);
    if (data && *data && snprintf(p, sizeof p, "%s/dxvk", data) < (int)sizeof p) setenv("DXVK_SHADER_CACHE_PATH", p, 0);
    signal(SIGPIPE, SIG_IGN); /* a launcher that went away: the write fails, as on Windows */
}
