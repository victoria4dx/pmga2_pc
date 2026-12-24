/* The game's own achievements (xb_achieve.c) */
#ifndef XB_ACHIEVE_H
#define XB_ACHIEVE_H
#include "xb.h"
void xb_achieve_start(u32 image, u32 size);
void xb_achieve_unlock(u32 id);
void xb_achieve_frame(void);
void xb_achieve_save_loaded(void);           /* the game read a save */
void xb_achieve_casual(const char *why);     /* "cheats": what follows does not count as earned in the plain game */
int xb_achieve_count(int *held);
int xb_achieve_row(int i, const char **name, const char **about, u32 *score);   /* 1 unlocked, 0 not, -1 no such row */
u32 xb_achieve_when(int i);                  /* Unix time, 0 not unlocked */
#endif
