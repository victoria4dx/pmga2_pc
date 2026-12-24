/* The Xbox 360 kit's side of the port base (base/console.h): the identity, guest memory for the scene dump, the pad as the
 * game reads it and the few hooks the base calls into the machine through. The rest of the machine is the other xb_*.c files.
 *
 * Nearest existing: saturn/console_sat.c (the same interface for a console with a CPU frame; this one draws into g_gfx's frame
 * target itself). */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "xb.h"
#include "console.h"
#include "host.h"
#include "scene_json.h"
#include "scene_dump.h"
#include "present.h"
#include "xb_setup.h"

#include "xb_game.h"

/* A replay's time limit at 2 frames a second: Too Human ran 12653 frames in 900 s headless on MAGNUS (14 a second), but only 2 to 4 a second in its first
 * 90 s while it loads, and the limit is only a guard against a hang: --stop-at ends the run at its frame */
/* No fixed-clock replay yet. The fixed clock moves a microsecond on every look at the time base from any guest thread, and Too Human runs some thirty
 * guest threads on host threads. In a dump's replay on it, the render thread's loader started the movie player 39 times in frame 2 until guest
 * memory ran out (likely its time-outs passing at once; not proven). A dump replays on the real clock instead and says so */
const PortConsole port_console = {"xbox360", "Xbox 360", XB_GAME_NAME, "xbox360 kit 1", 1280u, 720u, 60u, PORT_CONSOLE_FCAP, 2u,
                                  "its guest threads run on the host's threads, so the fixed clock does not give the same run (on it the movie player "
                                  "started over and over in frame 2 until guest memory ran out)", xb_start};

/* ---- the kit's options (base/game_options.c gives each its menu entry, settings key and --flag), for a game whose xb_game.h names what they need ----
 * frame-rate: the frames a second the game steps at (xb_main.c frame_rate), for a game that steps a fixed time a frame from a word the kit can set
 * (XB_FRAME_TICKS_VAR). The original is the device's own (pmga2: 30); a play run starts at 60. Fixed at the start and noted in the recording.
 * depth-of-field: the game's depth-of-field pass (XB_DOF_PS) as made, or drawing the sharp picture (xb_gpu_draw.h make_host); live, as it changes no
 * game state. The user, 2026-12-06: a launcher where "graphics settings can be configured prior to play" */
#ifdef XB_FRAME_TICKS_VAR
static const char *const k_rate_label[] = {"&30 (the original)", "&60", "&120", "&Unlimited"};
static const char *const k_rate_word[] = {"30", "60", "120", "unlimited"};
#endif
/* field-of-view: the 3D view's width (and height) at a given distance, as a share of the game's own: the camera matrices the converted vertex
 * shaders read are scaled (xb_gpu_bind.h view_regs, tools/shader_convert.py xb_pj), live, changing no game state. The user, 2026-12-06: "Add a
 * Field of View adjustment option to the launcher's menu"
 * precompile-shaders: every shader's object made before play (xb_gpu_draw.h shaders_precreate_start), else each at its first draw; the
 * launcher's pre-compile pass runs xbox_run --compile-shaders first, with its progress (xb_main.c). The user, 2026-12-06: "pre-compile all
 * shaders that will be needed for the whole game prior to starting the game" */
const char *const xb_fov_word[XB_FOV_CHOICES] = {"80", "90", "100", "110", "120", "130", "140", "150"};
static const char *const k_fov_label[XB_FOV_CHOICES] = {"&80%", "&90%", "&100% (the original)", "11&0%", "12&0%", "1&30%", "1&40%", "1&50%"};
#ifdef XB_SHADOW_PS
static const char *const k_shq_label[] = {"&Original", "&High (2x the map's texels)", "&Very high (4x)"};
static const char *const k_shq_word[] = {"original", "high", "very-high"};
static const char *const k_shs_label[] = {"&Original", "&Softer (1.5x)", "S&oft (2x)", "&Very soft (3x)"};
static const char *const k_shs_word[] = {"original", "softer", "soft", "very-soft"};
#endif
#ifdef XB_BLOOM_PART
static const char *const k_bloom_label[] = {"&25%", "&50%", "&75%", "&100% (the original)"};
static const char *const k_bloom_word[] = {"25", "50", "75", "100"};
#endif
static const char *const k_msaa_label[] = {"&Off (the original)", "&2x", "&4x", "&8x"};
static const char *const k_msaa_word[] = {"off", "2x", "4x", "8x"};
static const char *const k_dlss_label[] = {"&Off (the original)", "&DLAA (native resolution)", "&Quality", "&Balanced", "&Performance", "&Ultra Performance"};
static const char *const k_dlss_word[] = {"off", "dlaa", "quality", "balanced", "performance", "ultra"};
#ifdef XB_HUD_VS
static const char *const k_hudl_label[] = {"&Centred 16:9 (the original)", "At the &screen's edges"};
static const char *const k_hudl_word[] = {"centred", "edges"};
#endif
static const char *const k_spk_label[] = {"&Automatic", "&Stereo", "&Four speakers", "&5.1", "&7.1"}, *const k_spk_word[] = {"auto", "stereo", "quad", "5.1", "7.1"};
static const char *const k_sub_label[] = {"&Off", "&Low", "&Normal", "&High"}, *const k_sub_word[] = {"off", "low", "normal", "high"};
static const PortOption k_kit_options[] = {
    /* the speakers a game's own 5.1 mix goes to (xb_sound_out.c), live; automatic: as many as the sound device has. The user, 2026-12-23: "make sure
     * C/LFE and surround channels get used fully" */
    {"speakers", "Audio", "S&peakers", PORT_MENU_CHOICE, k_spk_label, k_spk_word, 5u, 0u, 1u, 0u, NULL},
    {"subwoofer", "Audio", "Sub&woofer level", PORT_MENU_CHOICE, k_sub_label, k_sub_word, 4u, 2u, 2u, 0u, NULL},
#ifdef XB_FRAME_TICKS_VAR
    {"frame-rate", "Display", "&Game frame rate (from the next start)", PORT_MENU_CHOICE, k_rate_label, k_rate_word, 4u, 1u, 0u, PORT_OPTION_NOTE, NULL},
    /* even-step: at the unlimited rate one step for every frame, the frames paced to it (xb_main.c even_step_pace), as the console's; off, each frame
     * steps its own time (more frames a second, and game logic that holds only at a constant step can fail: pmga2's World Map prompt, 2026-12-09) */
#ifdef XB_EVEN_STEP_DEFAULT
    {"even-step", "Display", "&Even game step at the unlimited rate (from the next start)", PORT_MENU_CHECK, NULL, NULL, 0u, XB_EVEN_STEP_DEFAULT, 0u, PORT_OPTION_NOTE, NULL},
#else
    {"even-step", "Display", "&Even game step at the unlimited rate (from the next start)", PORT_MENU_CHECK, NULL, NULL, 0u, 0u, 0u, PORT_OPTION_NOTE, NULL},
#endif
#endif
#ifdef XB_DOF_PS
    {"depth-of-field", "Display", "&Depth of field", PORT_MENU_CHECK, NULL, NULL, 0u, 1u, 1u, 0u, NULL},
#endif
    /* MSAA on the frame's surfaces (xb_gpu_msaa.h); live. The user, 2026-12-10: "Implement MSAA anti-aliasing, with 2x, 4x, and 8x options" */
    {"msaa", "Display", "MSAA a&nti-aliasing", PORT_MENU_CHOICE, k_msaa_label, k_msaa_word, 4u, 0u, 0u, 0u, NULL},
    /* NVIDIA DLSS on the 3D pass (xb_gpu_dlss.h); live; off with 3D output. The user, 2026-12-10: "Add DLSS to the game" */
    {"dlss", "Display", "NVIDIA DLSS &upscaling", PORT_MENU_CHOICE, k_dlss_label, k_dlss_word, 6u, 0u, 0u, 0u, NULL},
#ifdef XB_FXAA_PS   /* the game's anti-aliasing pass (xb_game.h), or the picture it read (xb_gpu_draw.h make_sharp); live. The user, 2026-12-06: "Add an option to disable FXAA" */
    {"fxaa", "Display", "&FXAA anti-aliasing", PORT_MENU_CHECK, NULL, NULL, 0u, 1u, 1u, 0u, NULL},
#endif
#ifdef XB_BLOOM_PS   /* the game's bloom drawn over the scene, or not (xb_game.h; xb_gpu_draw.h make_sharp); live. The user, 2026-12-07: "Add an option to disable bloom" */
    {"bloom", "Display", "&Bloom", PORT_MENU_CHECK, NULL, NULL, 0u, 1u, 1u, 0u, NULL},
#ifdef XB_BLOOM_PART   /* its strength while it is on (xb_gpu_draw.h make_part); live. The user, 2026-12-10: "keep the bloom but reduce how strong it is; 25%, 50%, 75%" */
    {"bloom-strength", "Display", "Bloo&m strength", PORT_MENU_CHOICE, k_bloom_label, k_bloom_word, 4u, 3u, 3u, 0u, NULL},
#endif
#endif
#ifdef XB_SHADOW_PS   /* the user, 2026-12-07: "add additional options to the graphics settings menu to raise the shadow quality and increase softness of shadows
                      * ... beyond the shadow quality levels that the game originally shipped with". Quality: the shadow maps' texels 2 or 4 times each way
                      * (xb_gpu.c frame_scale s_mapq); softness: the shadow filters' taps spread 1.5 to 3 times (xb_gpu_bind.h shadow_soft); both live */
    {"shadow-quality", "Display", "&Shadow quality", PORT_MENU_CHOICE, k_shq_label, k_shq_word, 3u, 0u, 0u, 0u, NULL},
    {"shadow-softness", "Display", "Shadow soft&ness", PORT_MENU_CHOICE, k_shs_label, k_shs_word, 4u, 0u, 0u, 0u, NULL},
#endif
#ifdef XB_HUD_VS   /* the user, 2026-12-07: the HUD at the edges of an ultrawide frame (xb_gpu_bind.h hud_fit), live */
    {"hud-layout", "Display", "HUD &layout", PORT_MENU_CHOICE, k_hudl_label, k_hudl_word, 2u, 0u, 0u, 0u, NULL},
#endif
#ifdef XB_HUD_NODE_FN   /* the user, 2026-12-07: "an option to disable the HUD entirely": the game's HUD scene left out (xb_gpu_bind.h hud_hidden_piece), live */
    {"hud", "Display", "Show the &HUD", PORT_MENU_CHECK, NULL, NULL, 0u, 1u, 1u, 0u, NULL},
#endif
    {"field-of-view", "Display", "Field of &view", PORT_MENU_CHOICE, k_fov_label, xb_fov_word, XB_FOV_CHOICES, 2u, 2u, 0u, NULL},
    {"precompile-shaders", "Display", "&Pre-compile all shaders before play (from the next start)", PORT_MENU_CHECK, NULL, NULL, 0u, 1u, 1u, 0u, NULL},
};
const PortOptions port_console_options = {k_kit_options, sizeof k_kit_options / sizeof k_kit_options[0]};

/* ---- run state ---- */
u32 port_vblank_count(void) { return xb_frame_number(); }
int port_extra_drawing(void) { return 0; }

/* ---- the scene dump: guest memory is big-endian, so a scalar is handed over byte-reversed ---- */
const u8 *console_guest_ptr(u32 addr, u32 size)
{
    static u8 scratch[8][16]; /* the dump holds a few pointers at once */
    static unsigned next;
    MEMORY_BASIC_INFORMATION mi;
    const u8 *p;
    if (!size || addr + size < addr) return NULL;
    p = tc_base + addr;
    if (!VirtualQuery(p, &mi, sizeof mi) || mi.State != MEM_COMMIT || p + size > (const u8 *)mi.BaseAddress + mi.RegionSize) return NULL;
    if (size != 2 && size != 4 && size != 8) return p;
    {
        u8 *out = scratch[next++ & 7];
        for (u32 i = 0; i < size; i++) out[i] = p[size - 1 - i];
        return out;
    }
}

void console_scene_extra(struct Json *j)
{
    json_f(j, ",\n    \"frame\": {\"number\": %u, \"draws\": %u, \"draws_since_start\": %u}", xb_frame_number(), xb_gpu_draw_count(1), xb_gpu_draw_count(0));
}

void console_replay_args(struct Json *j, int after)
{
    if (after) return;
    scene_carry(j, "--image", 1);
    scene_carry(j, "--entry", 0);
    scene_carry(j, "--game-dir", 1);
}

int console_capture_bmp(const char *path) { return xb_gpu_capture(path); }

void console_view(PortView *v)
{
    memset(v, 0, sizeof *v);
    v->headless = g_gfx.headless;
    v->warp = g_gfx.warp;
    v->out_w = g_gfx.out_w;
    v->out_h = g_gfx.out_h;
    v->frame_w = g_gfx.frame_w;
    v->frame_h = g_gfx.frame_h;
    v->presented_fps = (float)gfx_presented_fps();
}

void console_watch(u32 word, u32 tick)
{
    (void)word;
    (void)tick;
}

/* --poke-ram: none yet (0: scene_dump.c logs that the address is not in the game's memory and stops poking) */
int console_poke(u32 addr, u8 value)
{
    (void)addr;
    (void)value;
    return 0;
}

/* ---- the answer-key emulator: none ---- */
int console_lockstep_pad(HostPad *pad)
{
    (void)pad;
    return 0;
}
s32 console_lockstep_timer(s32 live) { return live; }
int console_lockstep_time(HostTime *t)
{
    (void)t;
    return 0;
}

/* ---- the menu bar: no console-only entries ---- */
const PortMenuItem *console_menu_extra(unsigned *count)
{
    *count = 0;
    return NULL;
}

/* ---- input: the XInput pad the game reads, sampled once a frame on the thread that pumps the window (the game's own polling
 * thread reads the sample). Every button of the pad and both sticks are actions the player can assign ---- */
void console_pads_changed(void) {}

enum { XI_UP = 0x1, XI_DOWN = 0x2, XI_LEFT = 0x4, XI_RIGHT = 0x8, XI_START = 0x10, XI_BACK = 0x20, XI_L3 = 0x40, XI_R3 = 0x80,
       XI_LB = 0x100, XI_RB = 0x200, XI_A = 0x1000, XI_B = 0x2000, XI_X = 0x4000, XI_Y = 0x8000 };
enum { ACT_BUTTONS = 14, ACT_LT = ACT_BUTTONS, ACT_RT, ACT_RSUP, ACT_RSDOWN, ACT_RSLEFT, ACT_RSRIGHT };
static const u16 k_xinput[ACT_BUTTONS] = {XI_A, XI_B, XI_X, XI_Y, XI_START, XI_BACK, XI_UP, XI_DOWN, XI_LEFT, XI_RIGHT, XI_LB, XI_RB, XI_L3, XI_R3};
static const PortAction k_actions[] = {{"A", "A"},       {"B", "B"},         {"X", "X"},       {"Y", "Y"},
                                       {"START", "START"}, {"BACK", "BACK"},   {"UP", "UP"},     {"DOWN", "DOWN"},
                                       {"LEFT", "LEFT"}, {"RIGHT", "RIGHT"}, {"LB", "LB"},     {"RB", "RB"},
                                       {"L3", "L3"},     {"R3", "R3"},       {"LT", "LT"},     {"RT", "RT"},
                                       {"RSUP", "RSUP"}, {"RSDOWN", "RSDOWN"}, {"RSLEFT", "RSLEFT"}, {"RSRIGHT", "RSRIGHT"}};

const PortAction *console_actions(unsigned *count)
{
    *count = (unsigned)(sizeof k_actions / sizeof k_actions[0]);
    return k_actions;
}

static struct { HostPad pad; u32 held, extra; } s_pads[HOST_PADS];
static u32 s_pads_there = 1u;
int (*xb_pads_watch)(const XbPadState *p);   /* xb.h */
static int s_pads_kept;                      /* its answer: every pad reads as let go until the next sample */
int xb_padlog_on(void);   /* xb_call.c */

/* The analog value when the host trigger is what is held, all of it for a button given its place */
static u8 trigger_of(u32 user, int act, u8 value) { return s_pads[user].held >> act & 1u ? (value ? value : 255u) : 0u; }

void xb_pads_poll(void)
{
    HostPad pad[HOST_PADS];
    u32 there = host_pads_read(pad) | 1u;
    if (xb_padlog_on()) {   /* XB_PADLOG_HOLD (xb_call.c): host buttons held on player 1, through the player's assignments */
        static u32 hold = ~0u, from, to;
        static int sx, sy;
        u32 v = xb_frame_number();
        if (hold == ~0u) {   /* XB_PADLOG_STICK=X,Y@FROM-TO: player 1's left stick (HostPad: -128..127, y down) over those vertical blanks */
            const char *e = getenv("XB_PADLOG_STICK");
            hold = getenv("XB_PADLOG_HOLD") ? (u32)strtoul(getenv("XB_PADLOG_HOLD"), NULL, 16) : 0u;
            if (e && sscanf_s(e, "%d,%d@%u-%u", &sx, &sy, &from, &to) == 4)
                port_log("padlog: left stick %d,%d over vertical blanks %u-%u\n", sx, sy, from, to);
            else from = 1, to = 0;
        }
        if (v >= from && v <= to) pad[0].x = (s8)sx, pad[0].y = (s8)sy;
        if (hold) {
            pad[0].buttons |= hold;
            input_binds_apply(pad);
        }
    }
    for (unsigned p = 0; p < HOST_PADS; p++) {
        /* The D-pad bits come from the real D-pad (and a key or script, which presses it) only. The base also counts the left stick past
         * half as a held direction; given to the game as wButtons that is a D-pad press, and Too Human binds D-pad Up and Down to the camera
         * style (TH1Input.ini, handlers 82632bb0 and 82632c58), so walking changed the camera. The stick still reaches the game whole, as lx
         * and ly (401) and as left-stick keys (408) */
        HostPad b = pad[p];
        s_pads[p].pad = pad[p];
        b.x = b.y = 0;
        s_pads[p].held = host_actions(&b);
#ifdef XB_GAME_PAD   /* xb_game.h: the game's own say, buttons pressed for a trigger */
        s_pads[p].extra = there >> p & 1u ? XB_GAME_PAD(p, trigger_of(p, ACT_LT, pad[p].l), trigger_of(p, ACT_RT, pad[p].r)) : 0u;
#endif
    }
    s_pads_there = there;
    if (xb_pads_watch) {
        XbPadState all, one;
        memset(&all, 0, sizeof all);
        s_pads_kept = 0;
        for (u32 u = 0; u < HOST_PADS; u++) {
            if (!xb_pad_state(u, &one)) continue;
            all.buttons |= one.buttons;
            if (abs(one.lx) > abs(all.lx)) all.lx = one.lx;
            if (abs(one.ly) > abs(all.ly)) all.ly = one.ly;
        }
        s_pads_kept = xb_pads_watch(&all);
    }
}

int xb_pads_touched(void)
{
    for (unsigned p = 0; p < HOST_PADS; p++) {
        const HostPad *d = &s_pads[p].pad;
        if (s_pads[p].held || (d->buttons & ~HOST_PAD_MOUSE_LOOK) || d->l > 64u || d->r > 64u || d->x > 48 || d->x < -48 || d->y > 48 || d->y < -48)
            return 1;
    }
    return 0;
}

static s16 stick_of(s8 v) { return (s16)(v < 0 ? v * 256 : v * 258 - (v == 127)); }

int xb_pad_state(u32 user, XbPadState *out)
{
    u32 held;
    const HostPad *pad;
    if (user == 0 && xb_flow_auto_set() && !(s_pads_there & 1u)) {   /* XB_AUTO_A (the front-end check): a pad that only presses A */
        memset(out, 0, sizeof *out);
        out->buttons = xb_flow_auto_a() ? 0x1000u : 0u;
        return 1;
    }
    if (user >= HOST_PADS || !(s_pads_there >> user & 1u)) return 0;
    if (s_pads_kept) {
        memset(out, 0, sizeof *out);
        return 1;
    }
    pad = &s_pads[user].pad;
    held = s_pads[user].held;
    out->buttons = (u16)s_pads[user].extra;
    for (unsigned i = 0; i < ACT_BUTTONS; i++)
        if (held >> i & 1u) out->buttons |= k_xinput[i];
    out->lt = trigger_of(user, ACT_LT, pad->l);
    out->rt = trigger_of(user, ACT_RT, pad->r);
    out->lx = stick_of(pad->x);
    /* HostPad: negative is up; XInput: positive is up. Negated in int and clamped: a stick fully up (-128, -32768) negated in 16 bits stayed
     * -32768, fully down, and walked pmga2's Pac-Man backwards when pushed forward (2026-12-05) */
    { int y = -(int)stick_of(pad->y); out->ly = (s16)(y > 32767 ? 32767 : y); }
    out->rx = (s16)((held >> ACT_RSRIGHT & 1u ? 32767 : 0) - (held >> ACT_RSLEFT & 1u ? 32767 : 0));
    out->ry = (s16)((held >> ACT_RSUP & 1u ? 32767 : 0) - (held >> ACT_RSDOWN & 1u ? 32767 : 0));
    if (user == 0 && xb_flow_auto_a()) out->buttons |= 0x1000u;
    return 1;
}

/* ---- the launcher contract: not reached yet. The game comes as an extracted package and a code image, and base/install.c
 * looks for a disc image, so nothing installs through it until that is settled ---- */
int console_install(const char *image, const char *work, const char *assets) /* the disc copy (install.c) */
{
    (void)image;
    (void)work;
    (void)assets;
    return -1;
}

int console_check_image(const char *image)
{
    return port_install_fail(5, "%s: the Xbox 360 kit has no launcher path yet", image);
}

/* ---- the presenter's hooks: xb_gpu.c draws into g_gfx's frame target. A play run's frame fills the window, with the game's own
 * 16:9 picture inside it, never stretched (the world does not widen yet) ---- */
int console_present_option(const char *arg, const char *value)
{
    (void)arg;
    (void)value;
    return 0;
}
void console_present_over(void *back_buffer) { (void)back_buffer; }
void console_present_release(void) {}
int console_widens(void) { return 1; }
void extra_set_interp(int on) { (void)on; }
int extra_interp(void) { return 0; }
void extra_set_fps(unsigned fps) { (void)fps; }
unsigned extra_fps(void) { return 0; }
