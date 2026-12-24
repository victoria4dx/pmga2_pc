"""Makes a release: a portable zip for Windows and an AppImage for Linux, with nothing of the game in them, that RecompLauncher can install as well.

    py -3.12 scripts/build_release.py [--version v1.0.0] [--only windows|linux] [--json-only] [--schema recomplauncher.schema.json]

First build what goes in (for Windows each needs Visual Studio, the first also MSYS2; for Linux, zig, on Windows too):
    port/xma_decoder/build_ffmpeg.py, port/xma_decoder/build.py, DecompPipeline's gen_xbox.py build --game pmga2, port/src/launcher/build_launcher.py
    the first two again with --linux, then DecompPipeline's targets/xbox360_ppc/port/tools/build_linux.py
Out, in dist/:
    pmga2_pc-VERSION-Windows-x64.zip       what players download
    pmga2_pc-VERSION-Linux-x64.AppImage    the same for Linux: port/third_party/appimage's runtime with a SquashFS (port/third_party/squashfs) behind it
    pmga2_pc-VERSION-ffmpeg-source.zip     FFmpeg's source, unchanged, with the script and options it was built with (the LGPL asks for it)
    pmga2_pc/                              the zip unpacked, to try

scripts/release/recomplauncher.json (https://github.com/elripalda/RecompLauncher docs/DEVELOPERS.md) is written by hand but for its "settings": those are
made here from the launcher's own table (pmga2_Launcher.exe --options), so both always offer the same. --json-only stops after that.
Refused: a program older than its source, a DLL that needs one a player's PC does not have, a key or a private path in any file (export_public.py's
check), a file of the game, and a recomplauncher.json its schema does not allow.

The user, 2026-12-24: "Make it friendly for a GitHub release. Require the user to supply their own copy of the Xbox 360 game".
Nearest existing: scripts/export_public.py - the source for GitHub, no programs."""
import argparse
import json
import os
import pathlib
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import zipfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "scripts"))
import export_public  # noqa: E402

PIPE, X360, REL = ROOT / "DecompPipeline", ROOT / "port/build/x360", ROOT / "scripts/release"
FF, FFSRC = ROOT / "port/build/ffmpeg", ROOT / "port/third_party/ffmpeg/ffmpeg-8.1.1.tar.xz"
MANIFEST = REL / "recomplauncher.json"
DISPLAY, NUMBER, CHECK, RESOLUTION = 3, 2, 0, 4   # launcher.h KIND_*
ADVANCED = {"even-step", "precompile-shaders", "shadow-softness", "bloom-strength", "hud-layout", "surround-mix", "haptic-events"}
SYSTEM = re.compile(r"(?i)(api-ms-win-.*|kernel32|user32|gdi32|winmm|shell32|advapi32|ole32|oleaut32|d3d11|dxgi|comctl32|bcrypt|dbghelp|ws2_32|setupapi|imm32|version|"
                    r"hid|cfgmgr32|d2d1|dwrite|dwmapi|windowscodecs|ntdll|shlwapi|crypt32|wintrust|psapi|d3d12|d3dcompiler_47|bcryptprimitives|avrt|ucrtbase|propsys|mmdevapi|winusb)\.dll")


def settings(options):
    out, by = [], {o["key"]: o for o in options}
    words = lambda o: ["off", "on"] if o["kind"] == CHECK else [w for w, _ in o["values"]]
    for o in options:
        k = o["key"]
        s = {"id": k.replace("-", "_"), "label": o["name"], "group": o["page"]}
        if o["about"]:
            s["help"] = o["about"] + "."
        if o["kind"] == DISPLAY:
            s["choices"], s["defaults"] = [{"label": "Full screen", "set": {k: "full"}}, {"label": "Window", "set": {k: "fit"}}], {k: "full"}
        elif o["kind"] == RESOLUTION:   # a display's modes are the launcher's to know; the game takes the nearest one there is
            s["label"], s["help"] = "Full screen resolution", "The game is drawn at this size."
            s["choices"] = [{"label": "Your desktop's", "set": {k: "desktop"}}] + [{"label": f"{w} x {h}", "set": {k: f"{w}x{h}"}} for w, h in
                                                                                 ((1280, 720), (1920, 1080), (2560, 1440), (3440, 1440), (3840, 2160))]
            s["defaults"], s["when"] = {k: "desktop"}, {"window": "full"}
        elif o["kind"] == NUMBER:
            s["label"] += {" nits": " (nits)", "%": " (%)"}.get(o["unit"], "")
            s["slider"] = {"key": k, "min": o["lo"], "max": o["hi"], "step": o["step"], "format": "%d"}
            s["defaults"] = {k: str(o["def"])}
        elif o["kind"] == CHECK:
            s["choices"], s["defaults"] = [{"label": "Off", "set": {k: "off"}}, {"label": "On", "set": {k: "on"}}], {k: ["off", "on"][o["def"]]}
        else:
            s["choices"], s["defaults"] = [{"label": n, "set": {k: w}} for w, n in o["values"]], {k: o["values"][o["def"]][0]}
        if o["needs"]:   # "when" can name one value only: a setting of use with several is left open
            ok = [w for i, w in enumerate(words(by[o["needs"]])) if o["needs_values"] >> i & 1]
            if len(ok) == 1:
                s["when"] = {o["needs"]: ok[0]}
        if k in ADVANCED:
            s["advanced"] = True
        out.append(s)
    return out


def settings_text(options):
    """xb_settings_text.h: every setting with its words and default, for the settings.txt that --prepare writes (xb_setup.c)"""
    rows, page, q = [], None, lambda t: json.dumps(t, ensure_ascii=True)
    assert all(ord(c) < 128 for o in options for c in o["name"] + o["about"] + o["page"]), "settings.txt is written as ASCII"
    for o in options:
        head = f"\n# ---- {o['page']} ----" if o["page"] != page else ""
        page = o["page"]
        if o["kind"] == CHECK:
            words, first = "off, on", ["off", "on"][o["def"]]
        elif o["kind"] == NUMBER:
            words, first = f"{o['lo']} to {o['hi']}{o['unit']}", str(o["def"])
        elif o["kind"] == RESOLUTION:
            words, first = "desktop, or a size like 1920x1080", "desktop"
        elif o["kind"] == DISPLAY:
            words, first = "full (full screen), fit (a window), or a window's size like 1280x720", "full"
        else:
            words, first = ", ".join(w if w == n.lower() else f"{w} ({n})" for w, n in o["values"]), o["values"][o["def"]][0]
        rows.append(f"    {{{q(o['key'])}, {q(first)}, {q(head)},\n     {q(o['name'] + (': ' + o['about'] if o['about'] else '') + '. ' + words)}}},")
    return ("/* Every setting, its words and its default, as settings.txt says them. Made by the port's scripts/build_release.py from its launcher's table: not edited\n"
            " * by hand. xb_setup.c writes the ones a player's file does not have yet. Nearest existing: port/base/settings_pages.cpp - the same settings as rows of a menu. */\n"
            "static const struct { const char *key, *value, *page, *about; } k_settings_text[] = {\n" + "\n".join(rows) + "\n};\n")


def valid(v, s, root, at="recomplauncher.json"):
    """What of JSON Schema recomplauncher.schema.json uses; the faults"""
    if "$ref" in s:
        yield from valid(v, root["definitions"][s["$ref"].rsplit("/", 1)[1]], root, at)
    kinds = {"object": dict, "array": list, "string": str, "boolean": bool, "integer": int, "number": (int, float)}
    if (t := s.get("type")) and not any(isinstance(v, kinds[x]) and not (x in ("integer", "number") and isinstance(v, bool)) for x in ([t] if isinstance(t, str) else t)):
        yield f"{at}: not {t}"
        return
    if "enum" in s and v not in s["enum"] or "const" in s and v != s["const"]:
        yield f"{at}: {v!r} is not allowed"
    if isinstance(v, str):
        if "pattern" in s and not re.search(s["pattern"], v):
            yield f"{at}: {v!r} does not match {s['pattern']}"
        if len(v) < s.get("minLength", 0):
            yield f"{at}: too short"
    if isinstance(v, list):
        if not s.get("minItems", 0) <= len(v) <= s.get("maxItems", 1 << 30):
            yield f"{at}: {len(v)} items"
        for i, x in enumerate(v):
            yield from valid(x, s.get("items", {}), root, f"{at}[{i}]")
    if isinstance(v, dict):
        yield from (f"{at}: no {k!r}" for k in s.get("required", []) if k not in v)
        for k, x in v.items():
            if "propertyNames" in s:
                yield from valid(k, s["propertyNames"], root, f"{at} name {k}")
            if k in s.get("properties", {}):
                yield from valid(x, s["properties"][k], root, f"{at}.{k}")
            elif s.get("additionalProperties") is False:
                yield f"{at}: {k!r} is not known"
            elif isinstance(s.get("additionalProperties"), dict):
                yield from valid(x, s["additionalProperties"], root, f"{at}.{k}")
    good = lambda sub: not any(True for _ in valid(v, sub, root, at))
    for sub in s.get("allOf", []):
        yield from valid(v, sub, root, at)
    if "anyOf" in s and not any(good(x) for x in s["anyOf"]):
        yield f"{at}: none of its allowed forms"
    if "not" in s and good(s["not"]):
        yield f"{at}: a form that is not allowed"
    if "if" in s and good(s["if"]):
        yield from valid(v, s.get("then", {}), root, at)


def imports(p):
    """The DLLs a program or DLL loads at its start (the PE import table)"""
    b = p.read_bytes()
    pe = struct.unpack_from("<I", b, 0x3C)[0]
    n, opt = struct.unpack_from("<H", b, pe + 6)[0], struct.unpack_from("<H", b, pe + 20)[0]
    secs = [struct.unpack_from("<IIII", b, pe + 24 + opt + 40 * i + 8) for i in range(n)]
    off = lambda rva: next(rva - va + raw for vs, va, rs, raw in secs if va <= rva < va + max(vs, rs))
    rva = struct.unpack_from("<I", b, pe + 24 + 112 + 8)[0]
    at = off(rva) if rva else None
    while at is not None and (name := struct.unpack_from("<I", b, at + 12)[0]):
        yield b[off(name):b.index(b"\0", off(name))].decode()
        at += 20


def manifest(schema):
    with tempfile.TemporaryDirectory() as d:
        subprocess.run([str(ROOT / "pmga2_Launcher.exe"), "--options", d + "/o.json"], check=True)
        options = json.loads(pathlib.Path(d, "o.json").read_text(encoding="utf-8-sig"))
    m = json.loads(MANIFEST.read_text(encoding="utf-8"))
    text, h = settings_text(options), PIPE / "targets/xbox360_ppc/port/games/pmga2/xb_settings_text.h"
    if not h.exists() or h.read_text(encoding="utf-8") != text:
        h.write_text(text, encoding="utf-8", newline="\n")
        print("xb_settings_text.h changed: build the game again")
    m["settings"] = settings(options)
    m["groups"] = [{"id": "HDR", "advanced": True}, {"id": "3D", "advanced": True}]
    text = json.dumps(m, indent=2, ensure_ascii=False)
    text = re.sub(r'\{\n\s+"label": ("[^"\n]*"),\n\s+"set": \{\n\s+("[^"\n]*": "[^"\n]*")\n\s+\}\n\s+\}', r'{ "label": \1, "set": { \2 } }', text)   # a choice a line
    text = re.sub(r'("(?:defaults|when)": )\{\n\s+("[^"\n]*": "[^"\n]*")\n\s+\}', r'\1{ \2 }', text)
    assert json.loads(text) == m
    MANIFEST.write_text(text + "\n", encoding="utf-8", newline="\n")
    print(f"recomplauncher.json: {len(m['settings'])} settings")
    if schema:
        root = json.loads(pathlib.Path(schema).read_text(encoding="utf-8"))
        if faults := list(valid(m, root, root)):
            sys.exit("recomplauncher.json does not fit its schema:\n  " + "\n  ".join(faults))
        print("  fits its schema")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--version", default="v1.0.0")
    ap.add_argument("--only", choices=("windows", "linux"))
    ap.add_argument("--json-only", action="store_true")
    ap.add_argument("--schema", help="RecompLauncher's docs/recomplauncher.schema.json, to check against")
    a = ap.parse_args()
    launcher, exe = ROOT / "pmga2_Launcher.exe", X360 / "pmga2.exe"
    if max(f.stat().st_mtime for f in (ROOT / "port/src/launcher").glob("launcher*.*")) > launcher.stat().st_mtime:
        sys.exit("pmga2_Launcher.exe is older than its source: run build_launcher.py first")
    manifest(a.schema)
    if a.json_only:
        return
    number = re.search(r'XB_ACHIEVE_VERSION "([^"]*)"', (PIPE / "targets/xbox360_ppc/port/games/pmga2/xb_game.h").read_text(encoding="utf-8"))[1]
    if a.version != "v" + number or f"pmga2_pc-{a.version}-Linux-x64.AppImage" not in MANIFEST.read_text(encoding="utf-8"):
        sys.exit(f"xb_game.h says {number} and recomplauncher.json names its AppImage: neither may differ from {a.version}")
    ks = export_public.keys()
    if not ks:
        sys.exit("no key in config.local.json to look for: the check cannot run")
    (ROOT / "dist").mkdir(exist_ok=True)
    if a.only != "linux":
        windows(a.version, launcher, exe, ks)
    if a.only != "windows":
        linux(a.version, ks)
    ffmpeg_source(a.version)
    print("keys looked for: " + ", ".join(ks))


def kit_notices():
    """The licences of what is built into the game's program"""
    kit, base = PIPE / "targets/xbox360_ppc/port", PIPE / "port/base"
    rl = base / "third_party/rl_achievements"
    return "\n\n".join(f"==== {n} ====\n\n{p.read_text(encoding='utf-8').split('*/')[0]}" for n, p in (
        ("DecompPipeline, the base this is built on", PIPE / "LICENSE"), ("Dear ImGui", base / "third_party/imgui/LICENSE.txt"),
        ("Recomp Achievements", rl / "LICENSE"), ("rcheevos, in Recomp Achievements", rl / "third_party/rcheevos/LICENSE"),
        ("cJSON, in Recomp Achievements", rl / "third_party/cjson/LICENSE"),
        ("Parts of the Xbox 360 kit", kit / "THIRD_PARTY_NOTICES.md"), ("Their notices in full", kit / "runtime/xb_xenos_colour.h")))


def faults(files, ks, programs):
    """What may not be in a release: a key, this PC's paths or names, the game's code, another setup mark in one program than in the other"""
    if missing := [str(p) for p in [*files.values(), FFSRC] if not p.is_file()]:
        sys.exit("missing: " + ", ".join(missing))
    mark = re.search(r'#define MARK "([^"]+)"', (ROOT / "port/src/launcher/launcher_game.c").read_text(encoding="utf-8"))[1].encode()
    why = [f"{n} has another setup mark than the launcher's source" for n in programs if mark not in files[n].read_bytes()]
    image, user = (ROOT / "decomp/image.bin").read_bytes(), os.environ["USERNAME"].encode()
    for n, p in files.items():
        b = p.read_bytes()
        code = n.endswith((".exe", ".dll")) or ".so" in n or n.startswith("usr/bin/")
        for form in {b, b.replace(b"\0", b"")}:   # also as two bytes a letter
            why += [f"{n}: {w}" for w in export_public.bad(form, ks, not code)]   # a library's own text can hold an address
            why += [f"{n}: {what}" for what, rx in export_public.TEXT_BAD.items() if code and what in ("a user folder", "a token") and re.search(rx, form)]
        if image[0x100000:0x100400] in b or (user in b and (code or n.endswith(".json")) and "libdxvk" not in n):
            why.append(f"{n}: the game's code, or this PC's user name")   # DXVK, as downloaded, has a graphics card of that name in it
    return why


def stop_on(why):
    if why:
        sys.exit("no release made:\n  " + "\n  ".join(sorted(set(why))))


def needed(p):
    """The libraries an ELF file loads at its start (DT_NEEDED)"""
    b = p.read_bytes()
    at, n = struct.unpack_from("<Q", b, 32)[0], struct.unpack_from("<H", b, 56)[0]
    heads = [struct.unpack_from("<IIQQQQQQ", b, at + 56 * i) for i in range(n)]
    off = lambda va: next(va - h[3] + h[2] for h in heads if h[0] == 1 and h[3] <= va < h[3] + h[5])
    d = next(h for h in heads if h[0] == 2)
    tags = [struct.unpack_from("<QQ", b, d[2] + i) for i in range(0, d[5], 16)]
    names = off(next(v for t, v in tags if t == 5))
    return [b[names + v:b.index(b"\0", names + v)].decode() for t, v in tags if t == 1]


def linux(version, ks):
    app, third, rl = ROOT / "port/build/linux/app", ROOT / "port/third_party", REL / "linux"
    ff, zig = ROOT / "port/build/ffmpeg-linux", next((ROOT / "port/third_party/zig").glob("zig-*"))
    src = [*(PIPE / "targets/xbox360_ppc/port/runtime").glob("*.*"), *(PIPE / "port/base/linux").rglob("*.*")]
    if max(f.stat().st_mtime for f in src) > (app / "usr/bin/pmga2").stat().st_mtime:
        sys.exit("the Linux program is older than its source: run build_linux.py first")
    files = {p.relative_to(app).as_posix(): p for p in sorted(app.rglob("*")) if p.is_file()}
    files |= {"AppRun": rl / "AppRun", "pmga2_pc.desktop": rl / "pmga2_pc.desktop", "pmga2_pc.png": ROOT / "icon.png", ".DirIcon": ROOT / "icon.png",
              "recomplauncher.json": MANIFEST, "licenses/README.txt": rl / "licenses.txt", "licenses/DXVK.txt": rl / "DXVK.txt",
              "licenses/SDL3.txt": third / "sdl3-linux/x/share/licenses/SDL3/LICENSE.txt", "licenses/LLVM.txt": zig / "lib/libcxx/LICENSE.TXT",
              "licenses/FFmpeg_LGPLv2.1.txt": ff / "FFmpeg_LGPLv2.1.txt", "licenses/FFmpeg_build.txt": ff / "config.txt"}
    why, have = faults(files, ks, ["usr/bin/pmga2"]), {pathlib.PurePosixPath(n).name for n in files}
    why += [f"{n} is not in the Linux build" for n in ("xma_decoder.so", "libavcodec.so.62", "libavutil.so.60", "libSDL3.so.0") if n not in have]
    for n, p in files.items():
        if p.read_bytes()[:4] == b"\x7fELF":
            why += [f"{n} needs {d}, which is not in the release" for d in needed(p) if d not in have and not re.fullmatch(r"(lib(c|m|dl|rt|pthread)|ld-linux-x86-64)\.so\.\d", d)]
    stop_on(why)
    out = ROOT / "dist" / f"pmga2_pc-{version}-Linux-x64.AppImage"
    with tempfile.TemporaryDirectory() as t:
        top = pathlib.Path(t, "a")
        for n, p in files.items():
            (top / n).parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(p, top / n)
        (top / "licenses/pmga2.txt").write_text(kit_notices(), encoding="utf-8", newline="\n")
        run = {"AppRun", "usr/bin/pmga2"}
        modes = "".join(f'"{p.relative_to(top).as_posix()}" m {755 if p.is_dir() or p.relative_to(top).as_posix() in run else 644} 0 0\n' for p in sorted(top.rglob("*")))
        pathlib.Path(t, "modes").write_text(modes, encoding="utf-8", newline="\n")
        sq = pathlib.Path(t, "a.squashfs")
        subprocess.run([str(third / "squashfs/mksquashfs.exe"), top.as_posix(), sq.as_posix(), "-comp", "zstd", "-all-root", "-root-mode", "755", "-noappend", "-no-xattrs", "-quiet",
                        "-no-progress", "-processors", "8", "-pf", pathlib.Path(t, "modes").as_posix()], check=True, creationflags=0x4000)
        out.write_bytes((third / "appimage/runtime-x86_64").read_bytes() + sq.read_bytes())
    print(f"{out.name}: {len(files) + 1} files, {out.stat().st_size / 1e6:.1f} MB")


def ffmpeg_source(version):
    name = f"pmga2_pc-{version}-ffmpeg-source"
    with zipfile.ZipFile(ROOT / "dist" / f"{name}.zip", "w", zipfile.ZIP_STORED) as z:
        for p, n in ((FFSRC, FFSRC.name), (ROOT / "port/xma_decoder/build_ffmpeg.py", "build_ffmpeg.py"), (FF / "config.txt", "config-windows.txt"),
                     (ROOT / "port/build/ffmpeg-linux/config.txt", "config-linux.txt"), (FF / "FFmpeg_LGPLv2.1.txt", "FFmpeg_LGPLv2.1.txt")):
            z.write(p, f"{name}/{n}")
    print(f"{name}.zip")


def windows(version, launcher, exe, ks):
    cfg = json.loads((PIPE / "config.local.json").read_text(encoding="utf-8"))
    dlss, rh = pathlib.Path(cfg["dlss_sdk"]), pathlib.Path(cfg["renhdrum_dll"]).parents[2]
    os.environ.setdefault("DECOMP_PROJECT", str(ROOT / "decomp"))
    sys.path.insert(0, str(PIPE))
    from core import check as core_check, paths  # noqa: E402
    redist = next((v for k, v in core_check.msvc_env(paths.config()).items() if k.upper() == "VCTOOLSREDISTDIR"), "")
    texts = {"README.txt": (REL / "README.txt").read_text(encoding="utf-8").replace("@VERSION@", version),
             "licenses/README.txt": (REL / "licenses.txt").read_text(encoding="utf-8"), "licenses/pmga2_exe.txt": kit_notices()}
    files = {"pmga2.exe": exe, "pmga2_Launcher.exe": launcher, "recomplauncher.json": MANIFEST,
             **{n: X360 / n for n in ("SDL3.dll", "xma_decoder.dll", "renhdrum.dll")},
             "avcodec-62.dll": FF / "avcodec-62.dll", "avutil-60.dll": FF / "avutil-60.dll",
             "vcruntime140.dll": next(iter(sorted(pathlib.Path(redist).glob("x64/Microsoft.VC*.CRT/vcruntime140.dll"))), pathlib.Path("vcruntime140.dll")),
             "licenses/SDL3.txt": X360 / "vcpkg_installed/x64-windows/share/sdl3/copyright", "licenses/NVIDIA_DLSS.txt": dlss / "LICENSE.txt",
             "licenses/FFmpeg_LGPLv2.1.txt": FF / "FFmpeg_LGPLv2.1.txt", "licenses/FFmpeg_build.txt": FF / "config.txt",
             "licenses/RenHDrum_MIT.txt": rh / "LICENSE-MIT", "licenses/RenHDrum_NOTICE.txt": rh / "NOTICE", "licenses/Opus.txt": rh / "vendor/opus/COPYING"}
    why = faults(files, ks, ["pmga2.exe", "pmga2_Launcher.exe"])
    for n, p in files.items():
        if n.endswith((".exe", ".dll")):
            why += [f"{n} needs {d}, which is not in the release" for d in imports(p) if not SYSTEM.fullmatch(d) and d.lower() not in {x.lower() for x in files}]
    stop_on(why)
    dist = ROOT / "dist"
    out = dist / f"pmga2_pc-{version}-Windows-x64.zip"
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for n, p in files.items():
            z.write(p, f"pmga2_pc/{n}")
        for n, t in texts.items():
            z.writestr(f"pmga2_pc/{n}", t.replace("\r\n", "\n").replace("\n", "\r\n"))
    with zipfile.ZipFile(out) as z:   # over the last one: a data folder made while trying it stays
        z.extractall(dist)
        print(f"{out.name}: {len(z.namelist())} files, {out.stat().st_size / 1e6:.1f} MB; also unpacked in dist/pmga2_pc")


if __name__ == "__main__":
    main()
