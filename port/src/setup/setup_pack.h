/* setup_pack.c: the port's own files, packed onto the end of the setup program (setup.c). */
#pragma once
#include <stdio.h>
#include <windows.h>

typedef struct {
    wchar_t name[128];           /* where it goes, relative to the install folder */
    unsigned long long off, csize, usize;
    unsigned char sha256[32];    /* of the unpacked file */
} PackEntry;

typedef struct {
    PackEntry *e;
    unsigned n;
    unsigned char image_sha1[20]; /* the game's code (image.bin) this build of pmga2.exe was made from */
    unsigned char title_key[16];  /* this game's own default.xex key (not the console's): the disc's copy is encrypted */
    int has_key;
    unsigned long long usize;     /* every file unpacked */
    HANDLE h;
} Pack;

/* setup.exe --pack OUT.exe IMAGE_SHA1 NAME=FILE...: a copy of this exe with the files packed (LZMS) after it, and the title key from the
 * environment variable PMGA2_TITLE_KEY (32 hex digits; build_setup.py sets it, so it is in no command line or log); 0 when written */
int pack_write(const wchar_t *out, const wchar_t *sha1_hex, int n, wchar_t **pairs, FILE *log);
/* The files packed onto this exe; 0 and why if there are none (the bare stub) or they are damaged */
int pack_open(Pack *p, wchar_t *why, size_t cap);
/* Entry i unpacked into a malloc'd buffer, its SHA-256 checked; NULL and why */
unsigned char *pack_read(Pack *p, unsigned i, wchar_t *why, size_t cap);
void pack_close(Pack *p);
int sha_of(LPCWSTR alg, const void *data, size_t n, unsigned char *out, ULONG outn);
