/* The kit's start-up, called by the base's entry (base/host_main.cpp): --image IMAGE.bin --entry HEX, with the log (--log) and
 * the base's options. It loads the image, calls the entry point and logs what ends the run. --seconds N ends the run after N
 * seconds whatever the game is doing (0 or none: never, a play run). Bring-up aids stay in the XB_* variables (README.md). */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "xb.h"
#include "xb_achieve.h"
#include "xb_game.h"   /* XB_FRAME_TICKS_VAR: frame_pace */
#include "console.h"
#include "game_log.h"
#include "scene_dump.h"
#include "frame_capture.h"   /* fcap_arm: XB_FCAP_AT */
#include "session.h"
#include "pace.h"       /* pace_next: frame_pace's grid */
#include "play_stats.h"
#include "xv_simd.h"   /* xb_vmx_mode: the vector helpers' route (SSE, the scalar answer key, or both checked) */
#include "present.h"
#include "present_cpu.h"
#include "host.h"
#include "haptics.h"

void xb_report(void)
{
    FILE *f = NULL;
    char p[540];
    unsigned i;
    port_log("touched %u of %u translated functions\n", xb_touched(), xb_fn_count);
    sprintf_s(p, sizeof p, "%s.touched", port_log_path());
    if (!fopen_s(&f, p, "w") && f) {
        for (i = 0; i < xb_fn_count; i++)
            if (xb_touched_addr(i)) fprintf(f, "%08x\n", xb_touched_addr(i));
        fclose(f);
    }
}

/* XB_VMX_CHECK=1: per vector helper, the calls and those whose SSE result differs from the scalar one in any of its 16
 * bytes (the scalar helpers record no VSCR[SAT], so there is no SAT bit to compare) */
#define VMX_IDS 128
static volatile LONG64 vmx_calls[VMX_IDS], vmx_bad[VMX_IDS];
static const char *volatile vmx_names[VMX_IDS];
int xb_vnative_off;   /* XB_VNATIVE_OFF: the nativised copies' vector helpers sent back to their scalar bodies, bit per helper */
int xb_avx512;   /* the nativised copies' AVX-512 forms (tools/xb_vnative.py): set below from cpuid, XB_AVX512=0 off */
void xb_vmx_check(int id, const char *name, const u32 *f, const u32 *s)
{
    if (id < 0 || id >= VMX_IDS) return;
    vmx_names[id] = name;
    InterlockedIncrement64(&vmx_calls[id]);
    if (f[0] != s[0] || f[1] != s[1] || f[2] != s[2] || f[3] != s[3]) InterlockedIncrement64(&vmx_bad[id]);
}
static void vmx_check_report(const char *when)
{
    long long calls = 0, bad = 0;
    int i;
    for (i = 0; i < VMX_IDS; i++) {
        if (!vmx_names[i]) continue;
        calls += vmx_calls[i];
        bad += vmx_bad[i];
        port_log("vmx check: %s %s calls %lld mismatches %lld\n", when, vmx_names[i], (long long)vmx_calls[i], (long long)vmx_bad[i]);
    }
    port_log("vmx check: %s all calls %lld mismatches %lld\n", when, calls, bad);
    port_log_flush();
}
static DWORD WINAPI vmx_check_logger(LPVOID p)
{
    (void)p;
    for (;;) {
        Sleep(5000);
        vmx_check_report("at");
    }
}

void port_exit(const char *why, int code)
{
    static LONG exiting;
    if (InterlockedExchange(&exiting, 1)) return;
    port_log("exit: %s (%d) after %u frames\n", why, code, xb_frame_number());
    if (xb_vmx_mode == 2) vmx_check_report("exit");
    xb_dcall_report("at exit");
    xb_rsum_report("at exit");
    xb_dglue_report("at exit");
    xb_icache_report("at exit");
    xb_largs_report("at exit");
    xb_report();
    xb_prof_write();
    xb_sound_close();
    haptics_close();
    play_stats_report();
    game_log_end(!strcmp(why, "the window was closed") ? "the window was closed by the user" : why, code, code != 0);
    port_log_flush();
    ExitProcess((UINT)code);
}

void xb_stop(const char *kind, const char *detail, u32 value)
{
    static LONG stopping;
    FILE *f = NULL;
    char p[540];
    if (InterlockedExchange(&stopping, 1)) Sleep(INFINITE); /* not the tick: another guest thread is reporting its stop, and the first one names the run */
    port_log("STOP %s %08x %s\n", kind, value, detail);
    xb_trace_dump();
    sprintf_s(p, sizeof p, "%s.stop", port_log_path());
    if (!fopen_s(&f, p, "w") && f) {
        fprintf(f, "%s %08x\n", kind, value);
        fclose(f);
    }
    port_exit(kind, 3);
}

static DWORD WINAPI watchdog(LPVOID p)
{
    Sleep((DWORD)(UINT_PTR)p * 1000u); /* not the tick: a watchdog */
    port_log("STOP timeout - the run was still going\n");
    xb_threads_dump();
    xb_cs_waits_dump();
    port_exit("watchdog", 4);
    return 0;
}

/* XB_SAMPLE=N: every N seconds, each guest thread's stack and the file reads since the last sample, so a screen that never moves on says whether
 * the game is loading or waiting (Too Human's quote card stayed 400 s and more after its logos) */
static DWORD WINAPI sampler(LPVOID p)
{
    ULONGLONG t0 = GetTickCount64();
    for (;;) {
        Sleep((DWORD)(UINT_PTR)p * 1000u);   /* not the tick: a sampler */
        port_log("sample at %.0f s, frame %u\n", (GetTickCount64() - t0) / 1000.0, port_vblank_count());
        xb_file_reads_since();
        xb_d3d_times_since();
        xb_import_counts_since();
        xb_peek_dump();
        xb_threads_dump();
        xb_cs_waits_dump();
    }
}

/* The kernel's KeTimeStampBundle, which the game's GetTickCount (821b8b48) reads straight from memory, so no call asks the kit: the game's 3-second
 * wait after it creates its first save never ended while this stayed 0. Each frame, from the run's clock: +0 and +8 the times in 100 ns, +0x10 the milliseconds. */
static void time_stamp_update(void)
{
    static u32 at;
    u64 ms = tc_timebase() / 49875u;
    for (unsigned i = 0; !at && i < xb_var_count; i++)
        if (xb_var_table[i].ord == 173 && !strcmp(xb_lib_name[xb_var_table[i].lib], "xboxkrnl.exe")) at = xb_var_table[i].value;
    if (!at) return;
    wr64(at, ms * 10000u);
    wr64(at + 8u, ms * 10000u);
    wr32(at + 0x10u, (u32)ms);
}

/* The Game frame rate option (console_x360.c, a game with XB_FRAME_TICKS_VAR): the game steps a fixed time a frame from a word the kit sets, so it can
 * make more frames a second at the same speed. The original rate is the device's (60 / its presentation interval: pmga2 30), paced as before (each Swap
 * that many 1/60 s ticks of sound and clock). Another rate: each Swap waits for its slot on a grid of 1/rate s (on time, a late frame is repaid by the next
 * not waiting; pace.h), the sound and the clock take every 1/60 s tick passed meanwhile, and the word gets the time the frame took in the game's ticks:
 * the slots it moved, so a frame on time steps exactly 1/rate s (10 ticks of 1/600 s at 60, 5 at 120). Unlimited: no wait, the measured time with its
 * remainder carried. At most the original's step (pmga2: 20, 1/30 s): a slower frame steps as the console's did, so a load is not one long jump. Under
 * --fixed-clock each frame is one slot (unlimited: 1/120 s) of the virtual clock. The user, 2026-12-06: "a capped framerate of 30, 60, 120, or unlimited",
 * the game "without the animations or gamespeed being improperly sped up" */
static unsigned s_rate = ~0u;   /* frames a second: 0 unlimited; ~0u not read yet */
static unsigned frame_rate(void)
{
    if (s_rate != ~0u) return s_rate;
    s_rate = 60u / xb_present_interval();
#ifdef XB_FRAME_TICKS_VAR
    {
        static const unsigned rates[4] = {30u, 60u, 120u, 0u};
        int v = port_option("frame-rate");
        if (v >= 0 && v < 4) s_rate = rates[v];
        if (s_rate == 30u && 60u / xb_present_interval() != 30u) s_rate = 60u / xb_present_interval();   /* "30" is the original's rate */
        port_log("frame rate: %s (the game's step %u ticks of 1/%u s, %u at the original %u a second)\n", s_rate ? (s_rate == 30u ? "30" : s_rate == 60u ? "60" : "120") : "unlimited",
                 s_rate ? XB_FRAME_TICKS_HZ / s_rate : 0u, XB_FRAME_TICKS_HZ, rd32(XB_FRAME_TICKS_VAR), 60u / xb_present_interval());
    }
#endif
    return s_rate;
}

/* The attract demos (XB_ATTRACT_FILE, xb_game.h) replay recorded input a sample a frame, so another rate changes them: from that file's opening (on
 * the loader's thread) until a pad is touched they get the original rate and step, the console's demo exactly */
static volatile LONG s_attract;
void xb_attract_begin(void)
{
    static int on = -1;
    if (on < 0) {
        const char *h = getenv("XB_ATTRACT_HOLD");
        on = !(h && h[0] == '0');
    }
    if (!on) {
        static int said;
        if (!said++) port_log("frame rate: attract demos at the chosen rate (XB_ATTRACT_HOLD=1 holds the original)\n");
        return;
    }
    if (!InterlockedExchange(&s_attract, 1)) port_log("frame rate: attract demos, the original rate until a pad is touched\n");
}

/* A game that races its loads at fast frames (xb_game.h XB_HOLD_LOADS): from each load's first file until 3 s after it ends (xb_flow.c) the
 * original rate and step (a pad's use does not end it: players press through loads, and the race is in the fade after one). XB_HOLD_RATE=0 not */
static volatile LONG s_hold;
static volatile LONGLONG s_hold_until;   /* 0 while its load runs; then the end, GetTickCount64's */
static int s_hold_logged;
void xb_hold_begin(const char *name)
{
    static int on = -1;
    if (on < 0) on = !(getenv("XB_HOLD_RATE") && getenv("XB_HOLD_RATE")[0] == '0');
    if (!on) return;
    InterlockedExchange64(&s_hold_until, 0);
    if (!InterlockedExchange(&s_hold, 1) && s_hold_logged < 8) port_log("frame rate: the original rate through the load from %s\n", name);
}
void xb_hold_loaded(void)
{
    if (s_hold && !s_hold_until) InterlockedExchange64(&s_hold_until, (LONGLONG)GetTickCount64() + 3000);
}

/* XB_TICK_FAKE=n[,m...] (bring-up, temporary): the unlimited rate's steps n, m, ... in turn whatever the time, the step apart from the frame
 * rate; a live line "ticks MIN n,m..." sets the shortest frame (ticks, 0 none) and the steps mid-run ("ticks 0 0": the clock's own again) */
static int s_fake[16], s_fake_n = -1, s_fake_at, s_fake_min = -1;
volatile long xb_hud_log_live = -1;   /* xb.h */
volatile long xb_live_resize;          /* xb.h */

static void tick_fake_set(const char *e)
{
    for (s_fake_n = 0; e && *e && s_fake_n < 16; e = strchr(e, ',') ? strchr(e, ',') + 1 : "") s_fake[s_fake_n++] = atoi(e);
}

#ifdef XB_FRAME_TICKS_VAR
/* The frame's step to the game: the word (XB_FRAME_TICKS_VAR) and, for a game that also reads a frame's length in seconds from a constant of its
 * image (xb_game.h XB_FRAME_SECONDS_VAR, a double), that too. At the original's step the image's own value goes back, bit for bit; another step
 * writes (ticks + 0.01) / 600, so a reader that multiplies by 600 in single precision and truncates (pmga2's 82118968) gets that many ticks
 * exactly (ticks / 600 alone would give one less on rounding). XB_FRAME_SECONDS=0 leaves the constant alone */
static void frame_step(u32 ticks)
{
    wr32(XB_FRAME_TICKS_VAR, ticks);
#ifdef XB_FRAME_SECONDS_VAR
    {
        static int on = -1;
        static u64 orig;
        if (on < 0) {
            on = !(getenv("XB_FRAME_SECONDS") && getenv("XB_FRAME_SECONDS")[0] == '0');
            orig = rd64(XB_FRAME_SECONDS_VAR);
            port_log("frame rate: the frame's length in seconds at %08x %s\n", XB_FRAME_SECONDS_VAR, on ? "follows the step" : "left at the image's (XB_FRAME_SECONDS=0)");
        }
        if (on) {
            if (ticks == XB_FRAME_TICKS_HZ * xb_present_interval() / 60u) wr64(XB_FRAME_SECONDS_VAR, orig);
            else wrf64(XB_FRAME_SECONDS_VAR, ((f64)ticks + 0.01) / (f64)XB_FRAME_TICKS_HZ);
        }
    }
#endif
}
#endif

#ifdef XB_FRAME_TICKS_VAR
/* The even step (XB_EVEN_STEP=1 on, 0 off; the default from xb_game.h XB_EVEN_STEP_DEFAULT, else off): at the unlimited rate every frame gets the
 * same step, a whole number of ticks, and the frames are paced to it, as the console's frames all stepped 20. The time since the last frame, the
 * other way, gives steps of 3 and 4 in turn at 170 a second, and some games' logic holds only at a constant step: pmga2's World Map prompt in the
 * plaza never showed at the unlimited rate, and flickered before (the user, 2026-12-09); on the fixed clock at 3 or 5 ticks every frame it
 * showed, at 3 and 4 in turn, 8 of 3 then 8 of 4, or 15 of 3 then one of 20 never (its script, run by 821faa20, skipped every other frame).
 * A single change of step is harmless (each load's end goes from the original's 20 to the frame's).
 * The step: the frames' own work (the time from one frame's pacing to the next frame's, averaged) in whole ticks (up when it no longer fits, down to a step it fits with a tenth to spare), at least
 * 2 (300 a second) and at most the original's; with vertical sync, no shorter than the display's refresh allows. It grows when the work has
 * needed more for 20 frames running and shrinks to what it needs after 2 s with room to spare (a long frame, a load's, counts as at most two
 * steps' time), so it changes seldom. A frame later than its
 * time still steps the same (the game falls that little behind, as the console's did when it dropped a frame); the pacing starts again from
 * it, with no catching up */
static int even_step_on(void)
{
    static int on = -1;
    if (on < 0) {
        const char *e = getenv("XB_EVEN_STEP");   /* the menu's Even game step (console_x360.c "even-step"), XB_EVEN_STEP over it */
        int v = port_option("even-step");
#ifdef XB_EVEN_STEP_DEFAULT
        on = e ? e[0] != '0' : v >= 0 ? v != 0 : XB_EVEN_STEP_DEFAULT;
#else
        on = e ? e[0] != '0' : v >= 0 ? v != 0 : 0;
#endif
        port_log("frame rate: even step %s (the Even game step option; XB_EVEN_STEP)\n", on ? "on: one step for every frame, the frames paced to it" : "off: each frame steps its own time");
    }
    return on;
}

static u64 even_step_pace(void)
{
    static u64 due, done, roomy_since, hz_at;
    static unsigned step, over, cap, logged;
    static double work;
    unsigned most = XB_FRAME_TICKS_HZ * xb_present_interval() / 60u, need, least = 2u;
    u64 now = host_ticks(1000000u), per;
    if (!hz_at || now - hz_at > 1000000u) {   /* the display's refresh with vertical sync, looked at once a second */
        DEVMODEW dm;
        memset(&dm, 0, sizeof dm);
        dm.dmSize = sizeof dm;
        cap = g_gfx.vsync && EnumDisplaySettingsW(NULL, ENUM_CURRENT_SETTINGS, &dm) && dm.dmDisplayFrequency > 1u ? (unsigned)dm.dmDisplayFrequency : 0u;
        hz_at = now;
    }
    if (cap) least = (XB_FRAME_TICKS_HZ + cap - 1u) / cap;
    if (done && now > done) {   /* a long frame (a load, a hitch) counts as at most two steps' time, so one can't lift the step alone */
        double w = (double)(now - done), top = step ? 2.0 * (double)step * 1000000.0 / XB_FRAME_TICKS_HZ : 1e9;
        if (w > top) w = top;
        work = work > 0.0 ? work * 0.9 + w * 0.1 : w;
    }
    {   /* up when the work no longer fits the step; down only to a step it fits with a tenth to spare (a dead band: no flip-flop at an edge) */
        double t = work * XB_FRAME_TICKS_HZ / 1000000.0;
        unsigned up = (unsigned)t + 1u, down = (unsigned)(t * 1.1) + 1u;
        if (up < least) up = least;
        if (up > most) up = most;
        if (down < least) down = least;
        if (down > most) down = most;
        need = up;
        if (!step) step = down;
        if (up > step) {
            if (++over >= 20u) step = up, over = 0u, roomy_since = 0u;
        } else over = 0u;
        if (down < step) {
            if (!roomy_since) roomy_since = now;
            else if (now - roomy_since > 2000000u) step = down, roomy_since = 0u;
        } else roomy_since = 0u;
    }
    {
        static unsigned last;
        if (step != last && logged++ < 40u) port_log("frame rate: even step %u ticks (%u a second) at frame %u, the frames' work %.2f ms\n", step, XB_FRAME_TICKS_HZ / step, port_vblank_count(), work / 1000.0);
        last = step;
    }
    per = (u64)step * 1000000u / XB_FRAME_TICKS_HZ;
    if (due > now) {
        while (host_ticks(1000000u) < due) pace_nap_until(due, 0);
        now = host_ticks(1000000u);
    }
    due = (due && now < due + per ? due : now) + per;
    done = now;
    if (s_fake_n < 0) tick_fake_set(getenv("XB_TICK_FAKE"));
    if (s_fake_n > 0 && s_fake[s_fake_at % s_fake_n] > 0) return (u64)s_fake[s_fake_at++ % s_fake_n];
    return step;
}
#endif

static void frame_pace(void)
{
    unsigned rate = frame_rate();
    if (s_hold) {
        if (s_hold_until && GetTickCount64() > (u64)s_hold_until) {
            InterlockedExchange(&s_hold, 0);
            if (s_hold_logged++ < 8) port_log("frame rate: 3 s after the load, the original rate ends\n");
        } else
            rate = 60u / xb_present_interval();
    }
    if (s_attract) {
        if (xb_pads_touched()) {
            InterlockedExchange(&s_attract, 0);
            port_log("frame rate: a pad touched, the attract's original rate ends\n");
        } else
            rate = 60u / xb_present_interval();
    }
    if (rate == 60u / xb_present_interval()) {   /* the original's: each Swap that many ticks of sound and clock */
        unsigned k, n = xb_present_interval();
#ifdef XB_FRAME_TICKS_VAR
        frame_step(XB_FRAME_TICKS_HZ * n / 60u);   /* the original's step (unchanged at the original rate; back to it for the demos) */
#endif
        for (k = 0; k < n; k++) {
            xb_sound_tick();
            play_stats_wait(1);
            if (host_fixed_clock()) host_virt_to_tick();
            else pace_next_tick(port_console.tick_hz, NULL);
            play_stats_wait(0);
        }
        return;
    }
#ifdef XB_FRAME_TICKS_VAR
    {
        static u64 due, last_slot, t60, last_us, carry;
        u64 ticks, now_us;
        play_stats_wait(1);
        if (host_fixed_clock()) {   /* one slot of the virtual clock */
            u64 per = VIRT_HZ / (rate ? rate : 120u), *v = host_virt_ptr();
            static int fixed = -1;   /* XB_FIXED_TICKS=n (bring-up): each fixed-clock frame n ticks, the unlimited rate's short steps repeatable */
            if (fixed < 0) fixed = getenv("XB_FIXED_TICKS") ? atoi(getenv("XB_FIXED_TICKS")) : 0;
            if (s_fake_n < 0) tick_fake_set(getenv("XB_TICK_FAKE"));   /* XB_TICK_FAKE=a,b,... here too: a repeatable uneven step (each frame the next) */
            if (s_fake_n > 0 && s_fake[s_fake_at % s_fake_n] > 0) fixed = s_fake[s_fake_at++ % s_fake_n];
            if (fixed > 0) per = VIRT_HZ * (u64)fixed / XB_FRAME_TICKS_HZ;
            *v = (*v / per + 1u) * per;
            ticks = fixed > 0 ? (u64)fixed : XB_FRAME_TICKS_HZ / (rate ? rate : 120u);
            host_tick_real();
        } else if (rate) {   /* the grid of 1/rate s */
            u64 slot = pace_next(&due, host_ticks(rate), 2), due_us = slot * 1000000u / rate;
            while (host_ticks(rate) < slot) pace_nap_until(due_us, 0);
            ticks = last_slot ? (slot - last_slot) * (XB_FRAME_TICKS_HZ / rate) : XB_FRAME_TICKS_HZ / rate;
            if (even_step_on()) ticks = XB_FRAME_TICKS_HZ / rate;   /* a missed slot: the same step, the game a little behind (the console's way) */
            last_slot = slot;
            host_tick_real();
        } else if (even_step_on()) {
            ticks = even_step_pace();
            host_tick_real();
        } else {   /* unlimited: the time since the last frame, the remainder carried. As many frames as can be shown: with vertical sync on, the
                    * display's refresh; off, the game's own clock (600 a second, a tick a frame). Unbounded, the menus ran at 400 to 1,000 frames a
                    * second, and in full screen the display took 2 to 8 of them a second, 0.6 s apart: the user saw the menus and HUD animate
                    * "very slow" (2026-12-06); above 600 each frame stepped a whole tick, the game too fast */
            static u64 next_us, hz_at, tmin = 1u;
            static unsigned cap;
            u64 per;
            now_us = host_ticks(1000000u);
            if (!hz_at || now_us - hz_at > 1000000u) {   /* the display's refresh, looked at once a second (a mode change) */
                DEVMODEW dm;
                memset(&dm, 0, sizeof dm);
                dm.dmSize = sizeof dm;
                cap = g_gfx.vsync && EnumDisplaySettingsW(NULL, ENUM_CURRENT_SETTINGS, &dm) && dm.dmDisplayFrequency > 1u ? (unsigned)dm.dmDisplayFrequency : XB_FRAME_TICKS_HZ;
                if (cap > XB_FRAME_TICKS_HZ) cap = XB_FRAME_TICKS_HZ;
                hz_at = now_us;
            }
            per = 1000000u / cap;
            {   /* The game's shortest step (xb_game.h XB_FRAME_TICKS_MIN): frames at least that many ticks apart, and no step shorter (the time's
                 * rounding gave 4 at frames 1/120 s apart). XB_TICK_MIN=n sets another, 0 none */
                static int m = -1;
#ifdef XB_FRAME_TICKS_MIN
                if (m < 0) m = getenv("XB_TICK_MIN") ? atoi(getenv("XB_TICK_MIN")) : (int)XB_FRAME_TICKS_MIN;
#else
                if (m < 0) m = getenv("XB_TICK_MIN") ? atoi(getenv("XB_TICK_MIN")) : 0;
#endif
                tmin = s_fake_min >= 0 ? (s_fake_min > 1 ? (u64)s_fake_min : 1u) : m > 1 ? (u64)m : 1u;
                if (per < tmin * 1000000u / XB_FRAME_TICKS_HZ) per = tmin * 1000000u / XB_FRAME_TICKS_HZ;
            }
            if (next_us > now_us) {
                while (host_ticks(1000000u) < next_us) pace_nap_until(next_us, 0);
                now_us = host_ticks(1000000u);
            }
            next_us = (next_us && now_us < next_us + per ? next_us : now_us) + per;
            carry += last_us ? (now_us - last_us) * XB_FRAME_TICKS_HZ : 1000000u * (XB_FRAME_TICKS_HZ / 60u);
            last_us = now_us;
            ticks = carry / 1000000u;
            if (ticks < tmin) ticks = tmin;
            carry = carry > ticks * 1000000u ? carry - ticks * 1000000u : 0u;
            if (s_fake_n < 0) tick_fake_set(getenv("XB_TICK_FAKE"));
            if (s_fake_n > 0 && s_fake[s_fake_at % s_fake_n] > 0) ticks = (u64)s_fake[s_fake_at++ % s_fake_n];
            host_tick_real();
        }
        play_stats_wait(0);
        {   /* the sound and the clock: every 1/60 s tick passed since the last frame (at most 6 behind: further is a load, dropped as pace.h does) */
            u64 now60 = host_ticks(60u);
            if (!t60 || now60 > t60 + 6u) t60 = now60 ? now60 - 1u : 0u;
            while (t60 < now60) xb_sound_tick(), t60++;
        }
        {
            u32 most = XB_FRAME_TICKS_HZ * xb_present_interval() / 60u;   /* the original's step */
            frame_step((u32)(ticks > most ? most : ticks));
            if (ticks > most) carry = 0u;
        }
    }
#endif
}

/* Each shown frame ends here, on the thread that pumps the window: the base's per-frame work, then the wait for the blank (the
 * original's Swap shows the frame on one). */
void xb_tick_end(void)
{
    u32 frame = xb_frame_number();
    game_log_poll(frame);
    scene_dump_poll(frame);
    {   /* XB_FCAP_AT=f[,f...] with XB_FCAP_DIR (bring-up): the frame capture of the frame after each, into XB_FCAP_DIR\fcap_<f>, several in one run (an
         * entry m+N counts from the scene marker instead: pmga2's attract demos, 2026-12-06; the
         * scene dump's --scene-dump-at takes one); scene_dump_poll has just ended the one before */
        static const char *at = (const char *)1;
        if (at == (const char *)1) at = getenv("XB_FCAP_DIR") ? getenv("XB_FCAP_AT") : 0;
        for (const char *p = at; p && *p;) {
            char *e;
            /* m+N: N frames from the scene marker's latest start (XB_MARK, xb_d3d.c mark_draw), for runs whose loading times differ */
            int rel = p[0] == 'm' && p[1] == '+';
            unsigned long f = strtoul(p + (rel ? 2 : 0), &e, 10);
            if (e == p + (rel ? 2 : 0)) break;
            if (rel) f = xb_mark_frame() == ~0u ? ~0ul : xb_mark_frame() + f;
            if (f == frame) {
                char dir[400];
                sprintf_s(dir, sizeof dir, "%s\\fcap_%05lu", getenv("XB_FCAP_DIR"), f);
                CreateDirectoryA(getenv("XB_FCAP_DIR"), NULL), CreateDirectoryA(dir, NULL);
                fcap_arm(dir);
                port_log("frame capture (XB_FCAP_AT) armed at frame %u into %s\n", frame, dir);
            }
            p = *e ? e + 1 : e;
        }
    }
    {   /* XB_SHOT_DIR with XB_SHOT_AT=from:to:step (a diagnostic, never on in play): the shown picture of every step-th frame from..to as
         * shot_<frame>.bmp, for picture series against a reference (the intro against Xenia's, 2026-11-15) without a scene dump each */
        static int set = -1;
        static unsigned long from, to, step;
        if (set < 0) set = getenv("XB_SHOT_DIR") && getenv("XB_SHOT_AT") && sscanf_s(getenv("XB_SHOT_AT"), "%lu:%lu:%lu", &from, &to, &step) == 3 && step;
        if (set > 0 && frame >= from && frame <= to && !((frame - from) % step)) {
            char path[400];
            CreateDirectoryA(getenv("XB_SHOT_DIR"), NULL);
            sprintf_s(path, sizeof path, "%s\\shot_%05u.bmp", getenv("XB_SHOT_DIR"), frame);
            console_capture_bmp(path);
        }
    }
    {   /* XB_LIVE=FILE with XB_SHOT_DIR (a diagnostic, never on in play; with --fixed-clock 1, whose blanks stop while it waits): a run stepped
         * from outside, for playing through a game from its pictures without replaying from boot (2026-12-05). At frame XB_LIVE_AT (default
         * 1) the run saves live_<frame>.bmp, writes the frame to FILE.at and waits for a new line in FILE: "N|entries", the entries in --input's
         * syntax with blanks counted from now, then runs N frames and waits again. A line "0|" or "quit" ends the run */
        static int set = -1;
        static u32 next;
        static long read_to;
        if (set < 0) {
            set = getenv("XB_LIVE") && getenv("XB_SHOT_DIR");
            next = getenv("XB_LIVE_AT") ? (u32)strtoul(getenv("XB_LIVE_AT"), NULL, 10) : 1u;
        }
        if (set > 0 && frame >= next) {
            char path[400], line[8192];
            FILE *f;
            CreateDirectoryA(getenv("XB_SHOT_DIR"), NULL);
            sprintf_s(path, sizeof path, "%s\\live_%05u.bmp", getenv("XB_SHOT_DIR"), frame);
            console_capture_bmp(path);
            sprintf_s(path, sizeof path, "%s.at", getenv("XB_LIVE"));
            if (!fopen_s(&f, path, "w") && f) fprintf(f, "%u\n", frame), fclose(f);
            port_log("live: waiting at frame %u (vertical blank %u)\n", frame, port_vblank_count());
            for (;;) {
                long size = 0;
                int got = 0;
                if (!fopen_s(&f, getenv("XB_LIVE"), "rb") && f) {
                    fseek(f, 0, SEEK_END);
                    size = ftell(f);
                    if (size > read_to) {
                        fseek(f, read_to, SEEK_SET);
                        if (fgets(line, sizeof line, f) && strchr(line, '\n')) read_to += (long)strlen(line), got = 1;
                    }
                    fclose(f);
                }
                if (!got) { Sleep(100); continue; }
                line[strcspn(line, "\r\n")] = 0;
                if (!strcmp(line, "quit") || !strncmp(line, "0|", 2)) { port_log("live: quit at frame %u\n", frame); port_exit("the live script said quit", 0); }
                if (!strncmp(line, "ticks ", 6)) {   /* XB_TICK_FAKE's mid-run form (frame_pace) */
                    s_fake_min = atoi(line + 6), tick_fake_set(strchr(line + 6, ' ') ? strchr(line + 6, ' ') + 1 : "");
                    port_log("live: shortest frame %d ticks, steps \"%s\"\n", s_fake_min, line + 6);
                    continue;
                }
                if (!strncmp(line, "size ", 5) && strchr(line, 'x')) {   /* "size WxH" (bring-up): the output resized before the next frame, as XB_RESIZE_AT
                                                                         * does: a route driven at a small size, then measured at the player's */
                    xb_live_resize = atol(line + 5) << 16 | atol(strchr(line, 'x') + 1);
                    port_log("live: output to %s asked\n", line + 5);
                    continue;
                }
                if (!strncmp(line, "option ", 7) && strchr(line + 7, ' ')) {   /* "option ID WORD" (bring-up): a live option set as its flag would,
                                                                                   * before the next frame: one run's same moment at each choice */
                    char arg[64];
                    const char *w = strchr(line + 7, ' ') + 1;
                    sprintf_s(arg, sizeof arg, "--%.*s", (int)(w - 1 - (line + 7)), line + 7);
                    port_log("live: %s %s at frame %u (%s)\n", arg, w, frame, port_options_option(arg, w) ? "set" : "no such option");
                    continue;
                }
                if (!strncmp(line, "achieve ", 8)) {   /* "achieve N" (bring-up): as if the game unlocked it */
                    xb_achieve_unlock((u32)atoi(line + 8));
                    continue;
                }
                if (!strncmp(line, "hudlog ", 7)) {   /* "hudlog N" (bring-up): XB_HUD_LOG's lines for the frame N after this one */
                    xb_hud_log_live = (long)frame + atol(line + 7);
                    port_log("live: HUD pieces logged at frame %ld\n", xb_hud_log_live);
                    continue;
                }
                if (!strncmp(line, "dump ", 5)) {   /* "dump ADDR LEN PATH" (hex; bring-up, temporary): guest memory to a file, for runs compared */
                    char *e2;
                    u32 a0 = (u32)strtoul(line + 5, &e2, 16), len = (u32)strtoul(e2, &e2, 16);
                    FILE *o;
                    while (*e2 == ' ') e2++;
                    if (!fopen_s(&o, e2, "wb") && o) {
                        for (u32 i = 0; i < len; i++) fputc(rd8(a0 + i), o);
                        fclose(o);
                    }
                    port_log("live: dumped %08x+%x to %s\n", a0, len, e2);
                    continue;
                }
                {
                    char *bar = strchr(line, '|');
                    u32 n = (u32)strtoul(line, NULL, 10);
                    if (bar && bar[1]) input_script_add(bar + 1, port_vblank_count());
                    next = frame + (n ? n : 1u);
                    port_log("live: frame %u, %u more, entries \"%s\"\n", frame, n, bar ? bar + 1 : "");
                }
                break;
            }
        }
    }
    play_stats_shown();
    frame_pace();   /* the wait for the frame's slot, its sound and clock, and the game's step (frame_rate) */
    xb_pads_poll();
    xb_achieve_frame();
    time_stamp_update();
}

typedef struct KitRun {
    const char *image, *log;
    u32 entry;
    unsigned seconds;
    int compile_shaders;   /* --compile-shaders 1 */
} KitRun;

/* This kit's own options; the arguments taken, 0 if not ours. --game-dir and --save-dir are read where they are used (host_arg). */
static int kit_option(const char *a, const char *v, KitRun *r)
{
    if (!v) return 0;
    if (!strcmp(a, "--image")) r->image = v;
    else if (!strcmp(a, "--entry")) r->entry = (u32)strtoul(v, NULL, 16);
    else if (!strcmp(a, "--log")) r->log = v;
    else if (!strcmp(a, "--seconds")) r->seconds = (unsigned)atoi(v);
    else if (!strcmp(a, "--volume")) audio_set_volume(atoi(v), 0);
    else if (!strcmp(a, "--fixed-clock")) host_set_fixed_clock(atoi(v) != 0);
    else if (!strcmp(a, "--game-dir") || !strcmp(a, "--save-dir")) (void)0;
    else if (!strcmp(a, "--compile-shaders")) r->compile_shaders = atoi(v) != 0;   /* the launcher's pre-compile pass: xb_gpu_compile_all, then exit */
    else return 0;
    return 2;
}

int port_main(int argc, char **argv)
{
    KitRun run = {NULL, "xbox360_port.log", 0, 0, 0};
    TcArgs a;
    host_set_args(argc, argv);
    for (int i = 1, used; i < argc; i += used) {
        const char *o = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
        if ((used = input_live_option(o, v)) != 0) continue; /* offered first: it owns --fast-until */
        if ((used = kit_option(o, v, &run)) == 0 && (used = input_option(o, v)) == 0 && (used = session_option(o, v)) == 0 &&
            (used = scene_dump_option(o, v)) == 0 && (used = game_log_option(o, v)) == 0 && (used = play_stats_option(o, v)) == 0 &&
            (used = host_window_option(o, v)) == 0 && (used = pace_option(o, v)) == 0 && (used = cpu_present_option(o, v)) == 0)
            used = 1; /* unknown: skipped */
    }
    port_log_open(run.log);
    if (run.compile_shaders) return xb_gpu_compile_all();   /* no game: the shaders' objects only (with --headless, no window) */
    game_log_start();
    host_phangrade_start();
    if (!run.image || !run.entry) {
        port_log("usage: EXE --image IMAGE.bin --entry HEX [--log LOG] [--seconds N]\n");
        return 2;
    }
    if ((g_gfx.headless || host_fixed_clock()) && !g_gfx.aspect_set) { /* checks and dumps stay at the game's own shape */
        g_gfx.aspect_set = 1;
        g_gfx.aspect = 16.0f / 9.0f;
    }
    if (!xb_mem_init(run.image, 0x82000000u)) {
        port_log("cannot set up guest memory from %s\n", run.image);
        return 2;
    }
    xb_achieve_start(0x82000000u, xb_image_size);
#ifdef XB_XMA_ARRAY_AT_START
    xb_xma_start();   /* the XMA context array and register 0x1800 before the game reads it (xb_game.h) */
#endif
    if (run.seconds) CreateThread(NULL, 0, watchdog, (LPVOID)(UINT_PTR)run.seconds, 0, NULL);
    { /* the vector helpers (runtime/xv_simd.h): SSE, unless XB_VMX_SCALAR=1 or the host lacks SSSE3 / SSE4.1 (cpuid 1: ecx 9,
       * 19); XB_VMX_CHECK=1 runs both and counts differing results (xb_vmx_check) */
        int c[4];
        __cpuid(c, 1);
        if ((getenv("XB_VMX_SCALAR") && atoi(getenv("XB_VMX_SCALAR")) > 0) || !(c[2] & (1 << 9)) || !(c[2] & (1 << 19)))
            xb_vmx_mode = 1;
        else if (getenv("XB_VMX_CHECK") && atoi(getenv("XB_VMX_CHECK")) > 0) {
            xb_vmx_mode = 2;
            CreateThread(NULL, 0, vmx_check_logger, NULL, 0, NULL);
        }
        if (getenv("XB_RSUM") && atoi(getenv("XB_RSUM")) == 0) xb_rsum = 0;   /* tools/xb_regsum.py's skipped reloads (xb_call.c) */
        else if (getenv("XB_RSUM_CHECK") && atoi(getenv("XB_RSUM_CHECK")) > 0) xb_rsum = 2;
        if (getenv("XB_TARGS") && atoi(getenv("XB_TARGS")) == 0) xb_targs = 0;   /* tools/xb_targs.py: direct calls fill their stack words again */
        if (getenv("XB_LARGS") && atoi(getenv("XB_LARGS")) == 0) xb_largs = 0;   /* tools/xb_largs.py: direct calls fill every register field */
        else if (getenv("XB_LARGS_CHECK") && atoi(getenv("XB_LARGS_CHECK")) > 0) xb_largs = 2;
        port_log("live args: %s\n", xb_largs == 0 ? "off (XB_LARGS=0: every register field filled)" : xb_largs == 2 ?
                 "checked (XB_LARGS_CHECK=1: skipped fields marked, each direct call's target fields looked at)" : "on");
        port_log("register summaries: %s\n", xb_rsum == 0 ? "off (XB_RSUM=0: every reload)" : xb_rsum == 2 ? "checked (XB_RSUM_CHECK=1)" : "on");
        {   /* tools/xb_vnative.py's AVX-512 forms (vfpclassps, masked flushes, vpternlogd on 128-bit vectors): cpuid 7 ebx F 16, DQ 17, BW 30,
             * VL 31, the OS saving the opmask and ZMM state (xcr0 bits 5-7 with 1-2); XB_AVX512=0 keeps the SSE / AVX2 forms */
            int d[4];
            const char *e = getenv("XB_AVX512");
            __cpuidex(d, 7, 0);
            xb_avx512 = (c[2] & (1 << 27)) && (_xgetbv(0) & 0xe6) == 0xe6 && (d[1] & (1 << 16)) && (d[1] & (1 << 17)) && (d[1] & (1 << 30))
                        && (d[1] & (1u << 31)) && !(e && e[0] == '0' && !e[1]);
            port_log("vector_native AVX-512 forms: %s\n", xb_avx512 ? "on" : e && e[0] == '0' ? "off (XB_AVX512=0)" : "off (the host has no AVX-512 F, DQ, BW and VL)");
        }
        if (getenv("XB_VNATIVE_OFF")) {   /* tools/xb_vnative.py: bit i sends its helper i back to the scalar body (a bisecting aid) */
            xb_vnative_off = (int)strtol(getenv("XB_VNATIVE_OFF"), NULL, 16);
            port_log("vector_native helpers off: mask %x\n", xb_vnative_off);
        }
        port_log("vector helpers: %s; float multiply-adds: %s\n", xb_vmx_mode == 1 ? "scalar (XB_VMX_SCALAR=1 or no SSSE3 / SSE4.1)"
                                         : xb_vmx_mode == 2 ? "check (XB_VMX_CHECK=1: SSE and scalar, scalar used)" : "SSE",
                 xs_fma_ok() ? "FMA3" : "scalar (no FMA3)");
    }
    if (getenv("XB_SAMPLE") && atoi(getenv("XB_SAMPLE")) > 0) {
        xb_import_counts_start();
        CreateThread(NULL, 0, sampler, (LPVOID)(UINT_PTR)atoi(getenv("XB_SAMPLE")), 0, NULL);
    }
    xb_prof_start();
    /* No pad read here: the base decides once whether the host's devices can be read, at the first read, and before the window
     * opens the answer would be no for the whole run. xb_tick_end reads them. */
    time_stamp_update();
    memset(&a, 0, sizeof a);
    a.sp[0] = 0x700FFF00u;
    port_log("start %08x\n", run.entry);
    (void)tc_call(run.entry, &a);
    port_exit("the entry point returned", 0);
    return 0;
}
