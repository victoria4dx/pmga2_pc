/* PAC-MAN and the Ghostly Adventures 2: what each playing sound asks of the six speakers, and what it feels like. The game mixes for 5.1 itself: every
 * tick 820ec988 gives each channel of each playing sound six levels (front left, front right, centre, low frequency, back left, back right) from its
 * angle and distance, and 82131458 hands them to the voice. native.json calls pm_sound_levels there.
 *
 * Its panning of placed sounds is good and is kept. What it left out (measured 2026-12-23 over the menus, the hub and a level: the low frequency
 * channel silent throughout, the centre 31 dB down or silent, the back pair the front's own sound 10 to 14 dB quieter): no sound of the game sends
 * anything to the low frequency channel or has a centre of its own. The option "surround-mix" (Audio), with four speakers or more, adds it by what a
 * sound is, which its name says (k_kinds below):
 *   music      the fronts, a little centre and low frequency, and in the back what its two sides do not share (each side less some of the other),
 *              so the room around the player and not the same tune again from behind;
 *   voices     the centre, a part still where the speaker stands;
 *   menus      across the front;
 *   surroundings (the rt_ beds, 2D)   mostly the back;
 *   the rest   where the game puts them, with a share of the low frequency by their weight: a blast most, a step hardly.
 * Two speakers get the game's own levels bit for bit.
 *
 * The same table says which sounds are felt in the controller (base/haptics.c): the game itself asks for its motors only a few times in a level. A
 * sound of the player's own is felt in full, any other by how near it is, on the side it is heard; nothing with the game's own Vibration option off. The user, 2026-12-23: "Overhaul the game's rumble".
 *
 * XB_SOUND_LOG=1 (bring-up): a line for each sound as it starts: its name, its data's, 2D or placed, the levels and the numbers they came from.
 * Nearest existing: runtime/xb_sound_out.c - the six channels after they are mixed; what a single sound is can only be seen here. */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "xb.h"
#include "base.h"
#include "console.h"
#include "haptics.h"

enum { OBJECTS = 0x824dfb20u };   /* the engine's objects by the low part of their handle; an object's handle at +0x44, its name at +8 */

enum { OTHER, MUSIC, VOICE, MENU, BED };
#define NONE (-1)
/* The first line whose word a sound's name starts with (after a *: holds) is its kind. lfe: its share of the low frequency channel. feel: what the
 * controller does as it starts, how strongly; own: the player's, felt in full at any distance */
static const struct { const char *word; u8 route; f32 lfe; signed char feel; f32 strength; u8 own; } k_kinds[] = {
    {"mus_", MUSIC, 0.22f, NONE},
    {"*roar", OTHER, 0.6f, HAPTIC_RUMBLE_DEEP, 0.8f},
    {"vo_", VOICE, 0.0f, NONE}, {"cin_vo_", VOICE, 0.0f, NONE},
    {"rt_", BED, 0.15f, NONE}, {"amb_", OTHER, 0.1f, NONE}, {"fs_", OTHER, 0.03f, NONE},
    {"ui_lose_", MENU, 0.2f, HAPTIC_HIT_TAKEN, 0.9f, 1}, {"ui_gain_", MENU, 0.0f, HAPTIC_HEAL, 0.5f, 1}, {"ui_", MENU, 0.0f, NONE}, {"menu_", MENU, 0.0f, NONE},
    /* the flying levels */
    {"gun_cyli_shoot", OTHER, 0.3f, HAPTIC_SNAP, 0.45f, 1}, {"*charged_shot", OTHER, 0.7f, HAPTIC_SLAM, 0.75f, 1}, {"lem_charge", OTHER, 0.3f, HAPTIC_BUZZ, 0.3f, 1},
    {"copter_dodge", OTHER, 0.25f, HAPTIC_SWEEP, 0.6f, 1}, {"copter_hit_react", OTHER, 0.5f, HAPTIC_HIT_TAKEN, 1.0f, 1}, {"copter_hit", OTHER, 0.5f, NONE},
    {"copter_death", OTHER, 0.9f, HAPTIC_COLLAPSE, 1.0f, 1}, {"cyli_speed_", OTHER, 0.4f, HAPTIC_RUMBLE_DEEP, 0.5f, 1}, {"lem_speed_up", OTHER, 0.4f, HAPTIC_RUMBLE_DEEP, 0.5f, 1},
    /* Pac-Man's own */
    {"pac_death", OTHER, 0.6f, HAPTIC_COLLAPSE, 0.9f, 1}, {"pac_big_knockback", OTHER, 0.6f, HAPTIC_HIT_TAKEN, 0.9f, 1}, {"pac_big_bf", OTHER, 0.6f, HAPTIC_LAND, 0.9f, 1},
    {"pac_bf_", OTHER, 0.35f, HAPTIC_LAND, 0.6f, 1}, {"pac_rubber_aoe", OTHER, 0.7f, HAPTIC_SLAM, 0.8f, 1}, {"pac_shark_slam", OTHER, 0.7f, HAPTIC_SLAM, 0.8f, 1},
    {"pac_granite_boost", OTHER, 0.6f, HAPTIC_RUMBLE_DEEP, 0.6f, 1}, {"pac_granite_roll", OTHER, 0.5f, NONE}, {"pac_trans", OTHER, 0.35f, HAPTIC_SHIMMER, 0.6f, 1},
    {"pac_kong_transform", OTHER, 0.5f, HAPTIC_SHIMMER, 0.7f, 1}, {"pac_chain_pull", OTHER, 0.2f, HAPTIC_CHAIN_PULL, 0.6f, 1}, {"pac_ice_blast", OTHER, 0.3f, HAPTIC_SNAP, 0.6f, 1},
    {"pacman_fireball_throw", OTHER, 0.35f, HAPTIC_SNAP, 0.6f, 1}, {"pac_cham_tongue_shoot", OTHER, 0.1f, HAPTIC_SNAP, 0.4f, 1}, {"pac_cham_tongue_contact", OTHER, 0.1f, HAPTIC_TAP, 0.6f, 1},
    {"pac_ice_hit", OTHER, 0.3f, HAPTIC_HIT_DEALT, 0.6f, 1}, {"pac_shield_block", OTHER, 0.4f, HAPTIC_CRACK, 0.8f, 1}, {"pac_magnet_", OTHER, 0.2f, HAPTIC_BUZZ, 0.4f, 1},
    {"pac_titanium_magnetland", OTHER, 0.4f, HAPTIC_LAND, 0.7f, 1}, {"pac_water_jump", OTHER, 0.2f, HAPTIC_SPLASH, 0.5f, 1}, {"pac_gulp", OTHER, 0.3f, HAPTIC_LAND_SOFT, 0.5f, 1},
    {"pu_gain_life", MENU, 0.1f, HAPTIC_FANFARE, 0.6f, 1}, {"pu_", OTHER, 0.05f, HAPTIC_PICKUP, 0.3f, 1},
    /* a ghost eaten: the bite is felt, once. What sounds after it is not: the ghost's own end (ghost_death_splort, a frame later) was a "*death", 1.8 s
     * of heavy rumble on a Flydigi Apex 5 for each ghost (the user, 2026-12-24), and the number that pops up is a "*chomp" */
    {"ghost_death", OTHER, 0.3f, NONE}, {"ghost_small_death", OTHER, 0.3f, NONE}, {"chomp_number", OTHER, 0.05f, NONE},
    {"pacz_punch", OTHER, 0.7f, HAPTIC_HIT_DEALT, 0.9f, 1}, {"*chomp", OTHER, 0.3f, HAPTIC_HIT_DEALT, 0.6f, 1},
    /* anything heavy, by what happens to it */
    {"exp_large", OTHER, 1.0f, HAPTIC_SLAM, 1.0f}, {"exp_", OTHER, 0.85f, HAPTIC_THUD, 0.9f}, {"*explo", OTHER, 0.85f, HAPTIC_THUD, 0.9f}, {"*crash", OTHER, 0.9f, HAPTIC_SLAM, 0.9f},
    {"*slam", OTHER, 0.85f, HAPTIC_SLAM, 0.8f}, {"*pound", OTHER, 0.7f, HAPTIC_SLAM, 0.7f}, {"*stomp", OTHER, 0.7f, HAPTIC_THUD, 0.8f}, {"*bodyfall", OTHER, 0.7f, HAPTIC_THUD, 0.8f},
    {"*death", OTHER, 0.7f, HAPTIC_THUD, 0.7f}, {"*collapse", OTHER, 0.7f, HAPTIC_COLLAPSE, 0.8f}, {"*boulder", OTHER, 0.7f, HAPTIC_THUD, 0.7f}, {"*shatter", OTHER, 0.5f, HAPTIC_CRACK, 0.7f},
    {"*break", OTHER, 0.5f, HAPTIC_CRACK, 0.7f}, {"*impact", OTHER, 0.6f, HAPTIC_THUD, 0.7f}, {"*rocket_launch", OTHER, 0.7f, HAPTIC_RUMBLE_DEEP, 0.6f},
    {"*missile_launch", OTHER, 0.6f, HAPTIC_RUMBLE_DEEP, 0.6f}, {"geyser_launch", OTHER, 0.5f, HAPTIC_SPLASH, 0.8f}, {"*splash", OTHER, 0.3f, HAPTIC_SPLASH, 0.5f},
    {"*bumper", OTHER, 0.3f, HAPTIC_SNAP, 0.7f}, {"*bouncepad", OTHER, 0.3f, HAPTIC_SNAP, 0.7f}, {"*bounce", OTHER, 0.25f, HAPTIC_TAP, 0.6f}, {"*lock_snap", OTHER, 0.3f, HAPTIC_SNAP, 0.6f},
    {"*_land", OTHER, 0.45f, HAPTIC_LAND, 0.6f}, {"cannon_fire", OTHER, 0.8f, HAPTIC_SLAM, 0.7f}, {"*engine", OTHER, 0.5f, NONE}, {"copter_cf_lp", OTHER, 0.45f, NONE},
    {"cyli_car", OTHER, 0.4f, NONE}, {"*waterfall", OTHER, 0.3f, NONE}, {"*door", OTHER, 0.35f, NONE}, {"*rolling", OTHER, 0.5f, NONE}, {"*charge", OTHER, 0.3f, NONE},
    /* the big ones' every sound */
    {"prex_", OTHER, 0.4f, NONE}, {"kong_", OTHER, 0.4f, NONE}, {"grinder_", OTHER, 0.35f, NONE}, {"paczilla_", OTHER, 0.5f, NONE}, {"oct_", OTHER, 0.3f, NONE}, {"stone_", OTHER, 0.4f, NONE},
    {"", OTHER, 0.12f, NONE},   /* anything else */
};

static u32 object(u32 handle)
{
    u32 o = handle ? rd32(OBJECTS + 4u * (handle & 0xffffu)) : 0u;
    return o && rd32(o + 0x44u) == handle ? o : 0u;
}

static void name_of(u32 o, char *s, unsigned n)
{
    unsigned i;
    for (i = 0; o && i + 1 < n; i++)
        if (!(s[i] = (char)rd8(o + 8u + i))) break;
    s[i] = 0;
}

static f32 fl(u32 at)
{
    u32 w = rd32(at);
    f32 f;
    memcpy(&f, &w, 4);
    return f;
}

static void put(u32 at, f32 f)
{
    u32 w;
    memcpy(&w, &f, 4);
    wr32(at, w);
}

static unsigned kind_of(const char *name)
{
    char low[64];
    unsigned i;
    for (i = 0; name[i] && i + 1 < sizeof low; i++) low[i] = name[i] >= 'A' && name[i] <= 'Z' ? (char)(name[i] + 32) : name[i];
    low[i] = 0;
    for (i = 0; k_kinds[i].word[0]; i++) {
        const char *w = k_kinds[i].word;
        if (w[0] == '*' ? strstr(low, w + 1) != NULL : !strncmp(low, w, strlen(w))) break;
    }
    return i;
}

/* The playing sounds seen, by their address: one is new when what it plays changed, it was not heard for a few frames or it plays from its start again */
typedef struct { u32 track, what, frame; f32 at; u32 kind; } Seen;
static Seen *seen_of(u32 track)
{
    static Seen seen[256];
    u32 now = xb_frame_number(), at = (track >> 4) * 2654435761u >> 24, i;
    for (i = 0; i < 256u; i++, at = (at + 1u) & 255u)
        if (seen[at].track == track || !seen[at].track || now - seen[at].frame > 600u) break;
    return &seen[at];
}

static int is_new(Seen *s, u32 track, u32 what, f32 at)
{
    u32 now = xb_frame_number();
    int is = s->track != track || s->what != what || now - s->frame > 4u || at < s->at;
    s->track = track, s->what = what, s->frame = now, s->at = at;
    return is;
}

/* How loud the game plays it, over all speakers: at: a channel's six levels */
static f32 loud(const f32 *f) { return sqrtf(f[0] * f[0] + f[1] * f[1] + f[2] * f[2] + f[4] * f[4] + f[5] * f[5]); }

int pm_vibration(void);   /* xb_cheats_pm.c */
static void feel(u32 p, unsigned kind)
{
    static u32 last[HAPTIC_KINDS];
    f32 f[6], near_by, l, r;
    unsigned k;
    u32 now = xb_frame_number();
    for (k = 0; k < 6; k++) f[k] = fl(p + 0x14u + 4u * k);
    near_by = k_kinds[kind].own ? 1.0f : loud(f);
    if (near_by * k_kinds[kind].strength < 0.08f || now - last[k_kinds[kind].feel] < 5u || !pm_vibration()) return;   /* two of a kind at once are one */
    last[k_kinds[kind].feel] = now;
    l = f[0] + f[4], r = f[1] + f[5];
    port_haptic(k_kinds[kind].feel, k_kinds[kind].strength * near_by, l + r + f[2] > 0.0f ? (k_kinds[kind].own ? 0.5f : 1.0f) * (r - l) / (l + r + f[2]) : 0.0f);
}

static void surround(u32 p, unsigned channels, unsigned kind)
{
    static int at = -1;
    unsigned c, k;
    if (at < 0) at = port_option_find("surround-mix");
    if (port_option_at(at) <= 0) return;
    for (c = 0; c < channels && c < 2u; c++) {
        u32 to = p + 0x14u + 0x18u * c;
        f32 f[6], a;
        int right = c == 1;   /* a stereo sound's right half */
        for (k = 0; k < 6; k++) f[k] = fl(to + 4u * k);
        a = loud(f);
        if (!(a > 0.0f)) continue;
        switch (k_kinds[kind].route) {
        case MUSIC:
        case BED: {
            int music = k_kinds[kind].route == MUSIC;
            f32 front = music ? 0.85f : 0.55f, back = music ? 0.45f : 0.83f;
            if (channels == 1u) f[0] = f[1] = 0.7071f * front * a, f[4] = f[5] = 0.7071f * back * a;
            else f[right] = front * a, f[!right] = 0.0f, f[4 + right] = (music ? 0.8f : back) * a, f[5 - right] = music ? -0.4f * a : 0.0f;
            f[2] = music ? 0.2f * a : 0.0f;
            break;
        }
        case VOICE:
            for (k = 0; k < 6; k++) f[k] *= k == 2 ? 1.0f : 0.5f;
            f[2] = sqrtf(f[2] * f[2] + 0.6f * a * a);
            break;
        case MENU:
            if (channels == 1u) f[0] = f[1] = 0.55f * a, f[2] = 0.63f * a, f[4] = f[5] = 0.0f;
            break;
        }
        f[3] += k_kinds[kind].lfe * a * (channels > 1u ? 0.7071f : 1.0f);
        for (k = 0; k < 6; k++) put(to + 4u * k, f[k]);
    }
}

u32 xb_sound_speakers(void);
void pm_sound_levels(u32 track, u32 p);
void pm_sound_levels(u32 track, u32 p)   /* track: a playing sound's part; p: its volume, pitch, .. six levels a channel at +0x14, its bus at +0xa4 */
{
    static int log = -1;
    char effect[64], data[64], line[400];
    u32 owner, e, td, d, list, channels;
    unsigned c, k;
    int at = 0;
    Seen *s;
    if (log < 0) log = getenv("XB_SOUND_LOG") != NULL;
    owner = rd32(track + 0xcu);
    e = owner ? object(rd32(owner + 0x3cu)) : 0u;
    if (!e || !(list = rd32(e + 0x60u)) || !(td = rd32(list + 4u * rd32(track + 0x28u)))) return;
    d = object(rd32(td + 0x14u));
    channels = d ? rd32(d + 0x60u) : 1u;
    s = seen_of(track);
    if (is_new(s, track, rd32(e + 0x44u) ^ (d ? rd32(d + 0x44u) << 1 : 0u), fl(track + 0x1cu))) {
        name_of(e, effect, sizeof effect);
        s->kind = kind_of(effect);
        if (k_kinds[s->kind].feel >= 0) feel(p, s->kind);
        if (log) {
            name_of(d, data, sizeof data);
            for (c = 0; c < 2u && d && c < channels; c++) {
                at += snprintf(line + at, sizeof line - at, " |");
                for (k = 0; k < 6; k++) at += snprintf(line + at, sizeof line - at, " %.2f", fl(p + 0x14u + 0x18u * c + 4u * k));
            }
            line[at] = 0;
            port_log("snd %u %s / %s: %s ch %u loop %u near %g far %g centre %g only %u lfe %g vol %.2f bus %d wet %.2f kind %s%s\n", xb_frame_number(), effect, data,
                     ((rd32(e + 0x58u) >> 1) & 1u) || (rd16(rd32(track + 8u) + 8u) & 2u) ? "flat" : "placed", channels, d ? rd32(d + 0x68u) : 0u, fl(e + 0x80u),
                     fl(e + 0x84u), rd32(td + 0x18u) >> 6 & 1u ? fl(td + 0x20u) : fl(e + 0x88u), rd32(td + 0x1cu), fl(td + 0x24u), fl(p), (int)rd32(p + 0xa4u), fl(p + 8u),
                     k_kinds[s->kind].word, line);
        }
    }
    if (xb_sound_speakers() >= 4u) surround(p, channels, s->kind);
}

extern __declspec(thread) u32 tc_sp;

/* The translator's float helpers the body calls (gen/fn_82131458.c has them as its own statics): a single read, bits to a double, a product, each
 * giving the console's answer for a not-a-number */
static f64 px_b2f(u64 x)
{
    f64 d;
    memcpy(&d, &x, 8);
    return d;
}

static f64 px_lfs(f32 f)
{
    u32 w;
    memcpy(&w, &f, 4);
    if ((w & 0x7f800000u) == 0x7f800000u && (w & 0x7fffffu)) return px_b2f((u64)(w >> 31) << 63 | 0x7ff0000000000000ull | (u64)(w & 0x7fffffu) << 29);
    return f;
}

static f64 px_fmul(f64 a, f64 c)
{
    f64 r = a * c, n = a != a ? a : c;
    u64 b;
    if (r == r) return r;
    memcpy(&b, &n, 8);
    return px_b2f(n != n ? b | 0x0008000000000000ull : 0x7ff8000000000000ull);
}

#include "body_82131458.h"
u64 fn_82131458(u64 a3, u64 a4, u64 a5, u64 a6, u64 a8, f64 f1, f64 f2, f64 f3, f64 f4, f64 f5, f64 f6, f64 f7, f64 f8, f64 f9, f64 f10, f64 f11, f64 f12, f64 f13);
void xg_82131458(const u64 *r, const f64 *f, u64 *out_r3, f64 *out_f1);
u64 fn_82131458(u64 a3, u64 a4, u64 a5, u64 a6, u64 a8, f64 f1, f64 f2, f64 f3, f64 f4, f64 f5, f64 f6, f64 f7, f64 f8, f64 f9, f64 f10, f64 f11, f64 f12, f64 f13)
{
    return fn_82131458_edit(a3, a4, a5, a6, a8, f1, f2, f3, f4, f5, f6, f7, f8, f9, f10, f11, f12, f13);
}
void xg_82131458(const u64 *r, const f64 *f, u64 *out_r3, f64 *out_f1)   /* the call table's row (gen's thunk) */
{
    *out_r3 = fn_82131458(r[0], r[1], r[2], r[3], r[5], f[0], f[1], f[2], f[3], f[4], f[5], f[6], f[7], f[8], f[9], f[10], f[11], f[12]);
    *out_f1 = tc_ret_f;
}
