/* setup_install.c: the install itself, shared by the window (setup.c) and its no-window mode. */
#pragma once
#include <windows.h>

typedef struct {
    const wchar_t *src;      /* the user's game: a disc image (.iso) or an extracted copy's default.xex */
    const wchar_t *dir;      /* the install folder (made if missing; must be empty) */
    const wchar_t *ffmpeg;   /* optional: a folder with the user's avcodec-62.dll, avutil-60.dll and swresample-6.dll, or NULL/"" */
    /* progress: done of 1000, and a line to show; called from the installing thread */
    void (*seen)(void *ctx, int permille, const wchar_t *line);
    void *ctx;
    volatile LONG *cancel;   /* set to stop; what was written is removed */
} InstallJob;

/* 0 when installed, else 1 and why (what was written removed again) */
int setup_has_key(void);
int install_run(const InstallJob *j, wchar_t *why, size_t cap);
/* An install folder is fine when it is missing or empty */
int folder_empty(const wchar_t *dir);
/* Where avcodec-62.dll and its two DLLs are on PATH, or 0 */
int ffmpeg_on_path(wchar_t *out, size_t cap);
/* Bytes the install needs on the folder's drive (the game's files, the port, the image), from the packed files; 0 if unknown */
unsigned long long install_need(void);
