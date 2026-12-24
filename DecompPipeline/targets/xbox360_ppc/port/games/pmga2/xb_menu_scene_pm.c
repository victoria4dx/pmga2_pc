/* PAC-MAN and the Ghostly Adventures 2: the two of the game's own menus that have "PC Settings" and "Exit Game" (xb_menu_pm.c), as the engine
 * holds them, and the engine's calls that change them. Nothing is drawn here: the font, the outline that fits the rows, the yellow highlight, the
 * arrow and the sounds are the game's.
 *
 * The main menu (DG_MM_MainMenu) has six rows, two of them hidden on the console: Awards and ExitToDesktop, whose text already reads "Exit Game".
 * Awards is moved after Options and reads "PC Settings", and both are shown. The pause menu (DG_Pause) has four, the last of them, N_ExitGame, hidden
 * too: it is shown, and two rows are added by the engine's call for a script that adds a row, from the template the others are made of: PC Settings,
 * and a spare one that only an open page shows. An open page takes the place of the counts below the rows, and the title, the box and the prompts
 * stand a little further out than on the console, to have room for two rows more.
 *
 * A menu's scene is a tree of nodes (big-endian, found 2026-12-23 with XB_SNAPMEM at the main menu, 2026-12-24 at the pause menu): +0 the class
 * (its function table), +4 the parent, +0xc the node it was made from (its name at +8, its template's id at +0xc0), +0x18 the first child, +0x20
 * the next sibling (a ring), +0xc0 flags (1 shown with its parents, 2 shown itself, 0x10 can be focused, 0x20 focused), +0x160 its place (across,
 * -, up), +0x30 the id (+8) of the row it stands below; what it was made from has the ids up and down go to at +0x58 and +0x5c, and the list of its
 * event scripts at +0x48 (Awards, ExitToDesktop, N_ExitGame and, with no save, Continue have one that hides them whenever they are shown); a
 * template's node has the made copy at +0x170, whose first child is at +0x88. A text box (gcUITextBoxInstance) has its string at +0x180 (UTF-16,
 * the length in the word before it; none: a string of the game's tables), read again by its "text changed" call, and the copy it draws at +0x1e4:
 * both hold 32 characters, so longer buffers are lent. +0x1a4 is its least width, kept at the open page's widest row so the outline holds still.
 * The dialog in front is the UI's word at 82864edc; a dialog's focused node is at +0x264. The sounds are the game's script functions
 * GAME_OnUIConfirm, GAME_OnUIBack and GAME_OnUIFocusChanged.
 *
 * Nearest existing: xb_native_pm.c - this game's other changes, each a function's rewrite; this one only calls the game's functions. */
#include <windows.h>
#include <string.h>
#include "xb_menu_pm.h"
#include "base.h"

enum { UI_FRONT = 0x82864edcu,   /* the dialog in front */
       C_DIALOG = 0x82018fd0u, C_TEXT = 0x82018438u, C_TEMPLATE = 0x82016008u, C_SCRIPT = 0x820152a0u, OBJECTS = 0x824dfb20u,   /* the engine's objects by the low half of their id (+0x44) */
       F_SHOW = 0x8224a410u,    /* (node, on, force): a node shown or hidden, its parents told */
       F_FOCUS = 0x822c3908u,   /* (dialog, node): the focus, with its event (the row's highlight) */
       F_DETACH = 0x82220658u, F_ATTACH = 0x8224aab0u,   /* (node); (parent, node): out of its parent, and in again as the last child */
       F_ADD = 0x82287fc8u,     /* (parent, template, four flags every row of these has on): a new last child, made from the template */
       F_TEXT = 0x822498f0u,    /* (text box): its text changed */
       F_MEASURE = 0x82249968u,   /* (text box): its text's size at +0x1c0, across and down */
       F_RUN = 0x8220de40u };   /* (a script's actions, whose it is, its variables) */

PmMenu pm_menu;
static u32 s_text;    /* the strings here (guest memory) */
static u32 s_wide;    /* the widest row of the open page so far (a float's bits; the box is as wide) */
static u32 s_stack;   /* the end of the main loop's guest stack, for the calls */

static u64 call6(u32 fn, u64 a, u64 b, u64 c, u64 d, u64 e, u64 f)
{
    TcArgs x;
    memset(&x, 0, sizeof x);
    x.r[0] = a, x.r[1] = b, x.r[2] = c, x.r[3] = d, x.r[4] = e, x.r[5] = f, x.sp[0] = s_stack;
    return tc_call(fn, &x);
}
static u64 call(u32 fn, u64 a, u64 b, u64 c) { return call6(fn, a, b, c, 0, 0, 0); }
static int named(u32 at, const char *name)   /* the text at at begins with name */
{
    for (; *name; at++, name++)
        if (rd8(at) != (u8)*name) return 0;
    return 1;
}
static int node_is(u32 node, const char *name)
{
    u32 t = rd32(node + 0xcu);
    return t && named(t + 8u, name) && !rd8(t + 8u + (u32)strlen(name));
}
static u32 object(u32 id)   /* an engine object by its id, or 0 */
{
    u32 o = id ? rd32(OBJECTS + 4u * (id & 0xffffu)) : 0;
    return o && rd32(o + 0x44u) == id ? o : 0;
}
/* the first node under a list that is of the class (or 0) and has the name (or NULL), looking inside template copies */
static u32 find(u32 first, u32 cls, const char *name, int depth)
{
    u32 n = first, got;
    unsigned guard = 0;
    while (n && guard++ < 64u) {
        if ((!cls || rd32(n) == cls) && (!name || node_is(n, name))) return n;
        if (depth) {
            if (rd32(n) == C_TEMPLATE && rd32(n + 0x170u) && !name && (got = find(rd32(rd32(n + 0x170u) + 0x88u), cls, name, depth - 1)) != 0) return got;
            if ((got = find(rd32(n + 0x18u), cls, name, depth - 1)) != 0) return got;
        }
        if ((n = rd32(n + 0x20u)) == first) break;
    }
    return 0;
}
int pm_shown(u32 node) { return (int)(rd32(node + 0xc0u) >> 1 & 1u); }
void pm_show(u32 node, int on)
{
    if (pm_shown(node) != on) call(F_SHOW, node, (u64)on, 0);
}
static void write(u32 at, const char *text, u32 room)
{
    u32 k;
    for (k = 0; text[k] && k + 1u < room; k++) wr16(at + 2u * k, (u8)text[k]);
    wr16(at + 2u * k, 0);
}
static int reads(u32 at, const char *text)
{
    u32 k;
    for (k = 0; text[k] && rd16(at + 2u * k) == (u8)text[k]; k++) {}
    return !text[k] && !rd16(at + 2u * k);
}
/* The game's own menu sounds, each a script of the package "Game" by its name (gcScript: its actions at +0x58, their list at +0x60) */
static const char *const k_sound[] = {"GAME_OnUIConfirm", "GAME_OnUIBack", "GAME_OnUIFocusChanged"};
static u32 script(int which)
{
    static u32 found[3];
    u32 i, o = found[which];
    if (o && rd32(o) == C_SCRIPT && named(o + 8u, k_sound[which])) return o;
    for (i = 1; i < 0x10000u; i++)
        if ((o = rd32(OBJECTS + 4u * i)) != 0 && rd32(o) == C_SCRIPT && named(o + 8u, k_sound[which])) return found[which] = o;
    return 0;
}
void pm_sound(int which)
{
    u32 o = script(which), at = s_text + 0x8000u, i;
    if (!o) return;
    for (i = 0; i < 0xc0u; i += 4u) wr32(at + i, 0);
    wr32(at, pm_menu.dlg);
    call(F_RUN, o + 0x58u, at, at + 0x20u);
}
/* The focus put on a row without the sound its event makes (its script's list read as empty): the pages make their own, once a press */
void pm_focus(u32 node)
{
    u32 o = script(MOVE), list = o ? rd32(o + 0x60u) : 0, n = list ? rd32(list - 4u) : 0;
    if (rd32(pm_menu.dlg + 0x264u) == node) return;
    if (n) wr32(list - 4u, 0);
    call(F_FOCUS, pm_menu.dlg, node, 0);
    if (n) wr32(list - 4u, n);
}

/* a row's own scripts, one an event, not run: each kept for an event that does not exist (the event's name, two words at +8). Awards,
 * ExitToDesktop and N_ExitGame each have one that hides the row again whenever it is shown, and Continue one that does when there is no save (found
 * with XB_DATABP on its flags: 822b81e8 82220240 82216048 under F_SHOW) */
static void mute(u32 node, int on)
{
    u32 list = rd32(rd32(node + 0xcu) + 0x48u), n = list ? rd32(list - 4u) : 0, i, at;
    for (i = 0; i < n && i < 32u; i++)
        if ((at = rd32(list + 4u * i)) != 0) wr32(at + 0xcu, on ? rd32(at + 0xcu) | 0x40000000u : rd32(at + 0xcu) & ~0x40000000u);
}

/* A box has two buffers of one size (32 characters, inside the box itself), the string and the copy it is drawn from; a longer string made the
 * engine free the copy to make a bigger one, and it is no block of the heap's. So while the pages show, the boxes are lent two longer ones */
static u32 lent(int i, int copy) { return s_text + (u32)(2 * i + copy) * 2u * CHARS + 16u; }
void pm_lend(int on)
{
    int i, c;
    for (i = 0; i < BOXES; i++) {
        for (c = 0; c < 2; c++) {
            wr32(lent(i, c) - 4u, CHARS - 8u), wr16(lent(i, c), 0);
            wr32(pm_menu.row[i].box + (c ? 0x1e4u : 0x180u), on ? lent(i, c) : pm_menu.row[i].was[c]);
        }
        if (!on) wr32(pm_menu.row[i].box + 0x1a4u, pm_menu.row[i].least);
        if (i < pm_menu.pc) mute(pm_menu.row[i].node, on);
        call(F_TEXT, pm_menu.row[i].box, 0, 0);
    }
}
/* The box fits its widest row and stands in the middle, so it would jump as rows scroll by and values change: every row of the open page is
 * given the width of the widest so far (a text box's least width, +0x1a4; positive floats compare as their bits do) */
static void wide(u32 box)
{
    int i;
    call(F_MEASURE, box, 0, 0);
    if (rd32(box + 0x1c0u) > s_wide && rd32(box + 0x1c0u) < 0x44c00000u) s_wide = rd32(box + 0x1c0u);   /* (1536: no sane width) */
    for (i = 0; i < ROWS; i++)
        if (rd32(pm_menu.row[i].box + 0x1a4u) != s_wide) wr32(pm_menu.row[i].box + 0x1a4u, s_wide), call(F_TEXT, pm_menu.row[i].box, 0, 0);
}
void pm_fit(void) { s_wide = 0; }
void pm_say(int i, const char *text)
{
    if (reads(lent(i, 0), text)) return;
    write(lent(i, 0), text, CHARS - 8u);
    call(F_TEXT, pm_menu.row[i].box, 0, 0);
    if (i < TITLE) wide(pm_menu.row[i].box);
}

/* ---- the two menus, seen for the first time ---- */
static void last(u32 node) { call(F_DETACH, node, 0, 0), call(F_ATTACH, pm_menu.list, node, 0); }
static int in_main(u32 all, u32 n[ROWS])
{
    static const char *const k_row[ROWS] = {"Continue", "NewGame", "Credits", "Options", "Awards", "ExitToDesktop"};   /* as they are to stand */
    int i;
    for (i = 0; i < ROWS; i++)
        if (!(n[i] = find(rd32(pm_menu.list + 0x18u), 0, k_row[i], 0))) return 0;
    pm_menu.back = find(all, 0, "prompts_Back", 3), pm_menu.pc = 4, pm_menu.exit = 5, pm_menu.where = "main";
    if (!pm_menu.back) return 0;
    mute(n[4], 1), last(n[4]), last(n[5]);
    return 1;
}
static void nudge(u32 node, float up)   /* moved up from where the scene has it */
{
    if (node) wrf32(node + 0x168u, (f32)(rdf32(node + 0x168u) + up));
}
static u32 add_row(u32 like)   /* one more row at the end, from the template that like is of; the engine gives it its id (its place in the scene's table, +0x60) */
{
    u32 from = object(rd32(rd32(like + 0xcu) + 0xc0u)), n;
    if (!from || !(n = (u32)call6(F_ADD, pm_menu.list, from, 1, 1, 1, 1))) return 0;
    wr32(n + 0x24u, rd32(like + 0x24u)), wr32(n + 0x28u, rd32(like + 0x28u));   /* it stands below another as like does */
    wr32(n + 0xc0u, rd32(n + 0xc0u) | 0x10u);
    return n;
}
static int in_pause(u32 all, u32 n[ROWS])
{
    static const char *const k_aside[3] = {"Pickups", "PacPrizes", "Spacer"};
    static const char *const k_row[4] = {"N_ReturnToGame", "N_QuitGame", "N_Options", "N_ExitGame"};
    u32 had[4];
    int i;
    for (i = 0; i < 4; i++)
        if (!(had[i] = find(rd32(pm_menu.list + 0x18u), 0, k_row[i], 0))) return 0;
    pm_menu.back = find(all, 0, "prompt_Back", 3), pm_menu.pc = 3, pm_menu.exit = 4, pm_menu.asks = 1, pm_menu.where = "pause";
    if (!pm_menu.back || !(n[3] = add_row(had[3]))) return 0;
    last(had[3]);
    if (!(n[5] = add_row(had[3]))) return 0;
    pm_show(n[5], 0);
    n[0] = had[0], n[1] = had[1], n[2] = had[2], n[4] = had[3];
    for (i = 0; i < 3; i++) pm_menu.aside[i] = find(all, 0, k_aside[i], 3);
    nudge(find(all, 0, "Title", 0), 30.0f), nudge(rd32(pm_menu.list + 4u), 34.0f), nudge(find(all, 0, "Prompts", 0), -32.0f);
    return 1;
}
static int prepare(u32 dlg, int pause)
{
    u32 all = rd32(dlg + 0x88u), title, n[ROWS];
    int i;
    memset(&pm_menu, 0, sizeof pm_menu);
    if (!s_text) s_text = xb_alloc_top(0x10000u);
    if (!(pm_menu.list = find(all, 0, "Selections", 3)) || !(title = find(all, 0, "Title", 3)) || !(pause ? in_pause(all, n) : in_main(all, n))) return 0;
    mute(n[pm_menu.exit], 1);
    for (i = 0; i < ROWS; i++) {   /* each stands below the row it names, and up and down go to the rows its template names */
        u32 made_from = rd32(n[i] + 0xcu), above = i ? rd32(n[i - 1] + 8u) : 0;
        pm_menu.row[i].node = n[i];
        wr32(n[i] + 0x30u, above), wr32(made_from + 0x58u, above);
        wr32(made_from + 0x5cu, i < ROWS - 1 ? rd32(n[i + 1] + 8u) : 0);
    }
    pm_menu.row[TITLE].node = title, pm_menu.row[PROMPT].node = rd32(pm_menu.back + 0x20u);   /* the A prompt, after the B one */
    for (i = 0; i < BOXES; i++) {
        u32 box = find(rd32(rd32(pm_menu.row[i].node + 0x170u) + 0x88u), C_TEXT, NULL, 3);
        if (!(pm_menu.row[i].box = box)) return 0;
        pm_menu.row[i].least = rd32(box + 0x1a4u), pm_menu.row[i].was[0] = rd32(box + 0x180u), pm_menu.row[i].was[1] = rd32(box + 0x1e4u);
    }
    if (!pm_menu.row[pm_menu.pc].was[0] || rd32(pm_menu.row[pm_menu.pc].was[0] - 4u) < 12u) return 0;
    write(pm_menu.row[pm_menu.pc].was[0], "PC Settings", rd32(pm_menu.row[pm_menu.pc].was[0] - 4u));
    call(F_TEXT, pm_menu.row[pm_menu.pc].box, 0, 0);
    pm_menu.dlg = dlg;
    port_log("pc menu: PC Settings and Exit Game added to the %s menu %08x, frame %u, thread %lu\n", pm_menu.where, dlg, xb_frame_number(), GetCurrentThreadId());
    return 1;
}
/* A pause menu is made anew for each pause, often where the last one was, so its address alone does not say that the rows are in it */
int pm_menu_there(void)
{
    u32 n = pm_menu.dlg && rd32(pm_menu.dlg) == C_DIALOG && rd32(pm_menu.list + 4u) ? rd32(pm_menu.list + 0x18u) : 0;
    int i;
    for (i = 0; n && i < 16; i++, n = rd32(n + 0x20u))
        if (n == pm_menu.row[pm_menu.pc].node) return rd32(n + 4u) == pm_menu.list && node_is(pm_menu.list, "Selections") && reads(pm_menu.row[pm_menu.pc].was[0], "PC Settings");
    return 0;
}
int pm_menu_front(u32 stack)
{
    static u32 failed;
    u32 dlg = rd32(UI_FRONT);
    int pause;
    s_stack = stack;
    if (!dlg || rd32(dlg) != C_DIALOG || (!(pause = named(dlg + 8u, "DG_Pause")) && !named(dlg + 8u, "DG_MM_MainMenu"))) { failed = 0; return 0; }
    if (dlg == failed) return 0;
    if (dlg == pm_menu.dlg && pm_menu_there()) return 1;
    if (prepare(dlg, pause)) return 1;
    port_log("pc menu: %08x is not the menu it was made for: left as it is\n", dlg);
    memset(&pm_menu, 0, sizeof pm_menu), failed = dlg;
    return 0;
}
