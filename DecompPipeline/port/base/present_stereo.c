/* Stereoscopic 3D for every port (the user, 2026-12-07: "Add stereoscopic 3D support to the game by using a second camera view and fix shaders
 * that are broken in 3D mode. Include side-by-side, over/under, and support for Leia Simulated Reality displays (i.e. Samsung Odyssey 3D or Acer
 * SpatialLabs). Include a depth and convergence slider in the options menu").
 *
 * The base owns the choice and the numbers; a console kit that can draw the game a second time from a second camera says so (gfx_stereo_capable)
 * and draws each eye into its own half of the frame: the left eye into the left half (side by side) or the top half (over and under), squeezed
 * there at the frame's own shape, the way a 3D television or a Leia SR display takes it. The Xbox 360 kit does it per draw (runtime/xb_gpu_stereo.h):
 * every draw into the frame's targets is drawn twice, the second time into a twin of each target with the camera's picture shifted, and the passes
 * that rebuild a position from the screen are given matrices that undo the shift. Each eye's picture is shown 1 / (1 - its shift at infinity)
 * larger, cut at its half: the strip at its inner edge, which only the moved camera sees, lies outside the game's own view (its shadow maps
 * don't reach it), so it is not shown (3.4% larger at strength 50 and depth 50). A Leia SR display then weaves the side-by-side frame for the viewer's eyes
 * (present_sr.cpp). A console without a second eye leaves the entries greyed.
 *
 * Settings (Display menu, live; the launcher has the numbers as sliders with boxes):
 *   stereo=off|sbs|ou|leia       3D output: off, side by side, over and under, a Leia SR display (side by side, woven for the display's lens)
 *   stereo-strength=N            0 to 100 (default 50): how far apart the eyes are, so how much everything stands out, near and far. At 50, with the
 *                                depth at 50, a point at infinity is 3.25% of the picture's width apart between the eyes (each eye's picture
 *                                shifted 1.6%), at 100 twice that, at 0 none (a flat picture)
 *   stereo-depth=N               0 to 100 (default 50): how deep the picture goes behind the screen: the most the two pictures of the farthest thing
 *                                in view may lie apart, as a share of the strength's. Below 50 the eyes come closer together only where the view is
 *                                that deep, so a close-up keeps its relief while a distant skyline, whose ghosts are the worst on a
 *                                glasses-free display, is held nearer; above 50 every view is that much deeper. In open views it is what
 *                                the number was before 2026-12-23, when it was the only one
 *   stereo-convergence=N         0 to 100 (default 50): how far away the screen's plane is; nearer than it comes out of the screen, farther goes
 *                                behind it. N is a distance in the game's camera units, 0.5 x 2^(N / 10): 0 is 0.5, 50 is 16, 100 is 512
 *   stereo-hud-depth=N           0 to 100 (default 0): how far in front of the screen the HUD and the menus float; at 0 they lie at the screen, where
 *                                they have no ghosts. What belongs to a thing in the world (a crosshair) takes that thing's distance
 * These are whole numbers: an option of 101 choices each, which the menu shows in tens ("50 to 59" > "57"; host_menu_tagged.cpp), so the option's value is
 * the number. Ctrl and Alt with the arrows change them by 1 while the game runs (present_stereo_keys.c, 2026-12-14). --stereo-depth N and the
 * others are the same as the settings; a number out of range or with a fraction is taken to the nearest.
 *   stereo-act=auto|off|static|dynamic   (2026-12-23) a Leia SR display's own correction of crosstalk (one eye seeing a little of the other's
 *                                picture); auto leaves it as the display's software has it
 *   stereo-contrast=N            50 to 100 in fives (default 100, as the display's software has it): a Leia SR display's; less leaves that correction
 *                                room in the darkest and brightest parts, where it can take no light away or add none
 *   stereo-auto-convergence=on|off   (2026-12-20) the screen's plane follows what the camera sees, cutscenes and camera changes included (the Xbox 360
 *                                kit: runtime/xb_gpu_autoconv.h); stereo-convergence is then where the subject stands: 50 at the screen, higher
 *                                in front of it, lower behind it
 *
 * Nearest existing: present_hdr.c (HDR output: an option of the base's with numbers the launcher sets) - a file of its own for the
 * 400-line cap and because the eyes are their own subject. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "present.h"
#include "console.h"
#include "host.h"

static int g_capable;   /* a console that draws two eyes said so (gfx_stereo_capable) */
static int stereo_available(void) { return g_capable; }

static const char *const k_mode_labels[] = {"Off", "Side by side", "Over and under", "Leia SR display (Acer SpatialLabs, Samsung Odyssey 3D)"};
static const char *const k_mode_words[] = {"off", "sbs", "ou", "leia"};
#define TEN(F, t) F(t, "0"), F(t, "1"), F(t, "2"), F(t, "3"), F(t, "4"), F(t, "5"), F(t, "6"), F(t, "7"), F(t, "8"), F(t, "9")
#define WORD(t, n) t n
#define DEPTH(t, n) t "0 to " t "9% > " t n "%"
#define CONV(t, n) t "0 to " t "9 > " t n
#define DEPTH_0(t, n) "0 (flat) to 9% > " n "%"
#define CONV_0(t, n) "0 (nearest) to 9 > " n
#define DEPTH_90(t, n) "90 to 100% > 9" n "%"
#define CONV_90(t, n) "90 to 100 (farthest) > 9" n
#define TENS(F) TEN(F, "1"), TEN(F, "2"), TEN(F, "3"), TEN(F, "4"), TEN(F, "5"), TEN(F, "6"), TEN(F, "7"), TEN(F, "8")
static const char *const k_depth_labels[] = {TEN(DEPTH_0, ""), TENS(DEPTH), TEN(DEPTH_90, ""), "90 to 100% > 100%"};   /* a path: the tens' popup > the number */
static const char *const k_conv_labels[] = {TEN(CONV_0, ""), TENS(CONV), TEN(CONV_90, ""), "90 to 100 (farthest) > 100"};
#define HUD_0(t, n) "0 (at the screen) to 9 > " n "%"
#define HUD_90(t, n) "90 to 100% (nearest) > 9" n "%"
static const char *const k_hud_labels[] = {TEN(HUD_0, ""), TENS(DEPTH), TEN(HUD_90, ""), "90 to 100% (nearest) > 100%"};
static const char *const k_numbers[] = {TEN(WORD, ""), TENS(WORD), TEN(WORD, "9"), "100"};
#define NUMBERS 101u
#define DEPTH_DEFAULT 50
#define CONV_DEFAULT 50
#define STRENGTH_DEFAULT 50
static const char *const k_act_labels[] = {"As the display's software has it", "Off", "Static", "Dynamic"};
static const char *const k_act_words[] = {"auto", "off", "static", "dynamic"};
static const char *const k_contrast_labels[] = {"50%", "55%", "60%", "65%", "70%", "75%", "80%", "85%", "90%", "95%", "100% (as the display has it)"};
static const char *const k_contrast_words[] = {"50", "55", "60", "65", "70", "75", "80", "85", "90", "95", "100"};
typedef char k_numbers_are_101[sizeof k_numbers / sizeof k_numbers[0] == NUMBERS && sizeof k_depth_labels == sizeof k_numbers &&
                               sizeof k_conv_labels == sizeof k_numbers ? 1 : -1];

static const PortOption k_options[] = {
    {"stereo", "Display", "&3D output (stereoscopic)", PORT_MENU_CHOICE, k_mode_labels, k_mode_words, 4u, 0u, 0u, 0u, stereo_available},
    {"stereo-strength", "Display", "3D &strength: how much everything stands out (Ctrl+Right, Ctrl+Left)", PORT_MENU_CHOICE, k_depth_labels, k_numbers, NUMBERS, STRENGTH_DEFAULT, STRENGTH_DEFAULT, 0u, stereo_available},
    {"stereo-depth", "Display", "3D &depth: how far back the background goes (Ctrl+Up, Ctrl+Down)", PORT_MENU_CHOICE, k_depth_labels, k_numbers, NUMBERS, DEPTH_DEFAULT, DEPTH_DEFAULT, 0u, stereo_available},
    {"stereo-convergence", "Display", "3D &convergence: the screen's distance (Alt+Up, Alt+Down)", PORT_MENU_CHOICE, k_conv_labels, k_numbers, NUMBERS, CONV_DEFAULT, CONV_DEFAULT, 0u, stereo_available},
    {"stereo-auto-convergence", "Display", "3D &automatic convergence (follows the camera and cutscenes)", PORT_MENU_CHECK, NULL, NULL, 0u, 0u, 0u, 0u, stereo_available},
    {"stereo-hud-depth", "Display", "3D &HUD: how far in front of the screen (Alt+Right, Alt+Left)", PORT_MENU_CHOICE, k_hud_labels, k_numbers, NUMBERS, 0u, 0u, 0u, stereo_available},
    {"stereo-act", "Display", "3D anti-&ghosting (Leia SR displays)", PORT_MENU_CHOICE, k_act_labels, k_act_words, 4u, 0u, 0u, 0u, stereo_available},
    {"stereo-contrast", "Display", "3D c&ontrast (Leia SR displays: less leaves anti-ghosting more room)", PORT_MENU_CHOICE, k_contrast_labels, k_contrast_words, 11u, 10u, 10u, 0u, stereo_available},
};
const PortOptions port_stereo_options = {k_options, sizeof k_options / sizeof k_options[0]};   /* the base's own (game_options.c) */

/* the numbers a hotkey moves (present.h GFX_STEREO_...): their ids, names and defaults */
static const struct { const char *id, *name; int dflt; } k_num[4] = {
    {"stereo-depth", "depth", DEPTH_DEFAULT}, {"stereo-convergence", "convergence", CONV_DEFAULT},
    {"stereo-strength", "strength", STRENGTH_DEFAULT}, {"stereo-hud-depth", "HUD depth", 0}};
static int g_mode_was = -1;

static int number(int which)
{
    static int at[4] = {-1, -1, -1, -1};
    int v;
    which &= 3;
    if (at[which] < 0) at[which] = port_option_find(k_num[which].id);
    v = port_option_at(at[which]);
    return v < 0 ? k_num[which].dflt : v;
}

/* a number out of range or with a fraction (a hand-edited file): the nearest whole one, as the option takes it */
int gfx_stereo_option(const char *arg, const char *value)
{
    double v;
    int i;
    if (!value || strncmp(arg, "--stereo-", 9)) return 0;
    v = atof(value), v = v > 0.0 ? v < 100.0 ? v : 100.0 : 0.0;
    if (!strcmp(arg, "--stereo-contrast")) return port_options_option(arg, k_contrast_words[v > 50.0 ? (int)((v - 50.0) / 5.0 + 0.5) : 0]);
    for (i = 0; i < 4 && strcmp(arg + 2, k_num[i].id); i++) {}
    return i < 4 ? port_options_option(arg, k_numbers[(int)(v + 0.5)]) : 0;
}

/* the hotkeys' step (present_stereo_keys.c): the number after it, or -1 when it was at its end already */
int gfx_stereo_step(int which, int by)
{
    int was = number(which), v = was + by;
    char arg[32];
    v = v < 0 ? 0 : v > 100 ? 100 : v;
    if (v == was) return -1;
    snprintf(arg, sizeof arg, "--%s", k_num[which & 3].id);
    port_options_option(arg, k_numbers[v]);
    return v;
}

/* and its end: the number written to the settings */
void gfx_stereo_keep(int which)
{
    port_log("gfx: 3D %s %d (the hotkeys)\n", k_num[which & 3].name, number(which));
    port_setting_set(k_num[which & 3].id, k_numbers[number(which)]);
}

int gfx_stereo_auto(void)
{
    static int at = -1;
    if (at < 0) at = port_option_find("stereo-auto-convergence");
    return port_option_at(at) == 1;
}

void gfx_stereo_capable(int on) { g_capable = on; }

int gfx_stereo_mode(void)
{
    int m = g_capable ? port_option("stereo") : 0;
    m = m < 0 || m > 3 ? 0 : m;
    if (m != g_mode_was) {
        if (g_mode_was >= 0 || m) port_log("gfx: 3D output %s\n", m ? k_mode_labels[m] : "off");
        g_mode_was = m;
    }
    return m;
}

/* each eye's shift at infinity, in clip units (the eye's picture is 2 across), where the depth holds nothing back: 0.0325 at strength 50 and depth
 * 50, 1.6% of the width. Only the settings change it, so the present's crop goes by it and does not breathe with the view */
float gfx_stereo_separation(void)
{
    float deeper = (float)number(GFX_STEREO_DEPTH) / (float)DEPTH_DEFAULT;
    return (float)number(GFX_STEREO_STRENGTH) * 0.00065f * (deeper > 1.0f ? deeper : 1.0f);
}

/* the most each eye's shift may be for the farthest thing in view: the console brings the eyes closer together for it when it is less than the above */
float gfx_stereo_limit(void)
{
    return (float)number(GFX_STEREO_STRENGTH) * 0.00065f * (float)number(GFX_STEREO_DEPTH) / (float)DEPTH_DEFAULT;
}

/* how far in front of the screen the HUD floats, each eye's shift in clip units: at 100 as far as infinity lies behind it (depth 50) */
float gfx_stereo_hud(void)
{
    return (float)number(GFX_STEREO_STRENGTH) * 0.00065f * (float)number(GFX_STEREO_HUD) * 0.01f;
}

/* a Leia SR display's anti-crosstalk (0 as its software has it, 1 off, 2 static, 3 dynamic) and contrast (1 as its software has it) */
int gfx_stereo_act(void)
{
    int v = port_option("stereo-act");
    return v < 0 ? 0 : v;
}
float gfx_stereo_contrast(void)
{
    int v = port_option("stereo-contrast");
    return v < 0 ? 1.0f : 0.5f + 0.05f * (float)v;
}

/* the distance of the screen's plane, in the game's camera units */
float gfx_stereo_convergence(void)
{
    return 0.5f * powf(2.0f, (float)number(GFX_STEREO_CONVERGENCE) / 10.0f);
}

/* the numbers, 0 to 100, as the log names them */
void gfx_stereo_numbers(float *strength, float *depth, float *conv)
{
    if (strength) *strength = (float)number(GFX_STEREO_STRENGTH);
    if (depth) *depth = (float)number(GFX_STEREO_DEPTH);
    if (conv) *conv = (float)number(GFX_STEREO_CONVERGENCE);
}

/* An eye's part of the frame for a picture of shape ar (width over height): the frame's own letterboxed rectangle, halved across (side by side,
 * a Leia SR display) or down (over and under) into the eye's half. eye 0 left, 1 right; mode 0 is the whole rectangle */
void gfx_stereo_rect(int mode, int eye, float ar, float r[4])
{
    float w = (float)g_gfx.frame_w, h = w / ar;
    if (h > (float)g_gfx.frame_h) h = (float)g_gfx.frame_h, w = h * ar;
    r[0] = ((float)g_gfx.frame_w - w) * 0.5f, r[1] = ((float)g_gfx.frame_h - h) * 0.5f, r[2] = w, r[3] = h;
    if (mode == 1 || mode == 3) r[2] *= 0.5f, r[0] = r[0] * 0.5f + (float)eye * (float)g_gfx.frame_w * 0.5f;
    else if (mode == 2) r[3] *= 0.5f, r[1] = r[1] * 0.5f + (float)eye * (float)g_gfx.frame_h * 0.5f;
}
