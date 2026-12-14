/* PAC-MAN and the Ghostly Adventures 2: the launcher. A small window beside Start Game.bat where the graphics settings are chosen before
 * play: the display (a window or full screen) and its resolution, which is also the resolution the game is drawn at, the game's frame
 * rate (30, the original, 60, 120 or unlimited), depth of field and vertical sync. Play saves them and starts the game the way
 * Start Game.bat does; Save only saves them.
 *
 * The settings are the port's own, data\settings.txt (key=value lines, the file the game's Display menu writes, read at each start):
 *   window=WxH | fit | full              DecompPipeline port/base host_window.cpp (--window)
 *   fullscreen-mode=WxH@Hz | desktop     host_resolution.cpp (--fullscreen-mode)
 *   frame-rate=30 | 60 | 120 | unlimited the Xbox 360 kit's option (console_x360.c, xb_main.c frame_pace): the game steps the time each
 *                                        frame took, so it keeps its speed at every rate
 *   depth-of-field=on | off              the kit's option (xb_gpu_draw.h make_host: the pass draws the sharp picture when off)
 *   vsync=on | off                       present_device.c (--vsync)
 *   field-of-view=80 .. 150              the kit's option (console_x360.c): the 3D view's width as a share of the game's (100 the original)
 *   aspect=fit | 4:3 | 16:9 | 21:9 | 32:9   the base's (present_aspect.c): the picture's shape, fit the resolution's own by default
 *   fxaa=on | off                        the kit's option (xb_game.h XB_FXAA_PS): the game's anti-aliasing pass, or the picture it read
 *   bloom=on | off                       the kit's option (xb_game.h XB_BLOOM_PS): the game's glow drawn over the scene, or not
 *   bloom-strength=25 | 50 | 75 | 100    the kit's option (xb_game.h XB_BLOOM_PART): the glow at that share of its strength while bloom is on
 *   msaa=off | 2x | 4x | 8x              the kit's option (xb_gpu_msaa.h): the frame's surfaces drawn with that many samples a pixel
 *   dlss=off | dlaa | quality | balanced | performance | ultra   the kit's option (xb_gpu_dlss.h): NVIDIA DLSS on the game's 3D pass
 *   shadow-quality=original | high | very-high   the kit's option (xb_game.h XB_SHADOW_PS): the shadow maps' texels 1, 2 or 4 times each way
 *   shadow-softness=original | softer | soft | very-soft   the kit's option: the shadow filters' taps spread 1, 1.5, 2 or 3 times
 *   hud-layout=centred | edges   the kit's option (xb_gpu_bind.h hud_fit): the HUD on the 16:9 canvas, or its side pieces at the frame's edges
 *   hud=on | off                 the kit's option: the game's HUD scene drawn or left out (menus and the pause overlay stay)
 *   hdr=on | off                 the base's option (base/present_hdr.c): an scRGB swap chain when Windows' HDR is on for the display
 *   hdr-peak-nits=N, hdr-paper-white=N   its peak (100 to 10000) and paper white (80 to 500) in nits: the sliders and boxes here
 *   stereo=off | sbs | ou | leia  the base's option (base/present_stereo.c): 3D output side by side, over and under, or woven for a Leia SR display
 *   stereo-depth=N, stereo-convergence=N   its depth (the eyes' separation) and convergence (the screen's distance), 0 to 100: sliders and boxes
 *   precompile-shaders=on | off          the kit's option: every shader made before play. On, Play first runs pmga2 --compile-shaders
 *                                        (no window) and shows its count on a progress bar, then starts the game
 * Only those lines change; every other line and comment stays as it was.
 *
 * Built by build_launcher.py (MSVC, no other library) into pmgaLauncher.exe at the project's top. Without a window, for checks:
 *   pmgaLauncher.exe --selftest OUT.txt      reads, changes and writes a copy of the settings in a temporary folder and writes what it did
 *   pmgaLauncher.exe --snapshot OUT.bmp      draws the window into a picture without showing it (WM_PRINT on a window never shown)
 *   pmgaLauncher.exe --precompile-check OUT.txt   runs the pre-compile pass as Play does and writes each count it read
 *
 * Nearest existing: Start Game.bat (starts the game, no settings) and the game's own Display menu (the same settings, but only once the
 * game is running). The user, 2026-12-06: "Create a launcher for the game where graphics settings can be configured prior to play". */
#define WIN32_LEAN_AND_MEAN
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#include <windows.h>
#include <shellapi.h>
#include <commctrl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(linker, "/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

#define TITLE L"PAC-MAN and the Ghostly Adventures 2"
#define ENTRY L"822f7078"

/* ---- the settings file ---- */
#define MAX_LINES 512
typedef struct {
    char *line[MAX_LINES];
    int n;
} Settings;

static void trim(char *s)
{
    char *b = s, *e;
    while (*b == ' ' || *b == '\t') b++;
    memmove(s, b, strlen(b) + 1);
    e = s + strlen(s);
    while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n')) *--e = 0;
}

static void settings_read(Settings *st, const wchar_t *path)
{
    FILE *f = NULL;
    char buf[1024];
    st->n = 0;
    if (_wfopen_s(&f, path, L"rb") || !f) return;
    while (st->n < MAX_LINES && fgets(buf, sizeof buf, f)) {
        size_t k = strlen(buf);
        while (k && (buf[k - 1] == '\n' || buf[k - 1] == '\r')) buf[--k] = 0;
        st->line[st->n++] = _strdup(buf);
    }
    fclose(f);
}

/* The value of key (the last line that sets it, as the game reads them), or NULL */
static const char *settings_get(const Settings *st, const char *key, char *out, size_t cap)
{
    const char *found = NULL;
    for (int i = 0; i < st->n; i++) {
        char text[1024], *eq, *hash;
        strncpy_s(text, sizeof text, st->line[i], _TRUNCATE);
        if ((hash = strchr(text, '#')) != NULL) *hash = 0;
        if (!(eq = strchr(text, '='))) continue;
        *eq = 0;
        trim(text);
        if (strcmp(text, key)) continue;
        trim(eq + 1);
        strncpy_s(out, cap, eq + 1, _TRUNCATE);
        found = out;
    }
    return found;
}

/* The key's first line is replaced where it stands and later ones dropped, or a line is added (the game's own rule, host_settings.cpp) */
static void settings_set(Settings *st, const char *key, const char *value)
{
    char line[256];
    int at = -1;
    sprintf_s(line, sizeof line, "%s=%s", key, value);
    for (int i = 0; i < st->n; i++) {
        char text[1024], *eq, *hash;
        strncpy_s(text, sizeof text, st->line[i], _TRUNCATE);
        if ((hash = strchr(text, '#')) != NULL) *hash = 0;
        if (!(eq = strchr(text, '='))) continue;
        *eq = 0;
        trim(text);
        if (strcmp(text, key)) continue;
        if (at < 0) {
            at = i;
            free(st->line[i]);
            st->line[i] = _strdup(line);
        } else {
            free(st->line[i]);
            memmove(&st->line[i], &st->line[i + 1], sizeof st->line[0] * (size_t)(st->n - i - 1));
            st->n--, i--;
        }
    }
    if (at < 0 && st->n < MAX_LINES) st->line[st->n++] = _strdup(line);
}

/* Written to FILE.new and moved over FILE, so a failed write never leaves half a file */
static int settings_write(const Settings *st, const wchar_t *path)
{
    wchar_t tmp[MAX_PATH + 8];
    FILE *f = NULL;
    swprintf_s(tmp, MAX_PATH + 8, L"%s.new", path);
    if (_wfopen_s(&f, tmp, L"wb") || !f) return 0;
    for (int i = 0; i < st->n; i++) fprintf(f, "%s\n", st->line[i]);
    if (fclose(f)) return 0;
    return MoveFileExW(tmp, path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
}

static void settings_free(Settings *st)
{
    for (int i = 0; i < st->n; i++) free(st->line[i]);
    st->n = 0;
}

/* ---- the choices ---- */
typedef struct {
    int w, h, hz;
} Size;

#define MAX_SIZES 64
static Size g_win[MAX_SIZES], g_full[MAX_SIZES];   /* the window sizes offered (0x0: fit to the screen), the full-screen modes (0x0: the desktop's) */
static int g_nwin, g_nfull;
static int g_desk_w, g_desk_h, g_desk_hz;

static const wchar_t *const k_rate_label[] = {L"30 (the original)", L"60", L"120", L"Unlimited"};
static const char *const k_rate_word[] = {"30", "60", "120", "unlimited"};
#define FOV_N 8
static const wchar_t *const k_fov_label[FOV_N] = {L"80%", L"90%", L"100% (the original)", L"110%", L"120%", L"130%", L"140%", L"150%"};
static const char *const k_fov_word[FOV_N] = {"80", "90", "100", "110", "120", "130", "140", "150"};
#define ASPECT_N 5
static const wchar_t *const k_aspect_label[ASPECT_N] = {L"Fit the resolution (default)", L"4:3", L"16:9 (the original)", L"21:9", L"32:9"};
static const char *const k_aspect_word[ASPECT_N] = {"fit", "4:3", "16:9", "21:9", "32:9"};
#define SHQ_N 3
static const wchar_t *const k_shq_label[SHQ_N] = {L"Original", L"High (2x the map's detail)", L"Very high (4x)"};
static const char *const k_shq_word[SHQ_N] = {"original", "high", "very-high"};
#define SHS_N 4
static const wchar_t *const k_shs_label[SHS_N] = {L"Original", L"Softer (1.5x)", L"Soft (2x)", L"Very soft (3x)"};
static const char *const k_shs_word[SHS_N] = {"original", "softer", "soft", "very-soft"};
#define BLS_N 4
static const wchar_t *const k_bls_label[BLS_N] = {L"25%", L"50%", L"75%", L"100% (the original)"};
static const char *const k_bls_word[BLS_N] = {"25", "50", "75", "100"};
#define MSA_N 4
static const wchar_t *const k_msa_label[MSA_N] = {L"Off", L"2x", L"4x", L"8x"};
static const char *const k_msa_word[MSA_N] = {"off", "2x", "4x", "8x"};
#define DLS_N 6
static const wchar_t *const k_dls_label[DLS_N] = {L"Off", L"DLAA", L"Quality", L"Balanced", L"Performance", L"Ultra perf."};
static const char *const k_dls_word[DLS_N] = {"off", "dlaa", "quality", "balanced", "performance", "ultra"};
#define HUDL_N 2
static const wchar_t *const k_hudl_label[HUDL_N] = {L"Centred 16:9 (the original)", L"At the screen's edges"};
static const char *const k_hudl_word[HUDL_N] = {"centred", "edges"};
/* HDR's numbers (the base's present_hdr.c clamps them the same way) */
#define PEAK_MIN 100
#define PEAK_MAX 10000
#define PAPER_MIN 80
#define PAPER_MAX 500
/* 3D output (the base's present_stereo.c): its choice and its two numbers, 0 to 100 */
#define ST_N 4
static const wchar_t *const k_st_label[ST_N] = {L"Off", L"Side by side (3D TV, glasses)", L"Over and under (3D TV, glasses)", L"Leia SR display (SpatialLabs, Odyssey 3D)"};
static const char *const k_st_word[ST_N] = {"off", "sbs", "ou", "leia"};

typedef struct {
    int full;        /* 0 a window, 1 full screen */
    int win, mode;   /* indexes in g_win and g_full */
    int rate;        /* index in k_rate_word */
    int dof, vsync;
    int fov;         /* index in k_fov_word */
    int aspect;      /* index in k_aspect_word */
    int fxaa;
    int bloom;
    int bls;         /* index in k_bls_word: the bloom's strength */
    int msa;         /* index in k_msa_word: MSAA's samples */
    int dls;         /* index in k_dls_word: NVIDIA DLSS */
    int shq, shs;   /* indices in k_shq_word, k_shs_word */
    int precompile;
    int hudl, hud;   /* index in k_hudl_word; the HUD shown */
    int hdr, peak, paper;   /* HDR output, its peak and paper white in nits */
    int st, depth, conv;    /* 3D output (index in k_st_word), its depth and convergence, 0 to 100 */
} Choice;

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

static void add_size(Size *list, int *n, int w, int h, int hz)
{
    for (int i = 0; i < *n; i++)
        if (list[i].w == w && list[i].h == h) {
            if (hz > list[i].hz) list[i].hz = hz;
            return;
        }
    if (*n < MAX_SIZES) list[*n].w = w, list[*n].h = h, list[*n].hz = hz, (*n)++;
}

static int by_area_desc(const void *a, const void *b)
{
    const Size *x = a, *y = b;
    if (!x->w) return -1;
    if (!y->w) return 1;
    return y->w * y->h - x->w * x->h ? y->w * y->h - x->w * x->h : y->w - x->w;
}

static void list_sizes(void)
{
    static const int std[][2] = {{1280, 720}, {1366, 768}, {1600, 900}, {1920, 1080}, {2560, 1080}, {2560, 1440}, {2560, 1600}, {3440, 1440},
                                       {3200, 1800}, {3840, 1080}, {3840, 2160}, {5120, 1440}, {5120, 2160}, {7680, 2160}, {7680, 4320}};
    DEVMODEW dm;
    RECT work;
    memset(&dm, 0, sizeof dm);
    dm.dmSize = sizeof dm;
    EnumDisplaySettingsW(NULL, ENUM_CURRENT_SETTINGS, &dm);
    g_desk_w = (int)dm.dmPelsWidth, g_desk_h = (int)dm.dmPelsHeight, g_desk_hz = (int)dm.dmDisplayFrequency;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    g_nwin = g_nfull = 0;
    add_size(g_win, &g_nwin, 0, 0, 0);
    for (size_t i = 0; i < sizeof std / sizeof std[0]; i++)   /* a window the work area holds (the title bar and the border need a little more) */
        if (std[i][0] < work.right - work.left && std[i][1] < work.bottom - work.top) add_size(g_win, &g_nwin, std[i][0], std[i][1], 0);
    add_size(g_full, &g_nfull, 0, 0, 0);
    for (DWORD k = 0; EnumDisplaySettingsW(NULL, k, &dm); k++)
        if (dm.dmBitsPerPel >= 32 && dm.dmPelsWidth >= 1024 && dm.dmPelsHeight >= 576)
            add_size(g_full, &g_nfull, (int)dm.dmPelsWidth, (int)dm.dmPelsHeight, (int)dm.dmDisplayFrequency);
    qsort(g_win, (size_t)g_nwin, sizeof g_win[0], by_area_desc);
    qsort(g_full, (size_t)g_nfull, sizeof g_full[0], by_area_desc);
}

static int find_size(const Size *list, int n, int w, int h)
{
    for (int i = 0; i < n; i++)
        if (list[i].w == w && list[i].h == h) return i;
    return -1;
}

/* What the settings say, with the game's own defaults where they say nothing: a window fit to the screen, the desktop's mode, 60 frames a
 * second (a play run's default, console_x360.c), depth of field on, vertical sync off */
static void choice_from(const Settings *st, Choice *c)
{
    char v[256];
    int w, h;
    memset(c, 0, sizeof *c);
    c->rate = 1, c->dof = 1, c->fov = 2, c->precompile = 1, c->aspect = 0, c->fxaa = 1, c->bloom = 1, c->shq = 0, c->shs = 0;
    c->bls = BLS_N - 1;
    c->msa = 0, c->dls = 0;
    c->hudl = 0, c->hud = 1, c->hdr = 0, c->peak = 1000, c->paper = 200;
    c->st = 0, c->depth = 50, c->conv = 50;
    if (settings_get(st, "window", v, sizeof v)) {
        if (!strcmp(v, "full")) c->full = 1;
        else if (sscanf_s(v, "%dx%d", &w, &h) == 2 && w > 16 && h > 16) {
            int i = find_size(g_win, g_nwin, w, h);
            if (i < 0) add_size(g_win, &g_nwin, w, h, 0), i = g_nwin - 1;   /* a size the player made by dragging the window: kept */
            c->win = i;
        }
    }
    if (settings_get(st, "fullscreen-mode", v, sizeof v) && strcmp(v, "desktop") && sscanf_s(v, "%dx%d", &w, &h) == 2) {
        int i = find_size(g_full, g_nfull, w, h);
        if (i >= 0) c->mode = i;
    }
    if (settings_get(st, "frame-rate", v, sizeof v))
        for (int i = 0; i < 4; i++)
            if (!strcmp(v, k_rate_word[i])) c->rate = i;
    if (settings_get(st, "depth-of-field", v, sizeof v)) c->dof = strcmp(v, "off") != 0;
    if (settings_get(st, "vsync", v, sizeof v)) c->vsync = strcmp(v, "off") != 0;
    if (settings_get(st, "field-of-view", v, sizeof v))
        for (int i = 0; i < FOV_N; i++)
            if (!strcmp(v, k_fov_word[i])) c->fov = i;
    if (settings_get(st, "precompile-shaders", v, sizeof v)) c->precompile = strcmp(v, "off") != 0;
    if (settings_get(st, "aspect", v, sizeof v))
        for (int i = 0; i < ASPECT_N; i++)
            if (!strcmp(v, k_aspect_word[i]) || (i == 0 && !strcmp(v, "window"))) c->aspect = i;
    if (settings_get(st, "fxaa", v, sizeof v)) c->fxaa = strcmp(v, "off") != 0;
    if (settings_get(st, "bloom", v, sizeof v)) c->bloom = strcmp(v, "off") != 0;
    if (settings_get(st, "bloom-strength", v, sizeof v))
        for (int i = 0; i < BLS_N; i++)
            if (!strcmp(v, k_bls_word[i])) c->bls = i;
    if (settings_get(st, "msaa", v, sizeof v))
        for (int i = 0; i < MSA_N; i++)
            if (!strcmp(v, k_msa_word[i])) c->msa = i;
    if (settings_get(st, "dlss", v, sizeof v))
        for (int i = 0; i < DLS_N; i++)
            if (!strcmp(v, k_dls_word[i])) c->dls = i;
    if (settings_get(st, "shadow-quality", v, sizeof v))
        for (int i = 0; i < SHQ_N; i++)
            if (!strcmp(v, k_shq_word[i])) c->shq = i;
    if (settings_get(st, "shadow-softness", v, sizeof v))
        for (int i = 0; i < SHS_N; i++)
            if (!strcmp(v, k_shs_word[i])) c->shs = i;
    if (settings_get(st, "hud-layout", v, sizeof v))
        for (int i = 0; i < HUDL_N; i++)
            if (!strcmp(v, k_hudl_word[i])) c->hudl = i;
    if (settings_get(st, "hud", v, sizeof v)) c->hud = strcmp(v, "off") != 0;
    if (settings_get(st, "hdr", v, sizeof v)) c->hdr = strcmp(v, "off") != 0;
    if (settings_get(st, "hdr-peak-nits", v, sizeof v)) c->peak = clampi(atoi(v), PEAK_MIN, PEAK_MAX);
    if (settings_get(st, "hdr-paper-white", v, sizeof v)) c->paper = clampi(atoi(v), PAPER_MIN, PAPER_MAX);
    if (settings_get(st, "stereo", v, sizeof v))
        for (int i = 0; i < ST_N; i++)
            if (!strcmp(v, k_st_word[i])) c->st = i;
    if (settings_get(st, "stereo-depth", v, sizeof v)) c->depth = clampi(atoi(v), 0, 100);
    if (settings_get(st, "stereo-convergence", v, sizeof v)) c->conv = clampi(atoi(v), 0, 100);
}

static void choice_to(Settings *st, const Choice *c)
{
    char v[64];
    const Size *s = &g_win[c->win], *m = &g_full[c->mode];
    if (c->full) strcpy_s(v, sizeof v, "full");
    else if (!s->w) strcpy_s(v, sizeof v, "fit");
    else sprintf_s(v, sizeof v, "%dx%d", s->w, s->h);
    settings_set(st, "window", v);
    if (!m->w) strcpy_s(v, sizeof v, "desktop");
    else sprintf_s(v, sizeof v, "%dx%d@%d.00", m->w, m->h, m->hz);
    settings_set(st, "fullscreen-mode", v);
    settings_set(st, "frame-rate", k_rate_word[c->rate]);
    settings_set(st, "depth-of-field", c->dof ? "on" : "off");
    settings_set(st, "vsync", c->vsync ? "on" : "off");
    settings_set(st, "field-of-view", k_fov_word[c->fov]);
    settings_set(st, "precompile-shaders", c->precompile ? "on" : "off");
    settings_set(st, "aspect", k_aspect_word[c->aspect]);
    settings_set(st, "fxaa", c->fxaa ? "on" : "off");
    settings_set(st, "bloom", c->bloom ? "on" : "off");
    settings_set(st, "bloom-strength", k_bls_word[clampi(c->bls, 0, BLS_N - 1)]);
    settings_set(st, "msaa", k_msa_word[clampi(c->msa, 0, MSA_N - 1)]);
    settings_set(st, "dlss", k_dls_word[clampi(c->dls, 0, DLS_N - 1)]);
    settings_set(st, "shadow-quality", k_shq_word[c->shq]);
    settings_set(st, "shadow-softness", k_shs_word[c->shs]);
    settings_set(st, "hud-layout", k_hudl_word[c->hudl]);
    settings_set(st, "hud", c->hud ? "on" : "off");
    settings_set(st, "hdr", c->hdr ? "on" : "off");
    sprintf_s(v, sizeof v, "%d", clampi(c->peak, PEAK_MIN, PEAK_MAX));
    settings_set(st, "hdr-peak-nits", v);
    sprintf_s(v, sizeof v, "%d", clampi(c->paper, PAPER_MIN, PAPER_MAX));
    settings_set(st, "hdr-paper-white", v);
    settings_set(st, "stereo", k_st_word[clampi(c->st, 0, ST_N - 1)]);
    sprintf_s(v, sizeof v, "%d", clampi(c->depth, 0, 100));
    settings_set(st, "stereo-depth", v);
    sprintf_s(v, sizeof v, "%d", clampi(c->conv, 0, 100));
    settings_set(st, "stereo-convergence", v);
}

/* ---- the game's files, beside this program as beside Start Game.bat ---- */
static wchar_t g_root[MAX_PATH];

static void path_of(wchar_t *out, const wchar_t *rel) { swprintf_s(out, MAX_PATH, L"%s\\%s", g_root, rel); }

static int exists(const wchar_t *rel, int dir)
{
    wchar_t p[MAX_PATH];
    DWORD a;
    path_of(p, rel);
    a = GetFileAttributesW(p);
    return a != INVALID_FILE_ATTRIBUTES && (!dir || (a & FILE_ATTRIBUTE_DIRECTORY));
}

/* Two layouts: the project's (port\build\x360\pmga2.exe, decomp\image.bin) and the portable install's made by the setup program
 * (port/src/setup: bin\pmga2.exe, bin\image.bin). bin\pmga2.exe beside the launcher picks the second. */
static const wchar_t *g_bin = L"port\\build\\x360", *g_img = L"decomp\\image.bin";
static int exists(const wchar_t *rel, int dir);
static void pick_layout(void)
{
    if (exists(L"bin\\pmga2.exe", 0)) g_bin = L"bin", g_img = L"bin\\image.bin";
}

/* What is missing for a start, as Start Game.bat checks it, or NULL */
static const wchar_t *missing(void)
{
    wchar_t exe[MAX_PATH];
    swprintf_s(exe, MAX_PATH, L"%s\\pmga2.exe", g_bin);
    if (!exists(exe, 0))
        return L"The port is not built yet: run DecompPipeline's targets/xbox360_ppc/port/tools/gen_xbox.py build --game pmga2 first.";
    if (!exists(g_img, 0)) return L"No image.bin for the game's code: in an install, run the setup program again; in the project, it is made from default.xex.";
    if (!exists(L"game-data", 1)) return L"No game-data folder beside the launcher: the game's files, extracted from its package.";
    return NULL;
}

static void command_line(wchar_t *cmd, size_t cap)
{
    swprintf_s(cmd, cap, L"\"%s\\%s\\pmga2.exe\" --image \"%s\\%s\" --entry " ENTRY L" --game-dir \"%s\\game-data\" --data-directory \"%s\\data\"",
               g_root, g_bin, g_root, g_img, g_root, g_root);
}

/* Start Game.bat's start: the game's folder the working folder (its compiled shaders, SDL3.dll and the sound decoder), the console with the
 * log's echo minimised beside the game's window */
static int start_game(wchar_t *why, size_t cap)
{
    wchar_t cmd[4 * MAX_PATH + 256], dir[MAX_PATH];
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_SHOWMINNOACTIVE;
    command_line(cmd, sizeof cmd / sizeof cmd[0]);
    path_of(dir, g_bin);
    if (!CreateProcessW(NULL, cmd, NULL, NULL, FALSE, CREATE_NEW_CONSOLE, NULL, dir, &si, &pi)) {
        swprintf_s(why, cap, L"The game did not start (Windows error %lu).", GetLastError());
        return 0;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return 1;
}

/* ---- the pre-compile pass: pmga2 --compile-shaders, no window, its "shaders: N of M" lines read from its output ---- */
typedef void (*CompileSeen)(long done, long total, void *ctx);
static HANDLE g_compile_proc;

/* Runs the pass to its end, calling seen for each count; the exit code, or -1 if it did not start */
static int run_compile(CompileSeen seen, void *ctx)
{
    wchar_t cmd[4 * MAX_PATH + 256], dir[MAX_PATH];
    SECURITY_ATTRIBUTES sa = {sizeof sa, NULL, TRUE};
    HANDLE rd, wr;
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    char buf[4096], line[256];
    size_t ln = 0;
    DWORD got, code = (DWORD)-1;
    if (!CreatePipe(&rd, &wr, &sa, 0)) return -1;
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = si.hStdError = wr;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    swprintf_s(cmd, sizeof cmd / sizeof cmd[0], L"\"%s\\%s\\pmga2.exe\" --compile-shaders 1 --headless --size 1280x720 --log \"%s\\data\\logs\\shaders.log\"",
               g_root, g_bin, g_root);
    path_of(dir, L"data");
    CreateDirectoryW(dir, NULL);
    path_of(dir, L"data\\logs");
    CreateDirectoryW(dir, NULL);
    path_of(dir, g_bin);
    if (!CreateProcessW(NULL, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS, NULL, dir, &si, &pi)) {
        CloseHandle(rd), CloseHandle(wr);
        return -1;
    }
    CloseHandle(wr);
    CloseHandle(pi.hThread);
    g_compile_proc = pi.hProcess;
    while (ReadFile(rd, buf, sizeof buf, &got, NULL) && got) {
        for (DWORD i = 0; i < got; i++) {
            if (buf[i] != '\n') {
                if (ln < sizeof line - 1) line[ln++] = buf[i];
                continue;
            }
            line[ln] = 0, ln = 0;
            {
                long n, m;
                if (sscanf_s(line, "shaders: %ld of %ld", &n, &m) == 2) seen(n, m, ctx);
            }
        }
    }
    CloseHandle(rd);
    WaitForSingleObject(pi.hProcess, INFINITE);
    GetExitCodeProcess(pi.hProcess, &code);
    g_compile_proc = NULL;
    CloseHandle(pi.hProcess);
    return (int)code;
}

static void settings_path(wchar_t *out)
{
    wchar_t dir[MAX_PATH];
    path_of(dir, L"data");
    CreateDirectoryW(dir, NULL);
    path_of(out, L"data\\settings.txt");
}

/* ---- the window ---- */
enum { ID_DISPLAY = 100, ID_RES, ID_RATE, ID_DOF, ID_VSYNC, ID_PLAY, ID_SAVE, ID_CLOSE, ID_NOTE, ID_FOV, ID_PRE, ID_BAR, ID_ASPECT, ID_FXAA, ID_SHQ, ID_SHS,
       ID_HUDL, ID_HUD, ID_HDR, ID_PEAK, ID_PEAK_EDIT, ID_PAPER, ID_PAPER_EDIT, ID_ST, ID_DEPTH, ID_DEPTH_EDIT, ID_CONV, ID_CONV_EDIT, ID_BLOOM, ID_BLS, ID_MSA, ID_DLS };
enum { WM_COMPILE_SEEN = WM_APP + 1, WM_COMPILE_DONE };
static HWND g_wnd, g_display, g_res, g_rate, g_dof, g_vsync, g_note, g_fov, g_pre, g_bar, g_aspect, g_fxaa, g_bloom, g_shq, g_shs;
static HWND g_hudl, g_hud, g_hdr, g_peak, g_peak_edit, g_paper, g_paper_edit, g_bls, g_bls_label, g_msa, g_dls;
static HWND g_st, g_depth, g_depth_edit, g_conv, g_conv_edit;
static int g_syncing;   /* a slider and its box being set from each other: their notifications are not passed on */
static int g_compiling;
static HFONT g_font, g_bold;
static Choice g_choice;
static Settings g_settings;
static UINT g_dpi = 96;

static int px(int v) { return MulDiv(v, (int)g_dpi, 96); }

static void size_label(wchar_t *out, size_t cap, const Size *s, int full)
{
    if (!s->w) {
        if (full) swprintf_s(out, cap, L"Desktop (%d x %d, %d Hz)", g_desk_w, g_desk_h, g_desk_hz);
        else swprintf_s(out, cap, L"Fit to the screen");
    } else if (full) swprintf_s(out, cap, L"%d x %d, %d Hz", s->w, s->h, s->hz);
    else swprintf_s(out, cap, L"%d x %d", s->w, s->h);
}

static void fill_resolutions(void)
{
    wchar_t t[96];
    const Size *list = g_choice.full ? g_full : g_win;
    int n = g_choice.full ? g_nfull : g_nwin;
    SendMessageW(g_res, CB_RESETCONTENT, 0, 0);
    for (int i = 0; i < n; i++) {
        size_label(t, 96, &list[i], g_choice.full);
        SendMessageW(g_res, CB_ADDSTRING, 0, (LPARAM)t);
    }
    SendMessageW(g_res, CB_SETCURSEL, (WPARAM)(g_choice.full ? g_choice.mode : g_choice.win), 0);
}

static void read_controls(void)
{
    int r = (int)SendMessageW(g_res, CB_GETCURSEL, 0, 0);
    g_choice.full = (int)SendMessageW(g_display, CB_GETCURSEL, 0, 0) == 1;
    if (r >= 0) {
        if (g_choice.full) g_choice.mode = r;
        else g_choice.win = r;
    }
    g_choice.rate = (int)SendMessageW(g_rate, CB_GETCURSEL, 0, 0);
    if (g_choice.rate < 0) g_choice.rate = 1;
    g_choice.dof = SendMessageW(g_dof, BM_GETCHECK, 0, 0) == BST_CHECKED;
    g_choice.vsync = SendMessageW(g_vsync, BM_GETCHECK, 0, 0) == BST_CHECKED;
    g_choice.fov = (int)SendMessageW(g_fov, CB_GETCURSEL, 0, 0);
    if (g_choice.fov < 0) g_choice.fov = 2;
    g_choice.precompile = SendMessageW(g_pre, BM_GETCHECK, 0, 0) == BST_CHECKED;
    g_choice.aspect = (int)SendMessageW(g_aspect, CB_GETCURSEL, 0, 0);
    if (g_choice.aspect < 0) g_choice.aspect = 0;
    g_choice.fxaa = SendMessageW(g_fxaa, BM_GETCHECK, 0, 0) == BST_CHECKED;
    g_choice.bloom = SendMessageW(g_bloom, BM_GETCHECK, 0, 0) == BST_CHECKED;
    g_choice.bls = (int)SendMessageW(g_bls, CB_GETCURSEL, 0, 0);
    if (g_choice.bls < 0) g_choice.bls = BLS_N - 1;
    g_choice.msa = (int)SendMessageW(g_msa, CB_GETCURSEL, 0, 0);
    if (g_choice.msa < 0) g_choice.msa = 0;
    g_choice.dls = (int)SendMessageW(g_dls, CB_GETCURSEL, 0, 0);
    if (g_choice.dls < 0) g_choice.dls = 0;
    g_choice.shq = (int)SendMessageW(g_shq, CB_GETCURSEL, 0, 0);
    if (g_choice.shq < 0) g_choice.shq = 0;
    g_choice.shs = (int)SendMessageW(g_shs, CB_GETCURSEL, 0, 0);
    if (g_choice.shs < 0) g_choice.shs = 0;
    g_choice.hudl = (int)SendMessageW(g_hudl, CB_GETCURSEL, 0, 0);
    if (g_choice.hudl < 0) g_choice.hudl = 0;
    g_choice.hud = SendMessageW(g_hud, BM_GETCHECK, 0, 0) == BST_CHECKED;
    g_choice.hdr = SendMessageW(g_hdr, BM_GETCHECK, 0, 0) == BST_CHECKED;
    g_choice.peak = (int)SendMessageW(g_peak, TBM_GETPOS, 0, 0);
    g_choice.paper = (int)SendMessageW(g_paper, TBM_GETPOS, 0, 0);
    g_choice.st = (int)SendMessageW(g_st, CB_GETCURSEL, 0, 0);
    if (g_choice.st < 0) g_choice.st = 0;
    g_choice.depth = (int)SendMessageW(g_depth, TBM_GETPOS, 0, 0);
    g_choice.conv = (int)SendMessageW(g_conv, TBM_GETPOS, 0, 0);
}

/* A slider and its box show one number: the slider moved sets the box; the box typed in moves the slider (and is clamped to the range when
 * it loses the focus) */
static void number_to_box(HWND box, int v)
{
    wchar_t t[16];
    swprintf_s(t, 16, L"%d", v);
    g_syncing = 1;
    SetWindowTextW(box, t);
    g_syncing = 0;
}

static void box_to_slider(HWND box, HWND slider, int lo, int hi, int clamp)
{
    wchar_t t[16];
    int v;
    GetWindowTextW(box, t, 16);
    v = _wtoi(t);
    if (!t[0] || (!clamp && (v < lo || v > hi))) return;   /* typing on the way to a number: the slider waits */
    v = clampi(v, lo, hi);
    SendMessageW(slider, TBM_SETPOS, TRUE, v);
    if (clamp) number_to_box(box, v);
}

/* The bloom's strength only while bloom is on */
static void bls_enable(void)
{
    BOOL on = SendMessageW(g_bloom, BM_GETCHECK, 0, 0) == BST_CHECKED;
    EnableWindow(g_bls, on), EnableWindow(g_bls_label, on);
}

static void hdr_enable(void)
{
    BOOL on = SendMessageW(g_hdr, BM_GETCHECK, 0, 0) == BST_CHECKED;
    EnableWindow(g_peak, on), EnableWindow(g_peak_edit, on), EnableWindow(g_paper, on), EnableWindow(g_paper_edit, on);
}

static void st_enable(void)
{
    BOOL on = SendMessageW(g_st, CB_GETCURSEL, 0, 0) > 0;
    EnableWindow(g_depth, on), EnableWindow(g_depth_edit, on), EnableWindow(g_conv, on), EnableWindow(g_conv_edit, on);
}

static int save(void)
{
    wchar_t path[MAX_PATH];
    box_to_slider(g_peak_edit, g_peak, PEAK_MIN, PEAK_MAX, 1);   /* a number typed in, the box still holding the focus */
    box_to_slider(g_paper_edit, g_paper, PAPER_MIN, PAPER_MAX, 1);
    box_to_slider(g_depth_edit, g_depth, 0, 100, 1);
    box_to_slider(g_conv_edit, g_conv, 0, 100, 1);
    read_controls();
    choice_to(&g_settings, &g_choice);
    settings_path(path);
    if (!settings_write(&g_settings, path)) {
        MessageBoxW(g_wnd, L"The settings could not be saved in the data folder.", TITLE, MB_OK | MB_ICONERROR);
        return 0;
    }
    return 1;
}

static HWND control(const wchar_t *cls, const wchar_t *text, DWORD style, int x, int y, int w, int h, int id)
{
    HWND c = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style, px(x), px(y), px(w), px(h), g_wnd, (HMENU)(INT_PTR)id, GetModuleHandleW(NULL), NULL);
    SendMessageW(c, WM_SETFONT, (WPARAM)g_font, TRUE);
    return c;
}

static void make_fonts(void)
{
    NONCLIENTMETRICSW m;
    memset(&m, 0, sizeof m);
    m.cbSize = sizeof m;
    SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof m, &m, 0, g_dpi);
    g_font = CreateFontIndirectW(&m.lfMessageFont);
    m.lfMessageFont.lfWeight = FW_SEMIBOLD;
    m.lfMessageFont.lfHeight = m.lfMessageFont.lfHeight * 13 / 10;
    g_bold = CreateFontIndirectW(&m.lfMessageFont);
}

#define CLIENT_W 900   /* two columns: the graphics, then HDR's numbers' neighbour, 3D */
#define CLIENT_H 760
static void make_controls(void)
{
    HWND t;
    const wchar_t *why = missing();
    t = control(L"STATIC", TITLE, SS_LEFT, 20, 16, 420, 26, 0);
    SendMessageW(t, WM_SETFONT, (WPARAM)g_bold, TRUE);
    control(L"STATIC", L"Saved for every start. The game's Display menu changes them too.", SS_LEFT, 20, 44, 420, 18, 0);
    control(L"BUTTON", L"Graphics", BS_GROUPBOX, 20, 70, 420, 586, 0);
    control(L"STATIC", L"Display", SS_LEFT, 36, 96, 120, 18, 0);
    g_display = control(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, 170, 92, 250, 200, ID_DISPLAY);
    control(L"STATIC", L"Resolution", SS_LEFT, 36, 128, 120, 18, 0);
    g_res = control(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, 170, 124, 250, 300, ID_RES);
    control(L"STATIC", L"Aspect ratio", SS_LEFT, 36, 160, 120, 18, 0);
    g_aspect = control(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP, 170, 156, 250, 200, ID_ASPECT);
    control(L"STATIC", L"Frame rate cap", SS_LEFT, 36, 192, 120, 18, 0);
    g_rate = control(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP, 170, 188, 250, 200, ID_RATE);
    control(L"STATIC", L"Field of view", SS_LEFT, 36, 224, 120, 18, 0);
    g_fov = control(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, 170, 220, 250, 260, ID_FOV);
    control(L"STATIC", L"Shadow quality", SS_LEFT, 36, 256, 120, 18, 0);
    g_shq = control(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP, 170, 252, 250, 200, ID_SHQ);
    control(L"STATIC", L"Shadow softness", SS_LEFT, 36, 288, 120, 18, 0);
    g_shs = control(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP, 170, 284, 250, 200, ID_SHS);
    control(L"STATIC", L"HUD layout", SS_LEFT, 36, 320, 120, 18, 0);
    g_hudl = control(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP, 170, 316, 250, 200, ID_HUDL);
    g_hud = control(L"BUTTON", L"Show the HUD", BS_AUTOCHECKBOX | WS_TABSTOP, 36, 352, 200, 20, ID_HUD);
    control(L"STATIC", L"MSAA", SS_LEFT, 254, 354, 60, 18, 0);
    g_msa = control(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP, 316, 349, 104, 200, ID_MSA);
    g_dof = control(L"BUTTON", L"Depth of field", BS_AUTOCHECKBOX | WS_TABSTOP, 36, 380, 200, 20, ID_DOF);
    g_fxaa = control(L"BUTTON", L"FXAA anti-aliasing", BS_AUTOCHECKBOX | WS_TABSTOP, 36, 408, 200, 20, ID_FXAA);
    g_bloom = control(L"BUTTON", L"Bloom", BS_AUTOCHECKBOX | WS_TABSTOP, 236, 380, 180, 20, ID_BLOOM);
    g_bls_label = control(L"STATIC", L"Strength", SS_LEFT, 254, 410, 60, 18, 0);
    g_bls = control(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP, 316, 405, 104, 200, ID_BLS);
    g_vsync = control(L"BUTTON", L"Vertical sync", BS_AUTOCHECKBOX | WS_TABSTOP, 36, 436, 200, 20, ID_VSYNC);
    control(L"STATIC", L"DLSS", SS_LEFT, 254, 438, 60, 18, 0);
    g_dls = control(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP, 316, 433, 104, 200, ID_DLS);
    g_pre = control(L"BUTTON", L"Pre-compile all shaders before playing", BS_AUTOCHECKBOX | WS_TABSTOP, 36, 464, 380, 20, ID_PRE);
    control(L"STATIC", L"Makes every shader of the whole game first, so none is made during play.", SS_LEFT, 54, 486, 370, 36, 0);
    g_hdr = control(L"BUTTON", L"HDR output (needs Windows HDR on for the display)", BS_AUTOCHECKBOX | WS_TABSTOP, 36, 530, 380, 20, ID_HDR);
    control(L"STATIC", L"Peak brightness", SS_LEFT, 36, 566, 120, 18, 0);
    g_peak = control(TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_NOTICKS | WS_TABSTOP, 164, 562, 176, 26, ID_PEAK);
    g_peak_edit = control(L"EDIT", L"", ES_NUMBER | ES_RIGHT | WS_BORDER | WS_TABSTOP, 346, 563, 50, 22, ID_PEAK_EDIT);
    control(L"STATIC", L"nits", SS_LEFT, 400, 566, 30, 18, 0);
    control(L"STATIC", L"Paper white", SS_LEFT, 36, 602, 120, 18, 0);
    g_paper = control(TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_NOTICKS | WS_TABSTOP, 164, 598, 176, 26, ID_PAPER);
    g_paper_edit = control(L"EDIT", L"", ES_NUMBER | ES_RIGHT | WS_BORDER | WS_TABSTOP, 346, 599, 50, 22, ID_PAPER_EDIT);
    control(L"STATIC", L"nits", SS_LEFT, 400, 602, 30, 18, 0);
    control(L"STATIC", L"Peak: your display's brightest (100 to 10000). Paper white: how bright white menus and mid-tones are (80 to 500).",
            SS_LEFT, 36, 626, 396, 28, 0);
    control(L"BUTTON", L"3D", BS_GROUPBOX, 460, 70, 420, 236, 0);
    control(L"STATIC", L"3D output", SS_LEFT, 476, 96, 120, 18, 0);
    g_st = control(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP, 610, 92, 250, 200, ID_ST);
    control(L"STATIC", L"Depth", SS_LEFT, 476, 132, 120, 18, 0);
    g_depth = control(TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_NOTICKS | WS_TABSTOP, 604, 128, 176, 26, ID_DEPTH);
    g_depth_edit = control(L"EDIT", L"", ES_NUMBER | ES_RIGHT | WS_BORDER | WS_TABSTOP, 786, 129, 50, 22, ID_DEPTH_EDIT);
    control(L"STATIC", L"%", SS_LEFT, 840, 132, 30, 18, 0);
    control(L"STATIC", L"Convergence", SS_LEFT, 476, 168, 120, 18, 0);
    g_conv = control(TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_NOTICKS | WS_TABSTOP, 604, 164, 176, 26, ID_CONV);
    g_conv_edit = control(L"EDIT", L"", ES_NUMBER | ES_RIGHT | WS_BORDER | WS_TABSTOP, 786, 165, 50, 22, ID_CONV_EDIT);
    control(L"STATIC", L"Side by side and over and under are for 3D televisions and glasses; a Leia SR display weaves the picture for its lens "
                       L"and your eyes (its SR platform installed). Depth: how far apart the two eyes are, 0 flat. Convergence: how far away "
                       L"the screen is; nearer things come out of it, farther ones go behind.",
            SS_LEFT, 476, 198, 396, 100, 0);
    g_note = control(L"STATIC", why ? why : L"The game is drawn at the chosen resolution and fills any shape: wider shows more to the sides, narrower more above and below.",
                     SS_LEFT, 20, 664, 860, 32, ID_NOTE);
    g_bar = control(PROGRESS_CLASSW, L"", PBS_SMOOTH, 20, 698, 860, 12, ID_BAR);
    ShowWindow(g_bar, SW_HIDE);
    control(L"BUTTON", L"&Play", BS_DEFPUSHBUTTON | WS_TABSTOP, 636, 718, 76, 28, ID_PLAY);
    control(L"BUTTON", L"&Save", WS_TABSTOP, 720, 718, 76, 28, ID_SAVE);
    control(L"BUTTON", L"Close", WS_TABSTOP, 804, 718, 76, 28, ID_CLOSE);
    SendMessageW(g_display, CB_ADDSTRING, 0, (LPARAM)L"Window");
    SendMessageW(g_display, CB_ADDSTRING, 0, (LPARAM)L"Full screen");
    SendMessageW(g_display, CB_SETCURSEL, (WPARAM)g_choice.full, 0);
    for (int i = 0; i < 4; i++) SendMessageW(g_rate, CB_ADDSTRING, 0, (LPARAM)k_rate_label[i]);
    SendMessageW(g_rate, CB_SETCURSEL, (WPARAM)g_choice.rate, 0);
    SendMessageW(g_dof, BM_SETCHECK, g_choice.dof ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(g_vsync, BM_SETCHECK, g_choice.vsync ? BST_CHECKED : BST_UNCHECKED, 0);
    for (int i = 0; i < FOV_N; i++) SendMessageW(g_fov, CB_ADDSTRING, 0, (LPARAM)k_fov_label[i]);
    SendMessageW(g_fov, CB_SETCURSEL, (WPARAM)g_choice.fov, 0);
    SendMessageW(g_pre, BM_SETCHECK, g_choice.precompile ? BST_CHECKED : BST_UNCHECKED, 0);
    for (int i = 0; i < ASPECT_N; i++) SendMessageW(g_aspect, CB_ADDSTRING, 0, (LPARAM)k_aspect_label[i]);
    SendMessageW(g_aspect, CB_SETCURSEL, (WPARAM)g_choice.aspect, 0);
    SendMessageW(g_fxaa, BM_SETCHECK, g_choice.fxaa ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(g_bloom, BM_SETCHECK, g_choice.bloom ? BST_CHECKED : BST_UNCHECKED, 0);
    for (int i = 0; i < BLS_N; i++) SendMessageW(g_bls, CB_ADDSTRING, 0, (LPARAM)k_bls_label[i]);
    SendMessageW(g_bls, CB_SETCURSEL, (WPARAM)clampi(g_choice.bls, 0, BLS_N - 1), 0);
    bls_enable();
    for (int i = 0; i < MSA_N; i++) SendMessageW(g_msa, CB_ADDSTRING, 0, (LPARAM)k_msa_label[i]);
    SendMessageW(g_msa, CB_SETCURSEL, (WPARAM)clampi(g_choice.msa, 0, MSA_N - 1), 0);
    for (int i = 0; i < DLS_N; i++) SendMessageW(g_dls, CB_ADDSTRING, 0, (LPARAM)k_dls_label[i]);
    SendMessageW(g_dls, CB_SETCURSEL, (WPARAM)clampi(g_choice.dls, 0, DLS_N - 1), 0);
    for (int i = 0; i < SHQ_N; i++) SendMessageW(g_shq, CB_ADDSTRING, 0, (LPARAM)k_shq_label[i]);
    SendMessageW(g_shq, CB_SETCURSEL, (WPARAM)g_choice.shq, 0);
    for (int i = 0; i < SHS_N; i++) SendMessageW(g_shs, CB_ADDSTRING, 0, (LPARAM)k_shs_label[i]);
    SendMessageW(g_shs, CB_SETCURSEL, (WPARAM)g_choice.shs, 0);
    for (int i = 0; i < HUDL_N; i++) SendMessageW(g_hudl, CB_ADDSTRING, 0, (LPARAM)k_hudl_label[i]);
    SendMessageW(g_hudl, CB_SETCURSEL, (WPARAM)g_choice.hudl, 0);
    SendMessageW(g_hud, BM_SETCHECK, g_choice.hud ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(g_hdr, BM_SETCHECK, g_choice.hdr ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(g_peak, TBM_SETRANGEMIN, FALSE, PEAK_MIN), SendMessageW(g_peak, TBM_SETRANGEMAX, FALSE, PEAK_MAX);
    SendMessageW(g_peak, TBM_SETLINESIZE, 0, 10), SendMessageW(g_peak, TBM_SETPAGESIZE, 0, 100);
    SendMessageW(g_peak, TBM_SETPOS, TRUE, g_choice.peak);
    SendMessageW(g_paper, TBM_SETRANGEMIN, FALSE, PAPER_MIN), SendMessageW(g_paper, TBM_SETRANGEMAX, FALSE, PAPER_MAX);
    SendMessageW(g_paper, TBM_SETLINESIZE, 0, 1), SendMessageW(g_paper, TBM_SETPAGESIZE, 0, 10);
    SendMessageW(g_paper, TBM_SETPOS, TRUE, g_choice.paper);
    SendMessageW(g_peak_edit, EM_SETLIMITTEXT, 5, 0), SendMessageW(g_paper_edit, EM_SETLIMITTEXT, 3, 0);
    number_to_box(g_peak_edit, g_choice.peak);
    number_to_box(g_paper_edit, g_choice.paper);
    hdr_enable();
    for (int i = 0; i < ST_N; i++) SendMessageW(g_st, CB_ADDSTRING, 0, (LPARAM)k_st_label[i]);
    SendMessageW(g_st, CB_SETCURSEL, (WPARAM)g_choice.st, 0);
    SendMessageW(g_depth, TBM_SETRANGEMIN, FALSE, 0), SendMessageW(g_depth, TBM_SETRANGEMAX, FALSE, 100);
    SendMessageW(g_depth, TBM_SETLINESIZE, 0, 1), SendMessageW(g_depth, TBM_SETPAGESIZE, 0, 10);
    SendMessageW(g_depth, TBM_SETPOS, TRUE, g_choice.depth);
    SendMessageW(g_conv, TBM_SETRANGEMIN, FALSE, 0), SendMessageW(g_conv, TBM_SETRANGEMAX, FALSE, 100);
    SendMessageW(g_conv, TBM_SETLINESIZE, 0, 1), SendMessageW(g_conv, TBM_SETPAGESIZE, 0, 10);
    SendMessageW(g_conv, TBM_SETPOS, TRUE, g_choice.conv);
    SendMessageW(g_depth_edit, EM_SETLIMITTEXT, 3, 0), SendMessageW(g_conv_edit, EM_SETLIMITTEXT, 3, 0);
    number_to_box(g_depth_edit, g_choice.depth);
    number_to_box(g_conv_edit, g_choice.conv);
    st_enable();
    fill_resolutions();
    if (why) EnableWindow(GetDlgItem(g_wnd, ID_PLAY), FALSE);
}

/* Play with Pre-compile on: the pass on its own thread, its counts to the window; then the game starts */
static void compile_seen_post(long done, long total, void *ctx) { (void)ctx; PostMessageW(g_wnd, WM_COMPILE_SEEN, (WPARAM)done, (LPARAM)total); }
static DWORD WINAPI compile_thread(LPVOID unused)
{
    (void)unused;
    PostMessageW(g_wnd, WM_COMPILE_DONE, (WPARAM)run_compile(compile_seen_post, NULL), 0);
    return 0;
}

static void play_controls(int on)
{
    static const int ids[] = {ID_DISPLAY, ID_RES, ID_ASPECT, ID_RATE, ID_FOV, ID_SHQ, ID_SHS, ID_HUDL, ID_HUD, ID_DOF, ID_FXAA, ID_BLOOM, ID_MSA, ID_DLS, ID_VSYNC, ID_PRE,
                              ID_HDR, ID_PEAK, ID_PEAK_EDIT, ID_PAPER, ID_PAPER_EDIT, ID_ST, ID_DEPTH, ID_DEPTH_EDIT, ID_CONV, ID_CONV_EDIT, ID_PLAY, ID_SAVE};
    for (size_t i = 0; i < sizeof ids / sizeof ids[0]; i++) EnableWindow(GetDlgItem(g_wnd, ids[i]), on);
    if (on) hdr_enable(), st_enable(), bls_enable();
    else EnableWindow(g_bls, FALSE);
}

static void play_now(HWND h)
{
    wchar_t why[160];
    if (!start_game(why, 160)) {
        MessageBoxW(h, why, TITLE, MB_OK | MB_ICONERROR);
        play_controls(1);
        return;
    }
    DestroyWindow(h);
}

static LRESULT CALLBACK wnd_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_COMPILE_SEEN: {
        wchar_t t[128];
        long done = (long)wp, total = (long)lp;
        SendMessageW(g_bar, PBM_SETRANGE32, 0, total > 0 ? total : 1);
        SendMessageW(g_bar, PBM_SETPOS, (WPARAM)done, 0);
        swprintf_s(t, 128, L"Compiling shaders: %ld of %ld", done, total);
        SetWindowTextW(g_note, t);
        return 0;
    }
    case WM_COMPILE_DONE:
        g_compiling = 0;
        if ((int)wp != 0) {
            wchar_t t[160];
            swprintf_s(t, 160, (int)wp == -1 ? L"The shader pass did not start: the game starts without it." :
                       L"The shader pass ended early (see data\\logs\\shaders.log): the game starts without it.");
            SetWindowTextW(g_note, t);
        }
        play_now(h);
        return 0;
    case WM_HSCROLL:   /* a slider moved: its box follows */
        if ((HWND)lp == g_peak) number_to_box(g_peak_edit, (int)SendMessageW(g_peak, TBM_GETPOS, 0, 0));
        else if ((HWND)lp == g_paper) number_to_box(g_paper_edit, (int)SendMessageW(g_paper, TBM_GETPOS, 0, 0));
        else if ((HWND)lp == g_depth) number_to_box(g_depth_edit, (int)SendMessageW(g_depth, TBM_GETPOS, 0, 0));
        else if ((HWND)lp == g_conv) number_to_box(g_conv_edit, (int)SendMessageW(g_conv, TBM_GETPOS, 0, 0));
        return 0;
    case WM_COMMAND:
        if ((LOWORD(wp) == ID_PEAK_EDIT || LOWORD(wp) == ID_PAPER_EDIT) && !g_syncing && (HIWORD(wp) == EN_CHANGE || HIWORD(wp) == EN_KILLFOCUS)) {
            int peak = LOWORD(wp) == ID_PEAK_EDIT;
            box_to_slider(peak ? g_peak_edit : g_paper_edit, peak ? g_peak : g_paper, peak ? PEAK_MIN : PAPER_MIN, peak ? PEAK_MAX : PAPER_MAX, HIWORD(wp) == EN_KILLFOCUS);
        } else if ((LOWORD(wp) == ID_DEPTH_EDIT || LOWORD(wp) == ID_CONV_EDIT) && !g_syncing && (HIWORD(wp) == EN_CHANGE || HIWORD(wp) == EN_KILLFOCUS)) {
            int d = LOWORD(wp) == ID_DEPTH_EDIT;
            box_to_slider(d ? g_depth_edit : g_conv_edit, d ? g_depth : g_conv, 0, 100, HIWORD(wp) == EN_KILLFOCUS);
        } else if (LOWORD(wp) == ID_ST && HIWORD(wp) == CBN_SELCHANGE) {
            st_enable();
        } else if (LOWORD(wp) == ID_HDR && HIWORD(wp) == BN_CLICKED) {
            hdr_enable();
        } else if (LOWORD(wp) == ID_BLOOM && HIWORD(wp) == BN_CLICKED) {
            bls_enable();
        } else if (LOWORD(wp) == ID_DISPLAY && HIWORD(wp) == CBN_SELCHANGE) {
            read_controls();
            fill_resolutions();
        } else if (LOWORD(wp) == ID_SAVE) {
            if (save()) SetWindowTextW(g_note, L"Saved. They apply from the game's next start.");
        } else if ((LOWORD(wp) == ID_PLAY || LOWORD(wp) == IDOK) && !g_compiling) {
            HANDLE th;
            if (!save()) return 0;
            if (!g_choice.precompile) {
                play_now(h);
                return 0;
            }
            play_controls(0);
            g_compiling = 1;
            SetWindowTextW(g_note, L"Compiling shaders...");
            ShowWindow(g_bar, SW_SHOW);
            if ((th = CreateThread(NULL, 0, compile_thread, NULL, 0, NULL)) != NULL) CloseHandle(th);
            else g_compiling = 0, play_now(h);
        } else if (LOWORD(wp) == ID_CLOSE || LOWORD(wp) == IDCANCEL) {
            if (g_compiling && g_compile_proc) TerminateProcess(g_compile_proc, 1);   /* our own pass, stopped with the launcher */
            DestroyWindow(h);
        }
        return 0;
    case WM_CTLCOLORSTATIC:
        SetBkMode((HDC)wp, TRANSPARENT);
        return (LRESULT)GetSysColorBrush(COLOR_WINDOW);
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static HWND make_window(HINSTANCE inst)
{
    WNDCLASSEXW wc;
    RECT r;
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    memset(&wc, 0, sizeof wc);
    wc.cbSize = sizeof wc;
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
    if (!wc.hIcon) wc.hIcon = LoadIconW(NULL, IDI_APPLICATION);
    wc.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
    wc.lpszClassName = L"Pmga2Launcher";
    RegisterClassExW(&wc);
    g_dpi = GetDpiForSystem();
    make_fonts();
    SetRect(&r, 0, 0, px(CLIENT_W), px(CLIENT_H));
    AdjustWindowRectExForDpi(&r, style, FALSE, 0, g_dpi);
    g_wnd = CreateWindowExW(0, wc.lpszClassName, TITLE L" - Launcher", style, CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left, r.bottom - r.top, NULL, NULL, inst, NULL);
    if (g_wnd) make_controls();
    return g_wnd;
}

static void center(HWND h)
{
    RECT r, work;
    GetWindowRect(h, &r);
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    SetWindowPos(h, NULL, work.left + (work.right - work.left - (r.right - r.left)) / 2, work.top + (work.bottom - work.top - (r.bottom - r.top)) / 2, 0, 0,
                 SWP_NOSIZE | SWP_NOZORDER);
}

/* ---- the checks without a window ---- */
static int write_bmp(HDC dc, HBITMAP bmp, int w, int h, const wchar_t *path)
{
    BITMAPINFOHEADER bi;
    BITMAPFILEHEADER fh;
    DWORD size = (DWORD)(w * h * 4);
    void *bits = malloc(size);
    FILE *f = NULL;
    memset(&bi, 0, sizeof bi);
    bi.biSize = sizeof bi, bi.biWidth = w, bi.biHeight = h, bi.biPlanes = 1, bi.biBitCount = 32, bi.biCompression = BI_RGB;
    if (!bits || !GetDIBits(dc, bmp, 0, (UINT)h, bits, (BITMAPINFO *)&bi, DIB_RGB_COLORS) || _wfopen_s(&f, path, L"wb") || !f) {
        free(bits);
        return 0;
    }
    memset(&fh, 0, sizeof fh);
    fh.bfType = 0x4d42, fh.bfOffBits = sizeof fh + sizeof bi, fh.bfSize = fh.bfOffBits + size;
    fwrite(&fh, sizeof fh, 1, f);
    fwrite(&bi, sizeof bi, 1, f);
    fwrite(bits, size, 1, f);
    fclose(f);
    free(bits);
    return 1;
}

/* The window drawn into a picture while never shown: WM_PRINT with its children (the common controls draw themselves for it) */
static int snapshot(HINSTANCE inst, const wchar_t *out)
{
    RECT r;
    HDC screen, dc;
    HBITMAP bmp, old;
    int ok;
    if (!make_window(inst)) return 2;
    GetWindowRect(g_wnd, &r);
    screen = GetDC(NULL);
    dc = CreateCompatibleDC(screen);
    bmp = CreateCompatibleBitmap(screen, r.right - r.left, r.bottom - r.top);
    old = SelectObject(dc, bmp);
    PatBlt(dc, 0, 0, r.right - r.left, r.bottom - r.top, WHITENESS);
    SendMessageW(g_wnd, WM_PRINT, (WPARAM)dc, PRF_NONCLIENT | PRF_CLIENT | PRF_ERASEBKGND | PRF_CHILDREN | PRF_OWNED);
    SelectObject(dc, old);
    ok = write_bmp(dc, bmp, r.right - r.left, r.bottom - r.top, out);
    {   /* and what each choice holds, beside the picture (a combo box's text is not always drawn by WM_PRINT) */
        wchar_t txt[MAX_PATH], t[128];
        HWND combos[5] = {g_display, g_res, g_rate, g_fov, g_aspect};
        FILE *f = NULL;
        swprintf_s(txt, MAX_PATH, L"%s.txt", out);
        if (!_wfopen_s(&f, txt, L"w") && f) {
            for (int i = 0; i < 5; i++) {
                int sel = (int)SendMessageW(combos[i], CB_GETCURSEL, 0, 0), n = (int)SendMessageW(combos[i], CB_GETCOUNT, 0, 0);
                t[0] = 0;
                if (sel >= 0) SendMessageW(combos[i], CB_GETLBTEXT, (WPARAM)sel, (LPARAM)t);
                fprintf(f, "%s: %d of %d, \"%ls\"\n", i == 0 ? "display" : i == 1 ? "resolution" : i == 2 ? "frame rate" : i == 3 ? "field of view" : "aspect", sel, n, t);
                for (int k = 0; k < n && k < 40; k++) {
                    SendMessageW(combos[i], CB_GETLBTEXT, (WPARAM)k, (LPARAM)t);
                    fprintf(f, "    %ls\n", t);
                }
            }
            fprintf(f, "shadow quality %d, shadow softness %d, ", (int)SendMessageW(g_shq, CB_GETCURSEL, 0, 0), (int)SendMessageW(g_shs, CB_GETCURSEL, 0, 0));
            fprintf(f, "msaa %d, dlss %d, ", (int)SendMessageW(g_msa, CB_GETCURSEL, 0, 0), (int)SendMessageW(g_dls, CB_GETCURSEL, 0, 0));
            fprintf(f, "fxaa %d, bloom %d, bloom strength %d (enabled %d), ", SendMessageW(g_fxaa, BM_GETCHECK, 0, 0) == BST_CHECKED,
                    SendMessageW(g_bloom, BM_GETCHECK, 0, 0) == BST_CHECKED, (int)SendMessageW(g_bls, CB_GETCURSEL, 0, 0), IsWindowEnabled(g_bls) != 0);
            {
                wchar_t pe[16], pa[16];
                GetWindowTextW(g_peak_edit, pe, 16), GetWindowTextW(g_paper_edit, pa, 16);
                fprintf(f, "hud layout %d, hud %d, hdr %d, peak slider %d box \"%ls\", paper white slider %d box \"%ls\", ", (int)SendMessageW(g_hudl, CB_GETCURSEL, 0, 0),
                        SendMessageW(g_hud, BM_GETCHECK, 0, 0) == BST_CHECKED, SendMessageW(g_hdr, BM_GETCHECK, 0, 0) == BST_CHECKED,
                        (int)SendMessageW(g_peak, TBM_GETPOS, 0, 0), pe, (int)SendMessageW(g_paper, TBM_GETPOS, 0, 0), pa);
            }
            {
                wchar_t de[16], co[16];
                GetWindowTextW(g_depth_edit, de, 16), GetWindowTextW(g_conv_edit, co, 16);
                fprintf(f, "3D %d, depth slider %d box \"%ls\", convergence slider %d box \"%ls\", ", (int)SendMessageW(g_st, CB_GETCURSEL, 0, 0),
                        (int)SendMessageW(g_depth, TBM_GETPOS, 0, 0), de, (int)SendMessageW(g_conv, TBM_GETPOS, 0, 0), co);
            }
            fprintf(f, "depth of field %d, vertical sync %d, pre-compile %d\n", SendMessageW(g_dof, BM_GETCHECK, 0, 0) == BST_CHECKED,
                    SendMessageW(g_vsync, BM_GETCHECK, 0, 0) == BST_CHECKED, SendMessageW(g_pre, BM_GETCHECK, 0, 0) == BST_CHECKED);
            fclose(f);
        }
    }
    DeleteObject(bmp);
    DeleteDC(dc);
    ReleaseDC(NULL, screen);
    DestroyWindow(g_wnd);
    return ok ? 0 : 3;
}

/* Reads a settings file with other lines, a comment and a key set twice; changes the choices; writes it; reads it back */
static int selftest(const wchar_t *out)
{
    wchar_t dir[MAX_PATH], path[MAX_PATH], cmd[4 * MAX_PATH + 256];
    FILE *f = NULL, *o = NULL;
    Settings st;
    Choice c;
    char v[256];
    int bad = 0;
    if (_wfopen_s(&o, out, L"w") || !o) return 2;
    GetTempPathW(MAX_PATH, dir);
    swprintf_s(path, MAX_PATH, L"%spmga2_launcher_selftest.txt", dir);
    _wfopen_s(&f, path, L"wb");
    if (!f) return 2;
    fputs("# a comment\nvolume=80\nwindow=1600x900\nvsync=on # the player's\nbind-A=JUMP\nwindow=fit\n", f);
    fclose(f);
    settings_read(&st, path);
    choice_from(&st, &c);
    fprintf(o, "read: full %d, window %dx%d, mode %dx%d, rate %s, dof %d, vsync %d\n", c.full, g_win[c.win].w, g_win[c.win].h, g_full[c.mode].w,
            g_full[c.mode].h, k_rate_word[c.rate], c.dof, c.vsync);
    bad += c.full != 0 || g_win[c.win].w != 0 || c.rate != 1 || !c.dof || !c.vsync || c.fov != 2 || !c.precompile || c.aspect != 0 || !c.fxaa || !c.bloom || c.shq || c.shs;   /* the last window line wins: fit; the defaults: 60, on, 100%, on */
    bad += c.hudl != 0 || !c.hud || c.hdr || c.peak != 1000 || c.paper != 200;   /* HUD centred and shown, HDR off at 1000 and 200 nits */
    bad += c.bls != BLS_N - 1;   /* the bloom at full strength */
    bad += c.msa != 0;           /* MSAA off */
    bad += c.dls != 0;           /* DLSS off */
    bad += c.st != 0 || c.depth != 50 || c.conv != 50;   /* 3D off at depth 50 and convergence 50 */
    fprintf(o, "read: hud layout %d, hud %d, hdr %d, peak %d, paper white %d\n", c.hudl, c.hud, c.hdr, c.peak, c.paper);
    c.full = 1, c.mode = g_nfull > 1 ? 1 : 0, c.rate = 2, c.dof = 0, c.vsync = 0, c.fov = 5, c.precompile = 0, c.aspect = 4, c.fxaa = 0, c.bloom = 0, c.shq = 2, c.shs = 3;
    c.hudl = 1, c.hud = 0, c.hdr = 1, c.peak = 20000, c.paper = 250;   /* a peak past the range: written as 10000 */
    c.bls = 1;
    c.msa = 3, c.dls = 4;
    c.st = 3, c.depth = 37, c.conv = 140;   /* a convergence past the range: written as 100 */
    choice_to(&st, &c);
    if (!settings_write(&st, path)) bad++, fprintf(o, "write failed\n");
    settings_free(&st);
    settings_read(&st, path);
    fprintf(o, "written:\n");
    for (int i = 0; i < st.n; i++) fprintf(o, "  %s\n", st.line[i]);
    bad += !settings_get(&st, "window", v, sizeof v) || strcmp(v, "full");
    bad += !settings_get(&st, "frame-rate", v, sizeof v) || strcmp(v, "120");
    bad += !settings_get(&st, "depth-of-field", v, sizeof v) || strcmp(v, "off");
    bad += !settings_get(&st, "vsync", v, sizeof v) || strcmp(v, "off");
    bad += !settings_get(&st, "field-of-view", v, sizeof v) || strcmp(v, "130");
    bad += !settings_get(&st, "precompile-shaders", v, sizeof v) || strcmp(v, "off");
    bad += !settings_get(&st, "aspect", v, sizeof v) || strcmp(v, "32:9");
    bad += !settings_get(&st, "fxaa", v, sizeof v) || strcmp(v, "off");
    bad += !settings_get(&st, "bloom", v, sizeof v) || strcmp(v, "off");
    bad += !settings_get(&st, "bloom-strength", v, sizeof v) || strcmp(v, "50");
    bad += !settings_get(&st, "msaa", v, sizeof v) || strcmp(v, "8x");
    bad += !settings_get(&st, "dlss", v, sizeof v) || strcmp(v, "performance");
    bad += !settings_get(&st, "shadow-quality", v, sizeof v) || strcmp(v, "very-high");
    bad += !settings_get(&st, "shadow-softness", v, sizeof v) || strcmp(v, "very-soft");
    bad += !settings_get(&st, "hud-layout", v, sizeof v) || strcmp(v, "edges");
    bad += !settings_get(&st, "hud", v, sizeof v) || strcmp(v, "off");
    bad += !settings_get(&st, "hdr", v, sizeof v) || strcmp(v, "on");
    bad += !settings_get(&st, "hdr-peak-nits", v, sizeof v) || strcmp(v, "10000");
    bad += !settings_get(&st, "hdr-paper-white", v, sizeof v) || strcmp(v, "250");
    bad += !settings_get(&st, "stereo", v, sizeof v) || strcmp(v, "leia");
    bad += !settings_get(&st, "stereo-depth", v, sizeof v) || strcmp(v, "37");
    bad += !settings_get(&st, "stereo-convergence", v, sizeof v) || strcmp(v, "100");
    bad += !settings_get(&st, "volume", v, sizeof v) || strcmp(v, "80");
    bad += !settings_get(&st, "bind-A", v, sizeof v) || strcmp(v, "JUMP");
    {
        int windows = 0;
        for (int i = 0; i < st.n; i++) windows += !strncmp(st.line[i], "window=", 7);
        bad += windows != 1;
    }
    choice_from(&st, &c);
    bad += !c.full || c.rate != 2 || c.dof || c.vsync || c.fov != 5 || c.precompile || c.aspect != 4 || c.fxaa || c.bloom || c.shq != 2 || c.shs != 3;
    bad += c.hudl != 1 || c.hud || !c.hdr || c.peak != 10000 || c.paper != 250 || c.bls != 1 || c.msa != 3 || c.dls != 4;
    bad += c.st != 3 || c.depth != 37 || c.conv != 100;
    fprintf(o, "window sizes offered: %d; full-screen modes: %d (desktop %dx%d %d Hz)\n", g_nwin, g_nfull, g_desk_w, g_desk_h, g_desk_hz);
    command_line(cmd, sizeof cmd / sizeof cmd[0]);
    fprintf(o, "start: %ls\nmissing: %ls\n", cmd, missing() ? missing() : L"nothing");
    fprintf(o, "%s\n", bad ? "FAILED" : "passed");
    settings_free(&st);
    DeleteFileW(path);
    fclose(o);
    return bad ? 1 : 0;
}

/* --precompile-check: the pass as Play runs it, each count it read written down */
static void compile_seen_file(long done, long total, void *ctx) { fprintf((FILE *)ctx, "seen: %ld of %ld\n", done, total); }
static int precompile_check(const wchar_t *out)
{
    FILE *o = NULL;
    int code;
    DWORD t0 = GetTickCount();
    if (_wfopen_s(&o, out, L"w") || !o) return 2;
    code = run_compile(compile_seen_file, o);
    fprintf(o, "exit %d after %lu ms\n", code, (unsigned long)(GetTickCount() - t0));
    fclose(o);
    return code ? 1 : 0;
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, PWSTR cmdline, int show)
{
    int argc;
    wchar_t **argv = CommandLineToArgvW(GetCommandLineW(), &argc), *slash, path[MAX_PATH];
    MSG m;
    (void)prev, (void)cmdline;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    GetModuleFileNameW(NULL, g_root, MAX_PATH);
    if ((slash = wcsrchr(g_root, L'\\')) != NULL) *slash = 0;
    pick_layout();
    INITCOMMONCONTROLSEX icc = {sizeof icc, ICC_STANDARD_CLASSES | ICC_PROGRESS_CLASS | ICC_BAR_CLASSES};
    InitCommonControlsEx(&icc);
    list_sizes();
    if (argc >= 3 && !wcscmp(argv[1], L"--selftest")) return selftest(argv[2]);
    if (argc >= 3 && !wcscmp(argv[1], L"--precompile-check")) return precompile_check(argv[2]);
    settings_path(path);
    settings_read(&g_settings, path);
    choice_from(&g_settings, &g_choice);
    if (argc >= 3 && !wcscmp(argv[1], L"--snapshot")) return snapshot(inst, argv[2]);
    if (!make_window(inst)) return 1;
    center(g_wnd);
    ShowWindow(g_wnd, show);
    while (GetMessageW(&m, NULL, 0, 0) > 0)
        if (!IsDialogMessageW(g_wnd, &m)) {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
    settings_free(&g_settings);
    return 0;
}
