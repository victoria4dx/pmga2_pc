/* xb_gpu_draw.h's gpu_draw, the part that sends a draw's constants and binds its states, then issues it (one translation unit with xb_gpu.c; here
 * for the 400-line cap). draw_bind(0, ...) is the play path, with XB_CB_RING and XB_SET_FILTER as they are set. draw_bind(1, ...) is the old path,
 * whatever the switches say: every state set again, both float constant buffers and the kit's registers mapped with a discard and filled whole,
 * bound with the plain calls. XB_DRAW_AB (xb_gpu_ab.h) draws a chosen draw both ways and compares the pictures. */

/* XB_HALF_PIXEL: the console's pixel centres at whole numbers for draws through the viewport, as the viewport-off path already has them: the
 * converted vertex shader moves its position half a pixel right and down (xb_hp, shader_convert.py). On for a game whose xb_game.h sets
 * XB_HALF_PIXEL_DEFAULT unless XB_HALF_PIXEL=0, otherwise only with XB_HALF_PIXEL=1 (Too Human not yet checked with it) */
static int half_pixel_on(void)
{
    static int on = -1;
    if (on < 0) {
        const char *e = getenv("XB_HALF_PIXEL");
#ifdef XB_HALF_PIXEL_DEFAULT
        on = !(e && e[0] == '0');
#else
        on = e && e[0] == '1';
#endif
    }
    return on;
}

/* XB_EDGE_KEEP: a corner on an edge of the view or of the 16:9 canvas is not moved by the half-pixel shift (shader_convert.py), so the frame's first host
 * pixels are covered as the console covers its pixel 0; on unless XB_EDGE_KEEP=0. The user, 2026-12-10: overlays "not entirely covering the top
 * and left side of the screen" */
static int edge_keep_on(void)
{
    static int on = -1;
    if (on < 0) {
        const char *e = getenv("XB_EDGE_KEEP");
        on = !(e && e[0] == '0');
        port_log("half-pixel shift: corners on the view's and canvas's edges %s (XB_EDGE_KEEP)\n", on ? "kept there" : "shifted as the rest");
    }
    return on;
}

/* The Field of view option as a factor: 1 at 100% (each choice's word read once: atoi at every draw's three asks, 2026-12-08) */
static float fov_factor(void)
{
    static int fov_at = -2;
    static float f[XB_FOV_CHOICES];
    int i;
    if (fov_at == -2) fov_at = port_option_find("field-of-view");
    if (fov_at >= 0 && (i = port_option_at(fov_at)) >= 0 && (unsigned)i < XB_FOV_CHOICES) {
        if (!f[i]) f[i] = (float)atoi(xb_fov_word[i]) / 100.0f;
        return f[i];
    }
    return 1.0f;
}

/* A pass's option (make_sharp's sharp_opt, one of a few names), its index kept by the name's pointer */
static int sharp_option(const char *id)
{
    static const char *ids[8];
    static int at[8];
    unsigned k;
    for (k = 0; k < 8 && ids[k] && ids[k] != id; k++) {}
    if (k == 8) return port_option(id);
    if (!ids[k]) ids[k] = id, at[k] = -2;
    return kit_option(id, &at[k]);
}

/* The Bloom strength option's pass (xb_gpu_draw.h make_part): the bloom at 25, 50 or 75%, or NULL for the pass as made (100%, or any other pass) */
static ID3D11PixelShader *bloom_part(const HostShader *ps)
{
#ifdef XB_BLOOM_PART
    static int at = -2;
    int i;
    if (!ps->ps_part[0]) return NULL;
    i = kit_option("bloom-strength", &at);
    return i >= 0 && i < 3 ? ps->ps_part[i] : NULL;
#else
    (void)ps;
    return NULL;
#endif
}

/* The wider view in the game (a game with XB_FOV_FN; on, XB_VIEW_IN_GAME=0 for the shaders' instead): the game's world cameras are widened in the
 * game (xb_gpu_view_angles below) instead of in the shaders, so its culling and sun shadow cascades follow the wider view. pmga2 (2026-12-06): the
 * world and its lighting right at 21:9, 32:9, 4:3 and 130%; its HUD, sized from the same camera, kept to its 16:9 size by xb_gpu_view_unwiden */
static int view_in_game(void)
{
#ifdef XB_FOV_FN
    static int on = -1;
    if (on < 0) on = !(getenv("XB_VIEW_IN_GAME") && getenv("XB_VIEW_IN_GAME")[0] == '0');
    return on;
#else
    return 0;
#endif
}

/* One angle in degrees widened (wide 1, tangent of its half times k) or, read back out of a projection (wide 0), given back as the game's own bits
 * when it is one widened here (worked out again through tan and atan it came back a hair off); any other is left as it is */
static float view_angle(float a, float k, int wide)
{
    static struct { float wide, game; } seen[32];
    static unsigned n;
    float r;
    unsigned i;
    if (!(a > 0.0f && a < 180.0f)) return a;
    if (!wide) {
        for (i = 0; i < 32 && i < n; i++)
            if (fabsf(seen[i].wide - a) < 0.01f) return seen[i].game;
        return a;
    }
    r = 2.0f * atanf(tanf(a * 0.00872664626f) * k) * 57.2957795f;
    for (i = 0; i < 32 && i < n; i++)
        if (seen[i].game == a && seen[i].wide == r) return r;
    seen[n & 31u].wide = r, seen[n & 31u].game = a, n++;
    return r;
}

/* With the view in the game: after the game's angle function (XB_FOV_FN, wide 1) a world camera's horizontal and vertical angles at h and v, widened by
 * the frame's shape and the Field of view option; after the function that reads them back out of a projection (XB_FOV_READ, wide 0) the game's
 * own again, so 8215b808, which rebuilds its projection from them each frame, widens them once (without it the view opened wider every frame).
 * Nothing is written at 16:9 and 100% */
void xb_gpu_view_angles(u32 h, u32 v, int wide)
{
    float f = fov_factor(), kx, ky;
    union { u32 w; float f; } u;
    if (!view_in_game() || s_view[0] <= 0.0f || s_view[1] <= 0.0f) return;
    kx = f / s_view[0], ky = f / s_view[1];
    if (kx == 1.0f && ky == 1.0f) return;
    if (!wide) kx = 1.0f / kx, ky = 1.0f / ky;
    if (kx != 1.0f) u.w = rd32(h), u.f = view_angle(u.f, kx, wide), wr32(h, u.w);
    if (ky != 1.0f) u.w = rd32(v), u.f = view_angle(u.f, ky, wide), wr32(v, u.w);
}

/* With the view in the game: a size the game works out from a camera's side plane (XB_HUD_FIT_FN, pmga2's 821f35a8: the distance that fits the HUD scene's width, from the tangent
 * of the half angle) is put back to what the game's own angle gives, so the HUD keeps its 16:9 size while its camera shows the wider view (and its full size at any field of view). plane:
 * the plane's normal (cos, sin of the half angle); 1 for a camera not widened here */
double xb_gpu_view_unwiden(u32 plane)
{
    union { u32 w; float f; } u;
    float h, o;
    if (!view_in_game()) return 1.0;
    u.w = rd32(plane + 4u);
    if (!(u.f > 0.0f && u.f < 1.0f)) return 1.0;
    h = 2.0f * asinf(u.f) * 57.2957795f;
    o = view_angle(h, 1.0f, 0);
    static int vlog = -1;
    if (vlog < 0) vlog = getenv("XB_VIEW_LOG") != NULL;   /* bring-up: each one in the log */
    if (vlog) port_log("view unwiden: plane %08x sine %g, angle %g, game's %g, frame %u\n", plane, (double)u.f, (double)h, (double)o, xb_frame_number());
    if (o == h) return 1.0;
    return tan(h * 0.00872664626) / tan(o * 0.00872664626) / fov_factor();   /* the distance goes with 1 over the tangent; nearer by the field of view, so the HUD keeps its size at any */
}

/* With the view in the game: the game's "where on the screen is this world point" (xb_game.h XB_SCREEN_FN) projects through the camera, which is
 * widened here, and answers in the HUD canvas's units, +-640 the camera's edge (and its limit). The canvas is only the 16:9 middle of a wider
 * frame, so at 32:9 a crosshair stood at half its distance from the middle. Scaled by the frame over the canvas it stands on its point again and
 * its limit is the frame's edge. XB_HUD_SCREEN=0: as the game answers */
void xb_gpu_view_screen(u32 out)
{
    static int on = -1;
    static unsigned said;
    union { u32 w; float f; } x, y;
    if (on < 0) on = !(getenv("XB_HUD_SCREEN") && getenv("XB_HUD_SCREEN")[0] == '0');
    if (!on || !view_in_game() || s_view[2] <= 0.0f || s_view[3] <= 0.0f || (s_view[2] == 1.0f && s_view[3] == 1.0f)) return;
    x.w = rd32(out), y.w = rd32(out + 8u);
    x.f /= s_view[2], y.f /= s_view[3];
    wr32(out, x.w), wr32(out + 8u, y.w);
    if (!said++) port_log("d3d view: the game's world-to-screen answers scaled to the frame, x %g, y %g (XB_HUD_SCREEN=0: not)\n", 1.0 / (double)s_view[2], 1.0 / (double)s_view[3]);
}

double xb_gpu_view_shape(void)
{
    return view_in_game() && s_view[2] > 0.0f && s_view[2] < 1.0f ? 1.0 / (double)s_view[2] : 1.0;
}

/* The view for this draw (xb_view, tools/shader_convert.py xb_pj, xb_sp and the ortho epilogue): the camera's x and y scales, then 2D's. Only a
 * draw into a frame-sized target takes the frame's shape (s_view, xb_gpu.c) and the field of view option; a shadow map, a reflection or any
 * other target keeps the game's view. With the view in the game (the default where a game has XB_FOV_FN) the game draws its wider view itself
 * and the camera's scales stay 1. The shaders' way (XB_VIEW_IN_GAME=0, or a game without XB_FOV_FN) leaves the game's culling and sun shadow
 * cascades fitted to its 16:9 view: beyond the old edges the floor's shading differs (a box at a 130% field of view), and scaling the pixel
 * shaders' screen matrices (veViewportToCamera, veScreenProjection) to match left the box and showed the cascades' bands (2026-12-06) */
/* The texture slots a pixel shader reads (its HLSL's texN declarations), one bit each; worked out once per table row */
static unsigned ps_tex_slots(const XbShader *psd)
{
    static unsigned short *memo;   /* bit 16 set: worked out */
    unsigned m = 0, i;
    const char *h;
    if (!psd || !psd->hlsl) return 0;
    if (psd >= xb_shader_table && psd < xb_shader_table + xb_shader_count) {
        if (!memo) memo = (unsigned short *)calloc(xb_shader_count, sizeof *memo * 2);
        if (memo && (memo[2 * (psd - xb_shader_table) + 1] & 1u)) return memo[2 * (psd - xb_shader_table)];
    }
    for (h = psd->hlsl; (h = strstr(h, " tex")) != NULL; h += 4)
        if (h >= psd->hlsl + 11 && (!strncmp(h - 9, "Texture2D", 9) || !strncmp(h - 11, "TextureCube", 11) || !strncmp(h - 9, "Texture3D", 9)) && h[4] >= '0' && h[4] <= '9')
            if ((i = (unsigned)atoi(h + 4)) < 16) m |= 1u << i;
    if (memo && psd >= xb_shader_table && psd < xb_shader_table + xb_shader_count)
        memo[2 * (psd - xb_shader_table)] = (unsigned short)m, memo[2 * (psd - xb_shader_table) + 1] = 1;
    return m;
}

/* 2D drawn into the frame is squeezed to the middle 16:9 (v[2], v[3]) so the HUD and menus keep their shape; a 2D draw whose pixel shader reads a
 * frame-sized target is a pass over the frame's own pixels and is not. pmga2's character shadows (ps fba464be, vs f2af938a) light a rectangle
 * around each character, with texture coordinates for the depth and normals it reads under it: squeezed at 32:9 to half its width while the
 * coordinates stayed, each pixel read the depth of a pixel elsewhere, and the characters and poles shadowed themselves in streaks, the shadows'
 * edges came out brushed (the user's 32:9 shot, 2026-12-06; mild at 21:9, none at 16:9 at any size or field of view). XB_VIEW_SCREEN_2D=0 squeezes
 * them as before */
static int reads_frame(const XbShader *psd)
{
    static int on = -1;
    unsigned m, i;
    if (on < 0) { const char *e = getenv("XB_VIEW_SCREEN_2D"); on = !(e && e[0] == '0'); }
    if (!on) return 0;
    m = ps_tex_slots(psd);
    for (i = 0; i < 16; i++)
        if ((m >> i & 1u) && s_tex[i] && s_tex[i]->w == s_tgt_w) return 1;
    return 0;
}

static void view_regs(float *v, const XbShader *psd)
{
    XbHostTex *t = s_target[0] ? s_target[0] : depth_tex();
    float f = fov_factor();
    if (!t || t->w != s_tgt_w) {
        v[0] = v[1] = v[2] = v[3] = 1.0f;
        return;
    }
    v[0] = view_in_game() ? 1.0f : s_view[0] / f, v[1] = view_in_game() ? 1.0f : s_view[1] / f, v[2] = s_view[2], v[3] = s_view[3];
    if ((v[2] != 1.0f || v[3] != 1.0f) && reads_frame(psd)) v[2] = v[3] = 1.0f;
}

/* The HUD in a frame of another shape (a game whose xb_game.h names its HUD's vertex shader, XB_HUD_VS). pmga2 draws its HUD, menus, pause dim and
 * cutscene bars as one scene through the main camera (vs f40239b2, after FXAA), laid out on a 16:9 canvas the kit keeps at its 16:9 size in the
 * middle (xb_gpu_view_unwiden). The wider view showed what the game parks just off that canvas: the pellet, ghost and lives boxes beside it once
 * they had slid out, the RB Pac-Man at the left, and the pause dim and the cutscene bars covered only the middle (the user's 32:9 shots,
 * 2026-12-07). Each such draw's extent is worked out here from its vertices and the camera constants:
 * - a plain-colour piece (no texture 0, or one of 8x8 or less: the game's 4x4 white) reaching the canvas's edge is stretched there to the frame's
 *   edge (xb_hud: x' = x * a + w * b, y the same), so the dim, the bars and the death iris cover the frame;
 * - every other piece is clipped to the canvas (the scissor), so what slides off the 16:9 screen leaves the view there, as at 16:9.
 * XB_HUD_FIT=0 leaves the HUD as before.
 * HUD layout "edges" (Display menu, hud-layout; the user, 2026-12-07: "an option to move the HUD elements out of the 16:9 area and instead be in
 * the periphery of whichever ultrawide aspect ratio is selected"): a piece whose middle is in the canvas's outer third is moved out by the width
 * the frame has beyond the canvas (x' = x + w * (1 - k), the same down for a taller frame), so the lives and pellets sit at the frame's left edge
 * and the boxes slide in from its right edge; what is parked past the canvas moves out of view with it. A frame's pieces after a plain piece
 * covering the canvas (the pause and menu dims) stay where they are: the menus over them are laid out as a whole.
 * A textured piece covering the whole canvas, opaque (no blending) or a frame-sized picture, is a backdrop (the main menu's): the world drawn under it
 * showed beside it at 32:9 (the user's report, 2026-12-07), so the frame beyond the canvas is filled black first, the bars of a 16:9 screen.
 * XB_HUD_BARS=0 leaves the world showing */
static unsigned s_hud_barred;
static unsigned s_hud_stretched, s_hud_clipped, s_hud_moved;
static unsigned s_hud_dim_frame = ~0u;   /* the frame a dim was drawn in (hud_fit): its later pieces are not moved */

static int hud_layout_edges(void)
{
    static int ix = -2;
    if (ix == -2) ix = port_option_find("hud-layout");
    return ix >= 0 && port_option_at(ix) == 1;
}

/* The HUD option off (the user, 2026-12-07: "an option to disable the HUD entirely"): a piece drawn under the game's HUD scene (xb_game.h
 * XB_HUD_NODE_FN, XB_HUD_SCENE: the scene's name read from the UI tree's root node) is not drawn; menus, the pause overlay and the dims are */
static int s_hud_hide;
static unsigned s_hud_hidden;

/* 1 if the piece being drawn is under a scene whose name starts with name (the root node's owner, xb_game.h XB_HUD_NODE_OWNER) */
static int hud_scene_is(const char *name)
{
#ifdef XB_HUD_NODE_FN
    u32 root = xb_d3d_hud_arg(1), owner, i;   /* xb_outer_arg(XB_HUD_NODE_FN), as the game's thread had it at the draw (XB_GQ) */
    if (!root || (owner = rd32(root + XB_HUD_NODE_OWNER)) < 0x10000u) return 0;
    for (i = 0; name[i]; i++)
        if (rd8(owner + XB_HUD_OWNER_NAME + i) != (u8)name[i]) return 0;
    return 1;
#else
    (void)name;
    return 0;
#endif
}

static int hud_hidden_piece(void)
{
#ifdef XB_HUD_NODE_FN
    static int ix = -2;
    if (ix == -2) ix = port_option_find("hud");
    if (ix < 0 || port_option_at(ix) != 0 || !hud_scene_is(XB_HUD_SCENE)) return 0;
    if (!s_hud_hidden++) port_log("d3d HUD: off (Display > HUD): the pieces of scene %s* are not drawn\n", XB_HUD_SCENE);
    return 1;
#else
    return 0;
#endif
}

/* The edges layout decides by a whole element, not by each piece (the user, 2026-12-07: the opening cutscene's dialogue box at 32:9 had its
 * right bracket at the frame's edge while the box stayed in the middle). pmga2 draws a box as a nine-slice under one UI node (the innermost
 * call of xb_game.h XB_HUD_NODE_FN: corners, sides and middle each a piece), so the shift goes by the extent of every piece of that node
 * this frame so far and the frame before. A node not seen the frame before counts only its pieces so far. XB_HUD_GROUP=0: by each piece */
typedef struct { u32 node, frame; float lo[2], hi[2], plo[2], phi[2]; int prev; } HudGroup;
static HudGroup s_hud_group[64];

static void hud_group_extent(const float lo[2], const float hi[2], float glo[2], float ghi[2])
{
    static int on = -1;
    u32 node = 0, f = xb_frame_number();
    HudGroup *g = NULL;
    unsigned i, j;
    glo[0] = lo[0], glo[1] = lo[1], ghi[0] = hi[0], ghi[1] = hi[1];
    if (on < 0) on = !(getenv("XB_HUD_GROUP") && getenv("XB_HUD_GROUP")[0] == '0');
#ifdef XB_HUD_NODE_FN
    node = xb_d3d_hud_arg(0);   /* xb_inner_arg(XB_HUD_NODE_FN), as the game's thread had it at the draw (XB_GQ) */
#endif
    if (!on || !node) return;
    for (i = 0; i < 64 && !g; i++)
        if (s_hud_group[i].node == node) g = &s_hud_group[i];
    if (!g) {   /* a free entry, else the one seen longest ago */
        for (g = &s_hud_group[0], i = 1; i < 64; i++)
            if (s_hud_group[i].frame < g->frame) g = &s_hud_group[i];
        g->node = node, g->frame = f - 2u, g->prev = 0;
        g->lo[0] = g->lo[1] = 1e30f, g->hi[0] = g->hi[1] = -1e30f;
    }
    if (g->frame != f) {
        g->prev = g->frame + 1u == f && g->lo[0] <= g->hi[0];
        for (j = 0; j < 2; j++) g->plo[j] = g->lo[j], g->phi[j] = g->hi[j], g->lo[j] = 1e30f, g->hi[j] = -1e30f;
        g->frame = f;
    }
    for (j = 0; j < 2; j++) {
        if (lo[j] < g->lo[j]) g->lo[j] = lo[j];
        if (hi[j] > g->hi[j]) g->hi[j] = hi[j];
        glo[j] = g->lo[j], ghi[j] = g->hi[j];
        if (g->prev && g->plo[j] < glo[j]) glo[j] = g->plo[j];
        if (g->prev && g->phi[j] > ghi[j]) ghi[j] = g->phi[j];
    }
}

/* One axis of a piece in the edges layout: the shift (clip units) that moves it to the frame's edge, 0 for one in the middle third */
static float hud_edge_shift(float lo, float hi, float k)
{
    float c = (lo + hi) * 0.5f / k;
    if (k >= 0.999f || (c > -1.0f / 3.0f && c < 1.0f / 3.0f)) return 0.0f;
    return c < 0.0f ? -(1.0f - k) : 1.0f - k;
}

/* 1 if the piece being drawn belongs to a UI template pinned to a point in the world (xb_game.h XB_HUD_WORLD, name starts comma apart: the
 * crosshairs): its place is the world's, so the edges layout must not move it nor the canvas clip it. XB_HUD_PINNED=0: as any other piece */
static int hud_template_in(const char *n)   /* the template's name starts with one of these: that one's length, else 0 */
{
#ifdef XB_HUD_NODE_TEMPLATE
    u32 node = xb_d3d_hud_arg(0), owner, i;
    if (!node || (owner = rd32(node + XB_HUD_NODE_TEMPLATE)) < 0x10000u) return 0;
    while (*n) {
        for (i = 0; n[i] && n[i] != ',' && rd8(owner + XB_HUD_OWNER_NAME + i) == (u8)n[i]; i++) {}
        if (!n[i] || n[i] == ',') return (int)i;
        while (*n && *n != ',') n++;
        if (*n) n++;
    }
#else
    (void)n;
#endif
    return 0;
}
static int hud_world_pinned(void)
{
#ifdef XB_HUD_WORLD
    static int on = -1;
    static unsigned said;
    if (on < 0) on = !(getenv("XB_HUD_PINNED") && getenv("XB_HUD_PINNED")[0] == '0');
    if (!on || !hud_template_in(XB_HUD_WORLD)) return 0;
    if (!said++) port_log("d3d HUD: a piece pinned to the world (one of %s) stays at its point, not moved or clipped (XB_HUD_PINNED=0: not)\n", XB_HUD_WORLD);
    return 1;
#else
    return 0;
#endif
}

static int hud_fit_on(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("XB_HUD_FIT"); on = !(e && e[0] == '0'); }
    return on;
}

/* One axis of a plain piece: [lo, hi] (clip units over w) on a canvas of half-width k, as a map a * u + b; 0 if it doesn't reach the canvas's edge */
static int hud_axis(float lo, float hi, float k, float *a, float *b)
{
    float nlo = lo, nhi = hi;
    if (!(hi > lo) || k <= 0.0f || k >= 0.999f) return 0;
    if (lo <= -0.995f * k) nlo = lo / k;
    if (hi >= 0.995f * k) nhi = hi / k;
    if (nlo == lo && nhi == hi) return 0;
    *a = (nhi - nlo) / (hi - lo), *b = nlo - lo * *a;
    return 1;
}

/* A particle draw of the game's HUD scene (xb_game.h XB_HUD_FX_VS): a HUD piece as XB_HUD_VS's are: moved, clipped and hidden with them. XB_HUD_FX=0: not */
static int hud_fx_piece(void)
{
#ifdef XB_HUD_FX_VS
    static int on = -1;
    static unsigned n;
    if (s_vs_addr != XB_HUD_FX_VS) return 0;
    if (on < 0) on = !(getenv("XB_HUD_FX") && getenv("XB_HUD_FX")[0] == '0');
    if (!on || !hud_scene_is(XB_HUD_SCENE)) return 0;
    if (!n++) port_log("d3d HUD: the HUD scene's particles (vertex shader %08x) are placed as its pieces are (XB_HUD_FX=0: not)\n", s_vs_addr);
    return 1;
#else
    return 0;
#endif
}

#ifdef XB_HUD_VS
/* a HUD piece's extent (clip units over w) from its vertices and the camera's constants; 0 when it has none or is behind the camera */
static int hud_extent(unsigned nrows, unsigned nattr, const float *vdata, float lo[2], float hi[2])
{
    const float *c = s_const[0], fx = c[XB_HUD_FIXED];
    unsigned r, j;
    lo[0] = lo[1] = 1e30f, hi[0] = hi[1] = -1e30f;
    if (nattr <= XB_HUD_POS_ATTR) return 0;
    for (r = 0; r < nrows; r++) {
        const float *p = vdata + (size_t)r * nattr * 4u + XB_HUD_POS_ATTR * 4u;
        float x = p[0] * fx, y = p[1] * fx, z = p[2] * fx, o[4];
        for (j = 0; j < 4; j++) o[j] = x * c[4 * XB_HUD_MAT + j] + y * c[4 * (XB_HUD_MAT + 1) + j] + z * c[4 * (XB_HUD_MAT + 2) + j] + c[4 * (XB_HUD_MAT + 3) + j];
        if (o[3] <= 1e-6f) return 0;
        o[0] /= o[3], o[1] /= o[3];
        for (j = 0; j < 2; j++) {
            if (o[j] < lo[j]) lo[j] = o[j];
            if (o[j] > hi[j]) hi[j] = o[j];
        }
    }
    return nrows != 0;
}
#endif

static void hud_fit(unsigned nrows, unsigned nattr, const float *vdata)
{
    s_hud[0] = s_hud[1] = s_hud[2] = s_hud[3] = 0.0f, s_hud_clip = 0;
#ifdef XB_HUD_VS
    {
        float kx = s_view[2], ky = s_view[3], lo[2], hi[2], ax = 1, bx = 0, ay = 1, by = 0;
        const XbHostTex *t0 = s_tex[0];
        int plain, sx, sy, fx_piece = hud_fx_piece(), piece = s_vs_addr == XB_HUD_VS || fx_piece;
        if (piece && hud_hidden_piece()) { s_hud_hide = 1; return; }
        {   /* XB_HUD_LOG / "hudlog": that frame's draws after its first HUD piece made with another vertex shader (the HUD's particles) */
            static unsigned first = ~0u;
            if (s_vs_addr == XB_HUD_VS) first = xb_frame_number();
            else if (first == xb_frame_number() && (long)first == xb_hud_log_live) {
                char st[1400];
                xb_stack_line_r3(st, sizeof st);
                port_log("hud other: vs %08x ps %08x, %u rows of %u, depth state %s, target %ux%u, texture 0 %ux%u, vte %u, root %08x node %08x; calls%s\n", s_vs_addr, s_ps_addr, nrows, nattr,
                         depth_for_draw() == s_depth_off ? "off" : "on", s_target[0] ? s_target[0]->w : 0, s_target[0] ? s_target[0]->h : 0, t0 ? t0->w : 0, t0 ? t0->h : 0, xb_rs(304),
                         xb_d3d_hud_arg(1), xb_d3d_hud_arg(0), st);
            }
        }
        if (!piece || !hud_fit_on() || (kx >= 0.999f && ky >= 0.999f) || !s_target[0] || s_target[0]->w != s_tgt_w) return;
        if (!hud_extent(nrows, nattr, vdata, lo, hi) || hud_world_pinned()) return;
        plain = !fx_piece && (!t0 || (t0->w <= 8 && t0->h <= 8));
        /* a plain piece on the canvas reaching its edge: stretched to the frame's edge */
        /* The edges layout: a plain piece reaching one side edge of the canvas but not covering its height, its middle in an outer third, is a
         * box's fill (the checkpoint box sliding in at the right: stretched, its left edge stayed in the 16:9 middle while the box's other pieces
         * moved out, the user's 32:9 report 2026-12-07): moved with them below, not stretched. The death iris's side quads cover the height
         * (x -1.17..-0.17, y -1..1 at 32:9, level 1 headless) and the dims and bars the width, so they are still stretched */
        if (plain && hud_layout_edges() && s_hud_dim_frame != xb_frame_number() && !(lo[1] <= -0.95f * ky && hi[1] >= 0.95f * ky) &&
            !(lo[0] <= -0.995f * kx && hi[0] >= 0.995f * kx) && hud_edge_shift(lo[0], hi[0], kx) != 0.0f) {
            static unsigned said;
            if (!said++) port_log("d3d HUD: the edges layout: a plain box fill at x %.3f..%.3f, y %.3f..%.3f moved with its box, not stretched\n",
                                  (double)lo[0], (double)hi[0], (double)lo[1], (double)hi[1]);
        } else if (plain && lo[0] < kx && hi[0] > -kx && lo[1] < ky && hi[1] > -ky) {
            sx = hud_axis(lo[0], hi[0], kx, &ax, &bx);
            sy = hud_axis(lo[1], hi[1], ky, &ay, &by);
            if (sx || sy) {
                s_hud[0] = ax, s_hud[1] = bx, s_hud[2] = ay, s_hud[3] = by;
                if (!s_hud_stretched++) port_log("d3d HUD (XB_HUD_VS %08x): a plain piece reaching the 16:9 canvas's edge (x %.3f..%.3f, y %.3f..%.3f of %.3f, %.3f) is stretched to the frame's edge; the rest of the HUD is clipped to the canvas (XB_HUD_FIT=0: neither)\n",
                                                 XB_HUD_VS, (double)lo[0], (double)hi[0], (double)lo[1], (double)hi[1], (double)kx, (double)ky);
            }
        }
        if (!plain && t0 && lo[0] <= -0.995f * kx && hi[0] >= 0.995f * kx && lo[1] <= -0.995f * ky && hi[1] >= 0.995f * ky &&
            (!xb_rs(60) || (t0->w >= 1280 && t0->h >= 720))) {   /* a backdrop: bars beside it */
            static int bars = -1;
            s_hud_dim_frame = xb_frame_number();   /* the menu over it is laid out as a whole: the edges layout leaves its pieces in the middle */
            if (bars < 0) bars = !(getenv("XB_HUD_BARS") && getenv("XB_HUD_BARS")[0] == '0');
            if (bars) {
                clear_outside_canvas();   /* xb_gpu.c */
                if (!s_hud_barred++) port_log("d3d HUD: a backdrop covering the 16:9 canvas (texture 0 %ux%u, blending %s): the frame beside it filled black (XB_HUD_BARS=0: not)\n",
                                              t0->w, t0->h, xb_rs(60) ? "on" : "off");
            }
        }
        if (plain && lo[0] <= -0.95f * kx && hi[0] >= 0.95f * kx && lo[1] <= -0.95f * ky && hi[1] >= 0.95f * ky) s_hud_dim_frame = xb_frame_number();
        else if (s_hud[0] == 0.0f && hud_layout_edges() && s_hud_dim_frame != xb_frame_number()
#ifdef XB_HUD_WHOLE
                 && !hud_scene_is(XB_HUD_WHOLE)   /* a scene laid out as a whole (xb_game.h): the dialogue box and its speaker's portrait together */
#endif
                ) {   /* the edges layout */
            float glo[2], ghi[2], mx, my;
            hud_group_extent(lo, hi, glo, ghi);
            mx = hud_edge_shift(glo[0], ghi[0], kx), my = hud_edge_shift(glo[1], ghi[1], ky);
            if (mx != 0.0f || my != 0.0f) {
                s_hud[0] = 1.0f, s_hud[1] = mx, s_hud[2] = 1.0f, s_hud[3] = my;
                if (!s_hud_moved++) port_log("d3d HUD: the edges layout: a piece at x %.3f..%.3f, y %.3f..%.3f moved %.3f, %.3f to the frame's edge\n", (double)lo[0], (double)hi[0],
                                             (double)lo[1], (double)hi[1], (double)mx, (double)my);
            }
        }
        if (s_hud[0] == 0.0f && (lo[0] < -kx * 1.001f || hi[0] > kx * 1.001f || lo[1] < -ky * 1.001f || hi[1] > ky * 1.001f)) s_hud_clip = 1, s_hud_clipped++;
        {   /* XB_HUD_LOG=frame (bring-up): each HUD piece of that frame, its extent, what was done and the guest calls that drew it */
            static long at = -2;
            static unsigned n_str;   /* XB_HUD_LOG=s: every piece stretched on one side only, its frame first (the first 2000) */
            int one = s_hud[0] != 0.0f && !(s_hud[0] == 1.0f && s_hud[2] == 1.0f) && !(lo[0] <= -0.995f * kx && hi[0] >= 0.995f * kx);
            if (at == -2) at = getenv("XB_HUD_LOG") ? (getenv("XB_HUD_LOG")[0] == 's' ? -3 : atol(getenv("XB_HUD_LOG"))) : -1;
            if (at == -3 && one && n_str++ < 2000) port_log("frame %u: ", xb_frame_number());
            if ((at >= 0 && (long)xb_frame_number() == at) || (long)xb_frame_number() == xb_hud_log_live ||(at == -3 && one && n_str <= 2000)) {
                char st[1400];
                xb_stack_line_r3(st, sizeof st);
                port_log("hud piece: x %.4f..%.4f y %.4f..%.4f (canvas %.3f %.3f), texture 0 %ux%u, %s%s; calls%s\n", (double)lo[0], (double)hi[0], (double)lo[1], (double)hi[1],
                         (double)kx, (double)ky, t0 ? t0->w : 0, t0 ? t0->h : 0, s_hud[0] == 1.0f && s_hud[2] == 1.0f ? "moved" : s_hud[0] != 0.0f ? "stretched" : s_hud_clip ? "clipped" : "kept",
                         plain ? ", plain" : "", st);
                if (getenv("XB_HUD_LOG_NODE")) {   /* =ADDR: the object the outermost call of ADDR was given (a UI tree's root), and its nodes on the way in */
                    u32 fn = (u32)strtoul(getenv("XB_HUD_LOG_NODE"), NULL, 16), root = xb_outer_arg(fn);
                    xb_obj_line(root, st, sizeof st);
                    port_log("hud node %08x:%s\n", root, st);
                    if (root) {
                        u32 o4 = rd32(root + 4u), oc = rd32(root + 0xcu);
                        xb_obj_line(o4, st, sizeof st);
                        port_log("hud node owner %08x:%s\n", o4, st);
                        xb_obj_line(oc, st, sizeof st);
                        port_log("hud node +c %08x:%s\n", oc, st);
                    }
                }
            }
        }
    }
#else
    (void)nrows, (void)nattr, (void)vdata;
#endif
}

/* The shadow filters' grid (a game whose xb_game.h names its shadow passes, XB_SHADOW_PS). pmga2's sun and character shadows are a hand-made PCF: nine
 * point taps at whole-texel offsets around the point, blended by the texture weights. The host makes the maps larger (3x at 2160 lines), and on the host's
 * texels the nine taps spanned a third of the console's width: a narrow edge, stepped along the map's texels (the user's 32:9 shot, 2026-12-07). Their
 * taps now step a grid of the game's texels times shadow-softness over shadow-quality (tools/shader_convert.py, each tap the centre of its texel
 * on that grid, as the console's point fetch), on the maps' slots only (not the frame-sized depth and normals the character pass reads):
 * - Shadow quality 1, 2 or 4: the grid that many times finer (the maps made at least that large, xb_gpu.c frame_scale);
 * - Shadow softness 1, 1.5, 2 or 3: the grid that many times coarser, the edge as many times wider.
 * Original and original is the console's filter. 0 for any other pass. XB_TEX_SCALE=0 leaves the host's texels as before 2026-12-07 */
#ifdef XB_SHADOW_PS
static const u32 k_shadow_ps[] = {XB_SHADOW_PS};
static float shadow_grid(const XbShader *psd)
{
    static int on = -1;
    unsigned i;
    if (on < 0) { const char *e = getenv("XB_TEX_SCALE"); on = !(e && e[0] == '0'); }
    if (!psd || !on) return 0.0f;
    for (i = 0; i < sizeof k_shadow_ps / sizeof *k_shadow_ps && k_shadow_ps[i] != psd->addr; i++) {}
    if (i == sizeof k_shadow_ps / sizeof *k_shadow_ps) return 0.0f;
    return shadow_grid_size();   /* xb_gpu_draw.h */
}
#else
static float shadow_grid(const XbShader *psd) { (void)psd; return 0.0f; }
#endif

/* The kit's registers (b2) for this draw: 240 bytes used, 256 kept so a ring block is whole */
static void kit_regs(u32 kb[64], const XbShader *psd)
{
    float *k = (float *)kb;
    u32 *g = kb + 8;
    unsigned i;
    memset(kb, 0, 64 * sizeof(u32));
    /* render state 304 off (the library writes 0x400 where on is 0x43f to the viewport control): the vertices are the game's pixels, whose centres are
     * at whole numbers. Render states 96 alpha test, 100 reference, 104 comparison; 7 is always */
    k[0] = 2.0f / (float)s_game_w;
    k[1] = 2.0f / (float)s_game_h;
    k[2] = xb_rs(304) ? 0.0f : 1.0f;
    k[3] = zflip_vs_on() ? 1.0f : 0.0f;   /* xb_vte.w: z = w - z, the console's depth for an upside-down range (zflip_vs_on) */
    k[4] = (float)xb_rs(100);
    k[5] = dev_words_on() ? ((s_dw[1] & 8u) ? (float)(s_dw[1] & 7u) : 7.0f) : xb_rs(96) ? (float)xb_rs(104) : 7.0f;
    /* xb_at.z: the converted pixel shader's colour times 2^(render target 0's exponent bias) with XB_COGBOX_RT_BIAS=1 (COGBox's rule,
     * xb_xenos_colour.h; shader_convert.py's epilogue), else exactly 1 */
    k[6] = xb_cogbox_rt_bias() ? xenos_exp_bias_factor(s_target_bias[0]) : 1.0f;
    k[7] = target_clamp_mode();
    /* xb_gam: each bound decoded texture's gamma channels (xb_xenos_gamma.h), slots 0..7 in .x and 8..15 in .y, 4 bits a slot; .z XB_SHADER_KILL */
    g[2] = shader_kill_on() ? 1u : 0u;
    g[3] = edge_keep_on() ? 1u : 0u;   /* xb_gam.w: a corner on an edge not moved by the half-pixel shifts (XB_EDGE_KEEP) */
    /* xb_hp: half a pixel of the game's viewport in clip units (XB_HALF_PIXEL) */
    k[12] = half_pixel_on() && s_vp.w > 0.0f ? 1.0f / s_vp.w : 0.0f;
    k[13] = half_pixel_on() && s_vp.h > 0.0f ? 1.0f / s_vp.h : 0.0f;
    /* xb_hp.z: the game's pixels per host pixel, for a pixel shader's PsParamGen register (shader_convert.py param_gen_reg): pmga2's sun pass
     * turns the pixel's position in the game's 1280x720 into its point in the world (2026-12-05) */
    k[14] = scale_x(s_vp.w) > 0.0f ? 1.0f / scale_x(s_vp.w) : 1.0f;
    k[15] = scale_y(s_vp.w) > 0.0f ? 1.0f / scale_y(s_vp.w) : 1.0f;   /* xb_hp.w: the same down (the frame's own shape, xb_gpu.c s_wide) */
    if (s_dl_bound) k[14] /= s_dl_r, k[15] /= s_dl_r;   /* DLSS's twins: a host pixel is larger */
    view_regs(k + 16, psd);   /* xb_view */
    for (i = 0; i < 16; i++)
        if (s_tex[i]) g[i >> 3] |= (xb_tex_gamma[i] & 15u) << ((i & 7u) * 4u);
    for (i = 0; i < 4; i++) k[20 + i] = s_hud[i];   /* xb_hud (hud_fit) */
    k[56] = s_st_shift, k[57] = s_st_piece ? 0.0f : s_st_conv;   /* xb_eye: 3D output's shift for this eye and the convergence distance (xb_gpu_stereo.h) */
    {   /* xb_tsc: a shadow pass's maps, the host texels per texel of its filter's grid (shadow_grid); 0 leaves the host's texels */
        float f = shadow_grid(psd);
        for (i = 0; f > 0.0f && i < 16; i++)
            if (s_tex[i] && !s_tex[i]->depth && s_tex[i]->w != s_tgt_w)
                k[24 + 2 * i] = (s_tex[i]->gsx > 0.0f ? s_tex[i]->gsx : 1.0f) * f, k[25 + 2 * i] = (s_tex[i]->gsy > 0.0f ? s_tex[i]->gsy : 1.0f) * f;
    }
}

/* XB_SLOT_USE (on unless 0): a draw binds textures and samplers only in the slots its pixel shader declares (register(tN) or register(sN) in its
 * HLSL); the others are left empty and the default sampler. The fetch constants of slots a shader never reads still named textures, which
 * changed from draw to draw and made the 16-slot binds go to the driver again (pmga2's heavy stage, 2026-12-08). A shader cannot read a slot it
 * does not declare, so the picture is the same. With no HLSL (or XB_FLAT_PS) every slot, as before */
static u32 slot_use(HostShader *ps, const XbShader *psd)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("XB_SLOT_USE"); on = !(e && e[0] == '0'); }
    if (!on || !ps || !psd || !psd->hlsl || s_flat_ps) return 0xffffu;
    if (!ps->slot_use_ok) {
        const char *p = psd->hlsl;
        u32 m = 0;
        while ((p = strstr(p, "register(")) != 0) {
            p += 9;
            if ((*p == 't' || *p == 's') && p[1] >= '0' && p[1] <= '9') {
                unsigned n = (unsigned)atoi(p + 1);
                m |= n < 16u ? 1u << n : 0xffffu;   /* a slot past 15: every slot, as before */
            }
        }
        ps->slot_use = m, ps->slot_use_ok = 1;
    }
    return ps->slot_use;
}

/* A buffer mapped with a discard and filled: the old path's upload */
static int cb_fill(ID3D11Buffer *b, const void *p, unsigned n)
{
    D3D11_MAPPED_SUBRESOURCE m;
    if (FAILED(ID3D11DeviceContext_Map(s_ctx, (ID3D11Resource *)b, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) return 0;
    memcpy(m.pData, p, n);
    ID3D11DeviceContext_Unmap(s_ctx, (ID3D11Resource *)b, 0);
    return 1;
}

/* Sends the draw's constants and binds every state it draws with. legacy: the old path (see the top). Returns sf, whether the filter skipped
 * states this draw (draw_issue's index buffer follows it) */
static int draw_bind(int legacy, HostShader *vs, HostShader *ps, const XbShader *psd, ID3D11Buffer *vb, unsigned stride, unsigned prim)
{
    ID3D11ShaderResourceView *srv[16];
    D3D11_PRIMITIVE_TOPOLOGY topo;
    float bf[4] = {0, 0, 0, 0};
    unsigned i;
    int sf, ring = s_ring && !legacy;
    u32 kb[64];

    if (legacy) {   /* the old path: all 512 registers and the kit's 64 bytes into their own buffers, every state bound again */
        xb_gpu_filter_reset();
        for (i = 0; i < 2; i++) cb_fill(s_cb[i], s_const[i], 256u * 16u);
    } else {
        ring_room(RING_DRAW);   /* XB_CB_RING: this draw's blocks fit before any is written */
        for (i = 0; i < 2; i++) {
            if (gpu_const_fast() && ((const_peek() && !s_const_dirty[i]) || !InterlockedExchange(&s_const_dirty[i], 0))) {   /* unchanged since its last upload: the buffer holds it */
                if (gpu_const_check()) {
                    s_const_skips++;
                    if (memcmp(s_const_sent[i], s_const[i], 256 * 16) && !s_const_skips_bad++)
                        port_log("const check (XB_CONST_CHECK): a skipped upload of constant buffer %u would have sent other bytes\n", i);
                    if (s_const_skips % 100000 == 0) port_log("const check (XB_CONST_CHECK): %lld uploads skipped, %lld would have sent other bytes\n", s_const_skips, s_const_skips_bad);
                }
                continue;
            }
            if (ring) {   /* XB_CB_RING */
                UINT at = ring_put(s_const[i], 256u * 16u);
                if (at == ~0u) s_const_dirty[i] = 1;
                else {
                    s_cb_first[i] = at / 16u;
                    if (gpu_const_check()) memcpy(s_const_sent[i], s_const[i], 256 * 16);
                }
            } else if (cb_fill(s_cb[i], s_const[i], 256u * 16u)) {
                if (gpu_const_check()) memcpy(s_const_sent[i], s_const[i], 256 * 16);
            } else
                s_const_dirty[i] = 1;   /* not sent: again at the next draw */
        }
    }
    {   /* MSAA: a surface this draw samples, its twin's newer picture resolved into it first */
        u32 use = slot_use(ps, psd);
        for (i = 0; i < 16; i++)
            if (s_tex[i] && (use >> i & 1u)) s_ms_why = "a draw samples it", ms_read(s_tex[i]);
    }
    bind_targets();
    sf = !legacy && set_filter_on() && s_sf.valid;   /* XB_SET_FILTER: what the context holds is known (bind_targets clears it when the targets change) */
    kit_regs(kb, psd);   /* the kit's registers (b2); XB_SET_FILTER: sent only when they changed */
    if (legacy) cb_fill(s_kit_cb, kb, 240);
    else if (!set_filter_on() || !s_kit_have || memcmp(kb, s_kit_last, sizeof s_kit_last)) {
        if (ring) {
            UINT at = ring_put(kb, 256u);
            if (at != ~0u) s_kit_first = at / 16u, memcpy(s_kit_last, kb, sizeof s_kit_last), s_kit_have = 1;
        } else if (cb_fill(s_kit_cb, kb, 240))
            memcpy(s_kit_last, kb, sizeof s_kit_last), s_kit_have = 1;
    }
    if (ring) {
        ring_unmap();   /* XB_RING_ONE_MAP: the blocks written, the ring unmapped before it is bound (xb_gpu_ring.h) */
        bind_cb(sf, 0, 0, s_ring, s_cb_first[0], 256u);
        bind_cb(sf, 1, 1, s_ring, s_cb_first[1], 256u);
        bind_cb(sf, 0, 2, s_ring, s_kit_first, 16u);
        bind_cb(sf, 1, 2, s_ring, s_kit_first, 16u);
    } else {
        bind_cb(sf, 0, 0, s_cb[0], 0, 0);
        bind_cb(sf, 1, 1, s_cb[1], 0, 0);
        bind_cb(sf, 0, 2, s_kit_cb, 0, 0);
        bind_cb(sf, 1, 2, s_kit_cb, 0, 0);
    }
    {
        ID3D11SamplerState *sm[16];
        u32 use = slot_use(ps, psd);   /* XB_SLOT_USE */
        for (i = 0; i < 16; i++) sm[i] = s_tex[i] && (use >> i & 1u) ? sampler_for_draw(i) : s_sampler;
        if (!sf || memcmp(sm, s_sf.sm, sizeof sm)) ID3D11DeviceContext_PSSetSamplers(s_ctx, 0, 16, sm), memcpy(s_sf.sm, sm, sizeof sm);
        for (i = 0; i < 16; i++) srv[i] = s_tex[i] && (use >> i & 1u) ? s_tex[i]->srv : 0;
    }
    if (!sf || memcmp(srv, s_sf.srv, sizeof srv)) ID3D11DeviceContext_PSSetShaderResources(s_ctx, 0, 16, srv), memcpy(s_sf.srv, srv, sizeof srv);
    {
        ID3D11RasterizerState *r = raster_for_draw();
        ID3D11BlendState *bl;
        ID3D11DepthStencilState *dss;
        D3D11_RECT rc;
        int clip = scissor_for_draw(&rc);   /* render state 200 on: the game's scissor rectangle */
        if (clip && s_dl_bound) dl_scissor(&rc);   /* DLSS: at the twins' size */
        UINT sref;
        if (clip) r = raster_scissored(r);
        if (!sf || r != s_sf.rs) ID3D11DeviceContext_RSSetState(s_ctx, r), s_sf.rs = r;
        if (clip && (!sf || memcmp(&rc, &s_sf.sc, sizeof rc))) ID3D11DeviceContext_RSSetScissorRects(s_ctx, 1, &rc), s_sf.sc = rc;
        if (xb_rs(60)) blend_factor(bf);
        bl = !psd ? no_colour_blend() : s_flat_ps ? 0 : blend_for_draw();
        if (!sf || bl != s_sf.bs || memcmp(bf, s_sf.bf, sizeof bf)) ID3D11DeviceContext_OMSetBlendState(s_ctx, bl, bf, 0xFFFFFFFF), s_sf.bs = bl, memcpy(s_sf.bf, bf, sizeof bf);
        dss = depth_for_draw();
        sref = xb_rs(132) & 255u;   /* render state 132: the stencil reference */
        if (!sf || dss != s_sf.ds || sref != s_sf.sref) ID3D11DeviceContext_OMSetDepthStencilState(s_ctx, dss, sref), s_sf.ds = dss, s_sf.sref = sref;
    }
    if (!sf || vs->layout != s_sf.il) ID3D11DeviceContext_IASetInputLayout(s_ctx, vs->layout), s_sf.il = vs->layout;
    {
        UINT st = stride, off = legacy ? 0 : s_vb_off;   /* XB_VB_RING: the ring's block (xb_gpu_vbring.h); the old path draws from its own buffer */
        if (!sf || vb != s_sf.vb || st != s_sf.vstride || off != s_sf.voff) ID3D11DeviceContext_IASetVertexBuffers(s_ctx, 0, 1, &vb, &st, &off), s_sf.vb = vb, s_sf.vstride = st, s_sf.voff = off;
    }
    topo = prim == 6 ? D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP : D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
    if (!sf || topo != s_sf.topo) ID3D11DeviceContext_IASetPrimitiveTopology(s_ctx, topo), s_sf.topo = topo;
    {
        ID3D11GeometryShader *g = prim == 8 ? vs->gs : 0;
        ID3D11PixelShader *p = !ps ? 0 : s_flat_ps ? s_flat_ps : hb_variant(ps, psd) ? ps->ps_hdr :   /* native HDR's edit (xb_gpu_hb.h) */
                               ps->ps_sharp && !sharp_option(ps->sharp_opt) ? ps->ps_sharp : bloom_part(ps) ? bloom_part(ps) : ps->ps;
        if (!sf || vs->vs != s_sf.vs) ID3D11DeviceContext_VSSetShader(s_ctx, vs->vs, 0, 0), s_sf.vs = vs->vs;
        if (!sf || g != s_sf.gs) ID3D11DeviceContext_GSSetShader(s_ctx, g, 0, 0), s_sf.gs = g;
        if (!sf || p != s_sf.ps) ID3D11DeviceContext_PSSetShader(s_ctx, p, 0, 0), s_sf.ps = p;
    }
    /* After the old path the filter holds what it bound, so the next draw's filter starts from the context as it is */
    if (set_filter_on()) s_sf.valid = 1;
    return sf;
}

/* The draw itself: its index buffer (unless the filter knows it is bound), the filter's check, the call */
static void draw_issue(int sf, int legacy, ID3D11Buffer *ixb, unsigned nverts)
{
    if (ixb && (!sf || ixb != s_sf.ib)) ID3D11DeviceContext_IASetIndexBuffer(s_ctx, ixb, DXGI_FORMAT_R32_UINT, 0), s_sf.ib = ixb;
    if (!legacy && set_filter_on() && sf_check_every() && ++s_sfc_n % sf_check_every() == 0) sf_check(ixb);   /* XB_SET_FILTER_CHECK */
    if (ixb)
        ID3D11DeviceContext_DrawIndexed(s_ctx, nverts, 0, 0);
    else
        ID3D11DeviceContext_Draw(s_ctx, nverts, 0);
}
