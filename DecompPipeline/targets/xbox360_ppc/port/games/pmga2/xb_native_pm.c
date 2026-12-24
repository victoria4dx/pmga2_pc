/* PAC-MAN and the Ghostly Adventures 2: native rewrites of translated game functions (native.json). gen_xbox.py compiles each gen/fn_ADDR.c listed
 * there as fn_ADDR_tx, and with "table": true its thunk as xg_ADDR_tx, so the game's calls (all through the call table) reach the function here,
 * which runs the native body or the translated one (the answer key).
 *
 * fn_82181a08, the game's main loop for the menus and play (82181a08 under 822ee000; the other loop, 821818e8, serves the boot). Each pass runs
 * the state's update (its vtable's +0x1c and +0x20 with the frame's step in r4) and the frame's end (820ee6c0, whose 820c38d0 adds the step to
 * the clock at 8252ffe0 that the UI's animations run on). The translated body reads the step, the word at 824d330c in ticks of 1/600 s, once
 * when the loop starts and passes that value on every pass, as the original does; the console's step never changes (20, 1/30 s), so there
 * that is the same thing. The kit's Game frame rate option writes each frame's own step into that word (xb_main.c frame_pace: 5 at 120 a
 * second, 2 or 3 at 240), and holds the original's 20 through loads, when this loop starts: so the UI's clock gained 20 ticks a frame and the
 * menus' animations, the "Saving..." icon and the pop-ins from the right in play ran at the frame rate over 30 times their speed (the user,
 * 2026-12-09, 7680x2160 unlimited). Found with XB_SNAPMEM on the fixed clock at 120 a second (the step word 5; 8252ffe0 and two of the UI's
 * timers gaining 20 a frame) and XB_DATABP on 8252ffe0 (written under 82181a08 in the main menu and in level 2).
 *
 * The rewrite is the translated body with the step (native.json "edits", put into the builder's own gen/fn_82181a08.c by xb_edits.py)
 * read at the top of every pass, as 821818e8 does: on the console's fixed step the same, at any other rate each pass gets its own frame's.
 * XB_NATIVE_82181A08=0 the translated route. Nearest existing: games/too_human/xb_native_th.c - the same native.json form (a speed-up there,
 * not a change of input). */
#include <stdio.h>
#include <windows.h>
#include <stdlib.h>
#include <string.h>
#include "tc_rt.h"

extern __declspec(thread) u32 tc_sp;
void port_log(const char *fmt, ...);
u64 fn_82181a08_tx(u64 arg_r3, u64 arg_r4, u64 arg_r5, u64 arg_r6, u64 arg_r7, u64 arg_r8, u64 arg_r9, u64 arg_r10, f64 arg_f1, f64 arg_f2, f64 arg_f3, f64 arg_f4,
                   f64 arg_f5, f64 arg_f6, f64 arg_f7, f64 arg_f8, f64 arg_f9, f64 arg_f10, f64 arg_f11, f64 arg_f12, f64 arg_f13);

static int n_81a08(void)
{
    static int m = -1;
    if (m < 0) {
        const char *e = getenv("XB_NATIVE_82181A08");
        m = !(e && e[0] == '0');
        port_log("native 82181a08 (XB_NATIVE_82181A08): %s\n", m ? "the main loop reads each frame's step (native)" : "translated route, the step read once");
    }
    return m;
}

void pm_menu_tick(u32 r1);   /* xb_menu_pm.c, at the top of each pass (native.json) */
void pm_cheat_tick(void);   /* xb_cheats_pm.c, there too */
#include "body_82181a08.h"

u64 fn_82181a08(u64 arg_r3, u64 arg_r4, u64 arg_r5, u64 arg_r6, u64 arg_r7, u64 arg_r8, u64 arg_r9, u64 arg_r10, f64 arg_f1, f64 arg_f2, f64 arg_f3, f64 arg_f4,
                f64 arg_f5, f64 arg_f6, f64 arg_f7, f64 arg_f8, f64 arg_f9, f64 arg_f10, f64 arg_f11, f64 arg_f12, f64 arg_f13)
{
    if (!n_81a08()) return fn_82181a08_tx(arg_r3, arg_r4, arg_r5, arg_r6, arg_r7, arg_r8, arg_r9, arg_r10, arg_f1, arg_f2, arg_f3, arg_f4, arg_f5, arg_f6, arg_f7, arg_f8, arg_f9, arg_f10, arg_f11, arg_f12, arg_f13);
    return fn_82181a08_edit(arg_r3, arg_r4, arg_r5, arg_r6, arg_r7, arg_r8, arg_r9, arg_r10, arg_f1, arg_f2, arg_f3, arg_f4, arg_f5, arg_f6, arg_f7, arg_f8, arg_f9, arg_f10, arg_f11, arg_f12, arg_f13);
}

void xg_82181a08(const u64 *r, const f64 *f, u64 *out_r3, f64 *out_f1);
void xg_82181a08(const u64 *r, const f64 *f, u64 *out_r3, f64 *out_f1)   /* the call table's row (gen's thunk, which is xg_82181a08_tx here) */
{
    (void)out_f1;
    *out_r3 = fn_82181a08(r[0], r[1], r[2], r[3], r[4], r[5], r[6], r[7], f[0], f[1], f[2], f[3], f[4], f[5], f[6], f[7], f[8], f[9], f[10], f[11], f[12]);
}



/* fn_8226fbf8, the game's script runtime's "set a variable" (an entity's variable table at +0x414; called by 822da3f0, the set node, with the
 * value in f1). The attract demos' playback (an entity named MGR_InputRecorderN in the demo level, its script variables the sample index and the
 * length, 900) adds 1 to its index on every script update, so a sample a frame; 822b0fc0 truncates the float index and 822791f8 reads that
 * sample of each of the 11 channels. At 120 a second a demo ran 4 times fast and its recorded Pac-Man left his path (found 2026-12-10:
 * XB_DATABP reads of the channels' copies, then a float gaining 1 a frame in XB_SNAPMEM's frames, then XB_DATABP on it: written here).
 * Native: when the entity's name holds "InputRecorder" and the new value is the old plus exactly 1, the old plus the frame's step over the
 * console's (the step word at 824d330c over 20) instead: the index is the same float, truncated the same way, so each sample lasts 1/30 s at
 * any rate and the demo ends after the same time. At the console's step (20) the same value bit for bit. XB_DEMO_TIME=0 the translated body */
u64 fn_8226fbf8_tx(u64 arg_r3, u64 arg_r4, u64 arg_r8, u64 arg_r9, u64 arg_r10, f64 arg_f1, f64 arg_f2, f64 arg_f3, f64 arg_f4, f64 arg_f5, f64 arg_f6, f64 arg_f7, f64 arg_f8, f64 arg_f9, f64 arg_f10, f64 arg_f11, f64 arg_f12, f64 arg_f13);
static int n_6fbf8(void)
{
    static int m = -1;
    if (m < 0) {
        const char *e = getenv("XB_DEMO_TIME");
        m = !(e && e[0] == '0');
        port_log("native 8226fbf8 (XB_DEMO_TIME): %s\n", m ? "the attract demos' recorded input steps by time" : "translated route, a sample a frame");
    }
    return m;
}
unsigned xb_frame_number(void);
static int is_recorder(u32 ent)
{
    char n[48];
    unsigned i;
    for (i = 0; i + 1 < sizeof n; i++)
        if (!(n[i] = (char)rd8(ent + 8u + i))) break;
    n[i] = 0;
    return strstr(n, "InputRecorder") != NULL;
}
/* XB_PATH_DUMP=<file> (bring-up): at every 15th sample of a demo's recording, each entity the scripts have set a variable of: the sample, its
 * address, its name (48 bytes) and its first 0x480 bytes as they are, so two runs' paths can be laid side by side */
static u32 s_path_ent[256];
static unsigned s_path_n;
static FILE *path_file(void)
{
    static FILE *f;
    static int read;
    if (!read && (read = 1, getenv("XB_PATH_DUMP"))) fopen_s(&f, getenv("XB_PATH_DUMP"), "wb");
    return f;
}
static void path_seen(u32 ent)
{
    unsigned i;
    if (!path_file()) return;
    for (i = 0; i < s_path_n; i++)
        if (s_path_ent[i] == ent) return;
    if (s_path_n < 256u) s_path_ent[s_path_n++] = ent;
}
static void path_dump(f32 sample)
{
    FILE *f = path_file();
    unsigned i, k;
    if (!f) return;
    for (i = 0; i < s_path_n; i++) {
        u32 head[2];
        memcpy(&head[0], &sample, 4), head[1] = s_path_ent[i];
        fwrite(head, 4, 2, f);
        for (k = 0; k < 0x480u; k++) fputc(rd8(s_path_ent[i] + k), f);
    }
    fflush(f);
}
static f64 demo_step(u64 ent, u32 at, f64 v)   /* the old plus 1 at a recorder: the old plus the frame's step over 20 */
{
    static u32 ticks;   /* game time since the index left 0, logged every 300 samples (10 s of the recording): the proof's measure */
    u32 step = rd32(0x824d330cu), ob = rd32(at);
    f32 old, now;
    memcpy(&old, &ob, 4);
    if (!step || (f32)v != (f32)(old + 1.0f) || !is_recorder((u32)ent)) return v;
    now = step != 20u ? (f32)(old + (f32)step / 20.0f) : (f32)v;
    if (old == 0.0f) ticks = 0;
    if (old == 0.0f) s_path_n = 0;
    if ((int)now / 15 > (int)old / 15) path_dump(now);
    ticks += step;
    if ((int)now / 300 > (int)old / 300)
        port_log("demo time: sample %d after %u ticks (%.2f s) of game time, frame %u, a frame's step %u\n", (int)now, ticks, ticks / 600.0, xb_frame_number(), step);
    return (f64)now;
}
/* Spiral's cherry copter (the entity CHAR_CF_Spiral_CherryCopterN, the player in Spiral Chopper) hangs off a path follower by an offset its script holds within a reach of its
 * own, the variable 496b0004 (an id's second word, its name's hash and slot; the first is a handle, another each run), set on every script update: 20 units each way in Spiral Chopper, where the 16:9 screen's half width is about 26
 * at that depth, so at 32:9 he stopped at the edge of the 16:9 middle (the user, 2026-12-12). Native: the reach set is the script's times the frame's
 * width over 16:9's (40 at 32:9), so he reaches the same part of the wider screen; a 16:9 or narrower frame keeps the script's bit for bit.
 * The height's reach (slot 5) is the script's. Cylindria (CHAR_CF_CylindriaN, Cyli Skies) has the same variable but already flies past the 16:9
 * edges with it; doubled, she ran into a dome the script keeps out of her way and lost all her hearts, so hers is left alone. XB_FLIGHT_REACH=0 the script's at any shape */
double xb_gpu_view_shape(void);
void pm_flying(u32 entity);   /* xb_triggers_pm.c */
static f64 flight_reach(u64 ent, u64 id, f64 v)
{
    static int on = -1;
    static const char who[] = "CHAR_CF_Spiral";
    static f32 said;
    f64 k;
    unsigned i;
    if (rd32((u32)id + 4u) != 0x496b0004u) return v;
    pm_flying((u32)ent);
    if (on < 0) on = !(getenv("XB_FLIGHT_REACH") && getenv("XB_FLIGHT_REACH")[0] == '0');
    if (!on || (k = xb_gpu_view_shape()) == 1.0) return v;
    for (i = 0; who[i]; i++)
        if (rd8((u32)ent + 8u + i) != (u8)who[i]) return v;
    if (said != (f32)(v * k)) said = (f32)(v * k), port_log("flight: the player's reach beside his path %g, the script's %g (XB_FLIGHT_REACH=0: the script's), frame %u\n", v * k, v, xb_frame_number());
    return (f64)(f32)(v * k);
}
/* XB_VAR_LOG=<text> (bring-up): each write of a script variable of an entity whose name holds that text: the variable's id (two words), its table and
 * slot, the value; the first 400 and a change of value after that, at most 4000 */
static void var_log(u64 ent, u64 id, u32 table, u32 slot, f64 v)
{
    static const char *want;
    static int read;
    static unsigned n;
    char name[48];
    unsigned i;
    if (!read) want = getenv("XB_VAR_LOG"), read = 1;
    if (!want || n >= 4000) return;
    for (i = 0; i + 1 < sizeof name; i++)
        if (!(name[i] = (char)rd8((u32)ent + 8u + i))) break;
    name[i] = 0;
    if (!strstr(name, want)) return;
    n++;
    port_log("var: %s id %08x %08x table %u slot %u = %g, frame %u\n", name, rd32((u32)id), rd32((u32)id + 4u), table, slot, v, xb_frame_number());
}
f64 pm_cheat_health(u32 id, u32 at, f64 v);   /* xb_cheats_pm.c: infinite health */
static f64 set_var(u64 ent, u64 id, u32 table, u32 slot, u32 at, f64 v)   /* the value the script's "set" writes at at (native.json's edit of the body) */
{
    var_log(ent, id, table, slot, v);
    path_seen((u32)ent);
    return pm_cheat_health((u32)id, at, flight_reach(ent, id, demo_step(ent, at, v)));
}
#include "body_8226fbf8.h"

u64 fn_8226fbf8(u64 arg_r3, u64 arg_r4, u64 arg_r8, u64 arg_r9, u64 arg_r10, f64 arg_f1, f64 arg_f2, f64 arg_f3, f64 arg_f4, f64 arg_f5, f64 arg_f6, f64 arg_f7, f64 arg_f8, f64 arg_f9, f64 arg_f10, f64 arg_f11, f64 arg_f12, f64 arg_f13);
u64 fn_8226fbf8(u64 arg_r3, u64 arg_r4, u64 arg_r8, u64 arg_r9, u64 arg_r10, f64 arg_f1, f64 arg_f2, f64 arg_f3, f64 arg_f4, f64 arg_f5, f64 arg_f6, f64 arg_f7, f64 arg_f8, f64 arg_f9, f64 arg_f10, f64 arg_f11, f64 arg_f12, f64 arg_f13)
{
    if (!n_6fbf8()) return fn_8226fbf8_tx(arg_r3, arg_r4, arg_r8, arg_r9, arg_r10, arg_f1, arg_f2, arg_f3, arg_f4, arg_f5, arg_f6, arg_f7, arg_f8, arg_f9, arg_f10, arg_f11, arg_f12, arg_f13);
    return fn_8226fbf8_edit(arg_r3, arg_r4, arg_r8, arg_r9, arg_r10, arg_f1, arg_f2, arg_f3, arg_f4, arg_f5, arg_f6, arg_f7, arg_f8, arg_f9, arg_f10, arg_f11, arg_f12, arg_f13);
}

void xg_8226fbf8(const u64 *r, const f64 *f, u64 *out_r3, f64 *out_f1);
void xg_8226fbf8(const u64 *r, const f64 *f, u64 *out_r3, f64 *out_f1)   /* the call table's row (gen's thunk) */
{
    (void)out_f1;
    *out_r3 = fn_8226fbf8(r[0], r[1], r[5], r[6], r[7], f[0], f[1], f[2], f[3], f[4], f[5], f[6], f[7], f[8], f[9], f[10], f[11], f[12]);
}

/* fn_82159038, the game's wide-string reader (a string object at r3: its count of UTF-16 units read from the stream r4, then the units into the
 * object's buffer, the word at r3). The boot's notice "This game saves data automatically at certain points. Do not switch off the Xbox 360
 * console when this icon is on the screen." comes through it, from the boot's 0000000100000001.cfg (frame 2; found 2026-12-10 with XB_SNAPMEM at
 * the notice, then XB_DATABP on the text). The user, 2026-12-10: change it "to say "computer" instead of "Xbox 360 console"". Native: the
 * translated body, then in the string read, each "Xbox 360 console" becomes "computer", the rest moved up and the freed units zero (the text
 * ends at its zero; the object keeps its size). The game data is not changed. XB_TEXT_COMPUTER=0 the translated route, the text as shipped */
u64 fn_82159038_tx(u64 arg_r3, u64 arg_r4, u64 arg_r6, u64 arg_r7, u64 arg_r8, u64 arg_r9, u64 arg_r10, f64 arg_f1, f64 arg_f2, f64 arg_f3, f64 arg_f4, f64 arg_f5,
                   f64 arg_f6, f64 arg_f7, f64 arg_f8, f64 arg_f9, f64 arg_f10, f64 arg_f11, f64 arg_f12, f64 arg_f13);
u64 fn_82159038(u64 arg_r3, u64 arg_r4, u64 arg_r6, u64 arg_r7, u64 arg_r8, u64 arg_r9, u64 arg_r10, f64 arg_f1, f64 arg_f2, f64 arg_f3, f64 arg_f4, f64 arg_f5,
                f64 arg_f6, f64 arg_f7, f64 arg_f8, f64 arg_f9, f64 arg_f10, f64 arg_f11, f64 arg_f12, f64 arg_f13);
u64 fn_82159038(u64 arg_r3, u64 arg_r4, u64 arg_r6, u64 arg_r7, u64 arg_r8, u64 arg_r9, u64 arg_r10, f64 arg_f1, f64 arg_f2, f64 arg_f3, f64 arg_f4, f64 arg_f5,
                f64 arg_f6, f64 arg_f7, f64 arg_f8, f64 arg_f9, f64 arg_f10, f64 arg_f11, f64 arg_f12, f64 arg_f13)
{
    static int on = -1;
    static const char from[] = "Xbox 360 console", to[] = "computer";
    u64 r = fn_82159038_tx(arg_r3, arg_r4, arg_r6, arg_r7, arg_r8, arg_r9, arg_r10, arg_f1, arg_f2, arg_f3, arg_f4, arg_f5, arg_f6, arg_f7, arg_f8, arg_f9, arg_f10,
                           arg_f11, arg_f12, arg_f13);
    u32 buf, n, i, k, fl = sizeof from - 1, tl = sizeof to - 1;
    if (on < 0) {
        const char *e = getenv("XB_TEXT_COMPUTER");
        on = !(e && e[0] == '0');
        port_log("native 82159038 (XB_TEXT_COMPUTER): %s\n", on ? "\"Xbox 360 console\" in the game's text reads \"computer\"" : "translated route, the text as shipped");
    }
    if (!on || !(buf = rd32((u32)arg_r3))) return r;
    for (n = 0; n < 4096u && rd16(buf + 2u * n); n++) {}
    for (i = 0; i + fl <= n; i++) {
        for (k = 0; k < fl && rd16(buf + 2u * (i + k)) == (u16)(u8)from[k]; k++) {}
        if (k < fl) continue;
        for (k = 0; k < tl; k++) wr16(buf + 2u * (i + k), (u16)(u8)to[k]);
        for (k = i + fl; k < n; k++) wr16(buf + 2u * (k - fl + tl), rd16(buf + 2u * k));
        for (k = n - fl + tl; k < n; k++) wr16(buf + 2u * k, 0);
        n -= fl - tl;
        port_log("text: \"%s\" read as \"%s\" (a string of %u units at %08x)\n", from, to, n, buf);
    }
    return r;
}
void xg_82159038(const u64 *r, const f64 *f, u64 *out_r3, f64 *out_f1);
void xg_82159038(const u64 *r, const f64 *f, u64 *out_r3, f64 *out_f1)   /* the call table's row (gen's thunk) */
{
    (void)out_f1;
    *out_r3 = fn_82159038(r[0], r[1], r[3], r[4], r[5], r[6], r[7], f[0], f[1], f[2], f[3], f[4], f[5], f[6], f[7], f[8], f[9], f[10], f[11], f[12]);
}
