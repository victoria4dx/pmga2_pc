"""xb_native.py's trim_args transform: at a direct call (tc_dcall, direct_calls) a nativised copy skips filling the call's eight stack
words `a.s[k]=rd64(...)`, which nothing on that path reads.

Why: every port-form call fills a TcArgs: r3..r10, f1..f13, the stack pointer, r12 and the caller's eight outgoing stack words, each an
8-byte guest load and byte swap. The stack words are for what reads arguments from TcArgs: imports (xb_import_call), the kit's library
entries (xb_lib_entry, the Direct3D layer) and the d3d command recorder. A direct call goes to a translated function outside the library
ranges, whose glue `xg_ADDR(r, f, &r3, &f1)` gets only r and f (a translated body reads its stack arguments from guest memory, where the
caller's frame is); the call path between (xb_call.c tc_dcall, call_hooked, call_with, tc_call_slow, the hooks) reads r, f, sp and r12.
XB_DCALL=0 sends a direct call through tc_call, whose lookup finds the same row (outside the library ranges).

The one hazard is the optimiser's: a call may leave a field unfilled when an earlier fill of `a` still holds it. So a function's fills of
a.s[k] are skipped only when every other call in it (tc_call, tc_callf: an import, a library entry, through a register) fills a.s[k] in its
own straight-line run of statements before it, and only when `&a` appears in calls alone (no setjmp slot, no other reader). Skipped fills
stay in the copy under `if(xb_targs!=1)`: XB_TARGS=0 fills them as before.

The same walk serves live_args (2026-12-09, xb_largs.py): a direct call's fills of the register fields r6..r10 and f1..f13 that its
target's call tree cannot read move under `if(xb_largs!=1)`, by the same rule: a register's fills move only when every call in the
function that reads it (any call but a direct one, or a direct call whose target reads it) fills it in its own run. r3, r4 and r5 are
always filled (the call stack's records read them).

Nearest existing: xb_regsum.py - the same call-site walk back over a call's stores and fields (stored_before), for the vector reloads after
a call; this drops field fills before a call, a different rule, so it reuses that module's walk.
"""
import re

import xb_largs
import xb_regsum

SITE = re.compile(r"\btc_(d?)callf?\(\s*[^,]+,\s*&a\s*\)\s*;")
FILL = re.compile(r"a\.s\[(\d)\]\s*=\s*rd64\([^;]*\)")
RFILL = re.compile(r"a\.(r|f)\[(\d+)\]\s*=\s*(.*)", re.S)
PRELUDE = "extern int xb_targs;"


def window(text, at):
    """[(start, end, statement)] of the straight-line `xv_stv` / `a.` statements just before position `at`, nearest first"""
    out = []
    end = at
    pos = text.rfind(";", 0, at)
    # the call's own prefix ("(void)", "f1=", "r3=") ends at `at`; the run starts at the semicolon before it
    while pos >= 0 and at - pos < 8000:
        prev = text.rfind(";", 0, pos)
        chunk = text[prev + 1:pos]
        s = chunk.strip()
        cut = max(s.rfind("{"), s.rfind("}"))
        head, s = (s[:cut + 1], s[cut + 1:].strip()) if cut >= 0 else ("", s)
        if s.startswith("xv_stv(") or (s.startswith("a.") and "=" in s and not re.search(r"\bv\d+\s*=", s)):
            out.append((pos - len(chunk) + chunk.index(s) if s else pos, pos + 1, s))
        else:
            break
        if head:
            break
        pos = prev
    return out


def trim_args(text, stack=True, live=None, keep=(), stats=None):
    """(text with the fills before direct calls that nothing on the call's path reads moved under a guard, stack-word fills moved,
    register fills moved). stack: the eight stack words, under `if(xb_targs!=1)`; live: xb_largs.live_ins' map (live_args), the register
    fields (a.r[3..7], r6..r10, and a.f, f1..f13) the target cannot read, under `if(xb_largs!=1)`; keep: the hooked targets (they read all);
    stats: a list that gets (target, register fills in the call's run, those moved, those its target cannot read) for each direct call"""
    b = xb_regsum.body(text)
    if xb_regsum.WILD.search(b) or len(re.findall(r"&a\b", b)) != len(SITE.findall(b)):
        return text, 0, 0
    sites = [(m, window(text, m.start()), xb_largs.target(m.group(0))) for m in SITE.finditer(text)]
    if not any(m.group(1) for m, _, _ in sites):
        return text, 0, 0
    ever = {int(f.group(1)) for _, w, _ in sites for _, _, s in w for f in [FILL.fullmatch(s)] if f}
    unsafe = set()
    for m, w, _ in sites:
        if not m.group(1):   # a call that may read the words: it must fill each itself
            own = {int(f.group(1)) for _, _, s in w for f in [FILL.fullmatch(s)] if f}
            unsafe |= ever - own
    if not stack:
        unsafe = ever
    # the register fields: a call that reads one (any but a direct call, or a direct call whose target's IN has it) must fill it in its
    # own run; then no call sees another's fill of it, and a direct call that does not read it need not fill it
    reg_unsafe = set(xb_largs.TRIM)
    if live is not None and not xb_largs.RREAD.search(b):   # a function that reads a field back keeps every fill
        reg_unsafe = set()
        for m, w, t in sites:
            own = {xb_largs.slot(f.group(1), f.group(2)) for _, _, s in w for f in [RFILL.fullmatch(s)] if f}
            reg_unsafe |= {r for r in xb_largs.TRIM if r not in own and (not m.group(1) or xb_largs.reads_field(t, r, live, keep))}
    cuts = []   # each direct call with the (start, end, statement) of its fills to move, stack words and registers apart
    for m, w, t in sites:
        if m.group(1):
            mv = [(st, en, s) for st, en, s in w if FILL.fullmatch(s) and int(FILL.fullmatch(s).group(1)) not in unsafe]
            mr = []
            for st, en, s in w:
                f = RFILL.fullmatch(s)
                if f and xb_largs.slot(f.group(1), f.group(2)) in xb_largs.TRIM and xb_largs.pure(f.group(3)):
                    r = xb_largs.slot(f.group(1), f.group(2))
                    if r not in reg_unsafe and not xb_largs.reads_field(t, r, live, keep):
                        mr.append((st, en, s))
            if stats is not None:
                stats.append((t, sum(1 for _, _, s in w if RFILL.fullmatch(s)), len(mr), sum(
                    1 for _, _, s in w for f in [RFILL.fullmatch(s)] if f and xb_largs.slot(f.group(1), f.group(2)) in xb_largs.TRIM
                    and xb_largs.pure(f.group(3)) and not xb_largs.reads_field(t, xb_largs.slot(f.group(1), f.group(2)), live, keep))))
            if mv or mr:
                cuts.append((m, mv, mr))
    if not cuts:
        return text, 0, 0
    out, last, n, nr = [], 0, 0, 0
    for m, mv, mr in cuts:   # sites in text order; within one, the fills sorted by position
        for st, en, _ in sorted(mv + mr):
            out.append(text[last:st])
            last = en
        n += len(mv)
        nr += len(mr)
        # the moved fills go straight before the call's statement (after its other fields)
        stmt = text.rfind(";", 0, m.start()) + 1
        out.append(text[last:stmt])
        if mv:
            out.append("if(xb_targs!=1){" + ";".join(s for _, _, s in sorted(mv)) + ";}")
        if mr:   # XB_LARGS_CHECK=1 (2): the skipped fields get xl_poison's marks instead, which xe_ADDR's check looks for
            mask = xb_largs.mask({xb_largs.slot(*RFILL.fullmatch(s).group(1, 2)) for _, _, s in mr})
            out.append(f"if(xb_largs!=1){{if(xb_largs==2)xl_poison(&a,0x{mask:x}u);else{{" + ";".join(s for _, _, s in sorted(mr)) + ";}}")
        last = stmt
    out.append(text[last:])
    return "".join(out), n, nr
