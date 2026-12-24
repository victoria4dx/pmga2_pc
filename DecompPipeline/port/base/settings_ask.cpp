// Which thread makes the changes settings_pages.cpp's pages ask for: the one that shows the frames, the window's, between two of them, as the menu
// bar's are. A game's own menu asks from the game's thread; its change waits for that thread's next port_settings_pump (gfx_pump, or a run
// without a window after its frame), and port_settings_busy says so. Before a frame has been shown they are made here and now.
// Nearest existing: host_window.cpp host_window_title_extra - a title handed to the window's thread the same way; only a title.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include "base.h"
#include "host_internal.hpp"
#include "settings_pages.h"

namespace {
struct { int page, row, by; } g_ask;
volatile LONG g_step, g_rest; // that thread has one to do, or is doing it
volatile DWORD g_thread;      // that thread
const char *volatile g_exit;  // the run is to end, and why
bool elsewhere() { return g_thread && g_thread != GetCurrentThreadId(); }
} // namespace

extern "C" int port_settings_busy(void) { return g_step || g_rest; }

extern "C" void port_settings_pump(void)
{
    g_thread = GetCurrentThreadId();
    if (g_step) host::settings_step_now(g_ask.page, g_ask.row, g_ask.by), InterlockedExchange(&g_step, 0);
    if (g_rest) host::settings_rest_now(), InterlockedExchange(&g_rest, 0);
    if (g_exit) port_exit(g_exit, 0);
    host::resolution_text_sync();
}

extern "C" void port_settings_exit(const char *why)
{
    if (elsewhere()) g_exit = why;
    else port_exit(why, 0);
}

extern "C" int port_settings_step(int page, int row, int by)
{
    if (!elsewhere()) return host::settings_step_now(page, row, by);
    if (port_settings_busy()) return 0;
    g_ask.page = page, g_ask.row = row, g_ask.by = by;
    InterlockedExchange(&g_step, 1);
    return 1;
}

extern "C" void port_settings_rest(void)
{
    if (!elsewhere()) host::settings_rest_now();
    else if (port_settings_busy() || host::settings_unwritten()) InterlockedExchange(&g_rest, 1);
}
