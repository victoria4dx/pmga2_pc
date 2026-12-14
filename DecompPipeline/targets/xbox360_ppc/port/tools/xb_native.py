"""The Xbox 360 kit's nativised copies (docs/NATIVISER.md, "The third codebase"): gen_xbox.py's build compiles out/native/nfn_ADDR.c in place of
gen/fn_ADDR.c when port/games/<game>/game.json "native" names a transform, and gen/ itself is never edited. Off (no "native", or
XB_NATIVE=0 for one build) builds exactly the files and tables of before.

Transforms:
  direct_calls  a call to a constant target that is a translated function outside the library ranges (xb_boundary), `tc_call(0xADDRu,&a)`
                or `tc_callf(...)`, becomes `tc_dcall(xd_ADDR,&a)`: tables.c's xd_ADDR is that function's row of xb_fn_table, so the call
                skips the lookup (the flat index's load, the range tests) and keeps every hook, counter and the glue (xb_call.c tc_dcall).
                Calls through a register, to imports and to library entries are left as they were. At run time XB_DCALL=0 sends them all
                through the lookup again, and XB_DCALL_CHECK=1 looks each one up too and stops on a row that differs.
  reg_summaries after a constant call, the reloads of vector registers the callee's whole tree never stores are skipped
                (xb_regsum.py); XB_RSUM=0 does them again, XB_RSUM_CHECK=1 checks each against tc_vr.
  trim_args     a direct call no longer fills its eight stack words (a.s), which only imports and library entries read
                (xb_targs.py); XB_TARGS=0 fills them again.
  live_args     a direct call no longer fills the register fields (r6..r10, f1..f13) its target's whole call tree cannot read: the
                analysis is xb_largs.py's, the moves are trim_args' walk (xb_targs.py); XB_LARGS=0 fills them again, XB_LARGS_CHECK=1
                marks each skipped field and checks the fields every direct call's target reads (xb_call.c xl_poison, xl_check).
  direct_glue   last: a direct call calls the target's glue xg_ADDR itself between xd_enter and xd_leave, no row load and no shared
                indirect call (xb_dglue.py); the game header's hooked targets and native.json rewrites keep tc_dcall; XB_DGLUE=0 off,
                XB_DGLUE_CHECK=1 checks each call's constants against the table and the lookup.
  call_cache    a call through a register keeps its last target's table row in a word of its own and, while the target stays the same,
                calls that row's glue between xd_enter and xd_leave as direct_glue does; a library entry, an import or a hooked target
                stays tc_call's (xb_dglue.py call_cache, xb_call.c xi_resolve); XB_ICACHE=0 sends every one through tc_call again.
  fused_entry   each copy's function gets xe_ADDR beside its glue: xd_enter's stores, the glue's statements and xd_leave's stores in one
                host function (runtime/xb_enter.h); direct_glue's sites call it, and tc_lastf() is read in place (xb_dglue.py
                fused_entry). XB_FUSE=0 (or anything that turns off the direct glue or its lean path) takes xd_go as before.
  ref_args      last: a function with five or more parameters takes its caller's TcArgs fields by reference (two pointers) and reads
                the ones it uses, in place of the glue loading all of them and storing all but four to the stack for the call
                (xb_largs.py ref_args). The signature is the change, so it has no run-time switch: without it in game.json the build
                makes the old form.
  vector_native the vector loads, stores, register saves and common word-wise helpers on whole SSE registers, same bytes out
                (xb_vnative.py); XB_VMX_SCALAR=1 and XB_VMX_CHECK=1 cover them as they cover xv_simd.h's.

A copy is written only when its text changes (so only it compiles again); stamp.json holds what every copy rests on (the transforms, the
set of direct targets, this module's text), and a change there remakes them all.

Nearest existing: port/tools/nativiser.py - the Dreamcast's nativised copies, kept in the judged workspace with a judge verdict per copy and
selected into the CMake build; the Xbox port form is not judged as built (TC_PORT, xv_simd.h) and gen_xbox.py compiles its own list, so the
copies here are build products checked at run time (XB_DCALL_CHECK) and by side-by-side runs, as the kit's other switched changes.
"""
import hashlib
import json
import os
import pathlib
import re
import sys

import xb_dglue
import xb_largs
import xb_regsum
import xb_targs
import xb_vnative

TRANSFORMS = ("direct_calls", "reg_summaries", "trim_args", "live_args", "vector_native", "direct_glue", "call_cache", "fused_entry", "ref_args")
CALL = re.compile(r"\btc_call(f?)\(0x([0-9a-f]{8})u,(\s*)&a\)")


def transforms(game_dir):
    """The transforms game.json "native" names (a list), [] when absent; XB_NATIVE=0 turns them off for one build"""
    if os.environ.get("XB_NATIVE") == "0":
        return []
    p = pathlib.Path(game_dir) / "game.json"
    want = json.loads(p.read_text(encoding="utf-8")).get("native", []) if p.exists() else []
    bad = sorted(set(want) - set(TRANSFORMS))
    if bad:
        raise SystemExit(f"xb_native: unknown transforms {bad} in {p} (known: {', '.join(TRANSFORMS)})")
    return [t for t in TRANSFORMS if t in want]


def direct_targets(fns, boundary):
    """The functions a direct call may name: every translated one outside the library ranges (whose calls the flat index sends to the
    library entry instead)"""
    return {a for a in fns if not any(lo <= a < hi for lo, hi, *_ in boundary)}


def table_lines(fns):
    """tables.c's rows for direct calls: xd_ADDR, the address of the function's xb_fn_table row (fns sorted as the table)"""
    return [f"const void *const xd_{a:08x} = &xb_fn_table[{k}];" for k, a in enumerate(fns)] + [""]


def direct_calls(text, ok):
    """(text with each constant call to a target in ok made a tc_dcall, the targets named)"""
    used = set()

    def one(m):
        a = int(m.group(2), 16)
        if a not in ok:
            return m.group(0)
        used.add(a)
        return f"tc_dcall{m.group(1)}(xd_{a:08x},{m.group(3)}&a)"
    return CALL.sub(one, text), used


def nativise(text, name, tf, ok, w=None, glue=None, live=None):
    """(the copy's text, direct calls made) of one gen/ file; the declarations go after its includes (the build's xv_simd.h test reads the
    include in the file's first 600 bytes)"""
    n = 0
    decl = [f"/* {name} nativised by xb_native.py: {', '.join(tf)} */"]
    if "direct_calls" in tf:
        before = len(CALL.findall(text))
        text, used = direct_calls(text, ok)
        n = before - len(CALL.findall(text))
        if used:
            decl += ["u64 tc_dcall(const void *d, const TcArgs *args);", "f64 tc_dcallf(const void *d, const TcArgs *args);"]
            decl += [f"extern const void *const xd_{a:08x};" for a in sorted(used)]
    if "reg_summaries" in tf:
        text, k = xb_regsum.reg_summaries(text, w)
        if k:
            decl.append(xb_regsum.PRELUDE)
    if "trim_args" in tf or "live_args" in tf:   # after reg_summaries: its walk back from a call reads the fills where they were
        text, k, kr = xb_targs.trim_args(text, "trim_args" in tf, live if "live_args" in tf else None, glue[1] if glue else ())
        if k:
            decl.append(xb_targs.PRELUDE)
        if kr:
            decl.append(xb_largs.PRELUDE)
    if "vector_native" in tf:
        text, done = xb_vnative.vector_native(text)
        if done:
            decl.append(xb_vnative.PRELUDE)
    if "direct_glue" in tf:   # last: reg_summaries and trim_args read the tc_dcall form
        text, gd = xb_dglue.direct_glue(text, *glue)
        if gd:
            decl += gd + [xb_dglue.PRELUDE]
    if "call_cache" in tf:   # after trim_args, which reads the tc_call form of every call
        text, cd = xb_dglue.call_cache(text)
        decl += cd
    if "fused_entry" in tf:   # on direct_glue's output: its xd_go sites call the target's xe_ADDR
        if "direct_glue" not in tf:
            raise SystemExit("xb_native: fused_entry needs direct_glue")
        text, fd = xb_dglue.fused_entry(text, *glue, live if "live_args" in tf else None)
        decl += fd
    if "ref_args" in tf:   # last: the glue's and the fused entry's calls of the function are in their final form
        text, _ = xb_largs.ref_args(text)
    decl = list(dict.fromkeys(decl))   # a prelude two transforms both need (direct_glue's xd_go) once
    lines = text.split("\n")
    at = max((i for i, ln in enumerate(lines[:60]) if ln.startswith("#include")), default=None)
    if at is None:
        raise SystemExit(f"xb_native: {name} has no #include in its first 60 lines")
    return "\n".join(lines[:at + 1] + decl + lines[at + 1:]), n


def copies(gen, out, fns, boundary, tf, skip=(), game=None):
    """{gen path: native path} for every gen/fn_*.c not in skip (the game folder's native.json rewrites, which build under their own
    name), each copy written when its text changed. Prints what it did."""
    nat = pathlib.Path(out) / "native"
    nat.mkdir(parents=True, exist_ok=True)
    ok = direct_targets(fns, boundary)
    w = None
    glue = None
    if "direct_glue" in tf or "live_args" in tf:   # (table row of each function, the targets left to tc_dcall)
        hdr = pathlib.Path(game) / "xb_game.h" if game else None
        keep = (xb_dglue.hooked(hdr.read_text(encoding="utf-8")) if hdr and hdr.exists() else set()) | {int(s.name[3:11], 16) for s in skip}
        glue = ({a: k for k, a in enumerate(fns)}, keep)
    texts = None
    if "reg_summaries" in tf or "live_args" in tf:   # whole-program facts: a change anywhere can change any copy
        texts = {int(g.name[3:11], 16): g.read_text(encoding="utf-8") for g in pathlib.Path(gen).glob("fn_*.c") if g not in skip}
    if "reg_summaries" in tf:   # every function's vector stores, through its calls
        w = xb_regsum.summaries(texts, ok)
    live = None
    if "live_args" in tf:   # the argument registers each function's tree can read (xb_largs.py)
        if "direct_calls" not in tf:
            raise SystemExit("xb_native: live_args needs direct_calls")
        live = xb_largs.live_ins(texts, ok, glue[1])
    sig = hashlib.sha1(json.dumps([tf, sorted(ok), sorted((w or {}).items()), sorted((a, sorted(s)) for a, s in (live or {}).items()), *(pathlib.Path(m.__file__).read_text(encoding="utf-8") for m in (sys.modules[__name__], xb_vnative, xb_regsum, xb_targs, xb_dglue, xb_largs)), sorted(glue[1]) if glue else None]).encode()).hexdigest()
    stamp = nat / "stamp.json"
    same = stamp.exists() and json.loads(stamp.read_text()).get("sig") == sig
    pick, wrote, calls = {}, 0, 0
    for g in sorted(pathlib.Path(gen).glob("fn_*.c")):
        if g in skip:
            continue
        n = nat / ("n" + g.name)
        pick[g] = n
        if same and n.exists() and n.stat().st_mtime >= g.stat().st_mtime:
            continue
        text, k = nativise(g.read_text(encoding="utf-8"), g.name, tf, ok, w, glue, live)
        calls += k
        if not n.exists() or n.read_text(encoding="utf-8") != text:
            tmp = n.with_suffix(".c.tmp")   # a killed build leaves no half-written copy
            tmp.write_text(text, encoding="utf-8")
            os.replace(tmp, n)
            wrote += 1
    keep = set(pick.values())
    for n in nat.glob("nfn_*.c"):   # a function gone from gen/ leaves no copy behind
        if n not in keep:
            n.unlink()
    stamp.write_text(json.dumps({"sig": sig, "transforms": tf, "direct_targets": len(ok)}))
    print(f"native: {', '.join(tf)}: {len(pick)} copies, {wrote} written ({calls} direct calls in those read)", flush=True)
    return pick
