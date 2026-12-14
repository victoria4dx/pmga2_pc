"""xb_native.py's reg_summaries transform: after a constant call, a nativised copy skips reloading a vector register that the callee's
whole call tree never stores, when the caller's local holds the value it stored for the call.

Why: the port form keeps the vector file in the thread's tc_vr (fn_parts.vector_abi). Before a call a function stores every vector it
writes, after the call it reloads every vector it uses, and the callee stores what it writes before it returns. pmga2's hottest caller
fn_82195330 makes 41 calls with 18 vectors reloaded after nearly each; its matrix product fn_820c1538 stores 6 of them.

The summary W(F) is the set of tc_vr slots F's code and everything it calls may store: its own `xv_stv(K, ...)` slots and its callees'
W, and every slot (ALL) when its tree holds a call through a register, a call of anything that is not a translated function outside the
library ranges (an import, a library entry), a game rewrite (native.json, its text not read here), a setjmp or longjmp, or tc_vr itself.
Only tc_call / tc_callf run guest code from a body (the rest of the runtime calls in gen/ are memory, reservation and time helpers), a
thread safe point only suspends, and an exception or a longjmp lands at a setjmp in its own frame, never after a call.

The rewrite, per call `tc_call(0xT u,&a)` / `tc_dcall(xd_T,&a)` (and the f forms) followed by reloads `vK=xv_ldv(K u);`: a reload is
skipped when K is not in W(T) and the statements between the call and the block it sits in (only `xv_stv` and the call's `a.` fields)
store `xv_stv(K u, vK)` itself - then vK equals tc_vr[K] at the call and the callee leaves tc_vr[K] alone, so the reload reads vK back.
Skipped reloads stay in the copy under `if(xb_rsum!=1)`: XB_RSUM=0 does them as before, XB_RSUM_CHECK=1 compares the local with tc_vr
first and counts every difference (xb_call.c xb_rsum_check, the log's "register summaries" lines). Functions with setjmp or longjmp are
left as they are.

Nearest existing: tools/handover.py - reads gen/'s vector stores (VST) per function for the register hand-over check, from the
translator's lifted blocks, a separate whole-game export; this needs the stores per function and the call graph from the C at build
time, in the copies only.
"""
import re

ALL = (1 << 128) - 1
BODY = re.compile(r"\n(?:u64|f64|void) fn_[0-9a-f]{8}\(")
STV = re.compile(r"\bxv_stv\(\s*(0x[0-9a-f]+|\d+)u\s*,")
ANY_STV = re.compile(r"\bxv_stv\(")
CALLS = re.compile(r"\btc_callf?\(\s*0x([0-9a-f]{8})u\s*,")
ANY_CALL = re.compile(r"\btc_callf?\(")
WILD = re.compile(r"\btc_vr\b|setjmp|longjmp")
SITE = re.compile(r"(tc_d?callf?\(\s*(?:xd_|0x)([0-9a-f]{8})u?\s*,\s*&a\s*\)\s*;)"
                  r"((?:\s*v\d+\s*=\s*xv_ldv\(\s*(?:0x[0-9a-f]+|\d+)u\s*\)\s*;)+)")
RELOAD = re.compile(r"(\s*)v(\d+)\s*=\s*xv_ldv\(\s*(0x[0-9a-f]+|\d+)u\s*\)\s*;")
STORE_OF = re.compile(r"xv_stv\(\s*(0x[0-9a-f]+|\d+)u\s*,\s*([^=;]*)\)")
ARGS = re.compile(r"a\.(r|f|s|sp|r12)\[")
PRELUDE = "extern int xb_rsum;\nvoid xb_rsum_check(u32 target, u32 k, const u32 *v);"


def body(text):
    """the function's own C (after the per-file helpers, before the glue)"""
    m = BODY.search(text)
    t = text[m.start():] if m else text
    return t.split("\nvoid xg_")[0]


def own(text, ok):
    """(W bits of the function's own stores, its constant callees), ALL for what the summary cannot see through"""
    b = body(text)
    if WILD.search(b) or len(ANY_STV.findall(b)) != len(STV.findall(b)) or len(ANY_CALL.findall(b)) != len(CALLS.findall(b)):
        return ALL, set()
    w = 0
    for m in STV.finditer(b):
        w |= 1 << int(m.group(1), 0)
    callees = {int(m.group(1), 16) for m in CALLS.finditer(b)}
    if any(c not in ok for c in callees):
        return ALL, set()
    return w, callees


def summaries(texts, ok):
    """{address: W bits} for every function in texts ({address: gen text}); a callee outside texts is ALL"""
    w, calls = {}, {}
    for a, t in texts.items():
        w[a], calls[a] = own(t, ok)
    callers = {}
    for a, cs in calls.items():
        for c in cs:
            callers.setdefault(c, set()).add(a)
    work = list(w)
    while work:   # W(F) |= W(callee) until nothing grows
        c = work.pop()
        for a in callers.get(c, ()):
            nw = w[a] | w.get(c, ALL)
            if nw != w[a]:
                w[a] = nw
                work.append(a)
    for a, cs in calls.items():   # a callee with no text here (a rewrite) reaches the callers above it too
        if any(c not in w for c in cs):
            w[a] = ALL
    changed = True
    while changed:
        changed = False
        for a, cs in calls.items():
            if w[a] != ALL and any(w.get(c, ALL) == ALL for c in cs):
                w[a] = ALL
                changed = True
    return w


def stored_before(text, at):
    """{K: var} of the `xv_stv(K u, vK)` statements straight before position `at` (back to anything but a store or a call field)"""
    out = {}
    for chunk in reversed(text[max(0, at - 8000):at].split(";")[:-1]):
        s = chunk.strip()
        cut = max(s.rfind("{"), s.rfind("}"))
        head, s = (s[:cut + 1], s[cut + 1:].strip()) if cut >= 0 else ("", s)
        m = STORE_OF.fullmatch(s)
        if m:
            k = int(m.group(1), 0)
            out.setdefault(k, m.group(2).strip())   # the nearest store of a slot is the one the call sees
        elif not ARGS.match(s) or "=" not in s or re.search(r"\bv\d+\s*=", s):
            break
        if head:
            break
    return {k: v for k, v in out.items() if v == f"v{k}"}


def reg_summaries(text, w):
    """(text with each reload the summary makes redundant moved under `if(xb_rsum!=1)`, the reloads moved)"""
    if WILD.search(body(text)):
        return text, 0
    n = 0

    def one(m):
        nonlocal n
        t = int(m.group(2), 16)
        wt = w.get(t, ALL)
        if wt == ALL:
            return m.group(0)
        have = stored_before(m.string, m.start())
        keep, skip = [], []
        for r in RELOAD.finditer(m.group(3)):
            k = int(r.group(3), 0)
            if int(r.group(2)) == k and k in have and not (wt >> k) & 1:
                skip.append(k)
            else:
                keep.append(r.group(0))
        if not skip:
            return m.group(0)
        n += len(skip)
        moved = "".join(f"if(xb_rsum==2)xb_rsum_check(0x{t:08x}u,{k}u,v{k}.w);v{k}=xv_ldv({k}u);" for k in skip)
        return m.group(1) + "".join(keep) + "if(xb_rsum!=1){" + moved + "}"
    return SITE.sub(one, text), n
