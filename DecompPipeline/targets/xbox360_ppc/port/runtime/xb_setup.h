/* The player's own copy of the game made ready for play (xb_setup.c), the copy read (xb_setup_src.c) and a start that needs no command line (xb_start.c). */
#ifndef XB_SETUP_H
#define XB_SETUP_H
#include <windows.h>
#include <stddef.h>

#define XS_PATH 1200   /* a path's room, with \\?\ before it */

typedef struct {
    wchar_t path[520];       /* relative to the copy's top, '\\' between names */
    unsigned long long size;
    unsigned long long off;  /* a disc: the byte offset in the image; a folder: unused */
    int dir;
} XsEntry;

typedef struct {
    HANDLE h;                /* a disc image, or INVALID_HANDLE_VALUE for a folder */
    unsigned long long base; /* the game partition's offset in the image */
    wchar_t top[XS_PATH];    /* a folder: its path */
    XsEntry *e;
    int n, cap;
    unsigned long long bytes; /* the files' total size */
    HANDLE file;             /* a folder: the file being read, open between its parts */
    const XsEntry *file_of;
} XsSource;

/* Opens an Xbox 360 disc image (XDVDFS), a folder with default.xex at its top, or that default.xex, and lists every entry. 0 and why on failure */
int xs_open(XsSource *s, const wchar_t *path, wchar_t *why, size_t cap);
void xs_close(XsSource *s);
int xs_read(XsSource *s, const XsEntry *e, unsigned long long at, void *buf, DWORD n);   /* n bytes of an entry; 0 on a read error */
const XsEntry *xs_find(const XsSource *s, const wchar_t *name);                          /* a file at the top (case ignored), or NULL */

enum { XS_OK, XS_BAD, XS_NEEDS_KEY, XS_WRONG_KEY };
typedef unsigned char XsKey[16];
/* The game's code as the kit loads it (--image): default.xex decrypted when it is encrypted, expanded and its imports resolved, exactly as xex.py
 * extract writes it. keys: the console keys to try (the development kits' own is always tried). A malloc'd buffer and its size; or NULL, *what one of
 * XS_* and why in words for the player */
unsigned char *xs_image(const unsigned char *x, size_t n, const XsKey *keys, int n_keys, size_t *out_n, int *what, wchar_t *why, size_t cap);
unsigned xs_title_id(const unsigned char *x, size_t n);   /* of default.xex; 0 none */
/* The keys a text or a 16-byte file holds: 32 hexadecimal digits each, however it writes them. How many, at most cap */
int xs_keys(const unsigned char *text, size_t n, XsKey *out, int cap);

int xs_path(wchar_t *out, const wchar_t *path);   /* made whole, with \\?\ before it, into XS_PATH; 0 when it cannot be */
int xs_ready(const wchar_t *data);                /* data\game was set up from a whole copy */
int xs_prepare(int argc, wchar_t **argv, const wchar_t *data);   /* --prepare: the exit code */
void xs_say(const wchar_t *fmt, ...);             /* a line on the standard output, in UTF-8 */
extern void (*xs_hear)(const wchar_t *line);       /* and, when set, to the setup screen in this same program (xb_setup_screen.cpp, Linux) */
int xs_setup_screen(const wchar_t *data);         /* the player's copy asked for in a window, and made ready: 1 done, 0 the player left */

struct PortStart;
int xb_start(int argc, char **argv, struct PortStart *s);   /* port_console.start */
#endif
