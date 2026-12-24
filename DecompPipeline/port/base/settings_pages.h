/* Every setting of the launcher and the menu bar as pages of rows, for a game's own menu to show (settings_pages.cpp). A presenter in the
 * console's or the game's code draws the rows in the game's style and passes the player's presses on; nothing here draws or reads a pad.
 * All calls from one thread, any; the changes are made on the window's (the display's settings change it), after a frame is shown. */
#ifndef PORT_SETTINGS_PAGES_H
#define PORT_SETTINGS_PAGES_H
#ifdef __cplusplus
extern "C" {
#endif
enum { PORT_ROW_VALUE, PORT_ROW_PAGE, PORT_ROW_ACTION };
typedef struct PortSettingsRow {
    char name[48];  /* "Shadow Quality" */
    char value[64]; /* "Very High"; empty for a page or an action */
    int kind;       /* PORT_ROW_* */
    int page;       /* PORT_ROW_PAGE: the page it opens */
} PortSettingsRow;
#define PORT_SETTINGS_ROOT 0 /* the first page: a row for each group */
const char *port_settings_title(int page);
int port_settings_parent(int page);                              /* the page it was opened from; -1 for the first */
int port_settings_count(int page);                               /* the rows the game offers now */
int port_settings_row(int page, int row, PortSettingsRow *out);  /* 1; 0 no such row */
int port_settings_step(int page, int row, int by);               /* -1, 1: the value before or after (its ends hold); 0: chosen (the next value, round;
                                                                  * an action done). 1 when something changed, or will */
int port_settings_busy(void);                                    /* 1 while that thread has a change to make: nothing else here is called then */
void port_settings_pump(void);                                   /* that thread, after each frame shown: the change made */
void port_settings_rest(void);                                   /* the player has stopped changing: what waits for that is applied (the resolution) and the
                                                                  * settings file written. Call it when a value has stood a moment and on leaving */
void port_settings_exit(const char *why);                         /* the run ended (port_exit) on that thread, as closing the window ends it */
void port_settings_log(void);                                    /* every page and value into the log, once a run */
#ifdef __cplusplus
}
#endif
#endif
