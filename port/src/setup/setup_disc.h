/* setup_disc.c: the user's copy of the game, read for the setup program (setup.c). */
#pragma once
#include <windows.h>

typedef struct {
    wchar_t path[520];       /* relative to the copy's top, '\\' between names */
    unsigned long long size;
    unsigned long long off;  /* a disc: the byte offset in the image; a folder: unused */
    int dir;
} SrcEntry;

typedef struct {
    HANDLE h;                /* a disc image, or INVALID_HANDLE_VALUE for a folder */
    unsigned long long base; /* the game partition's offset in the image */
    wchar_t top[MAX_PATH];   /* a folder: its path */
    SrcEntry *e;
    int n, cap;
    unsigned long long bytes; /* the files' total size */
} Source;

/* Opens an Xbox 360 disc image (.iso: XDVDFS) or the folder of a default.xex, and lists every entry. 0 and why on failure. */
int src_open(Source *s, const wchar_t *path, wchar_t *why, size_t cap);
void src_close(Source *s);
/* Reads n bytes of entry i at offset at; 0 on a read error */
int src_read(Source *s, const SrcEntry *e, unsigned long long at, void *buf, DWORD n);
/* The entry named name at the top (case ignored), or NULL */
const SrcEntry *src_find(const Source *s, const wchar_t *name);

/* The game's code as the port loads it (decomp\image.bin in the project): default.xex decrypted (AES-128-CBC with key, the title's own
 * key, when it is encrypted), expanded ("basic" compression) and its imports resolved, exactly as DecompPipeline's xex.py extract writes
 * it. A malloc'd buffer and its size, or NULL and why. */
unsigned char *xex_image(const unsigned char *x, size_t n, const unsigned char *key, size_t *out_n, wchar_t *why, size_t cap);
