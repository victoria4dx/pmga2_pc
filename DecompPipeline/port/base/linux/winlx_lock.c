/* Windows locks for the Linux build (include/windows.h): a slim lock is a pthread rwlock and a critical section a pthread mutex with its owner beside it,
 * so the uncontended case is as cheap as Windows' own; waits on an address are the kernel's futex.
 * Nearest existing: winlx_sync.c's objects - one lock guards all of those, too slow for these. */
#include <windows.h>
#include <unistd.h>
#include <linux/futex.h>
#include <pthread.h>
#include <sys/syscall.h>

static struct timespec at_ns(int64_t ns) { struct timespec t = {ns / 1000000000, ns % 1000000000}; return t; }
#define RW(l) ((pthread_rwlock_t *)(void *)(l))
#define CS(c) ((pthread_mutex_t *)(void *)(c))
_Static_assert(sizeof(pthread_rwlock_t) <= sizeof(SRWLOCK) && sizeof(pthread_mutex_t) <= 64, "room");
void InitializeSRWLock(SRWLOCK *l) { memset(l, 0, sizeof *l); }
void AcquireSRWLockExclusive(SRWLOCK *l) { pthread_rwlock_wrlock(RW(l)); }
void ReleaseSRWLockExclusive(SRWLOCK *l) { pthread_rwlock_unlock(RW(l)); }
void AcquireSRWLockShared(SRWLOCK *l) { pthread_rwlock_rdlock(RW(l)); }
void ReleaseSRWLockShared(SRWLOCK *l) { pthread_rwlock_unlock(RW(l)); }
BOOLEAN TryAcquireSRWLockExclusive(SRWLOCK *l) { return !pthread_rwlock_trywrlock(RW(l)); }
BOOLEAN TryAcquireSRWLockShared(SRWLOCK *l) { return !pthread_rwlock_tryrdlock(RW(l)); }

void InitializeCriticalSection(CRITICAL_SECTION *c) { memset(c, 0, sizeof *c); }
BOOL InitializeCriticalSectionAndSpinCount(CRITICAL_SECTION *c, DWORD spin) { return (void)spin, InitializeCriticalSection(c), TRUE; }
void DeleteCriticalSection(CRITICAL_SECTION *c) { (void)c; }
void EnterCriticalSection(CRITICAL_SECTION *c)
{
    HANDLE me = (HANDLE)(uintptr_t)GetCurrentThreadId();
    if (__atomic_load_n(&c->OwningThread, __ATOMIC_RELAXED) == me) { c->RecursionCount++; return; }
    pthread_mutex_lock(CS(c));
    __atomic_store_n(&c->OwningThread, me, __ATOMIC_RELAXED), c->RecursionCount = 1;
}
BOOL TryEnterCriticalSection(CRITICAL_SECTION *c)
{
    HANDLE me = (HANDLE)(uintptr_t)GetCurrentThreadId();
    if (__atomic_load_n(&c->OwningThread, __ATOMIC_RELAXED) == me) return c->RecursionCount++, TRUE;
    if (pthread_mutex_trylock(CS(c))) return FALSE;
    __atomic_store_n(&c->OwningThread, me, __ATOMIC_RELAXED), c->RecursionCount = 1;
    return TRUE;
}
void LeaveCriticalSection(CRITICAL_SECTION *c)
{
    if (--c->RecursionCount > 0) return;
    __atomic_store_n(&c->OwningThread, NULL, __ATOMIC_RELAXED);
    pthread_mutex_unlock(CS(c));
}

static int futex(volatile void *at, int op, uint32_t v, const struct timespec *t) { return (int)syscall(SYS_futex, at, op | FUTEX_PRIVATE_FLAG, v, t, NULL, 0); }

BOOL WaitOnAddress(volatile void *at, void *old, SIZE_T size, DWORD ms) /* 4 bytes, or the low 4 of 8 */
{
    uint32_t v;
    struct timespec t = at_ns((int64_t)ms * 1000000);
    memcpy(&v, old, size < 4 ? size : 4);
    if (futex(at, FUTEX_WAIT, v, ms == INFINITE ? NULL : &t) && errno == ETIMEDOUT) return SetLastError(ERROR_TIMEOUT), FALSE;
    return TRUE;
}
void WakeByAddressSingle(void *at) { futex(at, FUTEX_WAKE, 1, NULL); }
void WakeByAddressAll(void *at) { futex(at, FUTEX_WAKE, INT_MAX, NULL); }

BOOL InitOnceExecuteOnce(INIT_ONCE *o, PINIT_ONCE_FN fn, PVOID arg, PVOID *ctx)
{
    for (;;) {
        int32_t was = __sync_val_compare_and_swap(&o->state, 0, 1);
        if (was == 2) return TRUE;
        if (was == 1) { futex(&o->state, FUTEX_WAIT, 1, NULL); continue; }
        BOOL ok = fn(o, arg, ctx);
        __atomic_store_n(&o->state, ok ? 2 : 0, __ATOMIC_RELEASE);
        futex(&o->state, FUTEX_WAKE, INT_MAX, NULL);
        return ok;
    }
}
