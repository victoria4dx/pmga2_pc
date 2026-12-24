/* PAC-MAN and the Ghostly Adventures 2: the launcher's parts and what each gives the others.
 *   launcher_settings.c   the settings file and the table of settings (no window)
 *   launcher_game.c       the game's files, its start and the shader pass (no window)
 *   launcher_ui.cpp       what is shown and focused, and what an action (a key's, a button's, the mouse's) does to it
 *   launcher_setup.cpp    the first start: the player's copy of the game and its key asked for
 *   launcher_browse.cpp   the list of files and the digits a controller chooses from
 *   launcher_draw.cpp     drawing it, light or dark as Windows is set
 *   launcher_pad.c        a controller's presses, as actions
 *   launcher.cpp          the window, and the checks without one */
#ifndef LAUNCHER_H
#define LAUNCHER_H
#define WIN32_LEAN_AND_MEAN
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#ifdef __cplusplus
extern "C" {
#endif

#define TITLE L"PAC-MAN and the Ghostly Adventures 2"

/* ---- launcher_settings.c ---- */
enum { PAGE_DISPLAY, PAGE_GRAPHICS, PAGE_HDR, PAGE_3D, PAGE_SOUND, PAGE_PAD, PAGES };
extern const wchar_t *const k_page_name[PAGES];

enum { KIND_CHECK, KIND_CHOICE, KIND_NUMBER, KIND_DISPLAY, KIND_RESOLUTION };
typedef struct Option {
    int page, kind;
    const char *key;                    /* the line in data\settings.txt */
    const wchar_t *name, *about;        /* about: a short line below it, or NULL */
    const wchar_t *const *label;        /* a choice's, and the words the file has for them */
    const char *const *word;
    int n, def;                         /* how many; the game's own default (an index, 0 or 1, or a number) */
    int lo, hi, step;                   /* a number's */
    const wchar_t *unit;
    const char *needs;                  /* the setting this one is of use with, and its values (bits); NULL: always */
    unsigned needs_values;
} Option;
extern const Option k_option[];
extern const int k_options;

void settings_load(const wchar_t *path);   /* read into the values; the file need not exist */
int settings_save(const wchar_t *path);    /* the lines that were there or were changed, everything else in the file as it was; 0 failed */
int settings_changed(void);                /* a value differs from the file */
int value_of(int option);                  /* an index, 0 or 1, or a number */
void value_set(int option, int v);         /* held in its range */
int value_count(int option);               /* a choice's values now (the resolutions of the display mode chosen) */
void value_text(int option, int v, wchar_t *out, size_t cap);
int option_usable(int option);
int option_named(const char *key);
int settings_selftest(FILE *o);            /* the number of faults */

/* ---- launcher_game.c ---- */
void game_find(const wchar_t *root);       /* the folder this program is in */
const wchar_t *game_missing(void);         /* what a start needs and is not there, or NULL */
int game_needs_setup(void);                /* the program is here, the player's copy not yet made into its files */
int game_start(wchar_t *why, size_t cap);
void game_command(wchar_t *out, size_t cap);
void game_file(const wchar_t *name, wchar_t *out, size_t cap);   /* beside pmga2.exe */
void game_settings_path(wchar_t *out, size_t cap);
typedef void (*CompileSeen)(long done, long total, void *ctx);
int compile_run(CompileSeen seen, void *ctx);   /* the shader pass to its end: its exit code, or -1 if it did not start */
void run_stop(void);                       /* stops the pass, or the setup */
enum { COPY_OK, COPY_NEEDS_KEY, COPY_BAD };
int prepare_check(const wchar_t *copy, wchar_t *why, size_t cap);   /* COPY_* */
typedef void (*PrepareSeen)(float done, const wchar_t *text, void *ctx);
/* pmga2.exe --prepare to its end: 0 made; else why, and *key_wrong. key: 32 digits, handed over its input and nowhere else, or NULL; or key_file */
int prepare_run(const wchar_t *copy, const char *key, const wchar_t *key_file, PrepareSeen seen, void *ctx, int *key_wrong, wchar_t *why, size_t cap);
void prepare_clean(void);                  /* what a stopped setup left */

/* ---- actions ---- */
enum { ACT_NONE, ACT_UP, ACT_DOWN, ACT_LEFT, ACT_RIGHT, ACT_OK, ACT_BACK, ACT_PREV_PAGE, ACT_NEXT_PAGE, ACT_PLAY, ACT_SAVE, ACT_NEXT, ACT_PREV, ACT_COUNT };
extern const char *const k_act_name[ACT_COUNT];

/* ---- launcher_pad.c ---- */
enum { PAD_XBOX, PAD_PLAYSTATION };                  /* whose signs the buttons carry */
int pad_open(int virtual_only);                      /* 0: no SDL3.dll beside the game */
int pad_poll(int listen, int *repeats);              /* one action or ACT_NONE; repeats: how often a held direction has come again. listen 0: nothing is taken */
int pad_signs(void);
const char *pad_name(void);                          /* the last one used, or the first connected; "" none */
void pad_close(void);
int pad_selftest(FILE *o);

/* ---- launcher_ui.cpp ---- */
enum { ZONE_NAV, ZONE_ROWS, ZONE_BAR };
enum { BAR_CLOSE, BAR_SAVE, BAR_PLAY, BARS };
enum { BY_MOUSE, BY_KEYS, BY_PAD };
typedef struct Ui {
    float w, h;                     /* the client area, in 1/96 inch */
    int page, zone, row, bar;       /* row: the option's place on its page */
    float scroll;                   /* how far the page's rows are moved up */
    int list, list_at;              /* the option whose list of values is open or -1, and the value marked in it */
    float list_scroll;
    int drag;                       /* the option whose slider the mouse holds, or -1 */
    int typed, typed_for;           /* a number being typed (-1: none) and for which option */
    int input;                      /* BY_*: what the player uses, for the focus ring and the hints */
    float mx, my;                   /* the mouse, or -1 */
    wchar_t note[200];
    int note_bad;
    int compiling;
    long done, total;
    int setup;                      /* the first start's page is shown (g_setup) */
    int test;                       /* a check: nothing is started */
} Ui;
extern Ui g_ui;
enum { DO_NOTHING, DO_CLOSE, DO_PLAY, DO_STOP, DO_PICK_ISO, DO_PICK_FOLDER, DO_PICK_KEY, DO_PASTE, DO_SETUP };     /* what the window has to do after an action */
typedef struct Box { float x, y, w, h; } Box;
void ui_init(float w, float h);
void ui_note(const wchar_t *text, int bad);
int ui_action(int act, int repeats);
int ui_char(wchar_t c);                              /* a digit typed at a number; 1 taken */
int ui_mouse(int down, int moved, float x, float y); /* down: 1 pressed, 0 held or moving, -1 let go */
void ui_wheel(float by);
int ui_rows(int page, int *out, int cap);            /* the page's options */
void ui_nav_box(int page, Box *b);
void ui_row_box(int place, Box *b);
void ui_value_box(int place, Box *b);                /* the row's control */
void ui_view_box(Box *b);                            /* where the rows show */
void ui_bar_box(int bar, Box *b);
void ui_list_box(Box *b);
void ui_list_item(int i, Box *b);
int box_has(const Box *b, float x, float y);
float ui_scroll_max(void);

/* ---- launcher_setup.cpp ---- */
enum { SET_ISO, SET_FOLDER, SET_KEY, SET_PASTE, SET_KEYFILE, SET_CLOSE, SET_GO, SET_PARTS };
typedef struct Setup {
    wchar_t copy[MAX_PATH], key_file[MAX_PATH];
    char key[33];                   /* digits typed or pasted; wiped once used */
    int copy_ok, needs_key, at;     /* at: the focused part */
    int keypad, digit;              /* the digits are shown over the page; the focused one */
    int running;
    float done;
    wchar_t text[160], bad[300];    /* what it does now; what was wrong */
} Setup;
extern Setup g_setup;
void setup_begin(void);
void setup_copy(const wchar_t *path);
void setup_key_file(const wchar_t *path);
void setup_key_drop(void);
int setup_paste(const wchar_t *text);
int setup_char(wchar_t c);
void setup_say(const wchar_t *why);
int setup_usable(int part);
void setup_box(int part, Box *b);
void setup_digit_box(int i, Box *b);                 /* 0..15, KEYPAD_* */
void setup_item_box(int i, Box *b);                  /* a line of the file list */
void setup_wheel(float by);
int setup_action(int act, int repeats);
int setup_mouse(int down, float x, float y);
int setup_selftest(FILE *o);

/* ---- launcher_browse.cpp ---- */
enum { BROWSE_GAME, BROWSE_KEY };
enum { ITEM_PLACE, ITEM_UP, ITEM_FOLDER, ITEM_FILE };
enum { KEYPAD_DELETE = 16, KEYPAD_DONE };
typedef struct Browse {
    int open, what, at, n, bad;     /* bad: the folder cannot be read */
    float scroll;
    wchar_t dir[MAX_PATH];          /* "": the drives and the player's folders */
} Browse;
extern Browse g_browse;
void browse_open(int what, const wchar_t *near_file);
int browse_item(int i, wchar_t *name, size_t cap);   /* ITEM_* */
int browse_action(int act, wchar_t *picked);
int keypad_action(int at, int act);
int browse_selftest(FILE *o);

/* ---- launcher_draw.cpp ---- */
enum { THEME_LIGHT, THEME_DARK, THEME_CONTRAST };
int theme_of_windows(void);
void theme_set(int theme);
COLORREF theme_caption(int text);                    /* the title bar's colour, or its text's */
int draw_open(void);
int draw_window(HWND h);                             /* paints the client area */
void draw_window_lost(void);
int draw_picture(const wchar_t *png, float w, float h, float scale);
void draw_close(void);

int ui_selftest(FILE *o);
#ifdef __cplusplus
}
#endif
#endif
