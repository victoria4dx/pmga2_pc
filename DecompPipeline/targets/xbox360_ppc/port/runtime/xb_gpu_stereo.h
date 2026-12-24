/* xb_gpu.c: stereoscopic 3D's second eye (base/present_stereo.c has the choice, the numbers and the outputs). One translation unit with it.
 *
 * The user, 2026-12-07: "Add stereoscopic 3D support to the game by using a second camera view and fix shaders that are broken in 3D mode". The
 * game draws its frame once; with 3D output on, every draw into the frame's targets is made twice, once for each eye:
 * - Each target such a draw writes (and its depth texture, and each texture a resolve of one writes) gets a twin of the same size and format, made
 *   from it the first time. For the right eye every twin's texture and views take their record's place (st_enter), so the binding, the clears, the
 *   resolves and native HDR's high-brightness buffer (its own state per eye, hb_eye_swap) work on the right eye's pictures unchanged, then go back
 *   (st_leave). A draw is an eye's when its target has a twin or its viewport is the frame's or a fraction of it (map_width: not a shadow map's),
 *   so the shadow maps are drawn once and both eyes read them. Draws alternate which eye goes first, so a run of draws keeps its targets bound.
 * - The second camera: a perspective position from the camera's matrix (tools/shader_convert.py, the vertex shaders with veLocalToProjection)
 *   moves across by xb_eye.x (w - xb_eye.y): each eye's shift at infinity (-left, +right) times how far the point is past the convergence
 *   distance, the screen's plane, where both eyes agree. That is the picture of a camera moved sideways by half the eyes' distance with its view
 *   turned in to meet at that plane. 2D (w 1) is not moved: it stays at the screen; the HUD's scene has places of its own (xb_gpu_eyehud.h).
 * - The shift at infinity is the strength setting's, less where the depth setting holds a deep view nearer (st_frame, 2026-12-23): the farthest thing in view
 *   lies conv / distance short of the full shift, and that is kept within the depth's limit. The whole picture's separation goes down with it: a
 *   shift that bent with the distance would bend straight edges and break the passes that turn pixels back into points.
 * - The shaders the shift breaks are the passes that turn a pixel back into a point (pmga2's sun, fog and shadow passes, soft particles: 48 pixel
 *   shaders with veViewportToCamera) or a point into a pixel (veScreenProjection, 58 shaders): their matrices are given the eye's shift for the
 *   draw (st_patch), so a pixel turns back into the point the moved camera saw there, and a point finds its pixel in the eye's picture. The
 *   pixel's x (PsParamGen, the game's pixels) is moved back by K (1 - c / w), K the eye's shift in pixels, c the convergence and 1 / w = a + b d
 *   read from the matrix's own depth column; a point's screen x is moved by half the shift (texture units) times (h - lambda c), h the matrix's
 *   weight row. A matrix of another form is left as it is (logged once).
 * The present (xb_gpu_present) draws the left eye's picture into its half of the frame and the right eye's twin into the other, each a little
 * larger than its half and cut there, so the strip only the moved camera sees (outside the game's view and its shadow maps) is not shown.
 * The kit's registers are compared whole before they are sent again (xb_gpu_ring.h s_kit_last, 240 bytes): xb_eye is the last of them.
 * XB_STEREO=0 keeps one eye whatever the menu says. */
static volatile LONG s_const_dirty[2];   /* xb_gpu_draw.h's (defined there) */
static int s_st_on, s_st_mode;           /* 3D output this frame (the menu's choice at the frame's start) */
static int s_st_right;                   /* the right eye's pass: the twins are in their records' places */
static float s_st_shift;                 /* this draw's eye shift (xb_eye.x, kit_regs): -sep left, +sep right, 0 one eye */
static float s_st_sep, s_st_conv;
static float s_st_sep_max;               /* the shift where the depth setting holds nothing back: the settings' alone, so the present's crop keeps its size */
static int s_st_piece;                   /* this draw is a HUD piece, moved by s_st_hud towards the viewer whatever its w (xb_gpu_eyehud.h) */
static float s_st_hud;
static unsigned s_st_flip, s_st_draws, s_st_twins;
static XbHostTex *s_st_list[128];
static unsigned s_st_n;
static float s_st_saved[2][2][16];       /* the registers st_patch changed: stage, matrix, 4 registers */
static int s_st_saved_at[2][2] = {{-1, -1}, {-1, -1}};   /* their first register, -1 none */

static int st_has(const XbHostTex *t) { return t && t->etex && t->ew == t->w && t->eh == t->h; }

static void st_release_twin(XbHostTex *t)
{
    if (!t) return;
    if (t->esrv) ID3D11ShaderResourceView_Release(t->esrv);
    if (t->ertv) ID3D11RenderTargetView_Release(t->ertv);
    if (t->edsv) ID3D11DepthStencilView_Release(t->edsv);
    if (t->etex) ID3D11Texture2D_Release(t->etex);
    t->esrv = 0, t->ertv = 0, t->edsv = 0, t->etex = 0, t->ew = t->eh = 0;
}

/* t's twin, made from it (its picture copied) the first time or after t was made again at another size */
static int st_twin(XbHostTex *t)
{
    D3D11_TEXTURE2D_DESC d;
    if (!t || !t->tex || t->cube || s_st_right) return st_has(t);
    if (st_has(t)) return 1;
    st_release_twin(t);
    ID3D11Texture2D_GetDesc(t->tex, &d);
    if (FAILED(ID3D11Device_CreateTexture2D(s_dev, &d, 0, &t->etex))) return 0;
    if (t->srv) {
        D3D11_SHADER_RESOURCE_VIEW_DESC v;
        ID3D11ShaderResourceView_GetDesc(t->srv, &v);
        ID3D11Device_CreateShaderResourceView(s_dev, (ID3D11Resource *)t->etex, &v, &t->esrv);
    }
    if (t->rtv) {
        D3D11_RENDER_TARGET_VIEW_DESC v;
        ID3D11RenderTargetView_GetDesc(t->rtv, &v);
        ID3D11Device_CreateRenderTargetView(s_dev, (ID3D11Resource *)t->etex, &v, &t->ertv);
    }
    if (t->dsv) {
        D3D11_DEPTH_STENCIL_VIEW_DESC v;
        ID3D11DepthStencilView_GetDesc(t->dsv, &v);
        ID3D11Device_CreateDepthStencilView(s_dev, (ID3D11Resource *)t->etex, &v, &t->edsv);
    }
    if ((t->srv && !t->esrv) || (t->rtv && !t->ertv) || (t->dsv && !t->edsv)) return st_release_twin(t), 0;
    ID3D11DeviceContext_CopyResource(s_ctx, (ID3D11Resource *)t->etex, (ID3D11Resource *)t->tex);
    t->ew = t->w, t->eh = t->h;
    if (!t->elisted) {
        if (s_st_n == sizeof s_st_list / sizeof s_st_list[0]) return st_release_twin(t), 0;
        s_st_list[s_st_n++] = t, t->elisted = 1;
    }
    if (s_st_twins++ < 24) port_log("d3d host: 3D output: the right eye's twin of a %ux%u %s\n", t->w, t->h, t->depth ? "depth texture" : t->rtv ? "target" : "texture");
    return 1;
}

static void st_swap(void)
{
    unsigned i;
    for (i = 0; i < s_st_n; i++) {
        XbHostTex *t = s_st_list[i];
        if (st_has(t)) {
            ID3D11Texture2D *x = t->tex;
            ID3D11ShaderResourceView *s = t->srv;
            ID3D11RenderTargetView *r = t->rtv;
            ID3D11DepthStencilView *z = t->dsv;
            t->tex = t->etex, t->etex = x, t->srv = t->esrv, t->esrv = s, t->rtv = t->ertv, t->ertv = r, t->dsv = t->edsv, t->edsv = z;
        }
    }
    hb_eye_swap();   /* native HDR's high-brightness buffer: each eye's own (xb_gpu_hb.h) */
}
static void st_enter(void) { if (!s_st_right) st_swap(), s_st_right = 1; }
static void st_leave(void) { if (s_st_right) st_swap(), s_st_right = 0; }

/* a draw both eyes make: its targets have twins, or its viewport is the frame's (not a shadow map's) */
static int st_eye_draw(void)
{
    XbHostTex *t = s_target[0] ? s_target[0] : s_depth, *dt;
    unsigned i;
    if (!s_st_on || !t) return 0;
    if (!st_has(t) && map_width(s_vp.w)) return 0;
    for (i = 0; i < 4; i++)
        if (s_target[i] && !st_twin(s_target[i])) return 0;
    dt = depth_tex();
    if (dt && !st_twin(dt)) return 0;
    return 1;
}

/* A matrix's first register in a shader's constant table (the text's "constant $NAME: register set 2, cN"), memoised per table row; -1 none */
static int st_reg(const XbShader *s, int which)
{
    static const char *const names[2] = {"$veViewportToCamera: register set 2, c", "$veScreenProjection: register set 2, c"};
    static short *memo;
    const char *h;
    int r = -1;
    size_t row = s && s >= xb_shader_table && s < xb_shader_table + xb_shader_count ? (size_t)(s - xb_shader_table) : (size_t)-1;
    if (!s || !s->hlsl) return -1;
    if (row != (size_t)-1) {
        if (!memo) memo = (short *)calloc(xb_shader_count * 2u, sizeof *memo);
        if (memo && memo[row * 2u + which]) return memo[row * 2u + which] - 2;
    }
    if ((h = strstr(s->hlsl, names[which])) != NULL) r = atoi(h + strlen(names[which]));
    if (r < 0 || r > 252) r = -1;
    if (memo && row != (size_t)-1) memo[row * 2u + which] = (short)(r + 2);
    return r;
}

static void st_note(const char *what, u32 shader, const float *c)
{
    static u32 seen[16];
    static unsigned n;
    unsigned i;
    for (i = 0; i < n; i++)
        if (seen[i] == shader) return;
    if (n < 16) {
        seen[n++] = shader, port_log("d3d host: 3D output: shader %08x's %s is not of the form the eyes' fix takes: left as it is; its registers:", shader, what);
        for (i = 0; i < 16; i++) port_log("%s%g", i % 4 ? " " : " | ", (double)c[i]);
        port_log("\n");
    }
}

#include "xb_gpu_autoconv.h"   /* automatic convergence: the depths the camera sees */

/* veViewportToCamera (pixel x, pixel y, depth, 1 to the camera's homogeneous point, a register a column): the eye's pixel moved back */
static void st_fix_unproject(float *c, float e, u32 shader)
{
    float *c0 = c, *c2 = c + 8, *c3 = c + 12, z0 = c3[2], z1 = c2[2] + c3[2], zh = 0.5f * c2[2] + c3[2], i0, i1, ih, k;
    unsigned j;
    if (fabsf(z0) < 1e-12f || fabsf(z1) < 1e-12f || fabsf(zh) < 1e-12f) { st_note("viewport-to-camera matrix", shader, c); return; }
    i0 = fabsf(c3[3] / z0), i1 = fabsf((c2[3] + c3[3]) / z1), ih = fabsf((0.5f * c2[3] + c3[3]) / zh);
    if (fabsf(ih - 0.5f * (i0 + i1)) > 1e-3f * (fabsf(i0) + fabsf(i1)) + 1e-9f) { st_note("viewport-to-camera matrix", shader, c); return; }
    ac_seen(i0, i1);
    k = e * s_st_sep * s_vp.w * 0.5f;   /* the eye's shift at infinity in the game's pixels */
    for (j = 0; j < 4; j++) {
        c2[j] += k * s_st_conv * (i1 - i0) * c0[j];
        c3[j] += k * (s_st_conv * i0 - 1.0f) * c0[j];
    }
}

/* veScreenProjection (the camera's point to the screen's texture coordinates, a register a column): the eye's shift in texture units */
static void st_fix_project(float *c, float e, u32 shader)
{
    /* the weight row r is the depth input's alone: one column d of the first three (the point's depth; which one is the shader's choice,
     * f0c4ef13 and fd88b33d take the point's components in another order) has it, the other columns and the constant (the fourth) not */
    float h = 0.5f * e * s_st_sep, big = 1e-9f;
    int r = -1, d = -1, i, j;
    for (i = 0; i < 16; i++) big = fabsf(c[i]) > big ? fabsf(c[i]) : big;
    for (j = 3; j >= 2 && r < 0; j--)
        for (i = 0; i < 3 && r < 0; i++)
            if (fabsf(c[i * 4 + j]) > 1e-3f * big && fabsf(c[((i + 1) % 3) * 4 + j]) < 1e-4f * big && fabsf(c[((i + 2) % 3) * 4 + j]) < 1e-4f * big &&
                fabsf(c[12 + j]) < 1e-4f * big)   /* "none": under 1e-4 of the largest (the camera's product leaves a few 1e-6) */
                r = j, d = i;
    if (r < 0) { st_note("screen projection", shader, c); return; }
    for (i = 0; i < 4; i++) c[i * 4] += h * c[i * 4 + r];
    c[12] -= h * fabsf(c[d * 4 + r]) * s_st_conv;
}

static void st_patch(const XbShader *vsd, const XbShader *psd, float e)
{
    const XbShader *sh[2] = {vsd, psd};
    unsigned stage, m;
    for (stage = 0; stage < 2; stage++)
        for (m = 0; m < 2; m++) {
            int r = stage == 0 && m == 0 ? -1 : st_reg(sh[stage], (int)m);   /* veViewportToCamera only in pixel shaders */
            s_st_saved_at[stage][m] = r;
            if (r < 0) continue;
            memcpy(s_st_saved[stage][m], &s_const[stage][r * 4], 16 * sizeof(float));
            if (m == 0) st_fix_unproject(&s_const[stage][r * 4], e, sh[stage]->addr);
            else st_fix_project(&s_const[stage][r * 4], e, sh[stage]->addr);
            s_const_dirty[stage] = 1;
        }
}
static void st_unpatch(void)
{
    unsigned stage, m;
    for (stage = 0; stage < 2; stage++)
        for (m = 0; m < 2; m++)
            if (s_st_saved_at[stage][m] >= 0) {
                memcpy(&s_const[stage][s_st_saved_at[stage][m] * 4], s_st_saved[stage][m], 16 * sizeof(float));
                s_const_dirty[stage] = 1, s_st_saved_at[stage][m] = -1;
            }
}

/* one eye of a draw: 0 left, 1 right (the twins in place), its shift and its matrices */
static void st_eye(int right, const XbShader *vsd, const XbShader *psd)
{
    float e = right ? 1.0f : -1.0f;
    st_unpatch();
    if (right) st_enter();
    else st_leave();
    s_st_shift = e * s_st_sep;
    if (s_st_piece) { s_st_shift = -e * s_st_hud; return; }   /* the HUD's scene */
    st_patch(vsd, psd, e);
}
static void st_done(void) { st_unpatch(), st_leave(), s_st_shift = 0.0f; }

/* the frame's start (the first frame, and after each shown one): the menu's choice and numbers for the frame */
static void st_frame(void)
{
    static int env = -1, was;
    if (env < 0) { const char *e = getenv("XB_STEREO"); env = !(e && e[0] == '0'); }
    s_st_mode = env ? gfx_stereo_mode() : 0;
    s_st_on = s_st_mode != 0;
    s_st_sep = s_st_sep_max = gfx_stereo_separation(), s_st_conv = gfx_stereo_convergence();
    if (gfx_stereo_limit() < s_st_sep * s_ac_deep) s_st_sep = gfx_stereo_limit() / s_ac_deep;   /* the farthest thing in view within the depth's limit */
    if (s_ac_conv > 0 && gfx_stereo_auto()) s_st_conv *= s_ac_conv / 16.0f;   /* automatic: the subject where convergence 50 has 16 units (xb_gpu_autoconv.h) */
    if (s_st_on != was) {
        float s, d, c;
        gfx_stereo_numbers(&s, &d, &c);
        if (s_st_on) port_log("d3d host: 3D output on from frame %u: every draw into the frame's targets drawn for each eye, strength %g, depth %g (shift %g), convergence %g (%g units)\n",
                              s_frames, (double)s, (double)d, (double)s_st_sep_max, (double)c, (double)s_st_conv);
        else {
            unsigned i;
            for (i = 0; i < s_st_n; i++) st_release_twin(s_st_list[i]);   /* the twins' memory back; made again from the frame's own if 3D comes back */
            port_log("d3d host: 3D output off from frame %u (%u draws were drawn for both eyes; the twins freed)\n", s_frames, s_st_draws);
        }
        was = s_st_on;
    }
}
