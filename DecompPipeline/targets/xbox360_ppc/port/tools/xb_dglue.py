"""xb_native.py's direct_glue transform: a nativised copy's direct call (direct_calls' `tc_dcall(xd_ADDR,&a)`) calls the target's glue
xg_ADDR itself, between the runtime's xd_enter and xd_leave, with the address and the table row's index as constants.

Why (XB_PROF, pmga2's draw thread at 7680x2160, 2026-12-08): tc_dcall took 0.89 ms a frame. Its time sat on the row's load
(`known->addr`, a miss in a 16,152-row table), the thread variables, and its one indirect `call rax` to the glue, a single call site
for every direct call, so its target is predicted badly. Here each call site calls its own glue directly, and nothing loads the row.

xd_enter / xd_leave (xb_call.c) are call_with's bookkeeping for a translated function (its `fn` branch, which every direct call takes):
the safe point, the trace ring, tc_sp / tc_r12 / tc_nv, the call stack and its frame and argument records, the thread list, the perf
counts, the touched list, r3 preset to the first argument, f1 to 0, and s_last_r / s_last_f and tc_sp after. Left as tc_dcall: a target
the game's header names (xb_game.h: XB_XMA_LOCK_FN, XB_FOV_FN and every other address there, as call_hooked keys on them) and a target
the game folder rewrites (native.json). At run time xb_dglue decides once: tc_dcall when any diagnostic is on, XB_DCALL is not plain on,
or XB_DGLUE=0; XB_DGLUE_CHECK=1 checks each call's address, index and glue against the table row and the lookup, stopping on a difference.

Two more transforms of the same call path live here (2026-12-09, docs/NATIVISER.md "The call path"): call_cache, a per-site cache of a
call through a register's table row (XB_ICACHE=0 off), and fused_entry, each copy's xe_ADDR doing the enter, the glue and the leave in
one host function (XB_FUSE=0 off).

Nearest existing: xb_native.py direct_calls - names the row so tc_dcall skips the lookup but keeps call_with's indirect call; this goes one
step on from its output in the same copies, so it is a transform beside it, switched on its own.
"""
import re

import xb_largs

SITE =re.compile(r"\btc_dcall(f?)\(xd_([0-9a-f]{8}),(\s*)&a\)")
PRELUDE = r"""u32 xd_enter(u32 target, unsigned k, void (*g)(const u64 *, const f64 *, u64 *, f64 *), const TcArgs *args);
u64 xd_leave(u32 saved, u64 r3, f64 f1);
extern int xb_dglue;
int xb_dglue_mode(void);
static __forceinline u64 xd_go(u32 t, unsigned k, void (*g)(const u64 *, const f64 *, u64 *, f64 *), const void *d, const TcArgs *a)
{
    u64 r3;
    f64 f1 = 0.0;
    u32 s;
    if (xb_dglue <= 0 && (xb_dglue == 0 || xb_dglue_mode() == 0)) return tc_dcall(d, a);
    s = xd_enter(t, k, g, a);
    r3 = a->r[0];
    g(a->r, a->f, &r3, &f1);
    return xd_leave(s, r3, f1);
}
static __forceinline f64 xd_gof(u32 t, unsigned k, void (*g)(const u64 *, const f64 *, u64 *, f64 *), const void *d, const TcArgs *a)
{
    u64 r3;
    f64 f1 = 0.0;
    u32 s;
    if (xb_dglue <= 0 && (xb_dglue == 0 || xb_dglue_mode() == 0)) return tc_dcallf(d, a);
    s = xd_enter(t, k, g, a);
    r3 = a->r[0];
    g(a->r, a->f, &r3, &f1);
    (void)xd_leave(s, r3, f1);
    return f1;
}"""


# call_cache: a call through a register, `tc_call(EXPR,&a)` / `tc_callf(EXPR,&a)` with EXPR not a constant (a virtual call, a function
# pointer), becomes xi_go / xi_gof on a cache word of the copy's own (xi_c[N], one per call site). The word holds the last target and its
# table row (row << 32 | target); while the target is the same the call goes to the row's glue between xd_enter and xd_leave, as a
# direct_glue call does. Why (XB_PROF, pmga2's draw thread, 2026-12-09): tc_call took 0.47 ms a frame, half of it from one compiler loop
# (fn_820b01d0, a constructor called through a pointer for each element of an array), in a 0x150-byte frame with the lookup's load and
# one `call rax` for every target. xi_resolve (xb_call.c) fills the word; row ~0 means tc_call's own (a library entry, an import, a
# hooked target, the direct glue off, XB_ICACHE=0), so those calls take tc_call as before.
CACHE_SITE = re.compile(r"\btc_call(f?)\(")
CONST = re.compile(r"\s*0x[0-9a-fA-F]+u?\s*")
CACHE_PRELUDE = r"""u32 xd_enter(u32 target, unsigned k, void (*g)(const u64 *, const f64 *, u64 *, f64 *), const TcArgs *args);
u64 xd_leave(u32 saved, u64 r3, f64 f1);
u64 xi_resolve(u32 target);
typedef struct { u32 addr; void (*fn)(const u64 *, const f64 *, u64 *, f64 *); } XiRow;   /* xb.h's XbFn */
extern const XiRow xb_fn_table[];
static __forceinline u64 xi_go(u32 t, volatile u64 *c, const TcArgs *a)
{
    u64 e = *c, r3;
    f64 f1 = 0.0;
    unsigned k;
    u32 s;
    if (!e || (u32)e != t) *c = e = xi_resolve(t);
    k = (unsigned)(e >> 32);
    if (k == ~0u) return tc_call(t, a);
    s = xd_enter(t, k, xb_fn_table[k].fn, a);
    r3 = a->r[0];
    xb_fn_table[k].fn(a->r, a->f, &r3, &f1);
    return xd_leave(s, r3, f1);
}
static __forceinline f64 xi_gof(u32 t, volatile u64 *c, const TcArgs *a)
{
    u64 e = *c, r3;
    f64 f1 = 0.0;
    unsigned k;
    u32 s;
    if (!e || (u32)e != t) *c = e = xi_resolve(t);
    k = (unsigned)(e >> 32);
    if (k == ~0u) return tc_callf(t, a);
    s = xd_enter(t, k, xb_fn_table[k].fn, a);
    r3 = a->r[0];
    xb_fn_table[k].fn(a->r, a->f, &r3, &f1);
    (void)xd_leave(s, r3, f1);
    return f1;
}"""


def call_cache(text):
    """(text with each call through a register made xi_go / xi_gof on its own cache word, the declarations to add)"""
    out, at, n = [], 0, 0
    for m in CACHE_SITE.finditer(text):
        if m.start() < at:
            continue
        i, depth = m.end(), 0
        while i < len(text):   # the target: the first argument, to the comma outside parentheses
            ch = text[i]
            if ch == "(":
                depth += 1
            elif ch == ")":
                if depth == 0:
                    break
                depth -= 1
            elif ch == "," and depth == 0:
                break
            i += 1
        rest = re.match(r",(\s*)&a\)", text[i:])
        target = text[m.end():i]
        if not rest or CONST.fullmatch(target):
            continue
        out += [text[at:m.start()], f"xi_go{m.group(1)}({target},&xi_c[{n}],{rest.group(1)}&a)"]
        at, n = i + rest.end(), n + 1
    if not n:
        return text, []
    return "".join(out) + text[at:], [f"static volatile u64 xi_c[{n}];", CACHE_PRELUDE]


def hooked(header_text):
    """the guest addresses a game header's XB_ defines name (call_hooked keys on some of them; all are left to tc_dcall)"""
    out = set()
    for m in re.finditer(r"^\s*#define\s+XB_\w+\s+(.*)$", header_text, re.M):
        out |= {int(a, 16) for a in re.findall(r"0x(8[0-9a-fA-F]{7})u?\b", m.group(1).split("/*")[0])}
    return out


def direct_glue(text, index, keep):
    """(text with each direct call outside keep made an xd_go / xd_gof, the glue names used); index: {address: table row}"""
    used = set()

    def one(m):
        a = int(m.group(2), 16)
        if a in keep or a not in index:
            return m.group(0)
        used.add(a)
        return f"xd_go{m.group(1)}(0x{a:08x}u,{index[a]}u,xg_{a:08x},xd_{a:08x},{m.group(3)}&a)"
    text = SITE.sub(one, text)
    decl = [f"void xg_{a:08x}(const u64 *r, const f64 *f, u64 *out_r3, f64 *out_f1);" for a in sorted(used)]
    return text, decl


# fused_entry: each translated function with a nativised copy gets, beside its glue xg_ADDR, a fused entry xe_ADDR(&a) that does
# xd_enter's stores, the glue's own statements (r3, f1 as locals) and xd_leave's stores in one host function (runtime/xb_enter.h);
# direct_glue's call sites call it in place of xd_go, and tc_lastf() is read in place (xe_lastf). A direct call was five host calls and
# returns (xd_enter, the glue, the body, xd_leave, tc_lastf); it is two. While XE_LEAN does not hold (diagnostics, a suspend pending,
# XB_LEAN_ENTER=0, XB_FUSE=0, ...) xe_ADDR takes xd_go as before.
GO_SITE = re.compile(r"\bxd_go(f?)\(0x([0-9a-f]{8})u,(\d+)u,xg_[0-9a-f]{8},xd_[0-9a-f]{8},(\s*)&a\)")
GLUE = re.compile(r"^void xg_([0-9a-f]{8})\(const u64 \*r, const f64 \*f, u64 \*out_r3, f64 \*out_f1\)\n\{\n(.*?)\n\}", re.M | re.S)
GLUE_VOID = "    (void)r; (void)f; (void)out_r3; (void)out_f1;"
FUSED_PRELUDE = '#include "xb_enter.h"'


def fused_entry(text, index, keep, live=None):
    """(text with direct_glue's sites calling xe_ADDR, tc_lastf read in place and this copy's own xe_ADDR added, the declarations);
    live: live_args' map (xb_largs.live_ins), for the check of the fields this function reads on xe_ADDR's full path"""
    used = set()

    def one(m):
        used.add(int(m.group(2), 16))
        call = f"xe_{m.group(2)}({m.group(4)}&a)"
        return f"xe_f({call})" if m.group(1) else call
    text = GO_SITE.sub(one, text)
    n_last = len(re.findall(r"\btc_lastf\(\)", text))
    text = re.sub(r"\btc_lastf\(\)", "xe_lastf()", text)
    decl = [f"u64 xe_{a:08x}(const TcArgs *a);" for a in sorted(used)]
    g = GLUE.search(text)
    own = int(g.group(1), 16) if g else None
    if own is not None and own in index and own not in keep:
        lines = [ln for ln in g.group(2).split("\n") if ln != GLUE_VOID]
        body = "\n".join(ln.replace("*out_r3 = ", "r3 = ").replace("*out_f1 = ", "f1 = ") for ln in lines)
        if "out_r3" in body or "out_f1" in body:
            raise SystemExit(f"xb_dglue: glue xg_{own:08x} has a form fused_entry does not know")
        a, k = f"{own:08x}", index[own]
        slow = f"return xd_go(0x{a}u, {k}u, xg_{a}, xd_{a}, a);"
        if live is not None:   # XB_LARGS_CHECK=1 takes this path: the fields this function reads must not hold a skipped field's mark
            slow = f"{{ if (xb_largs == 2) xl_check(0x{a}u, 0x{xb_largs.mask(live.get(own, xb_largs.TRIM)):x}u, a); {slow} }}"
        fused = (f"\nu64 xe_{a}(const TcArgs *a)\n{{\n    const u64 *r = a->r;\n    const f64 *f = a->f;\n    u64 r3 = a->r[0];\n"
                 f"    f64 f1 = 0.0;\n    u32 s_;\n    (void)r; (void)f;\n"
                 f"    if (!XE_LEAN) {slow}\n    s_ = xe_enter(0x{a}u, {k}u, a);\n"
                 f"{body}\n    return xe_leave(s_, r3, f1);\n}}")
        text = text[:g.end()] + fused + text[g.end():]
        decl += [f"u64 xe_{a}(const TcArgs *a);", f"extern const void *const xd_{a};",
                 "u64 tc_dcall(const void *d, const TcArgs *args);", "f64 tc_dcallf(const void *d, const TcArgs *args);", PRELUDE]
        if live is not None:
            decl.append(xb_largs.PRELUDE)
    if decl or n_last:
        decl.append(FUSED_PRELUDE)
    return text, decl
