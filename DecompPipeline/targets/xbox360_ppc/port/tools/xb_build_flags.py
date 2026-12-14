"""gen_xbox.py's compile settings for the kit's own files and the game's (here for its 400-line cap)."""
import hashlib
import json
import os

# Kit files built /O2 (with /fp:strict like the rest): the vertex conversion's loop, 45 ms of a Too Human gameplay frame at /O1 (2026-11-14), and
# the draw path (2026-11-15). Since 2026-12-07 the whole kit builds /O2, as the Dreamcast kit's PORT_KIT_O2 (docs/RUNTIME_TARGET.md): MSVC's /O1
# has no /Oi, so _byteswap_ulong and the like were real calls on every guest memory access, and tc_call's lookup ran unoptimised
O2_FILES = {"xb_vconv.c", "xb_d3d.c", "xb_gpu.c"}


def prof_flags():
    """A profile build (XB_PROF_NOINLINE=1): xb_d3d.c's helpers not inlined"""
    return ["/DXB_PROF_NOINLINE"] if os.environ.get("XB_PROF_NOINLINE") == "1" else []


def game_o2(game_dir):
    """The game's translated C at /O2 (still /fp:strict): games/<game>/game.json "game_o2", as the Dreamcast kit's game.json key.
    XB_GAME_O2=0 or 1 overrides it for one build. The judge keeps its own /O1 build"""
    e = os.environ.get("XB_GAME_O2")
    if e in ("0", "1"):
        return e == "1"
    p = game_dir / "game.json"
    return bool(p.exists() and json.loads(p.read_text(encoding="utf-8")).get("game_o2"))


def o2_extra():
    """Flags the /O2 groups (the game's C and the kit) add: /GS- (no stack cookie checks). The translated functions all keep a TcArgs array on
    the stack, so each one paid a cookie store and __security_check_cookie at its return: about 1% of the render and game threads' samples in
    pmga2's heavy stage (XB_PROF, 2026-12-08). The port reads only its own game files; XB_GS=1 keeps the checks"""
    return [] if os.environ.get("XB_GS") == "1" else ["/GS-"]


def kit_o2():
    """The kit's own C at /O2: on, XB_KIT_O2=0 for the old /O1 (only the O2_FILES at /O2)"""
    return os.environ.get("XB_KIT_O2") != "0"


def flags_changed(obj_dir, name, flags):
    """1 when a response file's flags differ from the ones its objects were last compiled with (obj/<name>.flags): every object in that group
    is compiled again. Before, a changed flag reached only files whose source had changed"""
    sig = hashlib.sha1("\n".join(f for f in flags if not f.startswith("/Fo")).encode()).hexdigest()
    p = obj_dir / (name + ".flags")
    old = p.read_text().strip() if p.exists() else None
    return old != sig, (lambda: p.write_text(sig))
