/* The few Windows names xma_decoder.c uses, for the Linux build of the same file (build.py --linux): a once, a lock, a library.
 * Nearest existing: DecompPipeline's port/base/linux/include/windows.h - the game's, in another repository; this library stands alone. */
#pragma once
#include <dlfcn.h>
#include <pthread.h>
#include <stdint.h>
#include <string.h>
typedef int BOOL;
typedef unsigned DWORD;
typedef void *HANDLE;
typedef void *HMODULE;
typedef void *FARPROC;
typedef pthread_once_t INIT_ONCE, *PINIT_ONCE;
typedef pthread_mutex_t SRWLOCK;
#define CALLBACK
#define TRUE 1
#define INIT_ONCE_STATIC_INIT PTHREAD_ONCE_INIT
#define SRWLOCK_INIT PTHREAD_MUTEX_INITIALIZER
#define AcquireSRWLockExclusive pthread_mutex_lock
#define ReleaseSRWLockExclusive pthread_mutex_unlock
#define GetProcAddress dlsym
#define InitOnceExecuteOnce(once, fn, a, b) do { static BOOL (*f_)(PINIT_ONCE, void *, void **) = fn; (void)f_; pthread_once(once, init_once); } while (0)
#define WriteFile(h, p, n, put, x) ((void)(h), (void)(put))
#define CloseHandle(h) ((void)(h))
static BOOL init(PINIT_ONCE once, void *param, void **ctx);
static inline void init_once(void) { init(0, 0, 0); }
