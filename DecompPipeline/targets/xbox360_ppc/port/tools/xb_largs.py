"""xb_native.py's argument handoff (2026-12-09, docs/NATIVISER.md "The argument handoff"): two transforms.

live_args, its analysis here: which argument registers (TcArgs r3..r10, f1..f13) each translated function's behaviour can depend on,
through its whole call tree. trim_args' walk (xb_targs.py) then moves a direct call's fills of the other fields under
`if(xb_largs!=1)`, as it moves the stack words under `if(xb_targs!=1)`. ref_args (below): a function takes its caller's fields by
reference instead of as 5 to 21 parameters.

Why (XB_PROF, pmga2's draw thread, 2026-12-09): about 120,000 guest calls a frame, and every one fills all 21 register fields of its
TcArgs (r3..r10, f1..f13) whatever the callee takes. A call through a register must pass every register "as the caller leaves it"
(tc_rt.h), so a function that calls through one takes all 21 as parameters, and so does every caller that hands its own on: 7,969 of
16,152 functions take all 21. Most of those values are passed on and never read. Here a call skips the fills its callee cannot read.

The analysis, on gen/'s C (before any transform; the transforms move fills and calls but do not change what a register holds):
  - a function's call sites: a direct call (`tc_call(0xT u,&a)` with T a direct target, xb_native.direct_targets, not a hooked target or
    a rewrite: `keep`) reads the fields in IN(T); any other use of `&a` (a call through a register, an import, a library entry, a hooked
    target, setjmp) reads every field; a target with no text here (a rewrite, a body this does not parse) reads every field.
  - a fill `a.r[k] = E;` / `a.f[k] = E;` is dead when no call site of the function reads that field, E calls nothing but a guest read
    (rd8 .. rd64, rdf32, rdf64, rd16r, rd32r) or tc_lastf / tc_lastr, and the field is not r3, r4 or r5 (always filled: the call stack's
    records, xb_call.c s_stack_arg, read them for xb_outer_arg / xb_inner_arg and a stop's report);
  - a parameter `arg_X` is live when the body names arg_X anywhere but its entry copy `X = arg_X;`, or names the local X anywhere but as
    the left side of a plain assignment `X = ...;` (statement start) or inside a dead fill (a declaration's names are not reads; its
    initialisers are). Anything else counts as a read: a compound assignment, an assignment under an `if` without braces, `&X`, a
    member or macro of the same name. The return `tc_ret2(r3, f1)` reads r3 and f1.
  - IN(F) = F's live parameters, the least fixed point over the call graph (a parameter only handed round a recursion is dead).
A value that is not in IN(T) can change nothing T does: every path from it ends in a field no call reads, and a call reads a field only
through its callee's own IN or as a call that reads them all.

Nearest existing: xb_regsum.py - the same fixed point over the copies' call graph for what a call tree may store (W, the vector slots);
this one runs the other way (what a tree may read, from the parameters' uses), and it feeds trim_args' existing walk instead of a walk of
its own.
"""
import collections
import re

SIG = re.compile(r"\n(?:u64|f64|void) fn_([0-9a-f]{8})\(([^)]*)\)\n\{")
CALL = re.compile(r"\btc_call(f?)\(0x([0-9a-f]{8})u,(\s*)&a\)")   # xb_native.CALL: the constant calls direct_calls makes direct
FILL = re.compile(r"\ba\.(r|f)\[(\d+)\]\s*=\s*([^;]*);")
ANY_CALL = re.compile(r"\b[A-Za-z_]\w*\s*\(")
RREAD = re.compile(r"\ba\.(?:r|f)\[\d+\](?!\s*=[^=])")   # a register field read, not filled
ASSIGN = re.compile(r"(?<![=!<>])=(?!=)|<<=|>>=|\+\+|--")
PURE = re.compile(r"(?:rd8|rd16|rd32|rd64|rdf32|rdf64|rd16r|rd32r|tc_lastf|tc_lastr|xe_lastf)\s*\(")
DECL = re.compile(r"(?:^|(?<=[;{}]))(\s*(?:u8|u16|u32|u64|s8|s16|s32|s64|f32|f64|xv|TcArgs)\s+)([^;]*;)")
REG = re.compile(r"\b(?:arg_)?([rf](?:[3-9]|1[0-3]?|2))\b")   # a name of r3..r10, f1..f13, local or arg_
LHS = re.compile(r"(?:^|(?<=[;{}]))\s*([rf](?:[3-9]|1[0-3]?|2))\s*=(?!=)")
COPY = re.compile(r"\b([rf](?:[3-9]|1[0-3]?|2))\s*=\s*arg_\1\s*;")
ALWAYS = ("r3", "r4", "r5")
TRIM = tuple(f"r{i}" for i in range(6, 11)) + tuple(f"f{i}" for i in range(1, 14))   # the fields a call may skip
DSITE = re.compile(r"\btc_dcallf?\(\s*xd_([0-9a-f]{8})\s*,")
PRELUDE = "extern int xb_largs;\nvoid xl_poison(TcArgs *a, u32 mask);\nvoid xl_check(u32 target, u32 mask, const TcArgs *a);"


def close(text, at):
    """the index of the brace that closes the one at text[at] (comments and literals skipped); -1 when there is none. The compact form
    of gen/ ends a body with `;}` on its last line, so a body's end is found by its braces, not by a line"""
    depth, i, n = 0, at, len(text)
    while i < n:
        c = text[i]
        if c == "/" and text.startswith("/*", i):
            i = text.find("*/", i + 2)
            if i < 0:
                return -1
            i += 2
            continue
        if c == "/" and text.startswith("//", i):
            i = text.find("\n", i)
            if i < 0:
                return -1
            continue
        if c in "\"'":
            j = i + 1
            while j < n and text[j] != c:
                j += 2 if text[j] == "\\" else 1
            i = j + 1
            continue
        if c == "{":
            depth += 1
        elif c == "}":
            depth -= 1
            if depth == 0:
                return i
        i += 1
    return -1


def slot(kind, k):
    """the register a TcArgs field holds: a.r[k] is r(k+3), a.f[k] is f(k+1)"""
    return f"r{int(k) + 3}" if kind == "r" else f"f{int(k) + 1}"


def pure(expr):
    """the fill's value calls nothing but a guest read or the last call's result and assigns nothing (`a.r[3]=a.r[4]=0ull` fills two
    fields, `a.r[3]=r6=x` sets a local): dropping it changes nothing but the one field"""
    return not ASSIGN.search(expr) and all(PURE.match(expr, m.start()) for m in ANY_CALL.finditer(expr))


def parse(text, ok, keep):
    """one gen/ file's function: (address, its parameters' registers, its direct callees, uses of &a that read every field, the body's
    reads outside fills per register, its fills [(register, pure, {register: reads})]); None when the file is not of the one-function form"""
    m = SIG.search(text)
    if not m:
        return None
    end = close(text, m.end() - 1)
    if end < 0:
        return None
    body = text[m.end():end]
    params = [p.split()[-1][4:] for p in m.group(2).split(",") if p.strip() and p.strip() != "void"]
    direct = [int(c.group(2), 16) for c in CALL.finditer(body) if int(c.group(2), 16) in ok and int(c.group(2), 16) not in keep]
    every = len(re.findall(r"&a\b", body)) - len(direct) + len(RREAD.findall(body))   # a field read back counts as a call reading all
    body = DECL.sub(lambda d: d.group(1) + re.sub(r"\b[A-Za-z_]\w*\s*=(?!=)", "", d.group(2)), body)   # declared names are not reads
    want = set(params)
    fills = []
    for f in FILL.finditer(body):
        fills.append((slot(f.group(1), f.group(2)), pure(f.group(3)),
                      collections.Counter(n for n in REG.findall(f.group(3)) if n in want)))
    rest = FILL.sub(";", body)
    # a parameter's reads: the local's names and arg_X's, less the plain assignments' left sides and the entry copies (X = arg_X;),
    # each of which is one name of each kind
    n = collections.Counter(REG.findall(rest))
    n.subtract(LHS.findall(rest))
    n.subtract(COPY.findall(rest))
    return int(m.group(1), 16), params, direct, every, {p: n[p] for p in params}, fills


def live_ins(texts, ok, keep):
    """{address: frozenset of the argument registers its behaviour can depend on} for every function in texts ({address: gen text}) of
    the one-function form; a function missing from the result reads every field"""
    fns = {}
    for t in texts.values():
        p = parse(t, ok, keep)
        if p:
            fns[p[0]] = p
    live = {a: frozenset() for a in fns}

    def one(a):
        _, params, direct, every, reads, fills = fns[a]
        read = set()
        if every or any(t not in live for t in direct):
            read = None   # a call here reads every field
        else:
            for t in direct:
                read |= live[t]
        out = {p for p in params if reads[p] > 0}
        for s, ok_, uses in fills:
            if s in ALWAYS or not ok_ or read is None or s in read:
                out |= {p for p, n in uses.items() if n}
        return frozenset(out)
    callers = {}
    for a, f in fns.items():
        for t in f[2]:
            callers.setdefault(t, set()).add(a)
    work = list(fns)
    while work:   # least fixed point: a function's IN only grows as its callees' do
        a = work.pop()
        n = one(a)
        if n != live[a]:
            live[a] = n
            work.extend(c for c in callers.get(a, ()) if c in fns)
    return live


def target(site):
    """the address a direct call `tc_dcall(xd_T, &a)` (direct_calls' form) names; None for any other call"""
    m = DSITE.search(site)
    return int(m.group(1), 16) if m else None


def mask(regs):
    """the bits of TRIM's registers among regs (xl_poison's and xl_check's mask: r6..r10 bits 0..4, f1..f13 bits 5..17)"""
    return sum(1 << i for i, r in enumerate(TRIM) if r in regs)


def reads_field(target, s, live, keep):
    """does a direct call to target read register s's field (a hooked target, or one with no IN, reads them all)"""
    return target in keep or target not in live or s in live[target]


# ref_args: a copy's function with more than four parameters takes its caller's TcArgs fields by reference, `fn_ADDR(const u64 *xr_,
# const f64 *xf_)`, and reads arg_rN as xr_[N-3], arg_fN as xf_[N-1] where it used them. Why: its glue and its fused entry loaded
# every parameter from the caller's TcArgs and stored all but the first four to the stack for the call (x64 passes four in registers),
# where the body read them again: about 10 a call, all 21 for half the functions. Now the call passes two pointers, and the body loads
# only the fields it reads. The fields cannot change while the body runs: every TcArgs a glue gets is a local of its caller's (the
# copy's `a`, the runtime's own in xb_imports.c, xb_d3d_*.h, xb_eh.h, xb_main.c) on the same thread, which waits in that call, and a body
# writes no parameter (checked here: an `arg_X =` or `&arg_X` leaves the copy as it is), so __restrict holds. The glue and the fused
# entry must pass exactly arg_rN's r[N-3] and arg_fN's f[N-1] in order; a copy whose calls of its function pass anything else is left
# as it is. Not switchable at run time (the signature is the change): game.json without "ref_args" builds the old form.
REF_MIN = 5
PSIG = re.compile(r"\n(u64|f64|void) fn_([0-9a-f]{8})\(([^)]*)\)(\n\{|;)")
ARG = re.compile(r"\barg_([rf])(\d+)\b")


def ref_args(text):
    """(text with its function taking its arguments by reference, 1) or (text, 0) when it has fewer than REF_MIN parameters or
    another form"""
    sigs = list(PSIG.finditer(text))
    defs = [m for m in sigs if m.group(4) != ";"]
    if len(defs) != 1:
        return text, 0
    d = defs[0]
    a = d.group(2)
    params = [p.strip() for p in d.group(3).split(",") if p.strip() and p.strip() != "void"]
    if len(params) < REF_MIN or any(not re.fullmatch(r"(?:u64 arg_r(?:[3-9]|10)|f64 arg_f(?:[1-9]|1[0-3]))", p) for p in params):
        return text, 0
    names = [p.split()[1] for p in params]
    want = ", ".join(f"r[{int(n[5:]) - 3}]" if n[4] == "r" else f"f[{int(n[5:]) - 1}]" for n in names)
    end = close(text, d.end() - 1)
    if end < 0:
        return text, 0
    body = text[d.end():end]
    # a write to a parameter, its address (a unary &: after an operator or an open parenthesis, not `x&arg_r4`), the names used here, or
    # the function called by name in its own body
    if re.search(rf"\barg_[rf]\d+\s*(?:[-+*/%|&^]|<<|>>)?=(?!=)|(?:[(,=;{{}}!~+\-*/%<>|^?:]|\breturn)\s*&(?!&)\s*arg_[rf]\d+|"
                 rf"\bx[rf]_\b|\bfn_{a}\(", body):
        return text, 0
    new_sig = f"\n{d.group(1)} fn_{a}(const u64 *__restrict xr_, const f64 *__restrict xf_)"
    tail = re.sub(rf"\n(u64|f64|void) fn_{a}\([^)]*\);", lambda m: new_sig + ";", text[end:])   # the prototype before the glue
    calls = list(re.finditer(rf"\bfn_{a}\(([^()]*)\)", tail.replace(new_sig + ";", "")))
    if not calls or any(c.group(1) != want for c in calls):
        return text, 0
    body = ARG.sub(lambda m: f"xr_[{int(m.group(2)) - 3}]" if m.group(1) == "r" else f"xf_[{int(m.group(2)) - 1}]", body)
    tail = re.sub(rf"\bfn_{a}\({re.escape(want)}\)", f"fn_{a}(r, f)", tail)
    head = text[:d.start()]
    if re.search(rf"\bfn_{a}\(", head):   # a prototype or a call before the definition: another form
        return text, 0
    return head + new_sig + d.group(4) + body + tail, 1
