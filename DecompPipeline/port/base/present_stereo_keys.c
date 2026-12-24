/* The 3D output's hotkeys (the user, 2026-12-14: "hotkeys bound to "Ctrl + the up/down keys" to control the depth and "Alt + the up/down keys" to
 * control convergence for 3D mode and also allow fine tuning of both parameters by increments of 1 ... holding down the keys for longer than a
 * second cycles through the value instead of requiring the arrow key to be pressed again for each increment of 1").
 *
 *   Ctrl+Up / Ctrl+Down      3D depth up / down by 1        Alt+Up / Alt+Down      3D convergence up / down by 1 (either Ctrl, either Alt; both: neither)
 *   Ctrl+Right / Ctrl+Left   3D strength up / down by 1     Alt+Right / Alt+Left   the HUD nearer / back by 1 (both since 2026-12-23)
 * A press steps once at once; held for HOLD_MS it goes on stepping every REPEAT_MS until the keys are let go or the number is at its end (0, 100).
 * Only while 3D output is on: without it the keys do nothing and stay the game's. Each new number is shown over the window (host_notice) and is
 * drawn from the next frame; it is written to the settings once, when the keys are let go.
 *
 * Read with the keyboard, before the game's own keys (input.c read_keyboard), so a recording or a check, which read no keyboard, have none of it, and
 * --kbm-inject can press them in a test (LCTRL@900+120,UP@902+110). An arrow pressed with Ctrl or Alt held is the hotkey's until it is let go, even
 * when Ctrl or Alt is let go first: the game never sees it. An arrow already held when Ctrl or Alt goes down stays the game's (a player walking).
 *
 * Nearest existing: speed.c port_speed_key (Tab held: a key of the base's own, from the window's events) - those have no headless way in and do not
 * keep the key from the game; present_stereo.c has the numbers, and this is its keyboard. */
#include <stdio.h>
#include "present.h"
#include "console.h"
#include "host.h"
#include "input_kbm_priv.h"

void host_notice(const char *utf8);   /* host_notice.cpp: a line over the game's window for a few seconds */

#define HOLD_MS 1000u    /* held this long, the number goes on by itself */
#define REPEAT_MS 50u    /* then 20 steps a second: end to end in 5 seconds */

static const char *const k_arrow[4] = {"UP", "DOWN", "RIGHT", "LEFT"};
static int g_took[4];       /* each arrow: pressed with Ctrl or Alt held, the hotkey's until let go */
static int g_was[4];        /* and at the read before */
static int g_active;        /* 0 none; else 1 + which number (present.h GFX_STEREO_DEPTH ...) * 2 + (down or left) */
static int g_changed;       /* the number moved since the keys went down: to be written */
static u64 g_next;          /* ms: the next step while held */

static int held(const bool *keys, const char *name, u32 vb)
{
    return keys ? keys[input_key_code(name)] : kbm_injected_held(name, vb);
}

static void step(int which, int by)
{
    int v = gfx_stereo_step(which, by);
    char text[64];
    if (v < 0) return;
    g_changed = 1;
    snprintf(text, sizeof text, which == GFX_STEREO_DEPTH ? "3D depth %d%%" : which == GFX_STEREO_STRENGTH ? "3D strength %d%%" : which == GFX_STEREO_HUD ? "3D HUD %d%% in front of the screen" :
             gfx_stereo_auto() ? "3D convergence %d (automatic)" : "3D convergence %d", v);
    host_notice(text);
}

void gfx_stereo_keys(const bool *keys)
{
    u32 vb = port_vblank_count();
    u64 now = host_ticks(1000u);
    int ctrl = held(keys, "LCTRL", vb) || held(keys, "RCTRL", vb), alt = held(keys, "LALT", vb) || held(keys, "RALT", vb);
    int mod = ctrl != alt && kbm_window_ok() && gfx_stereo_mode(), active = 0;
    for (int i = 0; i < 4; i++) {
        int down = held(keys, k_arrow[i], vb);
        if (!down) g_took[i] = 0;
        else if (!g_was[i] && mod) g_took[i] = 1;
        g_was[i] = down;
    }
    if (mod && g_took[0] + g_took[1] + g_took[2] + g_took[3] == 1)   /* one arrow: up and down the first two numbers, right and left the others */
        active = 1 + (alt + 2 * (g_took[2] | g_took[3])) * 2 + (g_took[1] | g_took[3]);
    if (active != g_active) {
        if (g_active && g_changed) gfx_stereo_keep((g_active - 1) >> 1);   /* let go (or the other number's now): written once */
        g_active = active, g_changed = 0;
        if (active) step((active - 1) >> 1, (active - 1) & 1 ? -1 : 1), g_next = now + HOLD_MS;
    } else if (active && now >= g_next) {
        step((active - 1) >> 1, (active - 1) & 1 ? -1 : 1);
        g_next = now - g_next > 4u * REPEAT_MS ? now + REPEAT_MS : g_next + REPEAT_MS;   /* a long frame is not made up for */
    }
}

int gfx_stereo_keys_took(const char *name)
{
    for (int i = 0; i < 4; i++)
        if (g_took[i] && kbm_same(name, k_arrow[i])) return 1;
    return 0;
}
