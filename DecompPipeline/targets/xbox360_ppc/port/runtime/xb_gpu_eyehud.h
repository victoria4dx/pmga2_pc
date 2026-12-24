/* xb_gpu.c: where the HUD and the menus lie in the 3D output. One translation unit with it.
 *
 * The user, 2026-12-23: "check UI elements are at appropriate level of convergence in relation to the game's scene". What was there: every piece of the
 * HUD's scene (xb_game.h XB_HUD_VS) at the screen, which is right for most of it (no ghosts, easy to read), and four faults:
 * - what a HUD piece covers can be in front of the screen (a character up close under the subtitles): the piece then lies behind the thing it is
 *   painted over, which the eyes can't join. Now the whole HUD comes forward towards the nearest of what its pieces cover (s_eh_lift: there in 0.15 s,
 *   back over 1.5 s, at once at a cut). Less than 30% of the shift at infinity is let be (the ground at the foot of the level select): the eyes
 *   join that, and every step out of the screen costs a ghost. At most half of that shift: white text on black is what ghosts most, and a close-up under a fixed convergence comes out by twice all of it.
 * - a piece that belongs to a thing in the world (a flying level's crosshairs, an aiming reticle: XB_HUD_AIM) lay at the screen in front of a far
 *   target: two targets behind one crosshair. It takes the distance of its own point now: the game asks where that point is on the screen
 *   (XB_SCREEN_FN), and the same matrix says how far away it is (xb_gpu_screen_point). A label over a thing (the hub's "B World Map") is read, not aimed: at the screen, as the HUD.
 * - the HUD's particles (XB_HUD_FX_VS: the ring and stars on a box) are drawn with the world's vertex shader and were moved as the world is: away
 *   from their box. They lie with the HUD.
 * - the present cuts a strip off every side (xb_gpu_present: 1.6% at strength 50, 6% at 100), the HUD's margin with it: in the edges layout at 32:9 its
 *   outermost pieces were cut. The pieces are drawn that much smaller towards the middle, so they are shown at the place and size they have in 2D.
 * What covers the picture stays as it was, uncut and at the screen: the dims, the cutscenes' bars, and a whole scene with a backdrop or with a piece
 * as high as the picture at its side (the main menu, the death iris): moved, its edge would show.
 * The player's own number, stereo-hud-depth (base/present_stereo.c), puts the HUD in front of the screen; the nearer of the two counts.
 * The measure is the automatic convergence's (xb_gpu_autoconv.h: 64x36 distances a frame or more old). XB_EYE_HUD=0: as before; XB_EYE_HUD_LOG=1: twice
 * a second the numbers, and each pinned piece's distance.
 * Nearest existing: xb_gpu_bind.h hud_fit (where the pieces go in a wider frame) - it works in one picture, this between two. */
#ifndef XB_SCREEN_MATRIX
#define XB_SCREEN_MATRIX 0u   /* the camera's matrix XB_SCREEN_FN projects with, from the camera (its registers' fourth numbers the weight); 0 unknown */
#endif
typedef struct { float x, y, w; u32 frame; } EhPoint;
static EhPoint s_eh_pt[32];          /* the world points the game asked the place of: on the canvas (+-640, +-360), and their distance */
static volatile unsigned s_eh_pts;
static unsigned char s_eh_mask[AC_W * AC_H], s_eh_under[AC_W * AC_H];   /* what this frame's pieces cover, and the last whole frame's */
static u32 s_eh_frame;
static float s_eh_lift;              /* the HUD's shift towards the viewer, of the 2 across: 0 the screen */
static struct { u32 root, frame; } s_eh_whole[8];   /* scenes laid out over the whole picture */

static int eh_on(void)
{
    static int on = -1;
    if (on < 0) on = !(getenv("XB_EYE_HUD") && getenv("XB_EYE_HUD")[0] == '0');
    return on;
}
static int eh_log(void)
{
    static int on = -1;
    if (on < 0) on = getenv("XB_EYE_HUD_LOG") != NULL;
    return on;
}

/* after XB_SCREEN_FN (its projecting form): its answer put where a wider frame shows it, and kept with the point's distance. The game's thread */
void xb_gpu_screen_point(u32 cam, u32 point, u32 out)
{
    union { u32 w; float f; } u;
    float w = 0, p;
    EhPoint *e;
    u32 i;
    xb_gpu_view_screen(out);
    if (!s_st_on || !XB_SCREEN_MATRIX) return;
    for (i = 0; i < 4; i++) {
        p = 1.0f;
        if (i < 3) u.w = rd32(point + 4u * i), p = u.f;
        u.w = rd32(cam + XB_SCREEN_MATRIX + 16u * i + 12u), w += p * u.f;
    }
    e = &s_eh_pt[s_eh_pts & 31u];
    u.w = rd32(out), e->x = u.f, u.w = rd32(out + 8u), e->y = u.f, e->w = w, e->frame = s_frames;
    s_eh_pts++;
}

/* the distance of the world point a pinned piece stands on, its middle at x, y on the canvas: the nearest answer of the last frames within 90 units;
 * 0 unknown */
static float eh_distance(float x, float y, float off[2])
{
    float best = 90.0f * 90.0f, w = 0;
    unsigned i, n = s_eh_pts < 32u ? s_eh_pts : 32u;
    for (i = 0; i < n; i++) {
        const EhPoint *e = &s_eh_pt[i];
        float dx = e->x - x, dy = e->y - y, d = dx * dx + dy * dy;
        if (s_frames - e->frame > 4u || e->w <= 0.5f || d >= best) continue;
        best = d, w = e->w, off[0] = dx, off[1] = dy;
    }
    return w;
}

/* marks a scene as one laid out over the whole picture (mark 1), or asks: seen so this frame or the one before */
static int eh_whole(u32 root, int mark)
{
    unsigned i, old = 0;
    for (i = 0; i < 8; i++) {
        if (s_eh_whole[i].root == root && s_eh_whole[i].frame && s_frames + 1u - s_eh_whole[i].frame <= 1u) break;
        if (s_eh_whole[i].frame < s_eh_whole[old].frame) old = i;
    }
    if (mark) i = i < 8 ? i : old, s_eh_whole[i].root = root, s_eh_whole[i].frame = s_frames + 1u;
    return i < 8;
}

/* each draw while 3D output is on, after hud_fit: a HUD piece's place across, its size and its distance (st_eye uses them) */
static void eh_piece(unsigned nrows, unsigned nattr, const float *vdata)
{
    s_st_piece = 0, s_st_hud = 0.0f;
    if (!s_st_on) return;
#ifdef XB_HUD_VS
    {
        float lo[2], hi[2], kx = s_view[2], ky = s_view[3], keep = 1.0f - (s_st_sep_max < 0.5f ? s_st_sep_max : 0.5f), user = gfx_stereo_hud();
        const XbHostTex *t0 = s_tex[0];
        int fx = s_vs_addr != XB_HUD_VS && eh_on() && hud_fx_piece(), wide, tall, i, x, y, x1, y1;
        u32 root;
        if (s_vs_addr != XB_HUD_VS && !fx) return;
        s_st_piece = 1;
        if (!eh_on() || kx <= 0.0f || ky <= 0.0f || !s_target[0] || s_target[0]->w != s_tgt_w || !hud_extent(nrows, nattr, vdata, lo, hi)) return;
        if (s_eh_frame != s_frames) s_eh_frame = s_frames, memcpy(s_eh_under, s_eh_mask, sizeof s_eh_mask), memset(s_eh_mask, 0, sizeof s_eh_mask);
        root = xb_d3d_hud_arg(1);
        wide = lo[0] <= -0.95f * kx && hi[0] >= 0.95f * kx, tall = lo[1] <= -0.95f * ky && hi[1] >= 0.95f * ky;
        if (!fx && tall && (wide ? t0 && t0->w > 8 : lo[0] <= -0.995f * kx || hi[0] >= 0.995f * kx)) eh_whole(root, 1);
        if (wide || eh_whole(root, 0)) return;
#ifdef XB_HUD_AIM
        if (hud_template_in(XB_HUD_AIM)) {
            float off[2] = {0, 0}, w = eh_distance((lo[0] + hi[0]) * 0.5f / kx * 640.0f, (lo[1] + hi[1]) * 0.5f / ky * 360.0f, off);
            static unsigned said;
            s_eh_aim = (lo[0] + hi[0]) * 0.5f * (s_hud[0] == 0.0f ? 1.0f : s_hud[0]) + s_hud[1], s_eh_aim_at = s_frames;
            if (w > 0) s_st_hud = s_st_sep * (s_st_conv / w - 1.0f);
            if (s_st_hud > s_st_sep_max) s_st_hud = s_st_sep_max;   /* right at the camera: no nearer than infinity is far */
            if (eh_log() && said++ < 400u) port_log("eye hud: frame %u: a pinned piece at %.0f, %.0f (canvas units): distance %.1f (its point %.0f, %.0f away), shift %.4f\n", s_frames, (double)((lo[0] + hi[0]) * 0.5f / kx * 640.0f),
                                                    (double)((lo[1] + hi[1]) * 0.5f / ky * 360.0f), (double)w, (double)off[0], (double)off[1], (double)s_st_hud);
            return;
        }
#endif
        if (hud_world_pinned()) { s_st_hud = s_eh_lift > user ? s_eh_lift : user; return; }   /* its place is the world's: not made smaller towards the middle */
        if (s_hud[0] == 0.0f) s_hud[0] = s_hud[2] = 1.0f, s_hud[1] = s_hud[3] = 0.0f;
        for (i = 0; i < 4; i++) s_hud[i] *= keep;
        s_hud_keep = keep;
        x = (int)((lo[0] * s_hud[0] + s_hud[1] + 1.0f) * 0.5f * AC_W), x1 = (int)((hi[0] * s_hud[0] + s_hud[1] + 1.0f) * 0.5f * AC_W);
        i = (int)((1.0f - hi[1] * s_hud[2] - s_hud[3]) * 0.5f * AC_H), y1 = (int)((1.0f - lo[1] * s_hud[2] - s_hud[3]) * 0.5f * AC_H);
        x = x < 0 ? 0 : x, x1 = x1 >= AC_W ? AC_W - 1 : x1, y1 = y1 >= AC_H ? AC_H - 1 : y1;
        if (xb_rs(60) == 0 || (hi[0] - lo[0]) * (hi[1] - lo[1]) < 2.0f * kx * ky)   /* not a big see-through piece */
            for (y = i < 0 ? 0 : i; y <= y1; y++)
                if (x <= x1) memset(s_eh_mask + y * AC_W + x, 1, (size_t)(x1 - x + 1));
        s_st_hud = s_eh_lift > user ? s_eh_lift : user;
    }
#else
    (void)nrows, (void)nattr, (void)vdata;
#endif
}

/* each measurement (xb_gpu_autoconv.h ac_measure): how far out of the screen the nearest of what the HUD covers is (its nearest twentieth) */
static void eh_measure(const float *q, int cut, float dt)
{
    static float in[AC_W * AC_H];
    static u64 said;
    float near_q = 0, need;
    unsigned i, n = 0, k;
    for (i = 0; i < AC_W * AC_H; i++)
        if (s_eh_under[i] && s_frames - s_eh_frame < 8u) in[n++] = q[i];
    for (k = 0; k <= n / 20u && n; k++) {   /* the k'th nearest: a selection, n is a few hundred at most */
        unsigned at = k;
        for (i = k + 1; i < n; i++)
            if (in[i] > in[at]) at = i;
        near_q = in[at], in[at] = in[k], in[k] = near_q;
    }
    need = n && eh_on() ? s_st_sep * (s_st_conv * near_q - 1.0f) - 0.3f * s_st_sep_max : 0.0f;
    if (need < 0.0f) need = 0.0f;
    if (need > 0.5f * s_st_sep_max) need = 0.5f * s_st_sep_max;
    if (cut) s_eh_lift = need;
    else if (need > s_eh_lift) s_eh_lift += (need - s_eh_lift) * (1.0f - expf(-dt / 0.15f));
    else if (need < s_eh_lift * 0.9f || need == 0.0f) s_eh_lift += (need - s_eh_lift) * (1.0f - expf(-dt / 1.5f));
    if (s_eh_lift < 1e-5f) s_eh_lift = 0.0f;
    if (eh_log() && host_ticks(1000u) - said > 500u) {
        said = host_ticks(1000u);
        port_log("eye hud: frame %u: %u cells covered, the nearest at %.1f (the screen at %.1f): wants %.4f of the separation %.4f, the HUD at %.4f; the deepest share %.2f\n", s_frames, n,
                 near_q > 0 ? 1.0 / (double)near_q : 0.0, (double)s_st_conv, (double)need, (double)s_st_sep, (double)s_eh_lift, (double)s_ac_deep);
    }
}
