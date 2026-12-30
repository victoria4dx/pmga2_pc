/* Finds a USB input device that does not answer, before SDL looks for controllers.
 *
 * SDL's DirectInput side makes Windows ask every input device for its name (HidD_GetProductString), one after another, on the thread that starts
 * SDL's controllers. A device that ignores the question holds Windows for 5 seconds each time, and one device can be many: a wireless keyboard's
 * adapter (8BitDo Retro 108, 2dc8:520a) held the game's first picture for 30 seconds. So the same question is asked here first, of all devices at
 * once and on threads of their own, and with one silent the caller starts SDL without DirectInput (SDL_JOYSTICK_DIRECTINPUT = 0). Controllers with
 * drivers in SDL and XInput ones work as before; one that only DirectInput knows is not seen until the silent device is unplugged, or with the
 * environment variable SDL_JOYSTICK_DIRECTINPUT=1, which SDL takes over a program's own choice.
 *
 * Nearest existing: input_device.c - it opens the controllers SDL lists; this runs before SDL lists any, and in launchers without the kit. */
#include "hid_silent.h"
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cfgmgr32.h>
#include <stdlib.h>
#include <string.h>
#pragma comment(lib, "cfgmgr32.lib")

enum { LIMIT_MS = 1000, MOST = 256, STACK = 65536 };
typedef BOOLEAN(WINAPI *NameFn)(HANDLE, PVOID, ULONG);
typedef struct Asked {
    const wchar_t *path;
    volatile LONG answered;
} Asked;
static Asked s_asked[MOST];
static volatile LONG s_n, s_listed;
static NameFn s_name;
static ULONGLONG s_from;
static int s_result = -1;
static char s_who[24];

static DWORD WINAPI ask(LPVOID p)
{
    Asked *a = (Asked *)p;
    wchar_t name[256];
    HANDLE h = CreateFileW(a->path, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL); /* no access asked for: nothing of its input is read */
    if (h != INVALID_HANDLE_VALUE) {
        s_name(h, name, sizeof name);
        CloseHandle(h);
    }
    InterlockedExchange(&a->answered, 1);
    return 0;
}

static DWORD WINAPI list(LPVOID unused)
{
    static const GUID hid = {0x4d1e55b2, 0xf16f, 0x11cf, {0x88, 0xcb, 0x00, 0x11, 0x11, 0x00, 0x00, 0x30}}; /* GUID_DEVINTERFACE_HID */
    HMODULE dll = LoadLibraryExW(L"hid.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    ULONG len = 0;
    wchar_t *all = NULL;
    (void)unused;
    if (dll) s_name = (NameFn)(void *)GetProcAddress(dll, "HidD_GetProductString");
    if (s_name && CM_Get_Device_Interface_List_SizeW(&len, (GUID *)&hid, NULL, CM_GET_DEVICE_INTERFACE_LIST_PRESENT) == CR_SUCCESS && len > 1)
        all = (wchar_t *)calloc(len + 1u, sizeof *all); /* kept: the threads read it */
    if (all && CM_Get_Device_Interface_ListW((GUID *)&hid, NULL, all, len, CM_GET_DEVICE_INTERFACE_LIST_PRESENT) == CR_SUCCESS) {
        for (const wchar_t *p = all; *p && s_n < MOST; p += wcslen(p) + 1) {
            Asked *a = &s_asked[s_n];
            a->path = p;
            HANDLE th = CreateThread(NULL, STACK, ask, a, STACK_SIZE_PARAM_IS_A_RESERVATION, NULL);
            if (!th) break;
            CloseHandle(th);
            InterlockedIncrement(&s_n);
        }
    }
    InterlockedExchange(&s_listed, 1);
    return 0;
}

int hid_silent_check(void)
{
    const Asked *first = NULL;
    if (s_result >= 0) return s_result;
    if (!s_from) {
        HANDLE th;
        s_from = GetTickCount64();
        th = CreateThread(NULL, 0, list, NULL, 0, NULL);
        if (!th) return s_result = 1; /* as before this check */
        CloseHandle(th);
        return -1;
    }
    for (LONG i = 0; i < s_n && !first; i++)
        if (!s_asked[i].answered) first = &s_asked[i];
    if (s_listed && !first) return s_result = 1;
    if (GetTickCount64() - s_from < LIMIT_MS) return -1;
    if (first) { /* its thread is left to wait: CancelSynchronousIo itself would hold the caller until the device's 5 seconds are over */
        const wchar_t *id = wcsstr(first->path, L"VID_");
        if (!id) id = wcsstr(first->path, L"vid_");
        for (int i = 0; id && i < 17 && id[i]; i++) s_who[i] = (char)id[i]; /* VID_xxxx&PID_xxxx */
        if (!id) strcpy_s(s_who, sizeof s_who, "a device");
    }
    return s_result = 0;
}
#else
int hid_silent_check(void) { return 1; } /* only Windows' DirectInput asks this way */
static const char s_who[1];
#endif

const char *hid_silent_who(void) { return s_who; }
