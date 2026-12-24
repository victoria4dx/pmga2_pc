/* Shared by winlx_*.c: the kinds of object a HANDLE is. */
#pragma once
#include <windows.h>
typedef struct WlObj WlObj;
enum { WL_EVENT = 0x5701, WL_SEMAPHORE, WL_MUTEX, WL_TIMER, WL_THREAD, WL_PROCESS, WL_FILE, WL_FIND, WL_KINDS };
int wl_is(HANDLE h, int kind); /* kind 0: any object */
int64_t wl_now(void);          /* the steady clock, ns */
BOOL wl_file_close(HANDLE h);  /* winlx_file.c */
DWORD wl_error(void);          /* errno as Windows' error, kept for GetLastError */
#define WL_PATH 4400            /* a path's room */
const char *wl_real(const char *path, char out[WL_PATH]); /* winlx_file.c: a path as Linux has it */
char *wl_narrow(const wchar_t *w, char out[WL_PATH]);
#define WL_REAL(p) wl_real((p), (char[WL_PATH]){0})
#define WL_NARROW(w) wl_narrow((w), (char[WL_PATH]){0})
