/* xb_d3d.c, an indexed draw's indices read once, by vector, and listed only when they are needed (one translation unit with it; here for the
 * 400-line cap).
 *
 * DrawIndexedVertices (xb_d3d_draw.h, XB_DRAW_FAST) walked every index of every draw one at a time to find the lowest and highest and to write the
 * list s_vindex (base + index). The list is read only when the draw's vertices are converted or keyed the old way; a draw the vertex cache finds
 * reads the lowest, the highest and the hashes. pmga2's heavy stage (Gotta Bounce, 7680x2160, 2026-12-08) makes about 1,900 indexed draws and 4.3
 * million indices a frame, 99.99% of them kept: the walk was most of the draw's "gather" step, 4.1 ms of a 25 ms render-thread frame.
 * XB_IDX_LAZY (on unless 0): the lowest and highest come from one vector pass (no store), the list is written by vindex_fill when a reader asks
 * for it (a conversion, the old key, the checks). 0: the old walk.
 * Nearest existing: xb_d3d_th.h idx_top_vec - the highest only, for check_indexed's bounds; this pass also gives the lowest */
#include <smmintrin.h>   /* _mm_min_epu16 and the like (SSE4.1, as idx_top_vec); AVX2 and AVX-512 come with xb_d3d_hash.h */

static int idx_lazy_on(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("XB_IDX_LAZY"); on = !(e && e[0] == '0'); }
    return on;
}

/* The indexed draw's list, written on demand: n indices from at (32-bit when wide), each plus base */
static __declspec(thread) struct { u32 *buf, room, at, n, wide, base, pend; } s_ix;

static u32 *vindex_room(u32 n)   /* the list's storage, at least n entries */
{
    if (n > s_ix.room) {
        s_ix.room = (n + 0xfffu) & ~0xfffu;
        s_ix.buf = (u32 *)realloc(s_ix.buf, (size_t)s_ix.room * sizeof *s_ix.buf);
        if (!s_ix.buf) xb_stop("d3d_draw", "no host memory for an indexed draw's list", n);
    }
    return s_ix.buf;
}

static void vindex_fill(void)   /* before anything reads s_vindex: the list as the old walk wrote it */
{
    u32 i, n = s_ix.n, at = s_ix.at, base = s_ix.base, *o = s_ix.buf;
    if (!s_ix.pend) return;
    s_ix.pend = 0;
    if (s_ix.wide)
        for (i = 0; i < n; i++) o[i] = base + rd32(at + 4u * i);
    else
        for (i = 0; i < n; i++) o[i] = base + (u32)rd16(at + 2u * i);
}

/* XB_IDX_WIDE (on unless 0): the first part of idx_span_vec's pass 64 bytes a step by AVX-512 (F and BW), or 32 by AVX2, where the host has it
 * (xb_d3d_hash.h host_simd; XB_AVX512=0 AVX2 at most), its lowest and highest folded to 16 bytes for the SSE4.1 pass to go on from. Returns the
 * indices done. pmga2's Gotta Bounce: 0.27 ms of the draw thread's frame in the SSE4.1 pass (2026-12-08). Standalone, 16-bit indices in cache,
 * G indices/s, SSE4.1 / AVX2 / AVX-512: 2,300 a draw 23 / 32 / 51; 1,024 27 / 27 / 39; 256 26 / 13 / 14. XB_IDX_LAZY_CHECK=1 checks it too */
static u32 idx_span_wide(const u8 *p, u32 n, u32 wide, __m128i *pmn, __m128i *pmx)
{
    static int on = -1;
    u32 i = 0;
    int s;
    if (on < 0) { const char *e = getenv("XB_IDX_WIDE"); on = !(e && e[0] == '0' && !e[1]); }
    if (!on || n < 1024u || (s = host_simd()) == 0) return 0;   /* below 1024 indices its set-up costs what it saves (standalone, 9950X3D) */
#ifndef XB_NO_AVX512
    if (s == 2 && n >= (wide ? 16u : 32u)) {
        const __m512i sw = _mm512_broadcast_i32x4(wide ? _mm_setr_epi8(3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12)
                                                       : _mm_setr_epi8(1, 0, 3, 2, 5, 4, 7, 6, 9, 8, 11, 10, 13, 12, 15, 14));
        __m512i mn = _mm512_set1_epi32(-1), mx = _mm512_setzero_si512();
        __m256i a, b;
        if (wide)
            for (; i + 16 <= n; i += 16) { __m512i x = _mm512_shuffle_epi8(_mm512_loadu_si512(p + 4u * i), sw); mn = _mm512_min_epu32(mn, x), mx = _mm512_max_epu32(mx, x); }
        else
            for (; i + 32 <= n; i += 32) { __m512i x = _mm512_shuffle_epi8(_mm512_loadu_si512(p + 2u * i), sw); mn = _mm512_min_epu16(mn, x), mx = _mm512_max_epu16(mx, x); }
        a = _mm512_castsi512_si256(mn), b = _mm512_extracti64x4_epi64(mn, 1), a = wide ? _mm256_min_epu32(a, b) : _mm256_min_epu16(a, b);
        *pmn = wide ? _mm_min_epu32(_mm256_castsi256_si128(a), _mm256_extracti128_si256(a, 1)) : _mm_min_epu16(_mm256_castsi256_si128(a), _mm256_extracti128_si256(a, 1));
        a = _mm512_castsi512_si256(mx), b = _mm512_extracti64x4_epi64(mx, 1), a = wide ? _mm256_max_epu32(a, b) : _mm256_max_epu16(a, b);
        *pmx = wide ? _mm_max_epu32(_mm256_castsi256_si128(a), _mm256_extracti128_si256(a, 1)) : _mm_max_epu16(_mm256_castsi256_si128(a), _mm256_extracti128_si256(a, 1));
        _mm256_zeroupper();
    } else
#endif
    if (s >= 1 && n >= (wide ? 8u : 16u)) {
        const __m256i sw = _mm256_broadcastsi128_si256(wide ? _mm_setr_epi8(3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12)
                                                              : _mm_setr_epi8(1, 0, 3, 2, 5, 4, 7, 6, 9, 8, 11, 10, 13, 12, 15, 14));
        __m256i mn = _mm256_set1_epi32(-1), mx = _mm256_setzero_si256();
        if (wide)
            for (; i + 8 <= n; i += 8) { __m256i x = _mm256_shuffle_epi8(_mm256_loadu_si256((const __m256i *)(p + 4u * i)), sw); mn = _mm256_min_epu32(mn, x), mx = _mm256_max_epu32(mx, x); }
        else
            for (; i + 16 <= n; i += 16) { __m256i x = _mm256_shuffle_epi8(_mm256_loadu_si256((const __m256i *)(p + 2u * i)), sw); mn = _mm256_min_epu16(mn, x), mx = _mm256_max_epu16(mx, x); }
        *pmn = wide ? _mm_min_epu32(_mm256_castsi256_si128(mn), _mm256_extracti128_si256(mn, 1)) : _mm_min_epu16(_mm256_castsi256_si128(mn), _mm256_extracti128_si256(mn, 1));
        *pmx = wide ? _mm_max_epu32(_mm256_castsi256_si128(mx), _mm256_extracti128_si256(mx, 1)) : _mm_max_epu16(_mm256_castsi256_si128(mx), _mm256_extracti128_si256(mx, 1));
        _mm256_zeroupper();
    }
    return i;
}

/* The lowest and highest of n indices at at, as the old walk found them (n 0: ~0u and 0) */
static void idx_span_vec(u32 at, u32 n, u32 wide, u32 *plo, u32 *phi)
{
    const u8 *p = tc_base + at;
    u32 i, lo = ~0u, hi = 0, v;
    __m128i wmn = _mm_set1_epi32(-1), wmx = _mm_setzero_si128();   /* idx_span_wide's part, folded; all ones and zero when it did none */
    i = idx_span_wide(p, n, wide, &wmn, &wmx);
    if (wide) {
        const __m128i sw = _mm_setr_epi8(3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12);
        if (n >= 4) {
            __m128i mn = wmn, mx = wmx;
            for (; i + 4 <= n; i += 4) {
                __m128i x = _mm_shuffle_epi8(_mm_loadu_si128((const __m128i *)(p + 4u * i)), sw);
                mn = _mm_min_epu32(mn, x), mx = _mm_max_epu32(mx, x);
            }
            mn = _mm_min_epu32(mn, _mm_shuffle_epi32(mn, 0x4e)), mx = _mm_max_epu32(mx, _mm_shuffle_epi32(mx, 0x4e));
            mn = _mm_min_epu32(mn, _mm_shuffle_epi32(mn, 0xb1)), mx = _mm_max_epu32(mx, _mm_shuffle_epi32(mx, 0xb1));
            lo = (u32)_mm_cvtsi128_si32(mn), hi = (u32)_mm_cvtsi128_si32(mx);
        }
        for (; i < n; i++) {
            v = rd32(at + 4u * i);
            if (v < lo) lo = v;
            if (v > hi) hi = v;
        }
    } else {
        const __m128i sw = _mm_setr_epi8(1, 0, 3, 2, 5, 4, 7, 6, 9, 8, 11, 10, 13, 12, 15, 14);
        if (n >= 8) {
            __m128i mn = wmn, mx = wmx;
            for (; i + 8 <= n; i += 8) {
                __m128i x = _mm_shuffle_epi8(_mm_loadu_si128((const __m128i *)(p + 2u * i)), sw);
                mn = _mm_min_epu16(mn, x), mx = _mm_max_epu16(mx, x);
            }
            mn = _mm_minpos_epu16(mn);   /* the lowest of the eight in the low word */
            mx = _mm_max_epu16(mx, _mm_shuffle_epi32(mx, 0x4e));
            mx = _mm_max_epu16(mx, _mm_shuffle_epi32(mx, 0xb1));
            mx = _mm_max_epu16(mx, _mm_srli_epi32(mx, 16));
            lo = (u32)_mm_cvtsi128_si32(mn) & 0xffffu, hi = (u32)_mm_cvtsi128_si32(mx) & 0xffffu;
        }
        for (; i < n; i++) {
            v = (u32)rd16(at + 2u * i);
            if (v < lo) lo = v;
            if (v > hi) hi = v;
        }
    }
    *plo = lo, *phi = hi;
}

/* XB_IDX_LAZY's check (XB_IDX_LAZY_CHECK=1, bring-up): each draw's lowest and highest against the old walk's, the disagreements counted and logged
 * every 100 frames (none is the proof) */
static void idx_span_check(u32 at, u32 n, u32 wide, u32 lo, u32 hi)
{
    static int on = -1;
    static LONG64 asks, bad;
    static unsigned said_frame = ~0u;
    u32 i, v, l = ~0u, h = 0;
    if (on < 0) { const char *e = getenv("XB_IDX_LAZY_CHECK"); on = e && e[0] == '1'; }
    if (!on) return;
    for (i = 0; i < n; i++) {
        v = wide ? rd32(at + 4u * i) : (u32)rd16(at + 2u * i);
        if (v < l) l = v;
        if (v > h) h = v;
    }
    asks++;
    if (l != lo || h != hi) bad++;
    if (s_frame % 100u == 0u && said_frame != s_frame)
        said_frame = s_frame, port_log("idx lazy check (XB_IDX_LAZY_CHECK) at frame %u: %lld draws, %lld whose lowest or highest differ from the old walk\n", s_frame, asks, bad);
}

/* XB_TEX_MEMO (on unless 0): each fetch slot's answer kept for the rest of its frame. textures_for_draw asked all 16 slots of every draw again:
 * five byteswapped fetch words, the 128 Resolve records, the host texture's lookup and the seen table, about 1 us a draw and 2 ms of pmga2's
 * heavy frame (2,290 draws, 2026-12-08). A slot whose six fetch words (raw), device, frame and Resolve records (s_resolved_epoch) are as at its
 * last answer gets that answer again: the texture, its gamma channels and the slot's recorded words. fetch_texture answers a texture it has
 * met this frame without hashing it again, so the kept answer is the one it would give; a Resolve's copy is kept only under XB_RESOLVED_ONCE
 * (xb_d3d_tex.h: its written-since check once a frame), and never a slot the game set with SetTexture. XB_TEX_MEMO_CHECK=1: every kept answer is asked again and
 * compared, the disagreements counted and logged every 100 frames (none is the proof) */
static int tex_memo_on(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("XB_TEX_MEMO"); on = !(e && e[0] == '0'); }
    return on;
}

typedef struct { u32 words[6], dev, frame, epoch, ok, gamma, fetch[4], w05[3]; XbHostTex *t; } TexMemo;
static TexMemo s_tm[16];

static void textures_memo(void)
{
    static int check = -1;
    static LONG64 hits, asks, bad;
    static unsigned said_frame = ~0u;
    unsigned i;
    if (check < 0) { const char *e = getenv("XB_TEX_MEMO_CHECK"); check = e && e[0] == '1'; }
    for (i = 0; i < 16; i++) {
        TexMemo *m = &s_tm[i];
        const u8 *w = tc_base + s_fetch_dev + 0x480u + 24u * i;
        XbHostTex *t;
        asks++;
        if (s_texture[i] || !s_fetch_dev) { m->ok = 0; texture_slot(i); continue; }
        if (m->ok && m->frame == s_frame && m->epoch == s_resolved_epoch && m->dev == s_fetch_dev && !memcmp(m->words, w, 24)) {
            hits++;
            if (check) {
                t = texture_slot(i);
                if (t != m->t || xb_tex_gamma[i] != m->gamma || memcmp(xb_slot_fetch[i], m->fetch, 16) || memcmp(xb_slot_fetch_w05[i], m->w05, 12)) bad++;
                continue;
            }
            xb_tex_gamma[i] = m->gamma;
            memcpy(xb_slot_fetch[i], m->fetch, 16), memcpy(xb_slot_fetch_w05[i], m->w05, 12);
            if (!m->t) unbound_diag(i);
            xb_gpu_bind_texture(i, m->t, 0);
            continue;
        }
        memcpy(m->words, w, 24);
        t = texture_slot(i);
        m->ok = xb_slot_fetch[i][3] != 2u || resolved_once_on(), m->t = t, m->dev = s_fetch_dev, m->frame = s_frame, m->epoch = s_resolved_epoch;
        m->gamma = xb_tex_gamma[i], memcpy(m->fetch, xb_slot_fetch[i], 16), memcpy(m->w05, xb_slot_fetch_w05[i], 12);
    }
    if (check && s_frame % 100u == 0u && said_frame != s_frame)
        said_frame = s_frame, port_log("tex memo check (XB_TEX_MEMO_CHECK) at frame %u: %lld slot asks, %lld kept, %lld kept answers differ from a fresh one\n", s_frame, asks, hits, bad);
}
