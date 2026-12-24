/* The part of Windows the kit calls, for the Linux build: the types are DXVK native's (windows_base.h, which its Direct3D headers need too), the calls
 * are winlx_*.c beside this folder. Only what the kit uses is here, with the meaning the kit relies on; a call with nothing behind it on Linux
 * (another thread's registers, a window's style) fails as Windows' own can, and the kit already carries on without it.
 * Nearest existing: DXVK native's windows_base.h - types and no calls. */
#pragma once
#include "ms_crt.h"
#include "windows_base.h"
#include "unknwn.h"
#include "intrin.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef unsigned char BOOLEAN, *PBYTE, *LPBYTE;
typedef int64_t LONG64, *PLONG64, __time64_ms;
typedef uint64_t DWORD64, ULONG64, DWORDLONG, *PDWORD64;
typedef LONG *PLONG;
typedef ULONG *PULONG;
typedef DWORD *PDWORD;
typedef WORD *LPWORD, ATOM;
typedef HANDLE *PHANDLE, HGLOBAL, HLOCAL, HMENU, HICON, HCURSOR, HBRUSH, HFONT, HGDIOBJ, HRGN;
typedef HMODULE *PHMODULE;
typedef uintptr_t WPARAM, DWORD_PTR, *PDWORD_PTR;
typedef intptr_t LPARAM, LRESULT, SSIZE_T;
typedef int32_t NTSTATUS;
typedef void *FARPROC, *LPTOP_LEVEL_EXCEPTION_FILTER;
typedef union { struct { DWORD LowPart, HighPart; }; struct { DWORD LowPart, HighPart; } u; ULONGLONG QuadPart; } ULARGE_INTEGER, *PULARGE_INTEGER;
typedef LARGE_INTEGER *PLARGE_INTEGER;
typedef struct { DWORD dwLowDateTime, dwHighDateTime; } FILETIME, *PFILETIME;
typedef struct { WORD wYear, wMonth, wDayOfWeek, wDay, wHour, wMinute, wSecond, wMilliseconds; } SYSTEMTIME;
#define APIENTRY
#define CALLBACK
#define UNREFERENCED_PARAMETER(x) ((void)(x))
#define DECLSPEC_NORETURN __attribute__((noreturn))
#define INFINITE 0xffffffffu
#define ERROR_SUCCESS 0u
#define ERROR_FILE_NOT_FOUND 2u
#define ERROR_PATH_NOT_FOUND 3u
#define ERROR_ACCESS_DENIED 5u
#define ERROR_INVALID_HANDLE 6u
#define ERROR_NO_MORE_FILES 18u
#define ERROR_SHARING_VIOLATION 32u
#define ERROR_HANDLE_DISK_FULL 39u
#define ERROR_HANDLE_EOF 38u
#define ERROR_FILE_EXISTS 80u
#define ERROR_INVALID_PARAMETER 87u
#define ERROR_DISK_FULL 112u
#define ERROR_INSUFFICIENT_BUFFER 122u
#define ERROR_DIR_NOT_EMPTY 145u
#define ERROR_ALREADY_EXISTS 183u
#define ERROR_TIMEOUT 1460u
#define LOWORD(l) ((WORD)((DWORD_PTR)(l) & 0xffff))
#define HIWORD(l) ((WORD)(((DWORD_PTR)(l) >> 16) & 0xffff))
DWORD GetLastError(void);
void SetLastError(DWORD e);

/* threads, waits and locks: winlx_sync.c */
#define CREATE_SUSPENDED 4u
#define STACK_SIZE_PARAM_IS_A_RESERVATION 0x10000u
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 2u
#define TIMER_ALL_ACCESS 0x1f0003u
#define SYNCHRONIZE 0x100000u
#define THREAD_SUSPEND_RESUME 2u
#define THREAD_GET_CONTEXT 8u
#define THREAD_SET_CONTEXT 16u
#define THREAD_QUERY_INFORMATION 64u
#define THREAD_PRIORITY_IDLE (-15)
#define THREAD_PRIORITY_LOWEST (-2)
#define THREAD_PRIORITY_BELOW_NORMAL (-1)
#define THREAD_PRIORITY_NORMAL 0
#define THREAD_PRIORITY_ABOVE_NORMAL 1
#define THREAD_PRIORITY_HIGHEST 2
#define THREAD_PRIORITY_TIME_CRITICAL 15
#define TLS_OUT_OF_INDEXES 0xffffffffu
#define FLS_OUT_OF_INDEXES 0xffffffffu
#define MAXIMUM_WAIT_OBJECTS 64
typedef DWORD (*LPTHREAD_START_ROUTINE)(LPVOID);
typedef void (*PFLS_CALLBACK_FUNCTION)(PVOID);
typedef struct { DWORD dwProcessor; } PROCESSOR_NUMBER;
typedef struct { uint64_t w[8]; } SRWLOCK, *PSRWLOCK; /* a pthread_rwlock_t, all zero before its first use */
#define SRWLOCK_INIT {{0}}
typedef struct { uint64_t w[8]; HANDLE OwningThread; LONG RecursionCount; } CRITICAL_SECTION, *PCRITICAL_SECTION, *LPCRITICAL_SECTION;
typedef struct { uint64_t w[8]; } CONDITION_VARIABLE;
#define CONDITION_VARIABLE_INIT {{0}}
typedef struct { volatile int32_t state; } INIT_ONCE, *PINIT_ONCE;
#define INIT_ONCE_STATIC_INIT {0}
typedef BOOL (*PINIT_ONCE_FN)(PINIT_ONCE, PVOID, PVOID *);
HANDLE CreateThread(void *sa, SIZE_T stack, LPTHREAD_START_ROUTINE fn, LPVOID arg, DWORD flags, DWORD *id);
void ExitThread(DWORD code) DECLSPEC_NORETURN;
DWORD ResumeThread(HANDLE h);
DWORD SuspendThread(HANDLE h);
HANDLE OpenThread(DWORD access, BOOL inherit, DWORD id);
HANDLE GetCurrentThread(void);
DWORD GetCurrentThreadId(void);
DWORD GetThreadId(HANDLE h);
BOOL SetThreadPriority(HANDLE h, int p);
int GetThreadPriority(HANDLE h);
HRESULT SetThreadDescription(HANDLE h, const wchar_t *name);
BOOL GetExitCodeThread(HANDLE h, DWORD *code);
HANDLE GetCurrentProcess(void);
DWORD GetCurrentProcessId(void);
void Sleep(DWORD ms);
BOOL SwitchToThread(void);
HANDLE CreateEventA(void *sa, BOOL manual, BOOL set, const char *name);
HANDLE CreateEventW(void *sa, BOOL manual, BOOL set, const wchar_t *name);
HANDLE CreateSemaphoreA(void *sa, LONG n, LONG most, const char *name);
HANDLE CreateSemaphoreW(void *sa, LONG n, LONG most, const wchar_t *name);
HANDLE CreateMutexW(void *sa, BOOL own, const wchar_t *name);
HANDLE CreateWaitableTimerA(void *sa, BOOL manual, const char *name);
HANDLE CreateWaitableTimerW(void *sa, BOOL manual, const wchar_t *name);
HANDLE CreateWaitableTimerExW(void *sa, const wchar_t *name, DWORD flags, DWORD access);
BOOL SetWaitableTimer(HANDLE h, const LARGE_INTEGER *due, LONG period_ms, void *fn, void *arg, BOOL resume);
BOOL CancelWaitableTimer(HANDLE h);
BOOL SetEvent(HANDLE h);
BOOL ResetEvent(HANDLE h);
BOOL ReleaseSemaphore(HANDLE h, LONG n, LONG *before);
BOOL ReleaseMutex(HANDLE h);
DWORD WaitForSingleObject(HANDLE h, DWORD ms);
DWORD WaitForMultipleObjects(DWORD n, const HANDLE *h, BOOL all, DWORD ms);
BOOL CloseHandle(HANDLE h);
BOOL DuplicateHandle(HANDLE p, HANDLE h, HANDLE q, HANDLE *out, DWORD access, BOOL inherit, DWORD options);
void InitializeSRWLock(SRWLOCK *l);
void AcquireSRWLockExclusive(SRWLOCK *l);
void ReleaseSRWLockExclusive(SRWLOCK *l);
void AcquireSRWLockShared(SRWLOCK *l);
void ReleaseSRWLockShared(SRWLOCK *l);
BOOLEAN TryAcquireSRWLockExclusive(SRWLOCK *l);
BOOLEAN TryAcquireSRWLockShared(SRWLOCK *l);
void InitializeCriticalSection(CRITICAL_SECTION *c);
BOOL InitializeCriticalSectionAndSpinCount(CRITICAL_SECTION *c, DWORD spin);
void DeleteCriticalSection(CRITICAL_SECTION *c);
void EnterCriticalSection(CRITICAL_SECTION *c);
BOOL TryEnterCriticalSection(CRITICAL_SECTION *c);
void LeaveCriticalSection(CRITICAL_SECTION *c);
BOOL InitOnceExecuteOnce(INIT_ONCE *o, PINIT_ONCE_FN fn, PVOID arg, PVOID *ctx);
BOOL WaitOnAddress(volatile void *at, void *old, SIZE_T size, DWORD ms);
void WakeByAddressSingle(void *at);
void WakeByAddressAll(void *at);
DWORD TlsAlloc(void);
BOOL TlsFree(DWORD i);
LPVOID TlsGetValue(DWORD i);
BOOL TlsSetValue(DWORD i, LPVOID v);
DWORD FlsAlloc(PFLS_CALLBACK_FUNCTION fn);
LPVOID FlsGetValue(DWORD i);
BOOL FlsSetValue(DWORD i, LPVOID v);

/* time: winlx_misc.c */
BOOL QueryPerformanceCounter(LARGE_INTEGER *t);
BOOL QueryPerformanceFrequency(LARGE_INTEGER *f);
ULONGLONG GetTickCount64(void);
DWORD GetTickCount(void);
void GetLocalTime(SYSTEMTIME *t);
void GetSystemTime(SYSTEMTIME *t);
void GetSystemTimeAsFileTime(FILETIME *t);
void GetSystemTimePreciseAsFileTime(FILETIME *t);
BOOL GetProcessTimes(HANDLE h, FILETIME *made, FILETIME *ended, FILETIME *kernel, FILETIME *user);
BOOL QueryThreadCycleTime(HANDLE h, ULONG64 *cycles);
#define timeBeginPeriod(ms) 0
#define timeEndPeriod(ms) 0

/* memory: winlx_misc.c */
#define PAGE_NOACCESS 1u
#define PAGE_READONLY 2u
#define PAGE_READWRITE 4u
#define PAGE_EXECUTE_READWRITE 0x40u
#define PAGE_GUARD 0x100u
#define MEM_COMMIT 0x1000u
#define MEM_RESERVE 0x2000u
#define MEM_DECOMMIT 0x4000u
#define MEM_RELEASE 0x8000u
#define MEM_FREE 0x10000u
#define MEM_WRITE_WATCH 0x200000u
#define WRITE_WATCH_FLAG_RESET 1u
typedef struct { PVOID BaseAddress, AllocationBase; DWORD AllocationProtect; SIZE_T RegionSize; DWORD State, Protect, Type; } MEMORY_BASIC_INFORMATION;
LPVOID VirtualAlloc(LPVOID at, SIZE_T size, DWORD type, DWORD protect);
BOOL VirtualFree(LPVOID at, SIZE_T size, DWORD type);
BOOL VirtualProtect(LPVOID at, SIZE_T size, DWORD protect, DWORD *old);
SIZE_T VirtualQuery(LPCVOID at, MEMORY_BASIC_INFORMATION *m, SIZE_T size);
UINT GetWriteWatch(DWORD flags, PVOID at, SIZE_T size, PVOID *pages, ULONG_PTR *n, DWORD *gran);
#define GMEM_MOVEABLE 2u
HLOCAL LocalFree(HLOCAL h);
#define SecureZeroMemory(p, n) explicit_bzero((p), (n))
#define CopyMemory memcpy

/* a fault in the game's memory: winlx_misc.c */
#define EXCEPTION_ACCESS_VIOLATION 0xC0000005u
#define EXCEPTION_SINGLE_STEP 0x80000004u
#define EXCEPTION_STACK_OVERFLOW 0xC00000FDu
#define EXCEPTION_CONTINUE_EXECUTION (-1)
#define EXCEPTION_CONTINUE_SEARCH 0
#define EXCEPTION_EXECUTE_HANDLER 1
#define CONTEXT_CONTROL 0x100001u
#define CONTEXT_INTEGER 0x100002u
#define CONTEXT_FULL 0x10000Bu
#define CONTEXT_DEBUG_REGISTERS 0x100010u
#define UNW_FLAG_NHANDLER 0u
typedef struct { DWORD ContextFlags; DWORD64 Dr0, Dr1, Dr2, Dr3, Dr6, Dr7, Rax, Rcx, Rdx, Rbx, Rsp, Rbp, Rsi, Rdi, R8, R9, R10, R11, R12, R13, R14, R15, Rip; } CONTEXT, *PCONTEXT;
typedef struct { DWORD ExceptionCode, ExceptionFlags; PVOID ExceptionAddress; DWORD NumberParameters; ULONG_PTR ExceptionInformation[15]; } EXCEPTION_RECORD;
typedef struct { EXCEPTION_RECORD *ExceptionRecord; CONTEXT *ContextRecord; } EXCEPTION_POINTERS;
typedef LONG (*PVECTORED_EXCEPTION_HANDLER)(EXCEPTION_POINTERS *);
typedef struct { DWORD BeginAddress, EndAddress, UnwindData; } RUNTIME_FUNCTION, *PRUNTIME_FUNCTION;
PVOID AddVectoredExceptionHandler(ULONG first, PVECTORED_EXCEPTION_HANDLER fn);
#define GetThreadContext(h, c) ((void)(h), (void)(c), FALSE)
#define SetThreadContext(h, c) ((void)(h), (void)(c), FALSE)
#define RtlLookupFunctionEntry(rip, img, t) ((void)(rip), (void)(img), (PRUNTIME_FUNCTION)NULL)
#define RtlVirtualUnwind(a, b, c, d, e, f, g, h) ((void)(e), (PVOID)NULL)
#undef __try
#undef __except
#undef __finally
#define __try if (1)
#define __except(x) else if (0)
#define GetExceptionCode() 0u

/* files: winlx_file.c */
#define GENERIC_READ 0x80000000u
#define GENERIC_WRITE 0x40000000u
#define DELETE 0x10000u
#define FILE_SHARE_READ 1u
#define FILE_SHARE_WRITE 2u
#define FILE_SHARE_DELETE 4u
#define CREATE_NEW 1u
#define CREATE_ALWAYS 2u
#define OPEN_EXISTING 3u
#define OPEN_ALWAYS 4u
#define TRUNCATE_EXISTING 5u
#define FILE_ATTRIBUTE_READONLY 1u
#define FILE_ATTRIBUTE_HIDDEN 2u
#define FILE_ATTRIBUTE_DIRECTORY 16u
#define FILE_ATTRIBUTE_ARCHIVE 32u
#define FILE_ATTRIBUTE_NORMAL 128u
#define FILE_ATTRIBUTE_TEMPORARY 256u
#define FILE_ATTRIBUTE_REPARSE_POINT 1024u
#define FILE_FLAG_DELETE_ON_CLOSE 0x4000000u
#define FILE_FLAG_SEQUENTIAL_SCAN 0x8000000u
#define FILE_FLAG_BACKUP_SEMANTICS 0x2000000u
#define INVALID_FILE_ATTRIBUTES 0xffffffffu
#define FILE_BEGIN 0u
#define FILE_CURRENT 1u
#define FILE_END 2u
#define MOVEFILE_REPLACE_EXISTING 1u
#define MOVEFILE_WRITE_THROUGH 8u
#define CP_ACP 0u
#define CP_UTF8 65001u
typedef enum { GetFileExInfoStandard } GET_FILEEX_INFO_LEVELS;
typedef struct { DWORD dwFileAttributes; FILETIME ftCreationTime, ftLastAccessTime, ftLastWriteTime; DWORD nFileSizeHigh, nFileSizeLow; } WIN32_FILE_ATTRIBUTE_DATA;
typedef struct { DWORD dwFileAttributes; FILETIME ftCreationTime, ftLastAccessTime, ftLastWriteTime; DWORD nFileSizeHigh, nFileSizeLow; char cFileName[260]; } WIN32_FIND_DATAA;
typedef struct { DWORD dwFileAttributes; FILETIME ftCreationTime, ftLastAccessTime, ftLastWriteTime; DWORD nFileSizeHigh, nFileSizeLow; wchar_t cFileName[260]; } WIN32_FIND_DATAW;
typedef struct { DWORD dwFileAttributes; FILETIME ftCreationTime, ftLastAccessTime, ftLastWriteTime; DWORD dwVolumeSerialNumber, nFileSizeHigh, nFileSizeLow, nNumberOfLinks, nFileIndexHigh, nFileIndexLow; } BY_HANDLE_FILE_INFORMATION;
typedef struct { ULONG_PTR Internal, InternalHigh; DWORD Offset, OffsetHigh; HANDLE hEvent; } OVERLAPPED;
HANDLE CreateFileA(const char *path, DWORD access, DWORD share, void *sa, DWORD how, DWORD flags, HANDLE like);
HANDLE CreateFileW(const wchar_t *path, DWORD access, DWORD share, void *sa, DWORD how, DWORD flags, HANDLE like);
BOOL ReadFile(HANDLE h, LPVOID b, DWORD n, DWORD *got, OVERLAPPED *o);
BOOL WriteFile(HANDLE h, LPCVOID b, DWORD n, DWORD *put, OVERLAPPED *o);
BOOL SetFilePointerEx(HANDLE h, LARGE_INTEGER to, LARGE_INTEGER *now, DWORD from);
BOOL GetFileSizeEx(HANDLE h, LARGE_INTEGER *n);
BOOL SetEndOfFile(HANDLE h);
BOOL FlushFileBuffers(HANDLE h);
BOOL GetFileInformationByHandle(HANDLE h, BY_HANDLE_FILE_INFORMATION *i);
DWORD GetFileAttributesA(const char *path);
DWORD GetFileAttributesW(const wchar_t *path);
BOOL GetFileAttributesExA(const char *path, GET_FILEEX_INFO_LEVELS l, void *out);
BOOL GetFileAttributesExW(const wchar_t *path, GET_FILEEX_INFO_LEVELS l, void *out);
BOOL SetFileAttributesW(const wchar_t *path, DWORD a);
BOOL CreateDirectoryA(const char *path, void *sa);
BOOL CreateDirectoryW(const wchar_t *path, void *sa);
BOOL RemoveDirectoryA(const char *path);
BOOL RemoveDirectoryW(const wchar_t *path);
BOOL DeleteFileA(const char *path);
BOOL DeleteFileW(const wchar_t *path);
BOOL MoveFileW(const wchar_t *from, const wchar_t *to);
BOOL MoveFileExA(const char *from, const char *to, DWORD flags);
BOOL CopyFileA(const char *from, const char *to, BOOL fail_if_there);
HANDLE FindFirstFileA(const char *pattern, WIN32_FIND_DATAA *d);
HANDLE FindFirstFileW(const wchar_t *pattern, WIN32_FIND_DATAW *d);
BOOL FindNextFileA(HANDLE h, WIN32_FIND_DATAA *d);
BOOL FindNextFileW(HANDLE h, WIN32_FIND_DATAW *d);
BOOL FindClose(HANDLE h);
DWORD GetFullPathNameA(const char *path, DWORD cap, char *out, char **name);
DWORD GetFullPathNameW(const wchar_t *path, DWORD cap, wchar_t *out, wchar_t **name);
BOOL GetVolumePathNameA(const char *path, char *root, DWORD cap);
BOOL GetVolumeInformationA(const char *root, char *name, DWORD n, DWORD *serial, DWORD *longest, DWORD *flags, char *fs, DWORD m);
BOOL GetDiskFreeSpaceA(const char *root, DWORD *per_unit, DWORD *per_sector, DWORD *free_units, DWORD *units);
BOOL GetDiskFreeSpaceExA(const char *path, ULARGE_INTEGER *avail, ULARGE_INTEGER *total, ULARGE_INTEGER *free_all);
BOOL GetDiskFreeSpaceExW(const wchar_t *path, ULARGE_INTEGER *avail, ULARGE_INTEGER *total, ULARGE_INTEGER *free_all);
int MultiByteToWideChar(UINT cp, DWORD flags, const char *s, int n, wchar_t *w, int cap);
int WideCharToMultiByte(UINT cp, DWORD flags, const wchar_t *w, int n, char *s, int cap, const char *def, BOOL *used);

/* the process: winlx_misc.c */
#define ABOVE_NORMAL_PRIORITY_CLASS 0x8000u
#define PROCESS_POWER_THROTTLING_CURRENT_VERSION 1u
#define PROCESS_POWER_THROTTLING_EXECUTION_SPEED 1u
#define LOAD_WITH_ALTERED_SEARCH_PATH 8u
#define CTRL_C_EVENT 0u
#define CTRL_BREAK_EVENT 1u
#define CTRL_CLOSE_EVENT 2u
#define CTRL_LOGOFF_EVENT 5u
#define CTRL_SHUTDOWN_EVENT 6u
#define STD_OUTPUT_HANDLE ((DWORD)-11)
#define ATTACH_PARENT_PROCESS ((DWORD)-1)
#define MB_ICONINFORMATION 0x40u
#define MB_ICONWARNING 0x30u
#define MB_ICONERROR 0x10u
typedef struct { DWORD Version, ControlMask, StateMask; } PROCESS_POWER_THROTTLING_STATE;
typedef struct { DWORD dwNumberOfProcessors, dwPageSize; DWORD_PTR dwActiveProcessorMask; } SYSTEM_INFO;
typedef struct { DWORD cb; } STARTUPINFOW;
typedef struct { HANDLE hProcess, hThread; DWORD dwProcessId, dwThreadId; } PROCESS_INFORMATION;
typedef struct { int x, y; } POINTL_;
typedef struct { DWORD dmSize, dmPelsWidth, dmPelsHeight, dmBitsPerPel, dmDisplayFrequency, dmDisplayFlags; } DEVMODEW;
typedef BOOL (*PHANDLER_ROUTINE)(DWORD);
#define SetPriorityClass(p, c) ((void)(p), TRUE)
#define SetProcessInformation(p, w, s, n) ((void)(s), TRUE)
#define SetConsoleCtrlHandler(f, on) wl_on_stop(f)
#define AttachConsole(p) FALSE
#define GetStdHandle(n) ((HANDLE)1)
#define AllowSetForegroundWindow(p) ((void)(p), TRUE)
#define CreateProcessW(a, b, c, d, e, f, g, h, i, j) ((void)(b), (void)(i), (void)(j), FALSE)
#define TerminateProcess(p, code) _Exit((int)(code))
#define ExitProcess(code) _Exit((int)(code))
#define EnumDisplaySettingsW(d, n, m) ((void)(m), FALSE)
#define IsDebuggerPresent() FALSE
#define OutputDebugStringA(s) ((void)(s))
BOOL wl_on_stop(PHANDLER_ROUTINE fn);
void GetSystemInfo(SYSTEM_INFO *i);
BOOL GetComputerNameA(char *s, DWORD *n);
DWORD GetEnvironmentVariableA(const char *name, char *s, DWORD cap);
DWORD GetEnvironmentVariableW(const wchar_t *name, wchar_t *s, DWORD cap);
LPWSTR GetCommandLineW(void);
const char *GetCommandLineA(void);
LPWSTR *CommandLineToArgvW(LPCWSTR line, int *n);
int MessageBoxW(HWND h, const wchar_t *text, const wchar_t *title, UINT flags);
HMODULE GetModuleHandleA(const char *name);
HMODULE GetModuleHandleW(const wchar_t *name);
DWORD GetModuleFileNameA(HMODULE m, char *s, DWORD cap);
DWORD GetModuleFileNameW(HMODULE m, wchar_t *s, DWORD cap);
HMODULE LoadLibraryW(const wchar_t *name);
HMODULE LoadLibraryExA(const char *name, HANDLE f, DWORD flags);
FARPROC GetProcAddress(HMODULE m, const char *name);
BOOL FreeLibrary(HMODULE m);
#define OpenFileMappingA(a, b, c) ((HANDLE)NULL)
#define MapViewOfFile(h, a, b, c, d) ((void *)NULL)
#define FILE_MAP_ALL_ACCESS 0u
#define _set_invalid_parameter_handler(f) ((void)0)
#define _set_purecall_handler(f) ((void)0)
#define MAX_COMPUTERNAME_LENGTH 15

/* the program's own image, which the profiler and the save states' build mark read: GetModuleHandle(NULL)'s is a made-up one, its link stamp the file's time */
typedef struct { WORD e_magic, pad[29]; LONG e_lfanew; } IMAGE_DOS_HEADER;
typedef struct { DWORD Signature; struct { DWORD TimeDateStamp; } FileHeader; struct { DWORD SizeOfImage, CheckSum, SizeOfCode, BaseOfCode; } OptionalHeader; } IMAGE_NT_HEADERS;

/* the window: SDL's calls do what these asked of Windows, so each says no, and the callers' SDL branch is taken */
typedef struct { DWORD cbSize; RECT rcMonitor, rcWork; DWORD dwFlags; } MONITORINFO;
typedef struct { HWND hwnd; UINT message; WPARAM wParam; LPARAM lParam; } MSG;
#define MONITOR_DEFAULTTONEAREST 2u
#define MonitorFromWindow(h, f) ((void)(h), (HMONITOR)NULL)
#define GetMonitorInfo(m, i) ((void)(m), (void)(i), FALSE)
#define GetWindowRect(h, r) ((void)(r), FALSE)
#define GetClientRect(h, r) ((void)(r), FALSE)
#define IsZoomed(h) FALSE
#define IsIconic(h) FALSE
#define ShowWindow(h, how) ((void)(h), FALSE)
#define SW_RESTORE 9
#define SW_SHOWNOACTIVATE 4
#define SWP_NOSIZE 1u
#define SWP_NOZORDER 4u
#define SWP_NOACTIVATE 16u
#define SetWindowPos(h, after, x, y, w, l, f) ((void)(h))
#define ClipCursor(r) ((void)0)
#define PM_NOREMOVE 0u
#define PM_QS_SENDMESSAGE 0u
#define PeekMessageW(m, h, a, b, f) ((void)(m), FALSE)
#define MF_STRING 0u
#define MF_SEPARATOR 0x800u
#define MF_CHECKED 8u
#define MF_BYPOSITION 0x400u
#define CreatePopupMenu() ((HMENU)NULL)
#define AppendMenuW(m, f, id, s) ((void)(s))
#define GetMenuItemCount(m) 0
#define DeleteMenu(m, i, f) ((void)(m))
#ifdef __cplusplus
}
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
