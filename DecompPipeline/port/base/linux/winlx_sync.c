/* Windows threads and waits for the Linux build (include/windows.h). Every object a wait can take (event, semaphore, mutex, waitable timer,
 * thread) is one WlObj; one lock guards them all, held for a few instructions, and each waiting thread sleeps on a condition of its own that a signal
 * wakes, so a wait on several objects needs no polling. The locks are winlx_lock.c.
 * Nearest existing: SDL3's mutexes and semaphores - no wait on several objects, no manual events, no timers. */
#include <windows.h>
#include <unistd.h>
#include <pthread.h>
#include <sched.h>
#include <setjmp.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include "winlx.h"

typedef struct Waiter { pthread_cond_t c; int woken; struct Waiter *next; } Waiter;
typedef struct Seat { Waiter *w; struct Seat *next; } Seat; /* a waiting thread in one object's list */

struct WlObj {
    int kind, refs;
    int manual, set;      /* event, timer */
    LONG n, most;         /* semaphore's count and limit; mutex: the depth */
    DWORD owner;          /* mutex */
    int64_t due, period;  /* timer: the clock's ns, 0 not set */
    Seat *seats;
    pthread_t t;          /* thread */
    DWORD tid, code;
    int gate, prio;       /* made suspended: not let go yet */
    LPTHREAD_START_ROUTINE fn;
    void *arg;
    jmp_buf out;
};

static pthread_mutex_t g_m = PTHREAD_MUTEX_INITIALIZER;
static __thread WlObj *t_self;
static __thread DWORD t_id, t_error;
static __thread Waiter t_wait;
static __thread int t_wait_made;

DWORD GetLastError(void) { return t_error; }
void SetLastError(DWORD e) { t_error = e; }

int64_t wl_now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000000000 + t.tv_nsec;
}

static struct timespec at_ns(int64_t ns) { struct timespec t = {ns / 1000000000, ns % 1000000000}; return t; }

DWORD GetCurrentThreadId(void)
{
    if (!t_id) t_id = (DWORD)syscall(SYS_gettid);
    return t_id;
}

static WlObj *obj(int kind)
{
    WlObj *o = (WlObj *)calloc(1, sizeof *o);
    if (o) o->kind = kind, o->refs = 1;
    return o;
}

static WlObj *self(void) /* a thread not made by CreateThread gets its object when it first asks */
{
    if (!t_self && (t_self = obj(WL_THREAD)) != NULL) t_self->t = pthread_self(), t_self->tid = GetCurrentThreadId(), t_self->refs = 2, t_self->gate = 1;
    return t_self;
}

/* ---- under g_m: signals and what a wait takes */
static void wake(WlObj *o)
{
    for (Seat *s = o->seats; s; s = s->next) s->w->woken = 1, pthread_cond_signal(&s->w->c);
}

static int ready(WlObj *o, int64_t now)
{
    switch (o->kind) {
    case WL_EVENT: return o->set;
    case WL_SEMAPHORE: return o->n > 0;
    case WL_MUTEX: return !o->n || o->owner == GetCurrentThreadId();
    case WL_THREAD: return o->set;
    case WL_TIMER:
        if (o->due && now >= o->due) {
            o->set = 1;
            o->due = o->period ? o->due + ((now - o->due) / o->period + 1) * o->period : 0;
        }
        return o->set;
    }
    return 0;
}

static void take(WlObj *o)
{
    if ((o->kind == WL_EVENT || o->kind == WL_TIMER) && !o->manual) o->set = 0;
    else if (o->kind == WL_SEMAPHORE) o->n--;
    else if (o->kind == WL_MUTEX) o->n++, o->owner = GetCurrentThreadId();
}

DWORD WaitForMultipleObjects(DWORD n, const HANDLE *h, BOOL all, DWORD ms)
{
    Seat seat[MAXIMUM_WAIT_OBJECTS];
    WlObj *const *o = (WlObj *const *)h;
    int64_t now = 0, end = ms && ms != INFINITE ? wl_now() + (int64_t)ms * 1000000 : 0;
    DWORD got = WAIT_TIMEOUT, i;
    int seated = 0;
    if (!n || n > MAXIMUM_WAIT_OBJECTS) return t_error = ERROR_INVALID_PARAMETER, WAIT_FAILED;
    for (i = 0; i < n; i++)
        if (!wl_is(h[i], 0) || o[i]->kind == WL_FILE || o[i]->kind == WL_FIND) return t_error = ERROR_INVALID_HANDLE, WAIT_FAILED;
    pthread_mutex_lock(&g_m);
    for (;;) {
        int64_t until = end;
        DWORD on = 0;
        for (i = 0; i < n && !now; i++)
            if (o[i]->kind == WL_TIMER && o[i]->due) now = wl_now();
        for (i = 0; i < n; i++) {
            if (!ready(o[i], now)) {
                if (o[i]->due && (!until || o[i]->due < until)) until = o[i]->due;
                continue;
            }
            on++;
            if (!all) { take(o[i]); got = WAIT_OBJECT_0 + i; break; }
        }
        if (all && on == n) {
            for (i = 0; i < n; i++) take(o[i]);
            got = WAIT_OBJECT_0;
        }
        if (got != WAIT_TIMEOUT || !ms || (end && wl_now() >= end)) break;
        if (!seated) {
            if (!t_wait_made) {
                pthread_condattr_t a;
                pthread_condattr_init(&a), pthread_condattr_setclock(&a, CLOCK_MONOTONIC);
                pthread_cond_init(&t_wait.c, &a), t_wait_made = 1;
            }
            for (i = 0; i < n; i++) seat[i].w = &t_wait, seat[i].next = o[i]->seats, o[i]->seats = &seat[i];
            seated = 1;
        }
        t_wait.woken = 0;
        if (until) {
            struct timespec ts = at_ns(until);
            pthread_cond_timedwait(&t_wait.c, &g_m, &ts);
        } else pthread_cond_wait(&t_wait.c, &g_m);
        now = 0;
    }
    for (i = 0; seated && i < n; i++) {
        Seat **p = &o[i]->seats;
        while (*p && *p != &seat[i]) p = &(*p)->next;
        if (*p) *p = seat[i].next;
    }
    pthread_mutex_unlock(&g_m);
    return got;
}

DWORD WaitForSingleObject(HANDLE h, DWORD ms) { return WaitForMultipleObjects(1, &h, FALSE, ms); }

BOOL SetEvent(HANDLE h)
{
    WlObj *o = (WlObj *)h;
    if (!wl_is(h, WL_EVENT)) return t_error = ERROR_INVALID_HANDLE, FALSE;
    pthread_mutex_lock(&g_m);
    o->set = 1, wake(o);
    pthread_mutex_unlock(&g_m);
    return TRUE;
}

BOOL ResetEvent(HANDLE h)
{
    if (!wl_is(h, WL_EVENT)) return t_error = ERROR_INVALID_HANDLE, FALSE;
    pthread_mutex_lock(&g_m);
    ((WlObj *)h)->set = 0;
    pthread_mutex_unlock(&g_m);
    return TRUE;
}

BOOL ReleaseSemaphore(HANDLE h, LONG n, LONG *before)
{
    WlObj *o = (WlObj *)h;
    BOOL ok;
    if (!wl_is(h, WL_SEMAPHORE)) return t_error = ERROR_INVALID_HANDLE, FALSE;
    pthread_mutex_lock(&g_m);
    ok = n > 0 && o->n <= o->most - n;
    if (before) *before = o->n;
    if (ok) o->n += n, wake(o);
    pthread_mutex_unlock(&g_m);
    return ok;
}

BOOL ReleaseMutex(HANDLE h)
{
    WlObj *o = (WlObj *)h;
    BOOL ok;
    if (!wl_is(h, WL_MUTEX)) return FALSE;
    pthread_mutex_lock(&g_m);
    ok = o->n > 0 && o->owner == GetCurrentThreadId();
    if (ok && !--o->n) o->owner = 0, wake(o);
    pthread_mutex_unlock(&g_m);
    return ok;
}

BOOL SetWaitableTimer(HANDLE h, const LARGE_INTEGER *due, LONG period_ms, void *fn, void *arg, BOOL resume)
{
    WlObj *o = (WlObj *)h;
    int64_t at;
    (void)fn, (void)arg, (void)resume;
    if (!wl_is(h, WL_TIMER)) return FALSE;
    if (due->QuadPart > 0) { /* a date, in 100 ns since 1601 */
        FILETIME f;
        ULARGE_INTEGER n;
        GetSystemTimePreciseAsFileTime(&f);
        n.LowPart = f.dwLowDateTime, n.HighPart = f.dwHighDateTime;
        at = wl_now() + (due->QuadPart - (int64_t)n.QuadPart) * 100;
    } else at = wl_now() - due->QuadPart * 100;
    pthread_mutex_lock(&g_m);
    o->set = 0, o->due = at > 0 ? at : 1, o->period = (int64_t)period_ms * 1000000;
    wake(o); /* who waits already works out its time again */
    pthread_mutex_unlock(&g_m);
    return TRUE;
}

BOOL CancelWaitableTimer(HANDLE h)
{
    if (!wl_is(h, WL_TIMER)) return FALSE;
    pthread_mutex_lock(&g_m);
    ((WlObj *)h)->due = 0;
    pthread_mutex_unlock(&g_m);
    return TRUE;
}

HANDLE CreateEventW(void *sa, BOOL manual, BOOL set, const wchar_t *name)
{
    WlObj *o = obj(WL_EVENT);
    (void)sa, (void)name;
    if (o) o->manual = manual, o->set = set != 0;
    return o;
}
HANDLE CreateEventA(void *sa, BOOL manual, BOOL set, const char *name) { return (void)name, CreateEventW(sa, manual, set, NULL); }
HANDLE CreateSemaphoreW(void *sa, LONG n, LONG most, const wchar_t *name)
{
    WlObj *o = most > 0 && n >= 0 && n <= most ? obj(WL_SEMAPHORE) : NULL;
    (void)sa, (void)name;
    if (o) o->n = n, o->most = most;
    return o;
}
HANDLE CreateSemaphoreA(void *sa, LONG n, LONG most, const char *name) { return (void)name, CreateSemaphoreW(sa, n, most, NULL); }
HANDLE CreateMutexW(void *sa, BOOL own, const wchar_t *name)
{
    WlObj *o = obj(WL_MUTEX);
    (void)sa, (void)name;
    if (o && own) take(o);
    return o;
}
HANDLE CreateWaitableTimerW(void *sa, BOOL manual, const wchar_t *name)
{
    WlObj *o = obj(WL_TIMER);
    (void)sa, (void)name;
    if (o) o->manual = manual;
    return o;
}
HANDLE CreateWaitableTimerA(void *sa, BOOL manual, const char *name) { return (void)name, CreateWaitableTimerW(sa, manual, NULL); }
HANDLE CreateWaitableTimerExW(void *sa, const wchar_t *name, DWORD flags, DWORD access) { return (void)flags, (void)access, CreateWaitableTimerW(sa, FALSE, name); }

/* ---- handles */
static WlObj g_process = {.kind = WL_PROCESS, .refs = 1 << 30};
HANDLE GetCurrentProcess(void) { return &g_process; }
DWORD GetCurrentProcessId(void) { return (DWORD)getpid(); }

int wl_is(HANDLE h, int kind)
{
    const WlObj *o = (const WlObj *)h;
    return o && h != INVALID_HANDLE_VALUE && (kind ? o->kind == kind : o->kind >= WL_EVENT && o->kind < WL_KINDS);
}

BOOL CloseHandle(HANDLE h)
{
    WlObj *o = (WlObj *)h;
    int last;
    if (!wl_is(h, 0)) return t_error = ERROR_INVALID_HANDLE, FALSE;
    if (o->kind == WL_FILE) return wl_file_close(h);
    pthread_mutex_lock(&g_m);
    last = --o->refs == 0;
    if (last) o->kind = 0;
    pthread_mutex_unlock(&g_m);
    if (last) free(o);
    return TRUE;
}

BOOL DuplicateHandle(HANDLE p, HANDLE h, HANDLE q, HANDLE *out, DWORD access, BOOL inherit, DWORD options)
{
    (void)p, (void)q, (void)access, (void)inherit;
    if (!wl_is(h, 0)) return t_error = ERROR_INVALID_HANDLE, FALSE;
    *out = h;
    if (options & DUPLICATE_CLOSE_SOURCE) return TRUE;
    if (((WlObj *)h)->kind == WL_FILE) return *out = NULL, FALSE;
    pthread_mutex_lock(&g_m);
    ((WlObj *)h)->refs++;
    pthread_mutex_unlock(&g_m);
    return TRUE;
}

/* ---- threads */
#define FLS_MAX 64
static struct { int used; PFLS_CALLBACK_FUNCTION fn; } g_fls[FLS_MAX];
static __thread void *t_fls[FLS_MAX];

static void *thread_body(void *p)
{
    WlObj *o = (WlObj *)p;
    t_self = o;
    prctl(PR_SET_TIMERSLACK, 1ul); /* a wait ends at its time, not up to 50 us after it */
    pthread_mutex_lock(&g_m);
    o->tid = GetCurrentThreadId();
    wake(o);
    while (!o->gate) {
        Seat s = {&t_wait, o->seats};
        if (!t_wait_made) pthread_cond_init(&t_wait.c, NULL);
        o->seats = &s;
        pthread_cond_wait(&t_wait.c, &g_m);
        for (Seat **q = &o->seats; *q; q = &(*q)->next)
            if (*q == &s) { *q = s.next; break; }
        if (!t_wait_made) pthread_cond_destroy(&t_wait.c);
    }
    pthread_mutex_unlock(&g_m);
    if (o->prio) SetThreadPriority(o, o->prio);
    if (!setjmp(o->out)) o->code = o->fn(o->arg);
    for (int i = 0; i < FLS_MAX; i++)
        if (g_fls[i].used && g_fls[i].fn && t_fls[i]) g_fls[i].fn(t_fls[i]);
    pthread_mutex_lock(&g_m);
    o->set = 1, wake(o);
    pthread_mutex_unlock(&g_m);
    CloseHandle(o);
    return NULL;
}

HANDLE CreateThread(void *sa, SIZE_T stack, LPTHREAD_START_ROUTINE fn, LPVOID arg, DWORD flags, DWORD *id)
{
    WlObj *o = obj(WL_THREAD);
    pthread_attr_t a;
    (void)sa;
    if (!o) return NULL;
    o->fn = fn, o->arg = arg, o->refs = 2, o->gate = !(flags & CREATE_SUSPENDED);
    pthread_attr_init(&a);
    pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&a, stack < (1u << 20) ? 1u << 20 : (stack + 0xffffu) & ~(SIZE_T)0xffff);
    if (pthread_create(&o->t, &a, thread_body, o)) return free(o), t_error = ERROR_INVALID_PARAMETER, NULL;
    pthread_attr_destroy(&a);
    if (id) {
        while (!__atomic_load_n(&o->tid, __ATOMIC_ACQUIRE)) sched_yield();
        *id = o->tid;
    }
    return o;
}

void ExitThread(DWORD code)
{
    if (!t_self || !t_self->fn) pthread_exit(NULL);
    t_self->code = code;
    longjmp(t_self->out, 1);
}

DWORD ResumeThread(HANDLE h)
{
    WlObj *o = (WlObj *)h;
    DWORD was;
    if (!wl_is(h, WL_THREAD)) return (DWORD)-1;
    pthread_mutex_lock(&g_m);
    was = !o->gate, o->gate = 1, wake(o);
    pthread_mutex_unlock(&g_m);
    return was;
}

DWORD SuspendThread(HANDLE h) { return (void)h, (DWORD)-1; } /* only for the profilers and memory watches, which do without */
HANDLE OpenThread(DWORD access, BOOL inherit, DWORD id) { return (void)access, (void)inherit, (void)id, NULL; }
HANDLE GetCurrentThread(void) { return self(); }
DWORD GetThreadId(HANDLE h)
{
    if (!wl_is(h, WL_THREAD)) return 0;
    while (!__atomic_load_n(&((WlObj *)h)->tid, __ATOMIC_ACQUIRE)) sched_yield();
    return ((WlObj *)h)->tid;
}

BOOL SetThreadPriority(HANDLE h, int p) /* raising it needs a permission most players' accounts lack: then it stays */
{
    WlObj *o = (WlObj *)h;
    if (!wl_is(h, WL_THREAD)) return FALSE;
    o->prio = p;
    if (o->tid) setpriority(PRIO_PROCESS, o->tid, p > 0 ? -p * 5 < -15 ? -15 : -p * 5 : -p * 5 > 15 ? 15 : -p * 5);
    return TRUE;
}
int GetThreadPriority(HANDLE h) { return wl_is(h, WL_THREAD) ? ((WlObj *)h)->prio : 0; }

HRESULT SetThreadDescription(HANDLE h, const wchar_t *name)
{
    char s[16];
    size_t i = 0;
    for (; name[i] && i < 15; i++) s[i] = name[i] < 128 ? (char)name[i] : '?';
    s[i] = 0;
    return wl_is(h, WL_THREAD) && !pthread_setname_np(((WlObj *)h)->t, s) ? S_OK : E_FAIL;
}

BOOL GetExitCodeThread(HANDLE h, DWORD *code) { return wl_is(h, WL_THREAD) ? (*code = ((WlObj *)h)->set ? ((WlObj *)h)->code : 259u, TRUE) : FALSE; }
BOOL SwitchToThread(void) { return sched_yield() == 0; }
void Sleep(DWORD ms)
{
    struct timespec t = at_ns((int64_t)ms * 1000000);
    if (!ms) sched_yield();
    else while (nanosleep(&t, &t) && errno == EINTR) {}
}

DWORD FlsAlloc(PFLS_CALLBACK_FUNCTION fn)
{
    for (DWORD i = 0; i < FLS_MAX; i++)
        if (!__sync_lock_test_and_set(&g_fls[i].used, 1)) return g_fls[i].fn = fn, i;
    return FLS_OUT_OF_INDEXES;
}
LPVOID FlsGetValue(DWORD i) { return i < FLS_MAX ? t_fls[i] : NULL; }
BOOL FlsSetValue(DWORD i, LPVOID v) { return i < FLS_MAX ? (t_fls[i] = v, TRUE) : FALSE; }
DWORD TlsAlloc(void) { return FlsAlloc(NULL); }
LPVOID TlsGetValue(DWORD i) { return FlsGetValue(i); }
BOOL TlsSetValue(DWORD i, LPVOID v) { return FlsSetValue(i, v); }
BOOL TlsFree(DWORD i) { return i < FLS_MAX && g_fls[i].used ? (g_fls[i].used = 0, TRUE) : FALSE; }
