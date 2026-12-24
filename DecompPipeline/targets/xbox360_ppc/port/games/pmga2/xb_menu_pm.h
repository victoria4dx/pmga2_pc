/* The two parts of PC Settings and Exit Game in the game's own menus: the scene's nodes (xb_menu_scene_pm.c) and the pages and presses (xb_menu_pm.c).
 * Nearest existing: port/base/settings_pages.h - the settings themselves, for any game. */
#ifndef XB_MENU_PM_H
#define XB_MENU_PM_H
#include "xb.h"
enum { ROWS = 6, TITLE = ROWS, PROMPT, BOXES, CHARS = 128 };   /* a menu's rows, then its title and its A prompt */
enum { CONFIRM, BACK, MOVE };                                  /* the game's menu sounds */
typedef struct PmMenu {   /* the menu in front that has the two rows */
    u32 dlg, list, back;                                          /* its dialog, its rows' box, its B prompt */
    struct { u32 node, box, was[2], least; } row[BOXES];          /* in the order shown: the row, its text box, the box's own two buffers and least width */
    int pc, exit;                                                 /* the places of PC Settings and Exit Game */
    u32 aside[3];                                                 /* what makes room for an open page (the pause menu's counts), or 0 */
    int asks;                                                     /* leaving from here loses something: Exit Game asks first */
    const char *where;
} PmMenu;
extern PmMenu pm_menu;
int pm_menu_front(u32 stack);             /* each pass, the guest stack's end: 1 when a menu with the two rows is in front (they are added as it is first seen) */
int pm_menu_there(void);                  /* pm_menu's nodes are still the ones found */
int pm_shown(u32 node);
void pm_show(u32 node, int on);
void pm_focus(u32 node);
void pm_sound(int which);
void pm_lend(int on);                     /* the boxes lent longer strings, for a page's lines */
void pm_say(int i, const char *text);     /* row i, TITLE or PROMPT of an open page */
void pm_fit(void);                        /* a new page: the box as wide as its widest row again */
#endif
