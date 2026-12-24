/* What the player's hands feel (haptics.h). Three things come in, from any thread: a console's two motors for each player, moments of the game
 * (a hit, a landing, a shot) and what player 1's triggers should do. haptics_tick, on the thread that reads the pads, gives them to the controllers:
 *   - A controller RenHDrum knows (haptics_renhdrum.c: DualSense, Switch Pro, Flydigi Apex 5, Xbox) and player 1 uses gets them whole: notes on each
 *     side, and the triggers' resistance and kick. It is taken when player 1 first presses something on it and given back when they press something on
 *     another, so an idle controller is left alone.
 *   - Any other gets its two motors, a moment played as a short burst of them, and an Xbox pad's trigger motors for a trigger that shakes.
 * All off with Input > Rumble. The options here are live and never change what the game does.
 * PORT_HAPTICS_LOG=1 (bring-up): a line for each moment and each change of a trigger, also in a run without controllers.
 *
 * Nearest existing: input_device.c - which had one strength for both motors and nothing else. */
#include <stdlib.h>
#include "console.h"
#include "haptics.h"
#include "host.h"
#include "input_priv.h"

enum { QUEUE = 32, HOLD_MS = 250, AGAIN_MS = 150 };

static const char *const k_trig_label[] = {"&Off", "&Light", "&Medium", "&Strong", "&Full"}, *const k_trig_word[] = {"off", "light", "medium", "strong", "full"};
static const char *const k_str_label[] = {"&25%", "&50%", "&75%", "&100%", "&150%"}, *const k_str_word[] = {"25", "50", "75", "100", "150"};
enum { OPT_HD, OPT_EVENTS, OPT_TRIGGERS, OPT_STRENGTH, OPTS };
static const PortOption k_options[OPTS] = {
    {"hd-haptics", "Input", "&HD rumble and haptics (DualSense, Apex 5, Switch Pro)", PORT_MENU_CHECK, NULL, NULL, 0u, 1u, 0u, 0u, NULL},
    {"haptic-events", "Input", "Feel &hits, shots and landings", PORT_MENU_CHECK, NULL, NULL, 0u, 1u, 0u, 0u, NULL},
    {"trigger-effects", "Input", "&Trigger effects (resistance and vibration)", PORT_MENU_CHOICE, k_trig_label, k_trig_word, 5u, 4u, 0u, 0u, NULL},
    {"vibration-strength", "Input", "&Vibration strength", PORT_MENU_CHOICE, k_str_label, k_str_word, 5u, 3u, 3u, 0u, NULL},
};
const PortOptions port_haptics_options = {k_options, OPTS}; /* the base's own (game_options.c) */

typedef struct Motors { u32 low, high; u64 until; } Motors;
static SDL_SpinLock g_lock;
static Motors g_game[HOST_PADS], g_burst;               /* the console's; a moment's, player 1 only */
static struct { int kind; float strength, pan; } g_queue[QUEUE];
static unsigned g_queued;
static struct { int effect; float level; u64 said; } g_trigger[2];
static Motors g_sent[MAX_DEVICES];                      /* what each SDL motor pair was last told; until: when to say it again */
static SDL_JoystickID g_sent_to[MAX_DEVICES];
static SDL_Gamepad *g_hd;                               /* the one RenHDrum drives */
static SDL_JoystickID g_used, g_tried;

static int option(int which)
{
    static int at[OPTS] = {-1, -1, -1, -1};
    if (at[which] < 0) at[which] = port_option_find(k_options[which].id);
    return port_option_at(at[which]);
}

static int logging(void)
{
    static int on = -1;
    if (on < 0) on = getenv("PORT_HAPTICS_LOG") != NULL;
    return on;
}

void host_pad_motors(u32 player, u32 low, u32 high, u32 ms)
{
    if (player >= HOST_PADS) return;
    SDL_LockSpinlock(&g_lock);
    g_game[player].low = low > 0xffffu ? 0xffffu : low;
    g_game[player].high = high > 0xffffu ? 0xffffu : high;
    g_game[player].until = SDL_GetTicks() + ms;
    SDL_UnlockSpinlock(&g_lock);
}

void host_pad_rumble(u32 player, u32 strength, u32 ms) { host_pad_motors(player, strength, strength, ms); }

void port_haptic(int kind, float strength, float pan)
{
    if (kind < 0 || kind >= HAPTIC_KINDS || !(strength > 0.0f)) return;
    SDL_LockSpinlock(&g_lock);
    if (g_queued < QUEUE)
        g_queue[g_queued].kind = kind, g_queue[g_queued].strength = strength > 1.0f ? 1.0f : strength, g_queue[g_queued++].pan = pan < -1.0f ? -1.0f : pan > 1.0f ? 1.0f : pan;
    SDL_UnlockSpinlock(&g_lock);
}

void port_haptic_trigger(int side, int effect, float level)
{
    if (side < 0 || side > 1 || effect < TRIGGER_FREE || effect > TRIGGER_CHARGE) return;
    SDL_LockSpinlock(&g_lock);
    g_trigger[side].effect = effect, g_trigger[side].level = level, g_trigger[side].said = SDL_GetTicks();
    SDL_UnlockSpinlock(&g_lock);
}

/* A moment on two motors: the heavy one's and the light one's share, and how long */
static void burst(int kind, float strength, u64 now)
{
    static const struct { u8 low, high; u16 ms; } k[HAPTIC_KINDS] = {
        [HAPTIC_THUD] = {60, 20, 110},       [HAPTIC_TAP] = {0, 35, 45},          [HAPTIC_DOUBLE_TAP] = {0, 40, 90},   [HAPTIC_HIT_TAKEN] = {80, 60, 220},
        [HAPTIC_HIT_DEALT] = {40, 50, 90},   [HAPTIC_SWEEP] = {10, 35, 160},      [HAPTIC_SLAM] = {100, 60, 300},      [HAPTIC_LAND] = {50, 20, 90},
        [HAPTIC_STEP_LIGHT] = {0, 12, 30},   [HAPTIC_STEP_HEAVY] = {25, 10, 50},  [HAPTIC_GRIT] = {10, 30, 100},       [HAPTIC_CHAIN_PULL] = {15, 40, 160},
        [HAPTIC_SNAP] = {10, 55, 60},        [HAPTIC_DRY] = {0, 20, 30},          [HAPTIC_PICKUP] = {0, 40, 80},       [HAPTIC_FANFARE] = {20, 45, 350},
        [HAPTIC_HEAL] = {10, 30, 220},       [HAPTIC_HEARTBEAT] = {40, 0, 110},   [HAPTIC_SPLASH] = {20, 35, 180},     [HAPTIC_RUMBLE_DEEP] = {80, 15, 450},
        [HAPTIC_SHIMMER] = {0, 25, 220},     [HAPTIC_CRACK] = {45, 70, 110},      [HAPTIC_COLLAPSE] = {90, 45, 500},   [HAPTIC_BUZZ] = {10, 45, 140},
        [HAPTIC_LAND_SOFT] = {25, 10, 60}};
    u32 low = (u32)(k[kind].low * 655.35f * strength), high = (u32)(k[kind].high * 655.35f * strength);
    if (now >= g_burst.until) g_burst.low = g_burst.high = 0;
    if (low > g_burst.low) g_burst.low = low;
    if (high > g_burst.high) g_burst.high = high;
    if (now + k[kind].ms > g_burst.until) g_burst.until = now + k[kind].ms;
}

/* The motors SDL drives, told when they change and again before they run out */
static void motors(int i, u32 low, u32 high, u64 now)
{
    const HostDevice *d = &g_dev[i];
    Motors *s = &g_sent[i];
    if (g_sent_to[i] != d->id) g_sent_to[i] = d->id, s->low = s->high = 0;
    if (s->low == low && s->high == high && (now < s->until || !(low | high))) return;
    s->low = low, s->high = high, s->until = now + AGAIN_MS;
    if (d->pad) SDL_RumbleGamepad(d->pad, (Uint16)low, (Uint16)high, low | high ? 2u * AGAIN_MS : 0u);
    else SDL_RumbleJoystick(d->joy, (Uint16)low, (Uint16)high, low | high ? 2u * AGAIN_MS : 0u);
}

static void drop_hd(void)
{
    if (g_hd) hd_detach(g_hd);
    g_hd = NULL, g_tried = 0;
}

void haptics_used(u32 device) { g_used = device; }

void haptics_closing(void *pad)
{
    if (pad && pad == (void *)g_hd) drop_hd();
}

static void pick_hd(int on)   /* the controller player 1 is using */
{
    SDL_Gamepad *pad = NULL;
    if (!on) {
        drop_hd();
        return;
    }
    if (!g_used || g_used == g_tried) return;
    for (int i = 0; i < g_dev_n; i++)
        if (g_dev[i].id == g_used && g_dev[i].player == 0) pad = g_dev[i].pad;
    if (!pad) return;
    drop_hd();
    g_tried = g_used;
    if (hd_attach(pad)) g_hd = pad;
}

/* What a trigger does now, to the controller; an SDL pad's trigger motors (an Xbox pad's) have only the kinds that shake */
static void triggers(int step, int quiet, float strength, u64 now)
{
    static int was[2], stepped = -1;
    static float level[2];
    static u64 at[2], pulse_at;
    int shake = 0;
    if (g_hd && step > 0 && step != stepped) hd_trigger_strength(step - 1), stepped = step;
    if (!g_hd) stepped = -1;
    for (int s = 0; s < 2; s++) {
        int e;
        float l;
        SDL_LockSpinlock(&g_lock);
        e = !quiet && step > 0 && now - g_trigger[s].said < HOLD_MS ? g_trigger[s].effect : TRIGGER_FREE, l = g_trigger[s].level;
        SDL_UnlockSpinlock(&g_lock);
        if (e == TRIGGER_FIRING || e == TRIGGER_CHARGE) shake |= 1 << s;
        if (e == was[s] && (e == TRIGGER_FREE || (now - at[s] < AGAIN_MS && l - level[s] < 0.1f && level[s] - l < 0.1f))) continue;
        if (e != was[s] && logging()) port_log("haptics: trigger %d does %d at %.2f\n", s, e, l);
        was[s] = e, level[s] = l, at[s] = now;
        if (g_hd) hd_trigger(s, e, l);
    }
    if (g_hd || !shake || now < pulse_at) return;
    pulse_at = now + 85u;   /* 12 kicks a second, half of each still */
    for (int i = 0; i < g_dev_n; i++)
        if (g_dev[i].player == 0 && g_dev[i].pad) {
            float top = 65535.0f * 0.12f * (float)step * strength;
            u32 v = (u32)(top > 65535.0f ? 65535.0f : top);
            SDL_RumbleGamepadTriggers(g_dev[i].pad, (Uint16)(shake & 1 ? v : 0u), (Uint16)(shake & 2 ? v : 0u), 45u);
        }
}

void haptics_tick(int quiet)
{
    static const float k_strength[] = {0.25f, 0.5f, 0.75f, 1.0f, 1.5f};
    int pick = option(OPT_STRENGTH);
    static int hd_was_on, hd_was_quiet = -1;
    static SDL_Gamepad *hd_was;
    int on = input_rumble(), events = on && option(OPT_EVENTS) > 0 && !quiet;
    float strength = k_strength[pick >= 0 && pick < 5 ? pick : 3];
    u64 now = SDL_GetTicks();
    unsigned n;
    pick_hd(on && option(OPT_HD) > 0);
    if (g_hd != hd_was) hd_was = g_hd, hd_was_quiet = -1;
    if (g_hd && hd_was_quiet != quiet) hd_quiet(hd_was_quiet = quiet);
    for (;;) {
        int kind;
        float s, pan;
        SDL_LockSpinlock(&g_lock);
        if ((n = g_queued) > 0) {
            n = --g_queued;
            kind = g_queue[n].kind, s = g_queue[n].strength * strength, pan = g_queue[n].pan;
            SDL_UnlockSpinlock(&g_lock);
        } else {
            SDL_UnlockSpinlock(&g_lock);
            break;
        }
        if (s > 1.0f) s = 1.0f;
        if (logging()) port_log("haptics: moment %d at %.2f, side %.2f%s\n", kind, s, pan, events ? "" : " (off)");
        if (!events) continue;
        if (g_hd) hd_event(kind, s, pan);
        else burst(kind, s, now);
    }
    triggers(on ? option(OPT_TRIGGERS) : 0, quiet, strength, now);
    for (int i = 0; i < g_dev_n; i++) {
        int p = g_dev[i].player;
        u32 low = 0, high = 0;
        if (p == NO_PLAYER) continue;
        SDL_LockSpinlock(&g_lock);
        if (on && now < g_game[p].until) low = (u32)(g_game[p].low * strength), high = (u32)(g_game[p].high * strength);
        SDL_UnlockSpinlock(&g_lock);
        if (g_dev[i].pad && g_dev[i].pad == g_hd) {
            if (low | high || hd_was_on) hd_motors(g_hd, low > 0xffffu ? 1.0f : low / 65535.0f, high > 0xffffu ? 1.0f : high / 65535.0f);
            hd_was_on = (low | high) != 0;
            continue;
        }
        if (events && p == 0 && now < g_burst.until) {
            if (g_burst.low > low) low = g_burst.low;
            if (g_burst.high > high) high = g_burst.high;
        }
        motors(i, low > 0xffffu ? 0xffffu : low, high > 0xffffu ? 0xffffu : high, now);
    }
}

void haptics_close(void)
{
    static SDL_AtomicInt done;
    if (!SDL_SetAtomicInt(&done, 1)) hd_close();
}
