/* PAC-MAN and the Ghostly Adventures 2: "PC Settings" and "Exit Game" in the game's own menus, below Options: the main menu's and, in a level, the
 * pause menu's. The user, 2026-12-23: "Add a new 'PC Settings' menu in the game's main menu itself, below the original 'Options'. Have that new menu
 * item contain adjustments to all of the settings available on the launcher and top bar settings menu. Below that ... an 'Exit Game' menu option,
 * which exits the game to Windows. Have these menus utilize the same style as the game's original menus."; 2026-12-24: "Allow the 'PC Settings' and
 * 'Exit Game' menu items added to the in-game main menu to be accessed while in a level as well."
 *
 * The rows themselves, and all that is read of or changed in the game's menus, are in xb_menu_scene_pm.c. While PC Settings is open the menu's own six
 * rows show the pages of port/base/settings_pages.cpp, a longer page scrolling through them; the title and the B prompt follow.
 *
 * The last row of the first page is Achievements: the game's own (xb_achieve.c), each with a page that says how to get it. The console listed them on a
 * screen of its own, outside the game.
 *
 * In a level Exit Game asks first, as the game's own Quit to Chapter Map does, on a page of the same kind: leaving loses what was done in the level.
 *
 * This runs on the game's thread. A setting is changed on the window's, which port_settings_step asks (port/base/settings_ask.cpp).
 *
 * While a page is open the game reads the pad as let go (console_x360.c xb_pads_watch), until every button is up after it closes, so a press
 * goes to one of the two. XB_PC_MENU=0: both menus as the console has them.
 * Nearest existing: xb_native_pm.c - this game's other changes, each a function's rewrite; this one only calls the game's functions. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "xb_menu_pm.h"
#include "base.h"
#include "settings_pages.h"
#include "xb_achieve.h"
#include <time.h>

enum { STEP_WORD = 0x824d330cu };   /* this frame's step, 1/600 s */
enum { B_UP = 1, B_DOWN = 2, B_LEFT = 4, B_RIGHT = 8, B_A = 0x1000, B_B = 0x2000 };
enum { ASK = 100, LIST = 101, ONE = 102 };   /* the page that asks, the achievements, one of them; the others are the settings' */
static int s_one;                                        /* the achievement page ONE is about */
static int s_front;                                      /* a menu with the two rows is in front */
static int s_open, s_page, s_at, s_top, s_release, s_exit, s_ask;   /* a page is open; which; the cursor; the first row shown; let go first; 1/600 s to the exit; the page to open asks about it */
static int s_changing = -1;                                   /* a change was asked for: the sound for it, when it is made */
static int s_from[8];                                    /* the cursor on each page above */
static u32 s_held, s_new;                                /* the pad now, and what was pressed since the last tick */
static u32 s_same, s_rest;                               /* 1/600 s: a direction held; since the last change */
static int s_repeats;
static u32 s_shown_before;                               /* what the menu showed before a page opened: its rows, its B prompt, what stood aside */

/* The achievements' own pages: LIST a row each, ONE its description in lines of a row's width, what it is worth and when it was unlocked */
static int award_row(int row) { return s_page == PORT_SETTINGS_ROOT && xb_achieve_count(NULL) && row == port_settings_count(PORT_SETTINGS_ROOT); }
static int award_line(int row, char line[CHARS])
{
    enum { WIDE = 40 };
    const char *name, *about, *p;
    u32 score;
    int held = xb_achieve_row(s_page == LIST ? row : s_one, &name, &about, &score), n = 0;
    if (held < 0 || row < 0) return -1;
    if (s_page == LIST) {
        if (held) snprintf(line, CHARS, "%s: Unlocked", name);
        else snprintf(line, CHARS, "%s: %u G", name, score);
        return PORT_ROW_PAGE;
    }
    for (p = about; *p; n++) {   /* a line breaks at its last space */
        int len = (int)strlen(p), cut = len;
        if (len > WIDE) for (cut = WIDE; cut > 1 && p[cut] != ' '; cut--) {}
        if (n == row) return snprintf(line, CHARS, "%.*s", cut, p), PORT_ROW_ACTION;
        for (p += cut; *p == ' '; p++) {}
    }
    if (row == n) return snprintf(line, CHARS, "Worth %u G", score), PORT_ROW_ACTION;
    if (row != n + 1) return -1;
    if (held) {
        time_t t = (time_t)xb_achieve_when(s_one);
        struct tm d;
        if (localtime_s(&d, &t)) return -1;
        snprintf(line, CHARS, "Unlocked on %04d-%02d-%02d", d.tm_year + 1900, d.tm_mon + 1, d.tm_mday);
    } else snprintf(line, CHARS, "Not unlocked yet");
    return PORT_ROW_ACTION;
}
static int row_line(int row, char line[CHARS])   /* the kind of row, or -1 */
{
    static const char *const k_ask[] = {"No", "Yes, exit to Windows"};
    PortSettingsRow r;
    if (s_page == ASK) return row < 0 || row > 1 ? -1 : (snprintf(line, CHARS, "%s", k_ask[row]), PORT_ROW_ACTION);
    if (s_page == LIST || s_page == ONE) return award_line(row, line);
    if (award_row(row)) {
        int held, all = xb_achieve_count(&held);
        return snprintf(line, CHARS, "Achievements: %d of %d", held, all), PORT_ROW_PAGE;
    }
    if (!port_settings_row(s_page, row, &r)) return -1;
    snprintf(line, CHARS, r.value[0] ? "%s: %s" : "%s", r.name, r.value);
    return r.kind;
}
static int count(void)
{
    char line[CHARS];
    int n = 0;
    if (s_page == ASK) return 2;
    if (s_page == LIST) return xb_achieve_count(NULL);
    if (s_page == ONE) { while (award_line(n, line) >= 0) n++; return n; }
    return port_settings_count(s_page) + (s_page == PORT_SETTINGS_ROOT && xb_achieve_count(NULL));
}
static const char *title(void)
{
    const char *name = "", *about;
    u32 score;
    if (s_page == ONE) xb_achieve_row(s_one, &name, &about, &score);
    return s_page == ASK ? "Exit? Level progress will be lost." : s_page == LIST ? "Achievements" : s_page == ONE ? name : port_settings_title(s_page);
}
static int parent(void) { return s_page == ASK ? -1 : s_page == LIST ? PORT_SETTINGS_ROOT : s_page == ONE ? LIST : port_settings_parent(s_page); }
static void page_show(void)   /* the open page's rows, the cursor's in view */
{
    char line[CHARS];
    int n = count(), i, kind;
    if (s_at >= n) s_at = n ? n - 1 : 0;
    if (s_at < s_top) s_top = s_at;
    if (s_at >= s_top + ROWS) s_top = s_at - ROWS + 1;
    if (s_top > n - ROWS) s_top = n > ROWS ? n - ROWS : 0;
    for (i = 0; i < ROWS; i++) {
        kind = row_line(s_top + i, line);
        if (kind >= 0) pm_say(i, line);
        pm_show(pm_menu.row[i].node, kind >= 0);
        if (s_top + i == s_at) pm_say(PROMPT, s_page == ONE ? "Back" : kind == PORT_ROW_VALUE ? "Change" : "Select");
    }
    if (n > ROWS) snprintf(line, sizeof line, "%s  %d/%d", title(), s_at + 1, n);
    else snprintf(line, sizeof line, "%s", title());
    pm_say(TITLE, line);
    pm_focus(pm_menu.row[s_at - s_top].node);
}
static void page_to(int page, int at)
{
    char line[CHARS];
    int i;
    s_page = page, s_at = at, s_top = 0;
    pm_fit();
    for (i = 0; row_line(i, line) >= 0; i++) pm_say(0, line);   /* every row measured once */
    page_show();
    port_settings_rest();
}
static void open_menu(int page)
{
    int i;
    s_open = 1, s_changing = -1;
    s_shown_before = (u32)pm_shown(pm_menu.back) << ROWS;   /* the B prompt is there when the menu was opened from the game's hub */
    for (i = 0; i < ROWS; i++) s_shown_before |= (u32)pm_shown(pm_menu.row[i].node) << i;
    for (i = 0; i < 3; i++)
        if (pm_menu.aside[i]) s_shown_before |= (u32)pm_shown(pm_menu.aside[i]) << (ROWS + 1 + i), pm_show(pm_menu.aside[i], 0);
    port_settings_log();
    pm_show(pm_menu.back, 1);
    pm_lend(1);
    pm_sound(CONFIRM);
    page_to(page, 0);
}
static void close_menu(void)
{
    int i;
    pm_lend(0);
    for (i = 0; i < ROWS; i++) pm_show(pm_menu.row[i].node, (int)(s_shown_before >> i & 1u));
    pm_show(pm_menu.back, (int)(s_shown_before >> ROWS & 1u));
    for (i = 0; i < 3; i++)
        if (pm_menu.aside[i]) pm_show(pm_menu.aside[i], (int)(s_shown_before >> (ROWS + 1 + i) & 1u));
    pm_focus(pm_menu.row[s_page == ASK ? pm_menu.exit : pm_menu.pc].node);
    s_open = 0, s_release = 1;
    port_settings_rest();
}

/* console_x360.c, at each sample of the pads (every player's, together): 1 keeps it from the game */
static int watch(const XbPadState *p)
{
    u32 now = p->buttons & (B_UP | B_DOWN | B_LEFT | B_RIGHT | B_A | B_B), focus;
    if (p->ly > 16000) now |= B_UP;
    if (p->ly < -16000) now |= B_DOWN;
    if (p->lx < -16000) now |= B_LEFT;
    if (p->lx > 16000) now |= B_RIGHT;
    s_new |= now & ~s_held;
    if (s_open || s_exit) { s_held = now; return 1; }
    if (s_release) { s_held = now; if (!p->buttons && !now) s_release = 0; return 1; }
    focus = s_front ? rd32(pm_menu.dlg + 0x264u) : 0;
    if (!(now & ~s_held & B_A) || !focus || (focus != pm_menu.row[pm_menu.pc].node && focus != pm_menu.row[pm_menu.exit].node)) {
        s_held = now, s_new = 0;
        return 0;
    }
    s_held = now, s_new = 0;
    if (focus == pm_menu.row[pm_menu.exit].node) s_ask = pm_menu.asks, s_exit = !s_ask, s_open = s_ask ? -1 : 0;
    else s_ask = 0, s_open = -1;   /* opened at the next tick */
    return 1;
}

static void moves(void)   /* the open page takes what was pressed */
{
    static unsigned ticks;
    static char before[CHARS];
    char line[CHARS];
    u32 dirs = s_held & (B_UP | B_DOWN | B_LEFT | B_RIGHT), press = s_new, step = rd32(STEP_WORD);
    PortSettingsRow r;
    int n, by, was;
    if (port_settings_busy()) return;   /* the last change is being made: what is pressed meanwhile waits */
    if (s_changing >= 0 || !(++ticks & 7u)) page_show();   /* it is made; or the title bar's menu changed something */
    if (s_changing >= 0 && row_line(s_at, line) >= 0 && strcmp(line, before)) pm_sound(s_changing);
    s_changing = -1, n = count();
    s_new = 0;
    if (!dirs || (press & (B_UP | B_DOWN | B_LEFT | B_RIGHT))) s_same = 0, s_repeats = 0;
    else {   /* held: again after 0.4 s, then 8 a second, after 1.5 s 30 a second */
        s_same += step;
        if (s_same >= 240u + (u32)(s_repeats < 9 ? s_repeats * 75 : 675 + (s_repeats - 9) * 20)) press |= dirs, s_repeats++;
    }
    if ((s_rest += step) > 420u && !dirs) port_settings_rest();   /* 0.7 s without a change */
    if (press & B_B) {
        int up = parent();
        pm_sound(BACK);
        if (up < 0) close_menu();
        else page_to(up, s_from[up & 7]);
        return;
    }
    by = press & B_DOWN ? 1 : press & B_UP ? -1 : 0;
    if (by && n) {
        if (s_at + by < 0 || s_at + by >= n) return;   /* the ends hold, as in the game's own */
        s_at += by;
        pm_sound(MOVE);
        page_show();
        port_settings_rest();
        return;
    }
    if (s_page == ASK) {
        if (!(press & B_A)) return;
        if (s_at) s_exit = 1;
        else pm_sound(BACK), close_menu();
        return;
    }
    if (s_page == ONE) {
        if (press & B_A) pm_sound(BACK), page_to(LIST, s_one);
        return;
    }
    if (s_page == LIST || award_row(s_at)) {
        if (!(press & B_A)) return;
        s_from[s_page & 7] = s_at;
        if (s_page == LIST) s_one = s_at;
        pm_sound(CONFIRM);
        page_to(s_page == LIST ? ONE : LIST, 0);
        return;
    }
    if (!port_settings_row(s_page, s_at, &r)) return;
    if ((press & B_A) && r.kind == PORT_ROW_PAGE) {
        s_from[s_page & 7] = s_at;
        pm_sound(CONFIRM);
        page_to(r.page, 0);
        return;
    }
    was = press & B_A ? 0 : press & B_RIGHT ? 1 : press & B_LEFT ? -1 : 2;
    if (was == 2 || r.kind == PORT_ROW_PAGE) return;
    s_rest = 0;
    row_line(s_at, before);
    if (port_settings_step(s_page, s_at, was)) s_changing = was ? MOVE : CONFIRM;   /* shown at the next tick, or when it is made */
}

void pm_menu_tick(u32 r1);
void pm_menu_tick(u32 r1)   /* the top of each pass of the game's main loop (native.json 82181a08), whose stack ends at r1 */
{
    static const char k_exit[] = "Exit Game was chosen in the game's menu";
    static int on = -1;
    if (on < 0) {
        const char *e = getenv("XB_PC_MENU");
        on = !(e && e[0] == '0');
        port_log("pc menu (XB_PC_MENU): %s\n", on ? "PC Settings and Exit Game in the main menu and the pause menu" : "off, the menus as the console has them");
        if (on) xb_pads_watch = watch;
    }
    if (!on) return;
    s_front = pm_menu_front(r1);
    if (s_exit == 1) pm_sound(CONFIRM), port_settings_rest();
    if (s_exit && (s_exit += (int)rd32(STEP_WORD)) > 240) {   /* the setting written and a save finished first; 5 s at most */
        if (s_exit > 3000) port_exit(k_exit, 0);
        else if (!port_settings_busy() && !xb_content_busy()) port_settings_exit(k_exit);
    }
    if (!s_front) {
        if (s_open > 0 && pm_menu_there()) close_menu();   /* something of the game's came in front of an open page */
        s_open = 0;
        return;
    }
    if (!s_open) pm_show(pm_menu.row[pm_menu.pc].node, 1), pm_show(pm_menu.row[pm_menu.exit].node, 1);
    else if (s_open < 0) open_menu(s_ask ? ASK : PORT_SETTINGS_ROOT), s_new = 0;
    else if (!s_exit) moves();
}
