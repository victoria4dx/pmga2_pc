/* The launcher's settings: data\settings.txt (key=value lines, the file the game's menus write, read at each start) and the table of the ones
 * offered. A key's line is replaced where it stands; every other line and comment stays as it was, and a setting the player has not touched and
 * the file does not name is not written, so the game's own default keeps applying.
 *
 * The keys are the port's: window and fullscreen-mode (port/base host_window.cpp, host_resolution.cpp), the Xbox 360 kit's options
 * (console_x360.c), the base's (present_aspect.c, present_hdr.c, present_stereo.c, haptics.c, host_settings.cpp) and the game's (xb_cheats_pm.c). The
 * cheats, the key bindings and the speed keys are in the game's own PC Settings only.
 *
 * Nearest existing: DecompPipeline port/base/settings_pages.cpp - the same settings inside the running game; it changes live values there. */
#include "launcher.h"
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

const wchar_t *const k_page_name[PAGES] = {L"Display", L"Graphics", L"HDR", L"3D", L"Sound", L"Controller"};

#define LIST(name, ...) static const wchar_t *const name##_label[] = {__VA_ARGS__}
#define WORDS(name, ...) static const char *const name##_word[] = {__VA_ARGS__}
LIST(k_display, L"Window", L"Full screen");
LIST(k_aspect, L"Fit the resolution", L"4:3", L"16:9 (original)", L"21:9", L"32:9");
WORDS(k_aspect, "fit", "4:3", "16:9", "21:9", "32:9");
LIST(k_rate, L"30 (original)", L"60", L"120", L"Unlimited");
WORDS(k_rate, "30", "60", "120", "unlimited");
LIST(k_fov, L"80%", L"90%", L"100% (original)", L"110%", L"120%", L"130%", L"140%", L"150%");
WORDS(k_fov, "80", "90", "100", "110", "120", "130", "140", "150");
LIST(k_msaa, L"Off", L"2x", L"4x", L"8x");
WORDS(k_msaa, "off", "2x", "4x", "8x");
LIST(k_dlss, L"Off", L"DLAA (full resolution)", L"Quality", L"Balanced", L"Performance", L"Ultra performance");
WORDS(k_dlss, "off", "dlaa", "quality", "balanced", "performance", "ultra");
LIST(k_shq, L"Original", L"High (2x)", L"Very high (4x)");
WORDS(k_shq, "original", "high", "very-high");
LIST(k_shs, L"Original", L"Softer (1.5x)", L"Soft (2x)", L"Very soft (3x)");
WORDS(k_shs, "original", "softer", "soft", "very-soft");
LIST(k_bls, L"25%", L"50%", L"75%", L"100% (original)");
WORDS(k_bls, "25", "50", "75", "100");
LIST(k_hudl, L"Centred 16:9 (original)", L"At the screen's edges");
WORDS(k_hudl, "centred", "edges");
LIST(k_st, L"Off", L"Side by side", L"Over and under", L"Leia SR display");
WORDS(k_st, "off", "sbs", "ou", "leia");
LIST(k_act, L"As the display has it", L"Off", L"Static", L"Dynamic");
WORDS(k_act, "auto", "off", "static", "dynamic");
LIST(k_con, L"50%", L"55%", L"60%", L"65%", L"70%", L"75%", L"80%", L"85%", L"90%", L"95%", L"100% (the display's own)");
WORDS(k_con, "50", "55", "60", "65", "70", "75", "80", "85", "90", "95", "100");
LIST(k_spk, L"Automatic", L"Stereo", L"Four speakers", L"5.1", L"7.1");
WORDS(k_spk, "auto", "stereo", "quad", "5.1", "7.1");
LIST(k_sub, L"Off", L"Low", L"Normal", L"High");
WORDS(k_sub, "off", "low", "normal", "high");
LIST(k_vib, L"25%", L"50%", L"75%", L"100%", L"150%");
WORDS(k_vib, "25", "50", "75", "100", "150");
LIST(k_trig, L"Off", L"Light", L"Medium", L"Strong", L"Full");
WORDS(k_trig, "off", "light", "medium", "strong", "full");

#define CHOICE(name) name##_label, name##_word, (int)(sizeof name##_word / sizeof name##_word[0])
#define NO_CHOICE NULL, NULL, 0
#define NO_NUMBER 0, 0, 0, NULL
#define ALWAYS NULL, 0u
#define ON 2u          /* a check's value 1 */
#define NOT_FIRST ~1u  /* a choice's any value but the first */
const Option k_option[] = {
    {PAGE_DISPLAY, KIND_DISPLAY, "window", L"Display mode", NULL, k_display_label, NULL, 2, 1, NO_NUMBER, ALWAYS},
    {PAGE_DISPLAY, KIND_RESOLUTION, "fullscreen-mode", L"Resolution", L"The game is drawn at this size", NO_CHOICE, 0, NO_NUMBER, ALWAYS},
    {PAGE_DISPLAY, KIND_CHOICE, "aspect", L"Aspect ratio", L"A wider shape shows more to the sides", CHOICE(k_aspect), 0, NO_NUMBER, ALWAYS},
    {PAGE_DISPLAY, KIND_CHOICE, "frame-rate", L"Frame rate", L"The game's speed stays the same", CHOICE(k_rate), 1, NO_NUMBER, ALWAYS},
    {PAGE_DISPLAY, KIND_CHECK, "even-step", L"Even game step", L"Steadier motion at the unlimited rate", NO_CHOICE, 1, NO_NUMBER, "frame-rate", 8u},
    {PAGE_DISPLAY, KIND_CHECK, "vsync", L"Vertical sync", NULL, NO_CHOICE, 0, NO_NUMBER, ALWAYS},
    {PAGE_DISPLAY, KIND_CHECK, "fps-counter", L"Frame rate counter", NULL, NO_CHOICE, 0, NO_NUMBER, ALWAYS},

    {PAGE_GRAPHICS, KIND_CHOICE, "field-of-view", L"Field of view", NULL, CHOICE(k_fov), 2, NO_NUMBER, ALWAYS},
    {PAGE_GRAPHICS, KIND_CHOICE, "dlss", L"NVIDIA DLSS", L"Needs an RTX graphics card and nvngx_dlss.dll", CHOICE(k_dlss), 0, NO_NUMBER, ALWAYS},
    {PAGE_GRAPHICS, KIND_CHOICE, "msaa", L"MSAA", L"Smooth edges, the sharpest way", CHOICE(k_msaa), 0, NO_NUMBER, ALWAYS},
    {PAGE_GRAPHICS, KIND_CHECK, "fxaa", L"FXAA", L"The game's own edge smoothing", NO_CHOICE, 1, NO_NUMBER, ALWAYS},
    {PAGE_GRAPHICS, KIND_CHOICE, "shadow-quality", L"Shadow quality", NULL, CHOICE(k_shq), 0, NO_NUMBER, ALWAYS},
    {PAGE_GRAPHICS, KIND_CHOICE, "shadow-softness", L"Shadow softness", NULL, CHOICE(k_shs), 0, NO_NUMBER, ALWAYS},
    {PAGE_GRAPHICS, KIND_CHECK, "bloom", L"Bloom", NULL, NO_CHOICE, 1, NO_NUMBER, ALWAYS},
    {PAGE_GRAPHICS, KIND_CHOICE, "bloom-strength", L"Bloom strength", NULL, CHOICE(k_bls), 3, NO_NUMBER, "bloom", ON},
    {PAGE_GRAPHICS, KIND_CHECK, "depth-of-field", L"Depth of field", NULL, NO_CHOICE, 1, NO_NUMBER, ALWAYS},
    {PAGE_GRAPHICS, KIND_CHECK, "hud", L"Show the HUD", L"Hearts, lives, score and pellets", NO_CHOICE, 1, NO_NUMBER, ALWAYS},
    {PAGE_GRAPHICS, KIND_CHOICE, "hud-layout", L"HUD layout", NULL, CHOICE(k_hudl), 0, NO_NUMBER, "hud", ON},
    {PAGE_GRAPHICS, KIND_CHECK, "precompile-shaders", L"Prepare shaders before playing", L"None are made during play, so none can cause a stutter", NO_CHOICE, 1, NO_NUMBER, ALWAYS},

    {PAGE_HDR, KIND_CHECK, "hdr", L"HDR output", L"Needs HDR on for the display in Windows", NO_CHOICE, 0, NO_NUMBER, ALWAYS},
    {PAGE_HDR, KIND_NUMBER, "hdr-peak-nits", L"Peak brightness", L"The brightest your display can show", NO_CHOICE, 1000, 100, 10000, 10, L" nits", "hdr", ON},
    {PAGE_HDR, KIND_NUMBER, "hdr-paper-white", L"Paper white", L"How bright menus and mid-tones are", NO_CHOICE, 200, 80, 500, 1, L" nits", "hdr", ON},

    {PAGE_3D, KIND_CHOICE, "stereo", L"3D output", L"Side by side and over and under are for 3D televisions", CHOICE(k_st), 0, NO_NUMBER, ALWAYS},
    {PAGE_3D, KIND_NUMBER, "stereo-strength", L"Strength", L"How much everything stands out. In the game: Ctrl + Left, Right", NO_CHOICE, 50, 0, 100, 1, L"%", "stereo", NOT_FIRST},
    {PAGE_3D, KIND_NUMBER, "stereo-depth", L"Depth", L"How far back the background goes. In the game: Ctrl + Up, Down", NO_CHOICE, 50, 0, 100, 1, L"%", "stereo", NOT_FIRST},
    {PAGE_3D, KIND_CHECK, "stereo-auto-convergence", L"Automatic convergence", L"Keeps the main subject at the screen as the camera moves", NO_CHOICE, 0, NO_NUMBER, "stereo", NOT_FIRST},
    {PAGE_3D, KIND_NUMBER, "stereo-convergence", L"Convergence", L"How far away the screen is. In the game: Alt + Up, Down", NO_CHOICE, 50, 0, 100, 1, L"", "stereo", NOT_FIRST},
    {PAGE_3D, KIND_NUMBER, "stereo-hud-depth", L"HUD distance", L"How far it floats before the screen. In the game: Alt + Left, Right", NO_CHOICE, 0, 0, 100, 1, L"%", "stereo", NOT_FIRST},
    {PAGE_3D, KIND_CHOICE, "stereo-act", L"Anti-ghosting", L"Leia SR displays only", CHOICE(k_act), 0, NO_NUMBER, "stereo", 8u},
    {PAGE_3D, KIND_CHOICE, "stereo-contrast", L"Contrast", L"Leia SR displays only. Less gives anti-ghosting more room", CHOICE(k_con), 10, NO_NUMBER, "stereo", 8u},

    {PAGE_SOUND, KIND_NUMBER, "volume", L"Volume", NULL, NO_CHOICE, 100, 0, 100, 1, L"%", ALWAYS},
    {PAGE_SOUND, KIND_CHOICE, "speakers", L"Speakers", L"Automatic asks the sound device", CHOICE(k_spk), 0, NO_NUMBER, ALWAYS},
    {PAGE_SOUND, KIND_CHECK, "surround-mix", L"Fuller surround mix", L"With four speakers or more", NO_CHOICE, 1, NO_NUMBER, "speakers", ~2u},
    {PAGE_SOUND, KIND_CHOICE, "subwoofer", L"Subwoofer level", L"With 5.1 or 7.1 speakers", CHOICE(k_sub), 2, NO_NUMBER, "speakers", ~6u},
    {PAGE_SOUND, KIND_CHECK, "mute-unfocused", L"Mute in the background", NULL, NO_CHOICE, 0, NO_NUMBER, ALWAYS},

    {PAGE_PAD, KIND_CHECK, "rumble", L"Vibration", NULL, NO_CHOICE, 1, NO_NUMBER, ALWAYS},
    {PAGE_PAD, KIND_CHOICE, "vibration-strength", L"Vibration strength", NULL, CHOICE(k_vib), 3, NO_NUMBER, "rumble", ON},
    {PAGE_PAD, KIND_CHECK, "haptic-events", L"Feel hits, shots and landings", NULL, NO_CHOICE, 1, NO_NUMBER, "rumble", ON},
    {PAGE_PAD, KIND_CHECK, "hd-haptics", L"HD rumble", L"DualSense, Flydigi Apex 5 and Switch Pro", NO_CHOICE, 1, NO_NUMBER, "rumble", ON},
    {PAGE_PAD, KIND_CHOICE, "trigger-effects", L"Trigger effects", L"Resistance and vibration in the triggers", CHOICE(k_trig), 4, NO_NUMBER, "rumble", ON},
    {PAGE_PAD, KIND_CHECK, "trigger-shoot", L"Shoot with the triggers", L"In the flying levels", NO_CHOICE, 1, NO_NUMBER, ALWAYS},
};
const int k_options = (int)(sizeof k_option / sizeof k_option[0]);
#define MAX_OPTIONS 64
static int s_value[MAX_OPTIONS], s_loaded[MAX_OPTIONS], s_in_file[MAX_OPTIONS];

/* ---- the file ---- */
#define MAX_LINES 512
static struct { char *line[MAX_LINES]; int n; } s_file;

static void trim(char *s)
{
    char *b = s, *e;
    while (*b == ' ' || *b == '\t') b++;
    memmove(s, b, strlen(b) + 1);
    e = s + strlen(s);
    while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n')) *--e = 0;
}

static void file_drop(void)
{
    for (int i = 0; i < s_file.n; i++) free(s_file.line[i]);
    s_file.n = 0;
}

static void file_read(const wchar_t *path)
{
    FILE *f = NULL;
    char buf[1024];
    file_drop();
    if (_wfopen_s(&f, path, L"rb") || !f) return;
    while (s_file.n < MAX_LINES && fgets(buf, sizeof buf, f)) {
        size_t k = strlen(buf);
        while (k && (buf[k - 1] == '\n' || buf[k - 1] == '\r')) buf[--k] = 0;
        s_file.line[s_file.n++] = _strdup(buf);
    }
    fclose(f);
}

static int line_is(int i, const char *key, char *value, size_t cap)   /* line i sets key; its value */
{
    char text[1024], *eq, *hash;
    strncpy_s(text, sizeof text, s_file.line[i], _TRUNCATE);
    if ((hash = strchr(text, '#')) != NULL) *hash = 0;
    if (!(eq = strchr(text, '='))) return 0;
    *eq = 0;
    trim(text);
    if (strcmp(text, key)) return 0;
    trim(eq + 1);
    if (value) strncpy_s(value, cap, eq + 1, _TRUNCATE);
    return 1;
}

static int file_get(const char *key, char *out, size_t cap)   /* the last line that sets it, as the game reads them */
{
    int found = 0;
    for (int i = 0; i < s_file.n; i++) found |= line_is(i, key, out, cap);
    return found;
}

/* The key's first line is replaced where it stands and later ones dropped, or a line is added (the game's own rule, host_settings.cpp) */
static void file_set(const char *key, const char *value)
{
    char line[256];
    int at = -1;
    sprintf_s(line, sizeof line, "%s=%s", key, value);
    for (int i = 0; i < s_file.n; i++) {
        if (!line_is(i, key, NULL, 0)) continue;
        free(s_file.line[i]);
        if (at < 0) s_file.line[at = i] = _strdup(line);
        else {
            memmove(&s_file.line[i], &s_file.line[i + 1], sizeof s_file.line[0] * (size_t)(s_file.n - i - 1));
            s_file.n--, i--;
        }
    }
    if (at < 0 && s_file.n < MAX_LINES) s_file.line[s_file.n++] = _strdup(line);
}

static int file_write(const wchar_t *path)   /* to FILE.new and moved over FILE, so a failed write never leaves half a file */
{
    wchar_t tmp[MAX_PATH + 8];
    FILE *f = NULL;
    swprintf_s(tmp, MAX_PATH + 8, L"%s.new", path);
    if (_wfopen_s(&f, tmp, L"wb") || !f) return 0;
    for (int i = 0; i < s_file.n; i++) fprintf(f, "%s\n", s_file.line[i]);
    if (fclose(f)) return 0;
    return MoveFileExW(tmp, path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
}

/* ---- the display's sizes ---- */
typedef struct Size { int w, h, hz; } Size;
#define MAX_SIZES 64
static Size s_win[MAX_SIZES], s_full[MAX_SIZES];   /* the window sizes offered (0x0: fit to the screen), the full-screen modes (0x0: the desktop's) */
static int s_nwin, s_nfull, s_desk_w, s_desk_h, s_desk_hz;
static int s_win_at, s_full_at;                    /* the resolution chosen in each display mode */
static int s_win_was, s_full_was;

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
    if (!x->w || !y->w) return !x->w ? -1 : 1;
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
    s_desk_w = (int)dm.dmPelsWidth, s_desk_h = (int)dm.dmPelsHeight, s_desk_hz = (int)dm.dmDisplayFrequency;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    s_nwin = s_nfull = 0;
    add_size(s_win, &s_nwin, 0, 0, 0);
    for (size_t i = 0; i < sizeof std / sizeof std[0]; i++)   /* a window the work area holds (the title bar and the border need a little more) */
        if (std[i][0] < work.right - work.left && std[i][1] < work.bottom - work.top) add_size(s_win, &s_nwin, std[i][0], std[i][1], 0);
    add_size(s_full, &s_nfull, 0, 0, 0);
    for (DWORD k = 0; EnumDisplaySettingsW(NULL, k, &dm); k++)
        if (dm.dmBitsPerPel >= 32 && dm.dmPelsWidth >= 1024 && dm.dmPelsHeight >= 576)
            add_size(s_full, &s_nfull, (int)dm.dmPelsWidth, (int)dm.dmPelsHeight, (int)dm.dmDisplayFrequency);
    qsort(s_win, (size_t)s_nwin, sizeof s_win[0], by_area_desc);
    qsort(s_full, (size_t)s_nfull, sizeof s_full[0], by_area_desc);
}

static int find_size(const Size *list, int n, int w, int h)
{
    for (int i = 0; i < n; i++)
        if (list[i].w == w && list[i].h == h) return i;
    return -1;
}

/* ---- the values ---- */
static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

int option_named(const char *key)
{
    for (int i = 0; i < k_options; i++)
        if (!strcmp(k_option[i].key, key)) return i;
    return -1;
}

static int full(void) { return s_value[0]; }   /* k_option[0] is the display mode */

int value_of(int o) { return k_option[o].kind == KIND_RESOLUTION ? (full() ? s_full_at : s_win_at) : s_value[o]; }

int value_count(int o) { return k_option[o].kind == KIND_RESOLUTION ? (full() ? s_nfull : s_nwin) : k_option[o].kind == KIND_CHECK ? 2 : k_option[o].n; }

void value_set(int o, int v)
{
    const Option *p = &k_option[o];
    if (p->kind == KIND_NUMBER) s_value[o] = clampi(v, p->lo, p->hi);
    else {
        v = clampi(v, 0, value_count(o) - 1);
        if (p->kind != KIND_RESOLUTION) s_value[o] = v;
        else if (full()) s_full_at = v;
        else s_win_at = v;
    }
}

void value_text(int o, int v, wchar_t *out, size_t cap)
{
    const Option *p = &k_option[o];
    if (p->kind == KIND_NUMBER) swprintf_s(out, cap, L"%d%s", v, p->unit);
    else if (p->kind == KIND_CHECK) wcscpy_s(out, cap, v ? L"On" : L"Off");
    else if (p->kind != KIND_RESOLUTION) wcscpy_s(out, cap, p->label[clampi(v, 0, p->n - 1)]);
    else {
        const Size *s = full() ? &s_full[clampi(v, 0, s_nfull - 1)] : &s_win[clampi(v, 0, s_nwin - 1)];
        if (!s->w && full()) swprintf_s(out, cap, L"Desktop (%d x %d, %d Hz)", s_desk_w, s_desk_h, s_desk_hz);
        else if (!s->w) wcscpy_s(out, cap, L"Fit to the screen");
        else if (full()) swprintf_s(out, cap, L"%d x %d, %d Hz", s->w, s->h, s->hz);
        else swprintf_s(out, cap, L"%d x %d", s->w, s->h);
    }
}

int option_usable(int o)
{
    int n = k_option[o].needs ? option_named(k_option[o].needs) : -1;
    return n < 0 || (k_option[o].needs_values >> value_of(n) & 1u);
}

/* What the file says, with the game's own defaults where it says nothing: full screen at the desktop's mode, 60 frames a second */
void settings_load(const wchar_t *path)
{
    char v[256];
    int w, h, i;
    file_read(path);
    list_sizes();
    s_win_at = s_full_at = 0;
    for (int o = 0; o < k_options; o++) {
        const Option *p = &k_option[o];
        s_value[o] = p->def;
        if (!(s_in_file[o] = file_get(p->key, v, sizeof v))) continue;
        if (p->kind == KIND_CHECK) s_value[o] = !strcmp(v, "on") || !strcmp(v, "1") || (strcmp(v, "off") && strcmp(v, "0") && p->def);
        else if (p->kind == KIND_NUMBER) s_value[o] = clampi(atoi(v), p->lo, p->hi);
        else if (p->kind == KIND_CHOICE) {
            for (i = 0; i < p->n; i++)
                if (!strcmp(v, p->word[i])) s_value[o] = i;
        } else if (p->kind == KIND_DISPLAY) {
            s_value[o] = !strcmp(v, "full");
            if (!s_value[o] && sscanf_s(v, "%dx%d", &w, &h) == 2 && w > 16 && h > 16) {
                if ((i = find_size(s_win, s_nwin, w, h)) < 0) {   /* a size the player made by dragging the window: kept */
                    add_size(s_win, &s_nwin, w, h, 0);
                    qsort(s_win, (size_t)s_nwin, sizeof s_win[0], by_area_desc);
                    i = find_size(s_win, s_nwin, w, h);
                }
                s_win_at = i < 0 ? 0 : i;
            }
        } else if (strcmp(v, "desktop") && sscanf_s(v, "%dx%d", &w, &h) == 2 && (i = find_size(s_full, s_nfull, w, h)) >= 0) s_full_at = i;
    }
    memcpy(s_loaded, s_value, sizeof s_loaded);
    s_win_was = s_win_at, s_full_was = s_full_at;
}

int settings_changed(void) { return memcmp(s_loaded, s_value, sizeof(int) * (size_t)k_options) || s_win_was != s_win_at || s_full_was != s_full_at; }

int settings_save(const wchar_t *path)
{
    char v[64];
    for (int o = 0; o < k_options; o++) {
        const Option *p = &k_option[o];
        const Size *s = &s_win[s_win_at], *m = &s_full[s_full_at];
        if (p->kind == KIND_DISPLAY) {
            if (s_value[o] == s_loaded[o] && s_win_was == s_win_at) continue;
            if (full()) strcpy_s(v, sizeof v, "full");
            else if (!s->w) strcpy_s(v, sizeof v, "fit");
            else sprintf_s(v, sizeof v, "%dx%d", s->w, s->h);
        } else if (p->kind == KIND_RESOLUTION) {
            if (s_full_was == s_full_at) continue;
            if (!m->w) strcpy_s(v, sizeof v, "desktop");
            else sprintf_s(v, sizeof v, "%dx%d@%d.00", m->w, m->h, m->hz);
        } else if (s_value[o] == s_loaded[o]) continue;   /* as the file has it, or says nothing of it */
        else if (p->kind == KIND_CHECK) strcpy_s(v, sizeof v, s_value[o] ? "on" : "off");
        else if (p->kind == KIND_NUMBER) sprintf_s(v, sizeof v, "%d", s_value[o]);
        else strcpy_s(v, sizeof v, p->word[s_value[o]]);
        file_set(p->key, v);
    }
    if (!file_write(path)) return 0;
    memcpy(s_loaded, s_value, sizeof s_loaded);
    s_win_was = s_win_at, s_full_was = s_full_at;
    return 1;
}

/* A file with other lines, a comment and a key set twice, read; every setting changed, written and read back */
int settings_selftest(FILE *o)
{
    wchar_t dir[MAX_PATH], path[MAX_PATH], text[96];
    FILE *f = NULL;
    char v[256];
    int bad = 0, want[MAX_OPTIONS], windows = 0;
    GetTempPathW(MAX_PATH, dir);
    swprintf_s(path, MAX_PATH, L"%spmga2_launcher_selftest.txt", dir);
#define CHECK(what) do { if (!(what)) bad++, fprintf(o, "FAULT: %s\n", #what); } while (0)
#define VALUE(key) value_of(option_named(key))
    CHECK(k_options <= MAX_OPTIONS);
    for (int i = 0; i < k_options; i++) {
        const Option *p = &k_option[i];
        CHECK(option_named(p->key) == i);
        CHECK(!p->needs || option_named(p->needs) >= 0);
        CHECK(p->kind != KIND_NUMBER || (p->def >= p->lo && p->def <= p->hi && p->step > 0));
    }
    _wfopen_s(&f, path, L"wb");
    if (!f) return 1;
    fputs("# a comment\nvolume=80\nwindow=1600x900\nvsync=on # the player's\nbind-A=JUMP\nwindow=fit\nfield-of-view=95\n", f);
    fclose(f);
    settings_load(path);
    CHECK(VALUE("window") == 0 && s_win[s_win_at].w == 0);   /* the last line wins: fit */
    CHECK(VALUE("vsync") == 1 && VALUE("volume") == 80 && VALUE("frame-rate") == 1 && VALUE("field-of-view") == 2);
    CHECK(!settings_changed());
    CHECK(settings_save(path));
    settings_load(path);
    CHECK(s_file.n == 7);                                     /* nothing touched: not a line more or less, a value unknown here kept */
    CHECK(file_get("field-of-view", v, sizeof v) && !strcmp(v, "95"));
    for (int i = 0; i < k_options; i++) {
        const Option *p = &k_option[i];
        if (p->kind == KIND_RESOLUTION) { want[i] = 0; continue; }
        value_set(i, want[i] = p->kind == KIND_NUMBER ? (value_of(i) == p->lo ? p->hi : p->lo) : (value_of(i) + 1) % value_count(i));
    }
    value_set(1, value_count(1) > 1 ? 1 : 0), want[1] = value_of(1);
    CHECK(settings_changed());
    CHECK(settings_save(path) && !settings_changed());
    settings_load(path);
    for (int i = 0; i < k_options; i++)
        if (value_of(i) != want[i]) bad++, fprintf(o, "FAULT: %s is %d, not %d\n", k_option[i].key, value_of(i), want[i]);
    for (int i = 0; i < s_file.n; i++) windows += line_is(i, "window", NULL, 0), fprintf(o, "  %s\n", s_file.line[i]);
    CHECK(windows == 1);
    CHECK(file_get("bind-A", v, sizeof v) && !strcmp(v, "JUMP"));
    CHECK(file_get("window", v, sizeof v) && !strcmp(v, "full"));
    value_set(option_named("hdr-peak-nits"), 20000);
    CHECK(VALUE("hdr-peak-nits") == 10000);
    value_set(option_named("stereo"), 1);
    CHECK(option_usable(option_named("stereo-depth")) && !option_usable(option_named("stereo-act")));
    value_set(option_named("stereo"), 0);
    CHECK(!option_usable(option_named("stereo-depth")));
    value_text(1, value_of(1), text, 96);
    fprintf(o, "window sizes offered: %d; full-screen modes: %d (desktop %dx%d %d Hz); chosen \"%ls\"\n", s_nwin, s_nfull, s_desk_w, s_desk_h, s_desk_hz, text);
    DeleteFileW(path);
    return bad;
}
