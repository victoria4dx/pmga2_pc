/* PAC-MAN and the Ghostly Adventures 2: the Cheats menu, infinite health and infinite lives. The user, 2026-12-23: "Add a cheats menu with
 * infinite health and infinite lives." Two options of the game's (base/game_options.c): the menu bar's Cheats and PC Settings > Cheats show them,
 * settings.txt keeps them, off unless chosen, a change taken at the next pad read and kept in the session recording.
 *
 * Both hold at the place where the game's scripts write the number, so nothing else of the game changes:
 * - Health. Only one script lowers an entity's health, FIGHTER_OnHit ("vDamageable.CurHealth" less the hit's amount, 0 at least), through 8226fbf8
 *   (xb_native_pm.c set_var). With the cheat on, a lower health of an entity on the players' team ("vDamageable.TeamID", the next slot of the same
 *   table, eTeamID.GoodGuys) is not written. The hit still lands: he is knocked back and flashes as always. A fall costs a heart the same way, so
 *   it only puts him back. A death the scripts send outright (vChar.DeathType: crushed, some lava, slime and water) does not go through health and
 *   still kills.
 * - Lives. "gsGameInfo.CurNumLives" is written by 822186d8 (native.json's edit here). With the cheat on, one life less than before is not written;
 *   any other change (a life won, a new game's count) is, and none at all is too, as a new game starts from it. The death screen ends the game
 *   when no life is left, so none left becomes one at the next pass of the main loop. The death screen counts down by itself: it shows one less
 *   for a moment, the count kept is the full one.
 * The names were read from the scripts in the game's memory (XB_SNAPMEM, 2026-12-23): a variable is a key of two words, its group's handle (its
 * place in the engine's table of objects in the low half; the high half is another each run) and its own id (a hash, and its slot in the low
 * half), and its values are floats. The scripts have a debug switch of their own for this
 * (DEBUG_DamageMode_ToPlayers: Normal, No Death, Ignore Hits), which the finished game skips and whose Ignore Hits also takes the knock back away.
 * Nearest existing: xb_native_pm.c - this game's other rewrites, each a correction; these two are the player's choice and off at first. */
#include <windows.h>
#include <string.h>
#include "xb.h"
#include "base.h"
#include "console.h"
#include "xb_achieve.h"

extern __declspec(thread) u32 tc_sp;

enum { CUR_HEALTH = 0x69050000u, TEAM_SLOT = 1, GOOD_GUYS = 0x3f800000u,   /* vDamageable's; eTeamID.GoodGuys, 1 as a float's bits */
       CUR_LIVES = 0x41050000u,                            /* gsGameInfo's, its slot 0 */
       OBJECTS = 0x824dfb20u,                              /* the engine's objects by the low half of their handle; an object's name is at +8 */
       WORLD = 0x8286066cu, SETS = 0x1fe4u + 8u, HOLDERS = 0x1fe4u + 0x78u };   /* the engine's world: its setting groups (each one's handle at +8)
                                                            * and the holders of their values, the first the player's, a list for each group at +0x30 */

static const PortOption k_cheats[] = {
    {"infinite-health", "Cheats", "Infinite &health", PORT_MENU_CHECK, NULL, NULL, 0u, 0u, 0u, PORT_OPTION_NOTE | PORT_OPTION_AT_ONCE, NULL},
    {"infinite-lives", "Cheats", "Infinite &lives", PORT_MENU_CHECK, NULL, NULL, 0u, 0u, 0u, PORT_OPTION_NOTE | PORT_OPTION_AT_ONCE, NULL},
    /* the game's other options, in the one table a game has */
    {"trigger-shoot", "Input", "S&hoot with the triggers (flying levels)", PORT_MENU_CHECK, NULL, NULL, 0u, 1u, 0u, PORT_OPTION_NOTE | PORT_OPTION_AT_ONCE, NULL}, /* xb_triggers_pm.c */
    {"surround-mix", "Audio", "&Fuller surround mix (four speakers or more)", PORT_MENU_CHECK, NULL, NULL, 0u, 1u, 0u, 0u, NULL},                                 /* xb_sound_pm.c */
};
const PortOptions port_game_options = {k_cheats, sizeof k_cheats / sizeof k_cheats[0]};

static int on(int which)
{
    static int at[2] = {-1, -1};
    if (at[which] < 0) at[which] = port_option_find(k_cheats[which].id);
    return port_option_at(at[which]) > 0;
}

static f32 bits(u32 w)
{
    f32 f;
    memcpy(&f, &w, 4);
    return f;
}

static int is(u32 handle, const char *name)
{
    u32 o = rd32(OBJECTS + 4u * (handle & 0xffffu)), i;
    if (!o) return 0;
    for (i = 0; name[i]; i++)
        if (rd8(o + 8u + i) != (u8)name[i]) return 0;
    return !rd8(o + 8u + i);
}

f64 pm_cheat_health(u32 id, u32 at, f64 v);
f64 pm_cheat_health(u32 id, u32 at, f64 v)   /* xb_native_pm.c set_var: the value to write to an entity's variable at at */
{
    static unsigned said;
    f32 old;
    if (rd32(id + 4u) != CUR_HEALTH || !is(rd32(id), "vDamageable")) return v;
    old = bits(rd32(at));
    if (!((f32)v < old) || rd32(at + 4u * TEAM_SLOT) != GOOD_GUYS || !on(0)) return v;
    if (said++ < 20u) port_log("cheats: health kept at %g, not %g, frame %u\n", old, v, xb_frame_number());
    return old;
}

f64 pm_cheat_lives(u32 id, u32 at, f64 v);
f64 pm_cheat_lives(u32 id, u32 at, f64 v)   /* native.json's edit of 822186d8: the value to write to a setting at at */
{
    static unsigned said;
    f32 old;
    if (rd32(id + 4u) != CUR_LIVES || !is(rd32(id), "gsGameInfo")) return v;
    old = bits(rd32(at));
    if ((f32)v != old - 1.0f || v <= 0.0 || !on(1)) return v;
    if (said++ < 20u) port_log("cheats: lives kept at %g, frame %u\n", old, xb_frame_number());
    return old;
}

#include "body_822186d8.h"
void xg_822186d8(const u64 *r, const f64 *f, u64 *out_r3, f64 *out_f1);
u64 fn_822186d8(u64 a3, u64 a4, u64 a5, u64 a6, u64 a7, u64 a8, u64 a9, u64 a10, f64 f1, f64 f2, f64 f3, f64 f4, f64 f5, f64 f6, f64 f7, f64 f8, f64 f9, f64 f10,
                f64 f11, f64 f12, f64 f13);
u64 fn_822186d8(u64 a3, u64 a4, u64 a5, u64 a6, u64 a7, u64 a8, u64 a9, u64 a10, f64 f1, f64 f2, f64 f3, f64 f4, f64 f5, f64 f6, f64 f7, f64 f8, f64 f9, f64 f10,
                f64 f11, f64 f12, f64 f13)
{
    return fn_822186d8_edit(a3, a4, a5, a6, a7, a8, a9, a10, f1, f2, f3, f4, f5, f6, f7, f8, f9, f10, f11, f12, f13);
}
void xg_822186d8(const u64 *r, const f64 *f, u64 *out_r3, f64 *out_f1)   /* the call table's row (gen's thunk) */
{
    (void)out_f1;
    *out_r3 = fn_822186d8(r[0], r[1], r[2], r[3], r[4], r[5], r[6], r[7], f[0], f[1], f[2], f[3], f[4], f[5], f[6], f[7], f[8], f[9], f[10], f[11], f[12]);
}

/* Where the values of the group of settings so named are, 0 while there are none; group: its place among them, once found */
static u32 values_of(const char *name, u32 *group)
{
    u32 world = rd32(WORLD), sets, n, holders, values, g = *group;
    if (!world || !(sets = rd32(world + SETS)) || !(holders = rd32(world + HOLDERS)) || !rd32(holders - 4u)) return 0;
    n = rd32(sets - 4u);
    if (g >= n || !is(rd32(rd32(sets + 4u * g) + 8u), name))
        for (g = 0; g < n && !is(rd32(rd32(sets + 4u * g) + 8u), name); g++) {}
    *group = g;
    if (g >= n || !(values = rd32(rd32(holders) + 0x30u)) || g >= rd32(values - 4u)) return 0;
    return rd32(values + 4u * g);
}

int pm_vibration(void);
int pm_vibration(void)   /* the game's own Options > Vibration (the third value of gsPlayerPrefs_P1): what the port adds to feel keeps to it too */
{
    static u32 group;
    u32 at = values_of("gsPlayerPrefs_P1", &group);
    return !at || bits(rd32(at + 8u)) > 0.0f;
}

void pm_cheat_tick(void);
void pm_cheat_tick(void)   /* the top of each pass of the game's main loop (native.json 82181a08) */
{
    static u32 group;
    u32 at = on(1) ? values_of("gsGameInfo", &group) : 0u;
    if (on(0) || on(1)) xb_achieve_casual("cheats");
    if (!at || bits(rd32(at)) > 0.0f) return;
    wr32(at, 0x3f800000u);
    port_log("cheats: no life was left, one is, frame %u\n", xb_frame_number());
}
