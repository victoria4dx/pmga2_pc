/* The game's own achievements. Its program holds their list (names, descriptions, gamerscore: the console's XDBF resource) and unlocks them itself with
 * XUserWriteAchievements; here the list is read, what is unlocked is kept with the saves (achievements.dat), and both go to RecompLauncher when the port was
 * started from it (Recomp Achievements, port/base/third_party/rl_achievements). That launcher shows its own message then; else the port shows a line.
 *
 * The user, 2026-12-24: "Add Achievements".
 * XB_ACHIEVE=0: none of it. RL_ACH_TEST=1 (the library's own) writes what would be sent to a log, without the launcher.
 * Nearest existing: xb_content.c - the game's saves; the console keeps achievements apart from them, in the player's profile. */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "xb.h"
#include "xb_achieve.h"
#include "xb_game.h"
#include "third_party/rl_achievements/include/rl_achievements.h"

#ifndef XB_ACHIEVE_GAME
#define XB_ACHIEVE_GAME ""       /* its id at RecompLauncher, and the port's version (xb_game.h) */
#define XB_ACHIEVE_VERSION ""
#endif
void host_notice(const char *utf8);

enum { MOST = 64, IDS = 256 };
static struct { u32 id, score; char name[64], about[160]; } s_one[MOST];
static int s_n, s_on;
static struct { char mark[8]; u32 when[IDS]; } s_kept = {"XBACH01", {0}};   /* achievements.dat: when each id was unlocked (Unix time), 0 not */
static SRWLOCK s_lock = SRWLOCK_INIT;   /* the library is for one thread at a time; the game unlocks on its own */

static u32 be16(const u8 *p) { return (u32)p[0] << 8 | p[1]; }
static u32 be32(const u8 *p) { return be16(p) << 16 | be16(p + 2); }

static void text_of(const u8 *t, u32 size, u32 want, char *out, u32 cap)   /* one string of an XSTR table, UTF-8 */
{
    u32 n = size > 14 && !memcmp(t, "XSTR", 4) ? be16(t + 12) : 0, at = 14;
    out[0] = 0;
    for (; n && at + 4 <= size; n--) {
        u32 len = be16(t + at + 2);
        if (at + 4 + len > size) return;
        if (be16(t + at) == want) {
            if (len >= cap) len = cap - 1;
            memcpy(out, t + at + 4, len);
            while (len && (out[len - 1] == ' ' || !out[len - 1])) len--;
            out[len] = 0;
            return;
        }
        at += 4 + len;
    }
}

static void list_read(const u8 *b, u32 size)   /* the XDBF resource in the game's image */
{
    const u8 *ach = NULL, *str = NULL;
    u32 i, k, at, rows, base, ach_n = 0, str_n = 0;
    for (at = 0; at + 24 < size; at += 0x1000)
        if (!memcmp(b + at, "XDBF", 4) && be32(b + at + 4) == 0x10000u) break;
    if (at + 24 >= size) return;
    b += at, size -= at;
    rows = be32(b + 12), base = 24 + be32(b + 8) * 18 + be32(b + 16) * 8;
    if (rows > 4096 || base >= size || 24 + rows * 18 > size) return;
    for (i = 0; i < rows; i++) {
        const u8 *e = b + 24 + 18 * i;
        u32 kind = be16(e), id = be32(e + 6), off = base + be32(e + 10), len = be32(e + 14);
        if (off > size || len > size - off) continue;
        if (kind == 1 && len > 14 && !memcmp(b + off, "XACH", 4)) ach = b + off, ach_n = len;
        if (kind == 3 && id == 1) str = b + off, str_n = len;   /* English, the language the port answers */
    }
    if (!ach || !str) return;
    for (i = 0, k = be16(ach + 12); i < k && s_n < MOST && 14 + 36 * (i + 1) <= ach_n; i++) {
        const u8 *r = ach + 14 + 36 * i;
        if (be16(r) >= IDS) continue;
        s_one[s_n].id = be16(r), s_one[s_n].score = be16(r + 12);
        text_of(str, str_n, be16(r + 2), s_one[s_n].name, sizeof s_one->name);
        text_of(str, str_n, be16(r + 6), s_one[s_n].about, sizeof s_one->about);   /* how to get it; +4 is for one held */
        s_n++;
    }
}

/* beside the saved packages, so with them in a copy of the saves; written whole to another name first */
static int kept_file(int write)
{
    char path[MAX_PATH], next[MAX_PATH + 8];
    FILE *f = NULL;
    int ok;
    xb_save_dir(path, sizeof path - 20);
    strcat_s(path, sizeof path, "\\achievements.dat");
    sprintf_s(next, sizeof next, "%s.new", path);
    if (fopen_s(&f, write ? next : path, write ? "wb" : "rb") || !f) return 0;
    ok = (write ? fwrite(&s_kept, sizeof s_kept, 1, f) : fread(&s_kept, sizeof s_kept, 1, f)) == 1;
    ok = !fclose(f) && ok;
    return write ? ok && MoveFileExA(next, path, MOVEFILE_REPLACE_EXISTING) : ok;
}

void xb_achieve_start(u32 image, u32 size)   /* once, the game's image loaded and not yet run */
{
    const char *e = getenv("XB_ACHIEVE");
    char mark[8];
    int i, held = 0, there;
    if (e && e[0] == '0') return;
    list_read(tc_base + image, size);
    if (!s_n) return;
    s_on = 1;
    memcpy(mark, s_kept.mark, sizeof mark);
    if (!kept_file(0) || memcmp(mark, s_kept.mark, sizeof mark)) memset(&s_kept, 0, sizeof s_kept), memcpy(s_kept.mark, mark, sizeof mark);
    for (i = 0; i < s_n; i++) rl_ach_native_define(s_one[i].id, s_one[i].name, s_one[i].about, s_one[i].score);
    rl_ach_set_info(XB_ACHIEVE_GAME, XB_ACHIEVE_VERSION);
    there = rl_ach_init("x360", NULL, NULL);
    for (i = 0; i < s_n; i++)
        if (s_kept.when[s_one[i].id]) rl_ach_native_earlier(s_one[i].id), held++;
    port_log("achievements: %d in the game, %d unlocked before; RecompLauncher %s\n", s_n, held, there ? "connected" : "not there");
}

void xb_achieve_unlock(u32 id)   /* the game's own call; it says again what it said before */
{
    char line[200];
    int i;
    if (!s_on || id >= IDS) return;
    for (i = 0; i < s_n && s_one[i].id != id; i++) {}
    if (i == s_n) { port_log("achievement %u is not in the game's list\n", id); return; }
    AcquireSRWLockExclusive(&s_lock);
    rl_ach_native(id);
    if (!s_kept.when[id]) {
        s_kept.when[id] = (u32)time(NULL);
        port_log("achievement %u unlocked: %s\n", id, s_one[i].name);
        if (!kept_file(1)) port_log("achievements: the file could not be written\n");
        if (!rl_ach_quiet_toasts()) {
            snprintf(line, sizeof line, "Achievement unlocked: %s", s_one[i].name);
            host_notice(line);
        }
    }
    ReleaseSRWLockExclusive(&s_lock);
}
void xb_achieve_frame(void)
{
    if (!s_on) return;
    AcquireSRWLockExclusive(&s_lock);
    rl_ach_frame();
    ReleaseSRWLockExclusive(&s_lock);
}
void xb_achieve_save_loaded(void)
{
    if (!s_on) return;
    AcquireSRWLockExclusive(&s_lock);
    rl_ach_save_loaded();
    ReleaseSRWLockExclusive(&s_lock);
}
void xb_achieve_casual(const char *why)   /* once: what is unlocked from here on was made easier */
{
    static volatile LONG said;
    if (!s_on || InterlockedExchange(&said, 1)) return;
    AcquireSRWLockExclusive(&s_lock);
    rl_ach_casual(why);
    ReleaseSRWLockExclusive(&s_lock);
    port_log("achievements: casual from here on (%s)\n", why);
}

/* ---- for a page that lists them ---- */
int xb_achieve_count(int *held)
{
    int i, n = 0;
    for (i = 0; i < s_n; i++) n += s_kept.when[s_one[i].id] != 0;
    if (held) *held = n;
    return s_n;
}
int xb_achieve_row(int i, const char **name, const char **about, u32 *score)   /* 1 unlocked, 0 not, -1 no such row */
{
    if (i < 0 || i >= s_n) return -1;
    *name = s_one[i].name, *about = s_one[i].about, *score = s_one[i].score;
    return s_kept.when[s_one[i].id] != 0;
}
u32 xb_achieve_when(int i) { return i >= 0 && i < s_n ? s_kept.when[s_one[i].id] : 0;
}
