/* xb_d3d.c (through xb_d3d_tex.h), the Direct3D layer's data hash: data_hash, by AVX-512 or AVX2 where the host has it, data_hash_mul (xb_d3d_tex.h)
 * otherwise. Here for the 400-line cap.
 *
 * pmga2 at 7680x2160 hashed its indexed draws' index and vertex spans for 0.41 ms of a 12.5 ms draw-thread frame (vx_span from entry_draw,
 * XB_PROF 2026-12-08); data_hash_mul runs about 43 GB/s. The hashes key the kit's in-memory caches only (vertex conversion, textures, made
 * shaders, the kept answers): none is kept on disk, so a run may use any one of them, as long as it uses the same one throughout.
 *
 * Both vector hashes take the same whole 8-byte words of the range as data_hash_mul, in the way of XXH3's accumulator: each 64-bit lane adds
 * the neighbouring lane's word and the 32x32 product of the two halves of the word xor a key; two accumulators to overlap the multiplies; the
 * key moves on each step, so the same blocks in another order hash apart (a reordered vertex buffer). The words left over (fewer than a step)
 * are folded in one at a time. Which one hashes a range goes by its length, so a range always gets the same one. In a standalone test on a
 * Ryzen 9 9950X3D, in cache (GB/s, multiply / AVX2 / AVX-512): 24 bytes 12 / 3.5 / 1.0, 256 bytes 38 / 35 / 12, 512 bytes 43 / 56 / 23, 2 KB
 * 42 / 82 / 69, 6 KB 41 / 86 / 127; from memory all the vector ones about 67 at 6 KB (the loads are the limit). So: the multiply hash below
 * 512 bytes, AVX2 below 4 KB, AVX-512 from 4 KB.
 *
 * XB_FAST_HASH=0: data_hash_mul. XB_AVX512=0 (also read by xb_d3d_fast.h's index scan): no AVX-512, AVX2 at most.
 * XB_FAST_HASH_CHECK=1: data_hash_mul is made too for every range and a table per thread pairs them; two ranges with the same new hash and
 * different old ones count as a collision the old hash did not have (none is the proof), logged every 1,048,576 ranges ("d3d data hash check").
 * Nearest existing: xb_d3d_tex.h data_hash_mul - the scalar hash, kept as the fallback and the check's answer key */
#include <immintrin.h>
#include <intrin.h>   /* __cpuid, _xgetbv */

static int s_host_simd = -1;   /* -1 not read, 0 neither, 1 AVX2, 2 AVX-512 F and BW */
static int host_simd(void)
{
    int c[4], r = 0;
    const char *e;
    unsigned long long x;
    if (s_host_simd >= 0) return s_host_simd;   /* before getenv, which walks the environment (about 3 us) */
    e = getenv("XB_AVX512");
    __cpuid(c, 1);
    if ((c[2] & (1 << 27)) && (c[2] & (1 << 28))) {
        x = _xgetbv(0);
        __cpuidex(c, 7, 0);
        if ((x & 6) == 6 && (c[1] & (1 << 5))) r = 1;
        if (r && (x & 0xe6) == 0xe6 && (c[1] & (1 << 16)) && (c[1] & (1 << 30)) && !(e && e[0] == '0' && !e[1])) r = 2;
    }
    port_log("host vector units for the d3d layer: %s\n", r == 2 ? "AVX-512" : r == 1 ? (e && e[0] == '0' ? "AVX2 (XB_AVX512=0)" : "AVX2") : "SSE4 only");
    return s_host_simd = r;
}

static unsigned long long hash_fold(unsigned long long h, const unsigned long long *l, int k, const unsigned char *p, size_t i, size_t w)
{
    int j;
    for (j = 0; j < k; j++) h = (h ^ l[j]) * 0x100000001b3ull, h ^= h >> 29;
    for (; i < w; i++) {   /* the last whole words, fewer than a step */
        unsigned long long v;
        memcpy(&v, p + 8 * i, 8);
        h = (h ^ v) * 0x100000001b3ull, h ^= h >> 29;
    }
    h ^= h >> 32, h *= 0xd6e8feb86659fd93ull, h ^= h >> 32;
    return h | 1u;   /* never 0, which is "not hashed" */
}

static __declspec(noinline) unsigned long long data_hash_avx2(u32 a, size_t n)
{
    const unsigned char *p = tc_base + a;
    size_t w = n / 8, i = 0;
    __m256i acc0 = _mm256_set_epi64x(0x9e3779b97f4a7c15ll, 0xc2b2ae3d27d4eb4fll, 0x165667b19e3779f9ll, 0x27d4eb2f165667c5ll);
    __m256i acc1 = _mm256_set_epi64x(0x85ebca77c2b2ae63ll, 0x27d4eb2f165667c5ll, 0x9e3779b97f4a7c15ll, 0x61c8864e7a143579ll);
    __m256i k0 = _mm256_set_epi64x(0xbe4ba423396cfeb8ll, 0x1cad21f72c81017cll, 0xdb979083e96dd4dell, 0x1f67b3b7a4a44072ll);
    __m256i k1 = _mm256_set_epi64x(0x78e5c0cc4ee679cbll, 0x2172ffcc7dd05a82ll, 0x8e2443f7744608b8ll, 0x4c263a81e69035e0ll);
    const __m256i step = _mm256_set1_epi64x(0x9e3779b97f4a7c15ll);
    unsigned long long l[8];
    for (; i + 8 <= w; i += 8) {
        __m256i d0 = _mm256_loadu_si256((const __m256i *)(p + 8 * i)), d1 = _mm256_loadu_si256((const __m256i *)(p + 8 * i + 32));
        __m256i x0 = _mm256_xor_si256(d0, k0), x1 = _mm256_xor_si256(d1, k1);
        acc0 = _mm256_add_epi64(acc0, _mm256_add_epi64(_mm256_mul_epu32(x0, _mm256_srli_epi64(x0, 32)), _mm256_shuffle_epi32(d0, 0x4e)));
        acc1 = _mm256_add_epi64(acc1, _mm256_add_epi64(_mm256_mul_epu32(x1, _mm256_srli_epi64(x1, 32)), _mm256_shuffle_epi32(d1, 0x4e)));
        k0 = _mm256_add_epi64(k0, step), k1 = _mm256_add_epi64(k1, step);
    }
    _mm256_storeu_si256((__m256i *)l, acc0);
    _mm256_storeu_si256((__m256i *)(l + 4), acc1);
    _mm256_zeroupper();
    return hash_fold((unsigned long long)n * 0x9e3779b97f4a7c15ull, l, 8, p, i, w);
}

#ifdef XB_NO_AVX512   /* clang (base/linux): a function that uses AVX-512 says so, and one that only may (xb_d3d_fast.h, xb_d3d_gq.h) stays at AVX2 */
#define XB_AVX512_FN __attribute__((target("avx512f,avx512bw")))
#else
#define XB_AVX512_FN
#endif
static __declspec(noinline) XB_AVX512_FN unsigned long long data_hash_avx512(u32 a, size_t n)   /* the same, 128 bytes a step */
{
    const unsigned char *p = tc_base + a;
    size_t w = n / 8, i = 0;
    __m512i acc0 = _mm512_set_epi64(0x9e3779b97f4a7c15ll, 0xc2b2ae3d27d4eb4fll, 0x165667b19e3779f9ll, 0x27d4eb2f165667c5ll,
                                    0x85ebca77c2b2ae63ll, 0x61c8864e7a143579ll, 0xd6e8feb86659fd93ll, 0x9fb21c651e98df25ll);
    __m512i acc1 = _mm512_set_epi64(0x85ebca77c2b2ae63ll, 0x27d4eb2f165667c5ll, 0x9e3779b97f4a7c15ll, 0x61c8864e7a143579ll,
                                    0xc2b2ae3d27d4eb4fll, 0x9fb21c651e98df25ll, 0x165667b19e3779f9ll, 0xd6e8feb86659fd93ll);
    __m512i k0 = _mm512_set_epi64(0xbe4ba423396cfeb8ll, 0x1cad21f72c81017cll, 0xdb979083e96dd4dell, 0x1f67b3b7a4a44072ll,
                                  0x78e5c0cc4ee679cbll, 0x2172ffcc7dd05a82ll, 0x8e2443f7744608b8ll, 0x4c263a81e69035e0ll);
    __m512i k1 = _mm512_set_epi64(0xcb00c391bb52283cll, 0xa32e531b8b65d088ll, 0x4ef90da297486471ll, 0xd8acdea946ef1938ll,
                                  0x3f349ce33f76faa8ll, 0x1d4f0bc7c7bbdcf9ll, 0x3159b4cd4be0518all, 0x647378d9c97e9fc8ll);
    const __m512i step = _mm512_set1_epi64(0x9e3779b97f4a7c15ll);
    unsigned long long l[16];
    for (; i + 16 <= w; i += 16) {
        __m512i d0 = _mm512_loadu_si512(p + 8 * i), d1 = _mm512_loadu_si512(p + 8 * i + 64);
        __m512i x0 = _mm512_xor_si512(d0, k0), x1 = _mm512_xor_si512(d1, k1);
        acc0 = _mm512_add_epi64(acc0, _mm512_add_epi64(_mm512_mul_epu32(x0, _mm512_srli_epi64(x0, 32)), _mm512_shuffle_epi32(d0, 0x4e)));
        acc1 = _mm512_add_epi64(acc1, _mm512_add_epi64(_mm512_mul_epu32(x1, _mm512_srli_epi64(x1, 32)), _mm512_shuffle_epi32(d1, 0x4e)));
        k0 = _mm512_add_epi64(k0, step), k1 = _mm512_add_epi64(k1, step);
    }
    _mm512_storeu_si512(l, acc0);
    _mm512_storeu_si512(l + 8, acc1);
    _mm256_zeroupper();
    return hash_fold((unsigned long long)n * 0xc2b2ae3d27d4eb4full, l, 16, p, i, w);
}

static int s_fast_hash = -1;   /* -1 not read, 0 data_hash_mul, 1 AVX2, 2 AVX-512 */
static int s_fast_hash_check;
typedef struct { unsigned long long fresh, old; } HashPair;
static __declspec(thread) HashPair *t_hash_pairs;
static LONG64 s_fh_asks, s_fh_collide;
static const char *const s_fh_name[3] = {"multiply", "AVX2", "AVX-512"};

static int fast_hash_mode(void)
{
    const char *e = getenv("XB_FAST_HASH"), *k = getenv("XB_FAST_HASH_CHECK");
    int m = host_simd();
    if (e && e[0] == '0' && !e[1]) m = 0;
    s_fast_hash_check = m && k && k[0] == '1';
    port_log("d3d data hash: %s%s%s\n", s_fh_name[m], m == 0 && e && e[0] == '0' ? " (XB_FAST_HASH=0)" : "",
             s_fast_hash_check ? ", checked against the multiply hash (XB_FAST_HASH_CHECK=1)" : "");
    return s_fast_hash = m;
}

static void fast_hash_report(const char *when)
{
    if (s_fast_hash_check)
        port_log("d3d data hash check %s: %lld ranges of 512 bytes and more hashed both ways (%s, and multiply), %lld collisions the multiply hash does not have\n",
                 when, s_fh_asks, s_fast_hash == 2 ? "AVX2 below 4 KB, AVX-512 from 4 KB" : "AVX2", s_fh_collide);
}

static unsigned long long data_hash(u32 a, size_t n)
{
    unsigned long long h, o;
    HashPair *e;
    int m = s_fast_hash < 0 ? fast_hash_mode() : s_fast_hash;
    if (m == 0 || n < 512u) return data_hash_mul(a, n);   /* the vector hashes' set-up and fold cost more than they save below 512 bytes */
    h = m == 2 && n >= 4096u ? data_hash_avx512(a, n) : data_hash_avx2(a, n);   /* AVX2 the faster up to about 4 KB */
    if (!s_fast_hash_check) return h;
    o = data_hash_mul(a, n);
    if (!t_hash_pairs && (t_hash_pairs = (HashPair *)calloc(1u << 16, sizeof *t_hash_pairs)) == NULL) return h;
    e = &t_hash_pairs[(h ^ h >> 16 ^ h >> 32) & 0xffffu];
    if (e->fresh == h && e->old != o) InterlockedIncrement64(&s_fh_collide);
    e->fresh = h, e->old = o;
    if (!(InterlockedIncrement64(&s_fh_asks) & 0xfffff)) fast_hash_report("so far");
    return h;
}
