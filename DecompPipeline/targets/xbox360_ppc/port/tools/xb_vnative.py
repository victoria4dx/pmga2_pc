"""xb_native.py's vector_native transform: in a nativised copy, the translator's lane-by-lane vector helpers that have no SSE route
(xenontranslate/vmx.py SIMD) get one, with the same 16 bytes out.

Why: the port form loads a guest vector with four 4-byte loads and byte swaps (xv_ld) and stores it the same way, and the helpers with an
SSE route (xv_simd.h) then read those 16 bytes with one load. A 16-byte load of four 4-byte stores cannot be forwarded from the store
buffer, so each one waits for the stores to reach the cache: the hot spot of pmga2's 4x4 matrix product fn_820c1538 (0.73 ms a frame at
7680x2160, XB_PROF 2026-12-08). Here the loads, stores, register saves (tc_vr) and the common word-wise helpers work on whole registers.

Each rewritten helper keeps its scalar body as xv_NAME_s and follows xb_vmx_mode as the SSE helpers do: 1 (XB_VMX_SCALAR=1) the scalar
body, 2 (XB_VMX_CHECK=1) both, the scalar result used and any difference counted under the "(native)" name in the log's vmx check lines;
XB_VNATIVE_OFF=MASK (hex, bit i = HELPERS' i-th) sends chosen helpers back to their scalar bodies, to bisect a difference.
Exactness, per helper:
  ldl, ldr           lvlx / lvrx: the bytes of ea's quadword from ea on (ldl) or before ea (ldr), placed and zero-filled as the scalar
                     byte loops do, by one aligned 16-byte load and a byte shuffle (SSSE3, as the kit's xb_d3d_tex.h). The load reads the
                     whole aligned quadword: its page is the one of the bytes the scalar body reads (ldl always reads ea; ldr with ea
                     aligned reads nothing, and the native body then loads nothing and gives zero). fn_82301620's loops were these: 0.31 ms
                     of pmga2's draw-thread frame (XB_PROF 2026-12-09).
  ld, st, ldv, stv   the same bytes: a byte swap of each word of one 16-byte load or store (the port's rd32 / wr32 are plain accesses at
                     tc_base, TC_PORT), and a 16-byte copy of tc_vr[k].
  vand vor vxor vandc vsel vspltw vmrghw vmrglw   bitwise and word moves.
  vaddfp vsubfp vmulfp   one single-precision IEEE operation per word, as the scalar body's f32 arithmetic (both under the same MXCSR),
                     on operands with denormals flushed to a zero of their sign and a denormal result flushed the same way (xv_wf, xv_fw).
                     A word with a NaN or infinite operand sends the whole vector to the scalar body (its NaN choice is the guest's);
                     with finite operands no result is a NaN, so xv_nan3 changes nothing.

  vmaddfp vnmsubfp   xv_simd.h's exact FMA3 body (xs_fma4) inlined in the copy, inside the same xs_fma_ok branch; bit 17 of
                     XB_VNATIVE_OFF calls the out-of-line one again. The same instructions on the same operands.
  the SSE wrappers   every SSE-routed wrapper the translator wrote (xv_vmsum3fp, xv_vperm, ...) inlined, the lanes left to the scalar
                     body and the check mode in an out-of-line xv_NAME_m (wrappers_inline, compact_inline); bit 18 calls the
                     wrapper as written (xv_NAME_o). Where the code sits changes, not what it does.
  AVX-512 forms      where xb_avx512 is set (runtime/xb_main.c: AVX-512 F, DQ, BW and VL, XB_AVX512 not 0), the NaN / infinity tests
                     and denormal flushes of vaddfp, vsubfp, vmulfp and the multiply-adds use vfpclassps and masked ands, and vsel
                     vpternlogd (0xD8: c ? b : a); otherwise the SSE / AVX2 forms above. The same words: vfpclassps' NaN and infinity
                     classes are the words whose exponent is all ones, its denormal class the words xn_flush changes.
  the byte swap      of ld, st, ldl, ldr: one pshufb (SSSE3, which xb_vmx_mode 0 or 2 already needs) in place of shifts and shuffles.

Nearest existing: runtime/xv_simd.h and vmx.SIMD - the port form's SSE helpers, which change gen/ for every build and every game through the
translator; these change only the nativised copies, switched by game.json "native", and add the loads and stores xv_simd.h has no form for.
"""
import re

PRELUDE = r"""#include <intrin.h>
#include <tmmintrin.h>
extern int xb_vmx_mode, xb_vnative_off;
#define XN_OFF(i) (xb_vmx_mode == 1 || (xb_vnative_off >> (i) & 1))
#ifndef xb_vmx_check
void xb_vmx_check(int id, const char *name, const u32 *f, const u32 *s);
#endif
#define XN_L(p) _mm_loadu_si128((const __m128i *)(p))
#define XN_S(p, v) _mm_storeu_si128((__m128i *)(p), (v))
#define XN_F(x) _mm_castsi128_ps(x)
#define XN_I(x) _mm_castps_si128(x)
#define XN_IOTA _mm_setr_epi8(0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15)
static __forceinline __m128i xn_bswap(__m128i x) { return _mm_shuffle_epi8(x, _mm_setr_epi8(3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12)); }
static __forceinline __m128i xn_bad(__m128i x) { __m128i e = _mm_set1_epi32(0x7f800000); return _mm_cmpeq_epi32(_mm_and_si128(x, e), e); }
extern int xb_avx512;   /* runtime/xb_main.c: AVX-512 F, VL, DQ and BW on this host, and XB_AVX512 not 0 */
static __forceinline __m128i xn_flush(__m128i x) { return _mm_andnot_si128(_mm_andnot_si128(_mm_set1_epi32((int)0x80000000u), _mm_cmpeq_epi32(_mm_and_si128(x, _mm_set1_epi32(0x7f800000)), _mm_setzero_si128())), x); }
/* xb_avx512: a word NaN or infinite (vfpclassps QNaN 0x01, +inf 0x08, -inf 0x10, SNaN 0x80) and a denormal flushed to a zero of its sign
 * (vfpclassps denormal 0x20, then only the sign kept) in one instruction each; the same words as xn_bad / xn_flush */
static __forceinline int xn_bad2(__m128i x, __m128i y)
{
    if (xb_avx512) return (_mm_fpclass_ps_mask(XN_F(x), 0x99) | _mm_fpclass_ps_mask(XN_F(y), 0x99)) != 0;
    return _mm_movemask_epi8(_mm_or_si128(xn_bad(x), xn_bad(y))) != 0;
}
static __forceinline __m128i xn_fl(__m128i x)
{
    if (xb_avx512) return _mm_mask_and_epi32(x, _mm_fpclass_ps_mask(XN_F(x), 0x20), x, _mm_set1_epi32((int)0x80000000u));
    return xn_flush(x);
}"""

# name: (return type, the scalar signature's parameters, the native body; q_ the result, s_ the scalar body's, CHECK the check-mode tail)
CHECK = "if(xb_vmx_mode==2){xv s_=%s;xb_vmx_check(%d,\"%s(native)\",q_.w,s_.w);return s_;}return q_;"
FLOAT = ("xv a,xv b", "xv q_;__m128i x=XN_L(a.w),y=XN_L(b.w);if(xb_vmx_mode==1||xn_bad2(x,y))"
         "return xv_{n}_s(a,b);XN_S(q_.w,xn_fl(XN_I(_mm_{op}_ps(XN_F(xn_fl(x)),XN_F(xn_fl(y))))));")
TWO = ("xv a,xv b", "xv q_;__m128i x=XN_L(a.w),y=XN_L(b.w);if(xb_vmx_mode==1)return xv_{n}_s(a,b);XN_S(q_.w,{e});")
HELPERS = {
    "ld": ("xv", "u32 ea", "xv q_;if(xb_vmx_mode==1)return xv_ld_s(ea);XN_S(q_.w,xn_bswap(XN_L(tc_base+ea)));", "xv_ld_s(ea)"),
    "st": ("void", "u32 ea,xv v", "if(xb_vmx_mode==1){xv_st_s(ea,v);return;}XN_S(tc_base+ea,xn_bswap(XN_L(v.w)));", None),
    "ldv": ("xv", "u32 k", "xv q_;if(xb_vmx_mode==1)return xv_ldv_s(k);XN_S(q_.w,XN_L(tc_vr[k]));return q_;", None),
    "stv": ("void", "u32 k,xv v", "if(xb_vmx_mode==1){xv_stv_s(k,v);return;}XN_S(tc_vr[k],XN_L(v.w));", None),
    "vaddfp": ("xv",) + tuple(s.format(n="vaddfp", op="add") for s in FLOAT) + ("xv_vaddfp_s(a,b)",),
    "vsubfp": ("xv",) + tuple(s.format(n="vsubfp", op="sub") for s in FLOAT) + ("xv_vsubfp_s(a,b)",),
    "vmulfp": ("xv",) + tuple(s.format(n="vmulfp", op="mul") for s in FLOAT) + ("xv_vmulfp_s(a,b)",),
    "vand": ("xv",) + tuple(s.format(n="vand", e="_mm_and_si128(x,y)") for s in TWO) + ("xv_vand_s(a,b)",),
    "vor": ("xv",) + tuple(s.format(n="vor", e="_mm_or_si128(x,y)") for s in TWO) + ("xv_vor_s(a,b)",),
    "vxor": ("xv",) + tuple(s.format(n="vxor", e="_mm_xor_si128(x,y)") for s in TWO) + ("xv_vxor_s(a,b)",),
    "vandc": ("xv",) + tuple(s.format(n="vandc", e="_mm_andnot_si128(y,x)") for s in TWO) + ("xv_vandc_s(a,b)",),
    "vmrghw": ("xv",) + tuple(s.format(n="vmrghw", e="_mm_unpacklo_epi32(x,y)") for s in TWO) + ("xv_vmrghw_s(a,b)",),
    "vmrglw": ("xv",) + tuple(s.format(n="vmrglw", e="_mm_unpackhi_epi32(x,y)") for s in TWO) + ("xv_vmrglw_s(a,b)",),
    "vsel": ("xv", "xv a,xv b,xv c", "xv q_;if(xb_vmx_mode==1)return xv_vsel_s(a,b,c);{__m128i m=XN_L(c.w);"
             "XN_S(q_.w,xb_avx512?_mm_ternarylogic_epi32(XN_L(a.w),XN_L(b.w),m,0xD8)"   # c ? b : a, bit by bit (vpternlogd)
             ":_mm_or_si128(_mm_andnot_si128(m,XN_L(a.w)),_mm_and_si128(XN_L(b.w),m)));}", "xv_vsel_s(a,b,c)"),
    "vspltw": ("xv", "xv b,int n", "xv q_;if(xb_vmx_mode==1)return xv_vspltw_s(b,n);XN_S(q_.w,_mm_set1_epi32((int)b.w[n&3]));",
               "xv_vspltw_s(b,n)"),
    # lvlx / lvrx: one aligned 16-byte load of ea's quadword, its bytes moved by a shuffle (index i + s, s = ea & 15; ldl keeps the
    # indices below 16, ldr those from 16 less 16, the rest zero), then the words' byte swap as xv_ld
    "ldl": ("xv", "u32 ea", "xv q_;if(xb_vmx_mode==1)return xv_ldl_s(ea);{__m128i i_=_mm_add_epi8(XN_IOTA,_mm_set1_epi8((char)(ea&15u)));"
            "XN_S(q_.w,xn_bswap(_mm_shuffle_epi8(XN_L(tc_base+(ea&~15u)),_mm_or_si128(i_,_mm_cmpgt_epi8(i_,_mm_set1_epi8(15))))));}",
            "xv_ldl_s(ea)"),
    "ldr": ("xv", "u32 ea", "xv q_;if(xb_vmx_mode==1)return xv_ldr_s(ea);if(!(ea&15u)){XN_S(q_.w,_mm_setzero_si128());}else{"
            "__m128i i_=_mm_sub_epi8(_mm_add_epi8(XN_IOTA,_mm_set1_epi8((char)(ea&15u))),_mm_set1_epi8(16));"
            "XN_S(q_.w,xn_bswap(_mm_shuffle_epi8(XN_L(tc_base+(ea&~15u)),i_)));}", "xv_ldr_s(ea)"),
}
IDS = {n: 100 + i for i, n in enumerate(HELPERS)}
FMA_BIT = len(HELPERS)   # XB_VNATIVE_OFF bit 17: the inline FMA below back to xv_simd.h's out-of-line xs_vmaddfp / xs_vnmsubfp

# vmaddfp / vnmsubfp: xv_simd.h's xs_fma4 (the exact a * b + c by FMA3, its proof there) is out of line so that its VEX code runs only after
# xs_fma_ok; each call passed its operands through memory. In a native copy the same body is inlined inside the xs_fma_ok branch (MSVC
# emits an intrinsic where it is written and does not move it above the branch that guards it). The body is xs_fma4's, word for word.
FMA = r"""static __forceinline int xn_fma4(u32 *r, const u32 *pa, const u32 *pb, const u32 *pc, int neg)
{
    __m128i a = XVL(pa), b = XVL(pb), c = XVL(pc), q, bad, tiny, pz;
    __m128 x;
    bad = _mm_or_si128(_mm_or_si128(xs_fnan(a), xs_fnan(b)), xs_fnan(c));
    a = xs_fflush(a);
    b = xs_fflush(b);
    c = xs_fflush(c);
    x = neg ? _mm_fmsub_ps(_mm_castsi128_ps(a), _mm_castsi128_ps(b), _mm_castsi128_ps(c))
            : _mm_fmadd_ps(_mm_castsi128_ps(a), _mm_castsi128_ps(b), _mm_castsi128_ps(c));
    q = _mm_castps_si128(x);
    tiny = _mm_cmplt_epi32(_mm_andnot_si128(XB32, q), _mm_set1_epi32(0x00800001));
    pz = _mm_or_si128(_mm_cmpeq_epi32(_mm_andnot_si128(XB32, a), _mm_setzero_si128()),
                      _mm_cmpeq_epi32(_mm_andnot_si128(XB32, b), _mm_setzero_si128()));
    bad = _mm_or_si128(bad, _mm_andnot_si128(pz, tiny));
    if (neg) q = _mm_xor_si128(q, XB32);
    XVS(r, q);
    return _mm_movemask_ps(_mm_castsi128_ps(bad));
}
/* xb_avx512: xn_fma4's tests in mask registers. bad: a NaN or infinite operand (vfpclassps 0x99); flushes as xn_fl; tiny: the result's
 * size below 0x00800001 (unsigned compare of the same non-negative words xn_fma4 compares signed); pz: a or b a zero after the flush
 * (vfpclassps +0 0x02, -0 0x04, as xn_fma4's size == 0). The same FMA3 instruction on the same operands */
static __forceinline int xn_fma4_k(u32 *r, const u32 *pa, const u32 *pb, const u32 *pc, int neg)
{
    __m128i a = XVL(pa), b = XVL(pb), c = XVL(pc), q, sg = _mm_set1_epi32((int)0x80000000u);
    __mmask8 bad, tiny, pz;
    __m128 x;
    bad = _mm_fpclass_ps_mask(_mm_castsi128_ps(a), 0x99) | _mm_fpclass_ps_mask(_mm_castsi128_ps(b), 0x99) | _mm_fpclass_ps_mask(_mm_castsi128_ps(c), 0x99);
    a = _mm_mask_and_epi32(a, _mm_fpclass_ps_mask(_mm_castsi128_ps(a), 0x20), a, sg);
    b = _mm_mask_and_epi32(b, _mm_fpclass_ps_mask(_mm_castsi128_ps(b), 0x20), b, sg);
    c = _mm_mask_and_epi32(c, _mm_fpclass_ps_mask(_mm_castsi128_ps(c), 0x20), c, sg);
    x = neg ? _mm_fmsub_ps(_mm_castsi128_ps(a), _mm_castsi128_ps(b), _mm_castsi128_ps(c))
            : _mm_fmadd_ps(_mm_castsi128_ps(a), _mm_castsi128_ps(b), _mm_castsi128_ps(c));
    q = _mm_castps_si128(x);
    tiny = _mm_cmplt_epu32_mask(_mm_andnot_si128(sg, q), _mm_set1_epi32(0x00800001));
    pz = _mm_fpclass_ps_mask(_mm_castsi128_ps(a), 0x06) | _mm_fpclass_ps_mask(_mm_castsi128_ps(b), 0x06);
    if (neg) q = _mm_xor_si128(q, sg);
    XVS(r, q);
    return (int)((bad | (tiny & ~pz)) & 15u);
}
static __forceinline int xn_vmaddfp(u32 *r, const u32 *pa, const u32 *pb, const u32 *pc)
{
    if (XN_OFF(%d)) return xs_vmaddfp(r, pa, pb, pc);
    return !xs_fma_ok() ? 15 : xb_avx512 ? xn_fma4_k(r, pa, pb, pc, 0) : xn_fma4(r, pa, pb, pc, 0);
}
static __forceinline int xn_vnmsubfp(u32 *r, const u32 *pa, const u32 *pb, const u32 *pc)
{
    if (XN_OFF(%d)) return xs_vnmsubfp(r, pa, pb, pc);
    return !xs_fma_ok() ? 15 : xb_avx512 ? xn_fma4_k(r, pa, pb, pc, 1) : xn_fma4(r, pa, pb, pc, 1);
}
""" % (FMA_BIT, FMA_BIT)
FMA_CALL = re.compile(r"\bxs_(vmaddfp|vnmsubfp)\(")
INLINE_BIT = FMA_BIT + 1   # XB_VNATIVE_OFF bit 18: each SSE-routed wrapper's out-of-line copy (as the translator wrote it) again

# The translator's SSE-routed wrappers (xenontranslate/vmx.py simd_text: xv_NAME choosing xs_NAME, the scalar xv_NAME_s or both) are
# plain static functions, which take their vectors and return theirs through memory; MSVC kept the larger ones out of line (xv_vmaddfp,
# xv_vmsum3fp: 0.34 and 0.15 ms of pmga2's draw-thread frame, 2026-12-09). In a native copy each becomes __forceinline, the lanes a
# masked one leaves to the scalar body (a NaN or infinite operand, a tiny result) and the check mode taken in an out-of-line
# xv_NAME_m. The same calls in the same order: only where the code sits changes. Bit 18 calls xv_NAME_o, the wrapper as written.
WRAP = re.compile(r"^static xv (xv_\w+)\(([^)]*)\)@\{@    xv q_;@(    int m_;@)?    if \(xb_vmx_mode == 1\) return \1_s\(([^)]*)\);@"
                  r"(.*?)@    return q_;@\}".replace("@", chr(10)), re.M | re.S)
MASKED = "    if (m_ || xb_vmx_mode == 2) {" + chr(10)


def wrappers_inline(text):
    """(text with each SSE-routed wrapper inlined as above, the number changed)"""
    n = [0]

    def one(m):
        name, params, masked, sc, mid = m.group(1), m.group(2), m.group(3), m.group(4), m.group(5)
        whole = m.group(0)
        out = whole.replace(f"static xv {name}(", f"static __declspec(noinline) xv {name}_o(", 1) + chr(10)
        guard = f"    if (XN_OFF({INLINE_BIT})) return {name}_o({sc});" + chr(10)
        if masked:
            if MASKED not in mid or not mid.endswith(chr(10) + "    }"):
                return whole
            first, block = mid.split(MASKED, 1)
            block = block[:-len(chr(10) + "    }")]
            out += (f"static __declspec(noinline) xv {name}_m({params}, xv q_, int m_)" + chr(10) + "{" + chr(10) + block + chr(10)
                    + "    return q_;" + chr(10) + "}" + chr(10))
            out += (f"static __forceinline xv {name}({params})" + chr(10) + "{" + chr(10) + "    xv q_;" + chr(10) + "    int m_;" + chr(10) + guard
                    + f"    if (xb_vmx_mode == 1) return {name}_s({sc});" + chr(10) + first
                    + f"    if (m_ || xb_vmx_mode == 2) return {name}_m({sc}, q_, m_);" + chr(10) + "    return q_;" + chr(10) + "}")
        else:
            out += (f"static __forceinline xv {name}({params})" + chr(10) + "{" + chr(10) + "    xv q_;" + chr(10) + guard
                    + f"    if (xb_vmx_mode == 1) return {name}_s({sc});" + chr(10) + mid + chr(10) + "    return q_;" + chr(10) + "}")
        n[0] += 1
        return out
    return WRAP.sub(one, text), n[0]

# The same wrappers in the translator's older one-line form (95 of pmga2's 1,800): the whole wrapper inlined, the same bit-18 copy
COMPACT = re.compile(r"^static xv (xv_@w+)@(([^)]*)@)@{xv q_;(int m_;)?if@(xb_vmx_mode==1@)return @1_s@(([^)]*)@);".replace("@", chr(92)), re.M)


def compact_inline(text):
    out, at, n = [], 0, 0
    for m in COMPACT.finditer(text):
        if m.start() < at:
            continue
        depth, k = 0, text.index("{", m.start())
        while True:   # the function's closing brace
            if text[k] == "{":
                depth += 1
            elif text[k] == "}":
                depth -= 1
                if depth == 0:
                    break
            k += 1
        whole, name, sc = text[m.start():k + 1], m.group(1), m.group(4)
        head = "{xv q_;" + (m.group(3) or "")
        o = whole.replace(f"static xv {name}(", f"static __declspec(noinline) xv {name}_o(", 1)
        i = whole.replace(f"static xv {name}(", f"static __forceinline xv {name}(", 1).replace(
            head, head + f"if(XN_OFF({INLINE_BIT}))return {name}_o({sc});", 1)
        out += [text[at:m.start()], o, chr(10), i]
        at, n = k + 1, n + 1
    return "".join(out) + text[at:], n

DEF = re.compile(r"(?<![\w])static (xv|void) xv_(" + "|".join(HELPERS) + r")\(")


def native_def(n):
    ret, params, body, scalar = HELPERS[n]
    body = body.replace("xb_vmx_mode==1", f"XN_OFF({IDS[n] - 100})")   # XB_VNATIVE_OFF
    tail = CHECK % (scalar, IDS[n], n) if scalar else ("return q_;" if ret == "xv" and not body.endswith("return q_;") else "")
    return f"static {ret} xv_{n}_s({params});\nstatic __forceinline {ret} xv_{n}({params}){{{body}{tail}}}\n"


def vector_native(text):
    """(text with each scalar helper of HELPERS defined in it given a native body, its scalar one renamed xv_NAME_s; the helpers changed)"""
    done = []

    def one(m):
        n = m.group(2)
        if f"xv_{n}_s(" in text or n in done:   # already an SSE route (xv_simd.h) or seen: left as it is
            return m.group(0)
        done.append(n)
        return native_def(n) + f"static {m.group(1)} xv_{n}_s("
    text = DEF.sub(one, text)
    m = FMA_CALL.search(text)
    if m and "static __forceinline int xn_fma4(" not in text:   # the FMA's definitions before the first function that calls it
        at = text.rfind("\nstatic ", 0, m.start()) + 1
        text = text[:at] + FMA + FMA_CALL.sub(lambda q: f"xn_{q.group(1)}(", text[at:])
        done.append("fma")
    text, k = wrappers_inline(text)
    text, k2 = compact_inline(text)
    k += k2
    if k:
        done.append("inline")
    return text, done
