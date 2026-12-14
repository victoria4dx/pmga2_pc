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
 * don't reach it), so it is not shown (3.3% larger at depth 50). A Leia SR display then weaves the side-by-side frame for the viewer's eyes
 * (present_sr.cpp). A console without a second eye leaves the entries greyed.
 *
 * Settings (Display menu, live; the launcher has the numbers as sliders with boxes):
 *   stereo=off|sbs|ou|leia       3D output: off, side by side, over and under, a Leia SR display (side by side, woven for the display's lens)
 *   stereo-depth=N               0 to 100 (default 50): the eyes' separation. At 100 a point at infinity is 6.5% of the picture's width apart
 *                                between the eyes (each eye's picture shifted 3.25% of its width), at 50 half that, at 0 none (a flat picture)
 *   stereo-convergence=N         0 to 100 (default 50): how far away the screen's plane is; nearer than it comes out of the screen, farther goes
 *                                behind it. N is a distance in the game's camera units, 0.5 x 2^(N / 10): 0 is 0.5, 50 is 16, 100 is 512
 * The menu's entries take steps of 10; a number the launcher or the command line gave in between is kept (the nearest step is ticked) until a step
 * is picked. --stereo-depth N and --stereo-convergence N are the same as the settings, read again whenever the settings file changes.
 *
 * Nearest existing: present_hdr.c (HDR output: an option of the base's with numbers the launcher sets, read the same way) - a file of its own for the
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
static const char *const k_depth_labels[] = {"0% (flat)", "10%", "20%", "30%", "40%", "50%", "60%", "70%", "80%", "90%", "100%"};
static const char *const k_conv_labels[] = {"0 (nearest)", "10", "20", "30", "40", "50", "60", "70", "80", "90", "100 (farthest)"};
static const char *const k_steps[] = {"0", "10", "20", "30", "40", "50", "60", "70", "80", "90", "100"};
#define DEPTH_DEFAULT 50
#define CONV_DEFAULT 50

static const PortOption k_options[] = {
    {"stereo", "Display", "&3D output (stereoscopic)", PORT_MENU_CHOICE, k_mode_labels, k_mode_words, 4u, 0u, 0u, 0u, stereo_available},
    {"stereo-depth", "Display", "3D &depth (the launcher has a slider)", PORT_MENU_CHOICE, k_depth_labels, k_steps, 11u, DEPTH_DEFAULT / 10, DEPTH_DEFAULT / 10, 0u, stereo_available},
    {"stereo-convergence", "Display", "3D &convergence (the screen's distance)", PORT_MENU_CHOICE, k_conv_labels, k_steps, 11u, CONV_DEFAULT / 10, CONV_DEFAULT / 10, 0u, stereo_available},
};
const PortOptions port_stereo_options = {k_options, 3u};   /* the base's own (game_options.c) */

static float g_depth = DEPTH_DEFAULT, g_conv = CONV_DEFAULT;   /* 0..100 */
static int g_depth_set, g_conv_set;       /* a number given on the command line: kept over the settings file's */
static int g_depth_ix = -2, g_conv_ix = -2;   /* the menu's step when the number was last taken from it (-2: not yet) */
static unsigned g_seen_changes = ~0u;
static int g_mode_was = -1;

static float clamp100(float v) { return v < 0.0f ? 0.0f : v > 100.0f ? 100.0f : v; }

/* the menu ticks the step nearest a number given in between (port_options_option takes the step's word) */
static void tick_nearest(const char *flag, float v)
{
    int i = (int)floorf(clamp100(v) / 10.0f + 0.5f);
    port_options_option(flag, k_steps[i]);
}

int gfx_stereo_option(const char *arg, const char *value)
{
    if (!value) return 0;
    if (!strcmp(arg, "--stereo-depth")) return g_depth = clamp100((float)atof(value)), g_depth_set = 1, tick_nearest(arg, g_depth), 2;
    if (!strcmp(arg, "--stereo-convergence")) return g_conv = clamp100((float)atof(value)), g_conv_set = 1, tick_nearest(arg, g_conv), 2;
    return 0;
}

/* the settings file's numbers, again whenever it changed (the launcher, or a hand edit while the game runs) */
static void read_numbers(void)
{
    char path[1024], line[256];
    const char *f;
    FILE *in;
    if (port_settings_changes() == g_seen_changes) return;
    g_seen_changes = port_settings_changes();
    f = port_settings_file();
    if (!f || !*f) return;
    snprintf(path, sizeof path, "%s", f);
    if (fopen_s(&in, path, "r") || !in) return;
    while (fgets(line, sizeof line, in)) {
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        if (!strcmp(line, "stereo-depth") && !g_depth_set) g_depth = clamp100((float)atof(eq + 1));
        if (!strcmp(line, "stereo-convergence") && !g_conv_set) g_conv = clamp100((float)atof(eq + 1));
    }
    fclose(in);
}

/* a step picked in the menu: its number (a number given in between stays until then) */
static void follow_menu(const char *id, int *seen, float *v)
{
    int ix = port_option(id);
    if (ix < 0) return;
    if (*seen == -2) *seen = ix;   /* the first look: the menu shows the number's nearest step, or the default */
    else if (ix != *seen) *seen = ix, *v = (float)(ix * 10);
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

/* each eye's shift at infinity, in clip units (the eye's picture is 2 across): 0.065 at 100, 3.25% of the width */
float gfx_stereo_separation(void)
{
    read_numbers();
    follow_menu("stereo-depth", &g_depth_ix, &g_depth);
    return g_depth * 0.00065f;
}

/* the distance of the screen's plane, in the game's camera units */
float gfx_stereo_convergence(void)
{
    read_numbers();
    follow_menu("stereo-convergence", &g_conv_ix, &g_conv);
    return 0.5f * powf(2.0f, g_conv / 10.0f);
}

/* the numbers as the log and the launcher name them */
void gfx_stereo_numbers(float *depth, float *conv)
{
    if (depth) *depth = g_depth;
    if (conv) *conv = g_conv;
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
