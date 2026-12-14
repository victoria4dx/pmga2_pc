"""native.json "edits": a game's native function that is its translated body with a line or two changed. The change is kept, never the body: no
translated code of a game is in the repository, each build takes the body from its own gen/ (translated from the builder's own copy).
  "8226fbf8": {"note": ..., "table": true, "edits": [["regex", "replacement"], ...]}
Every regex must match the body exactly once, else the build stops and names it. Written to out/edits/body_ADDR.h as static fn_ADDR_edit; the
game folder's C file includes it. Nearest existing: xb_native.py - it transforms every function by rule; it takes no change of one function."""
import re


def body(text, addr, edits):
    """gen/fn_ADDR.c's function, edited, as static fn_ADDR_edit (its thunk and prototypes left out)"""
    text = text.replace("\r\n", "\n")
    m = re.search(rf"^u64 fn_{addr}\([^;\n]*\)\n\{{\n.*?^\}}\n", text, re.S | re.M)
    if not m:
        raise SystemExit(f"xb_edits: no body of fn_{addr} in gen/fn_{addr}.c")
    out = m.group(0)
    for rx, new in edits:
        out, n = re.subn(rx, new, out, flags=re.M)
        if n != 1:
            raise SystemExit(f"xb_edits: {addr}: {rx!r} matches {n} times, not once")
    return f"/* made by xb_edits.py from gen/fn_{addr}.c and native.json's edits: not for the repository */\nstatic " \
        + out.replace(f"fn_{addr}(", f"fn_{addr}_edit(", 1)


def write(gen, out, native):
    """out/edits/body_ADDR.h for every entry with edits, rewritten only when changed; returns the folder and the files"""
    d, made = out / "edits", []
    for a, v in native.items():
        if not isinstance(v, dict) or not v.get("edits"):
            continue
        d.mkdir(parents=True, exist_ok=True)
        p, t = d / f"body_{a}.h", body((gen / f"fn_{a}.c").read_text(encoding="utf-8"), a, v["edits"])
        if not p.exists() or p.read_text(encoding="utf-8") != t:
            p.write_text(t, encoding="utf-8", newline="\n")
        made.append(p)
    return d, made
