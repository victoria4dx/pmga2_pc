/* xb_gpu_dlss_cam.h (included by xb_gpu_dlss.h): the camera's motion for DLSS's motion vectors, from the game's own matrices. One translation unit with xb_gpu.c.
 *
 * The game's vertex shaders name their matrices in their constant tables (in each converted shader's HLSL comments): veLocalToProjection
 * (four registers, a column each) and veLocalToWorld (three: only the turn, no position, so the camera cannot be had from one draw). For an
 * object that did not move, last frame's local-to-projection times the inverse of this frame's is the camera's motion from this frame's
 * clip space to the last one's, whatever the object. The first six distinct 3D draws of each frame are kept; a draw is compared with the
 * same draw of the last frame (its place among those six, its shader and world matrix the same), and the motion most of them agree on
 * (two at least) is the camera's. A moving object (Pac-Man) gives its own and is outvoted. Which way the registers read (columns, as the
 * shaders multiply) is checked the first time the camera moves and logged.
 * Nearest existing: xb_gpu_stereo.h's st_patch - it reads the game's screen matrices for one draw; this needs two frames of the 3D draws'. */
static double s_dl_m[16];                   /* this frame's clip to last frame's (row-major, clip = M p), from the camera's motion */
static int s_dl_have, s_dl_hyp = -1;
static double s_dl_samp[2][6][2][16];       /* this frame's and the last one's 3D draws' matrices (projection, world) */
static unsigned s_dl_nsamp[2], s_dl_wregs[2][6], s_dl_svs[2][6], s_dl_cur;

/* the camera: the register numbers of a vertex shader's veLocalToProjection and veLocalToWorld (its constant table, in its HLSL's comments) */
static int dl_regs(const XbShader *v, unsigned *pr, unsigned *wr, unsigned *wn)
{
    static struct { const XbShader *v; unsigned pr, wr, wn; int ok; } memo[128];
    static unsigned n;
    unsigned i, pn = 0;
    const char *a, *b;
    for (i = 0; i < n; i++)
        if (memo[i].v == v) return *pr = memo[i].pr, *wr = memo[i].wr, *wn = memo[i].wn, memo[i].ok;
    static const char kp[] = "$veLocalToProjection: register set 2, c", kw[] = "$veLocalToWorld: register set 2, c";
    a = strstr(v->hlsl, kp), b = strstr(v->hlsl, kw);
    *pr = *wr = *wn = 0;
    i = a && b && sscanf_s(a + sizeof kp - 1, "%u, %u", pr, &pn) == 2 && pn == 4 && sscanf_s(b + sizeof kw - 1, "%u, %u", wr, wn) == 2 && (*wn == 3 || *wn == 4) && *pr < 252 && *wr < 252;
    if (n < 128) memo[n].v = v, memo[n].pr = *pr, memo[n].wr = *wr, memo[n].wn = *wn, memo[n].ok = (int)i, n++;
    return (int)i;
}

static void dl_camera(void)
{
    const XbShader *v;
    unsigned pr, wr, wn, k, i, c = s_dl_cur, n = s_dl_nsamp[c];
    if (n >= 6 || !(v = xb_shader_find(s_vs_addr)) || !v->hlsl || !dl_regs(v, &pr, &wr, &wn)) return;
    for (k = 0; k < n; k++) {
        unsigned sw, sp;
        for (sw = 0; sw < wn * 4 && s_dl_samp[c][k][1][sw] == (double)s_const[0][wr * 4 + sw]; sw++) {}
        for (sp = 0; sp < 16 && s_dl_samp[c][k][0][sp] == (double)s_const[0][pr * 4 + sp]; sp++) {}
        if (sw == wn * 4 && sp == 16) return;   /* the same object again */
    }
    for (i = 0; i < 16; i++) s_dl_samp[c][n][0][i] = s_const[0][pr * 4 + i], s_dl_samp[c][n][1][i] = i < wn * 4 ? s_const[0][wr * 4 + i] : 0;
    s_dl_wregs[c][n] = wn, s_dl_svs[c][n] = s_vs_addr, s_dl_nsamp[c] = n + 1;
}

static int dl_inv(const double *m, double *o)   /* a 4x4 inverse (Gauss-Jordan, row-major); 0 when singular */
{
    double a[4][8];
    int i, j, k, p;
    for (i = 0; i < 4; i++)
        for (j = 0; j < 8; j++) a[i][j] = j < 4 ? m[i * 4 + j] : (j - 4 == i);
    for (i = 0; i < 4; i++) {
        for (p = i, k = i + 1; k < 4; k++)
            if (fabs(a[k][i]) > fabs(a[p][i])) p = k;
        if (fabs(a[p][i]) < 1e-12) return 0;
        for (j = 0; j < 8; j++) { double t = a[i][j]; a[i][j] = a[p][j], a[p][j] = t; }
        for (j = 7; j >= 0; j--) a[i][j] /= a[i][i];
        for (k = 0; k < 4; k++)
            if (k != i)
                for (j = 7; j >= i; j--) a[k][j] -= a[k][i] * a[i][j];
    }
    for (i = 0; i < 4; i++)
        for (j = 0; j < 4; j++) o[i * 4 + j] = a[i][j + 4];
    return 1;
}

static void dl_mul(const double *x, const double *y, double *o)
{
    int i, j, k;
    for (i = 0; i < 4; i++)
        for (j = 0; j < 4; j++) {
            double s = 0;
            for (k = 0; k < 4; k++) s += x[i * 4 + k] * y[k * 4 + j];
            o[i * 4 + j] = s;
        }
}

/* draw k's motion under reading h (bit 0: the projection's registers are rows, else columns): last frame's local-to-projection times the
 * inverse of this frame's, for the same draw (the same shader and world matrix at the same place in the frame). For an object that stayed
 * where it was that is the camera's motion, the same for each such object; one that moved gives another */
static int dl_motion_of(unsigned k, int h, double *m)
{
    unsigned c = s_dl_cur, p = c ^ 1u, i, j;
    double a[16], b[16], bi[16];
    if (k >= s_dl_nsamp[p] || s_dl_svs[p][k] != s_dl_svs[c][k] || s_dl_wregs[p][k] != s_dl_wregs[c][k] ||
        memcmp(s_dl_samp[p][k][1], s_dl_samp[c][k][1], sizeof s_dl_samp[c][k][1]))
        return 0;
    for (i = 0; i < 4; i++)
        for (j = 0; j < 4; j++)
            a[i * 4 + j] = (h & 1) ? s_dl_samp[p][k][0][i * 4 + j] : s_dl_samp[p][k][0][j * 4 + i],
            b[i * 4 + j] = (h & 1) ? s_dl_samp[c][k][0][i * 4 + j] : s_dl_samp[c][k][0][j * 4 + i];
    return dl_inv(b, bi) ? (dl_mul(a, bi, m), 1) : 0;
}

/* this frame's camera motion: under the reading where most draws (two at least) agree; the reading is kept once one is plain (a still
 * camera gives the identity under both, which says nothing) */
static void dl_solve(void)
{
    double mm[6][16];
    int ok[6], h, best = -1, bk = 0, bn = 0, k, j, i, cnt[2] = {0, 0}, still = 1;
    unsigned n = s_dl_nsamp[s_dl_cur];
    if (s_dl_have || n < 2) return;
    for (h = 0; h < 2; h++) {
        int hk = 0, hn = 0;
        for (k = 0; k < (int)n; k++) ok[k] = dl_motion_of((unsigned)k, h, mm[k]);
        for (k = 0; k < (int)n; k++) {
            int c = 0;
            if (!ok[k]) continue;
            for (i = 0; i < 16; i++) still &= fabs(mm[k][i] - (i % 5 == 0)) < 1e-6;
            for (j = 0; j < (int)n; j++) {
                double e = 0;
                if (j == k || !ok[j]) continue;
                for (i = 0; i < 16; i++) e = fmax(e, fabs(mm[j][i] - mm[k][i]));
                c += e < 1e-3;
            }
            if (c > hn) hn = c, hk = k;
        }
        cnt[h] = hn;
        if (hn > bn) bn = hn, best = h, bk = hk;
    }
    if (best >= 0 && !still && cnt[best ^ 1] < bn && s_dl_hyp != best)
        port_log("d3d host: DLSS camera: the projection's registers read as %s (%d of %u draws agree on the camera's motion, %d the other way)\n",
                 best ? "rows" : "columns", bn + 1, n, cnt[best ^ 1] + 1), s_dl_hyp = best;
    if (s_dl_hyp >= 0 && bn >= 1 && dl_motion_of((unsigned)bk, s_dl_hyp, s_dl_m)) s_dl_have = 1, s_dl_cams++;
    else if (still && bn >= 1) for (i = 0; i < 16; i++) s_dl_m[i] = i % 5 == 0, s_dl_have = 1, s_dl_cams += i == 0;
}
