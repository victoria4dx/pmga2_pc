"""build_linux.py [--only NAME...] [--jobs N]: the game for Linux, from the Windows build's own files, made on Windows with Zig's C compiler.

It needs a finished Windows build (gen_xbox.py): that one's link list says which generated functions, kit files and shaders the game is made of. The kit's
files are copied to OUT/src with `long` written as `int`: on Windows a long is 32 bits and the kit relies on it (structures, interlocked words, formats),
on Linux it is 64. The Windows calls are port/base/linux (include/windows.h and winlx_*.c), Direct3D is DXVK native, the window is SDL's own. The files
that are Windows' menus, dialogs and tools are left out; port/base/linux/host_linux.cpp stands in for what the rest of the kit asks of them.
The kit's own HLSL, compiled when the game runs, has no compiler on Linux: d3dcompile_table.py makes its bytecode here instead.

Folders (under --root, the project's folder): port/build/x360 (the Windows build), port/build/linux (OUT), port/third_party/{zig,dxvk-native,sdl3-linux}.
Nearest existing: gen_xbox.py build() - Visual Studio's compiler, its object files and its linker throughout.
"""
import argparse
import json
import os
import pathlib
import re
import shutil
import struct
import subprocess
import sys
import time

import d3dcompile_table

HERE = pathlib.Path(__file__).resolve().parent
KIT = HERE.parent
X360 = KIT.parent
REPO = X360.parent.parent
TARGET = "x86_64-linux-gnu.2.35"
# Windows' own menus, dialogs, title bar and text drawing (host_*), the level editor (no provider on this console), online play, NVIDIA's libraries
LEFT_OUT = {"host_app_name", "host_bar", "host_bar_draw", "host_bar_menu", "host_bar_open", "host_bar_shot", "host_copy_button", "host_counter", "host_crash",
            "host_menu", "host_menu_kbm", "host_menu_tagged", "host_modal", "host_notice", "host_online", "host_phangrade", "host_resume", "host_text",
            "level_edit", "level_edit_bars", "level_edit_gizmo", "level_edit_gpu", "level_edit_move", "level_edit_overlay", "level_edit_panels", "level_edit_view",
            "imgui_build", "work_count", "np_udp", "present_sr", "present_sr_find", "pad_virtual", "haptics_renhdrum", "shader_dxbc", "game_icon"}
COMMON = ["-fdeclspec", "-fms-extensions", "-fms-volatile", "-fno-strict-aliasing", "-fwrapv", "-fno-delete-null-pointer-checks", "-ffp-model=strict", "-ffp-contract=off",
          "-DTC_PORT", "-DTC_FMA_FUSED=1", "-DNOMINMAX", "-DWIN32_LEAN_AND_MEAN", "-g0", "-fvisibility=hidden", "-Wno-everything", "-Werror=implicit-function-declaration"]
LOOSE = ["-Wno-incompatible-pointer-types", "-Wno-int-conversion"]

_STR = re.compile(r'"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\'|/\*.*?\*/|//[^\n]*', re.S)


def words(t):
    t = re.sub(r"\blong\s+long\b", "\1", t)
    t = re.sub(r"\blong\s+int\b", "int", t)
    t = re.sub(r"\blong\b(?!\s+double)", "int", t)
    t = re.sub(r"\b((?:0[xX][0-9a-fA-F]+|\d+)[uU]?)[lL]\b", r"\1", t)
    return t.replace("\1", "long long")


def narrow_long(t):
    """C text with every long of Windows' 32 bits as an int, in the code and in the formats"""
    out, at = [], 0
    for m in _STR.finditer(t):
        out.append(words(t[at:m.start()]))
        s = m.group(0)
        out.append(re.sub(r"(%[-+ #0-9.*]*)l([udxXi])", r"\1\2", s) if s[0] == '"' else s)
        at = m.end()
    out.append(words(t[at:]))
    return "".join(out)


class Build:
    def __init__(self, root):
        self.root, self.win, self.out = root, root / "port/build/x360", root / "port/build/linux"
        self.third = root / "port/third_party"
        self.zig = next((self.third / "zig").glob("*/zig.exe"))
        self.dxvk = self.third / "dxvk-native/usr"
        self.sdl = self.third / "sdl3-linux/x"
        self.src = self.out / "src"
        self.game = json.loads((self.win / "gen_xbox_game.json").read_text())["game"] if (self.win / "gen_xbox_game.json").exists() else "pmga2"

    def copy(self, p):
        """the copy of one kit file, made again when it changed; the vendored libraries know both kinds of long"""
        p = pathlib.Path(p).resolve()
        to = self.src / p.relative_to(REPO)
        t = p.read_bytes()
        if "third_party" not in p.parts and p.suffix in (".c", ".h", ".cpp", ".hpp"):
            t = re.sub(r"(?m)^\s*#\s*pragma\s+comment\(lib.*$", "", narrow_long(t.decode("utf-8").replace("\r\n", "\n"))).encode("utf-8")
        if not to.exists() or to.read_bytes() != t:
            to.parent.mkdir(parents=True, exist_ok=True)
            to.write_bytes(t)
        return to

    def sources(self):
        base, rt, run, game = REPO / "port/base", X360 / "runtime", KIT / "runtime", KIT / "games" / self.game
        for d in (base, rt, run, game):
            for p in d.glob("*.h*"):
                self.copy(p)
        for p in [q for q in (base / "third_party").rglob("*") if q.is_file()] + list((base / "linux").rglob("*.h")):
            self.copy(p)
        for p in (self.win / "edits").glob("*.h"):
            to = self.src / "edits" / p.name
            to.parent.mkdir(parents=True, exist_ok=True)
            to.write_bytes(p.read_bytes())
        native = json.loads((game / "native.json").read_text(encoding="utf-8"))
        gen, kit, special = [], [], []
        for ln in (self.win / "link.rsp").read_text(encoding="utf-8").splitlines():
            if not ln.lower().endswith(".obj") or ln.startswith("/"):
                continue
            stem = pathlib.PureWindowsPath(ln).stem
            if stem in LEFT_OUT:
                continue
            if stem.startswith("fn_") and stem[3:] in native:
                v = native[stem[3:]]
                table = isinstance(v, dict) and v.get("table")
                special.append((self.win / "gen" / f"{stem}.c", [f"-D{stem}={stem}_tx"] + ([f"-Dxg_{stem[3:]}=xg_{stem[3:]}_tx"] if table else [])))
            elif stem.startswith(("nfn_", "xg_")) or (self.win / "gen" / f"{stem}.c").exists():
                gen.append(next(p for p in (self.win / "native" / f"{stem}.c", self.win / "gen" / f"{stem}.c") if p.exists()))
            else:
                p = next((d / (stem + e) for d in (run, rt, game, base, base / "third_party") for e in (".c", ".cpp") if (d / (stem + e)).exists()), None)
                if not p:
                    raise SystemExit(f"build_linux: no source for {stem}")
                kit.append(self.copy(p))
        kit += [self.copy(p) for p in [run / "xb_setup_screen.cpp", *sorted((base / "linux").glob("*.c*"))]]
        return gen, special, kit

    def shaders(self):
        """the converted shaders' bytecode, out of the Windows build's object file, as an assembler file"""
        b = (self.win / "obj/shader_dxbc.obj").read_bytes()
        size, at = struct.unpack_from("<II", b, 20 + 16)
        (self.out / "shader_dxbc.bin").write_bytes(b[at:at + size])
        s = self.out / "shader_dxbc.S"
        s.write_text(f'.section .rodata\n.globl xb_shader_dxbc\n.balign 16\nxb_shader_dxbc:\n.incbin "{(self.out / "shader_dxbc.bin").as_posix()}"\n.section .note.GNU-stack,"",@progbits\n')
        return s

    def hlsl(self):
        """the bytecode d3dcompile_table.py recorded, as an assembler file: count, then {key, offset, length} by key, then the bytes"""
        rows = sorted((int(p.stem, 16), p.read_bytes()) for p in (self.out / "hlsl").glob("*.bin"))
        at, head, body = 16 + 16 * len(rows), struct.pack("<QQ", len(rows), 0), b""
        for key, code in rows:
            head += struct.pack("<QII", key, at + len(body), len(code))
            body += code + bytes(-len(code) % 16)
        (self.out / "hlsl_table.bin").write_bytes(head + body)
        s = self.out / "hlsl_table.S"
        s.write_text(f'.section .rodata\n.globl wl_hlsl_table\n.balign 16\nwl_hlsl_table:\n.incbin "{(self.out / "hlsl_table.bin").as_posix()}"\n.section .note.GNU-stack,"",@progbits\n')
        return s

    def flags(self):
        s = self.src
        inc = [s / "port/base/linux/include", s / "targets/xbox360_ppc/runtime", s / "targets/xbox360_ppc/port/runtime", s / "targets/xbox360_ppc/port/games" / self.game, s / "port/base", s / "edits"]
        return [*COMMON, *(f"-I{i.as_posix()}" for i in inc), f"-isystem{(self.dxvk / 'include/dxvk').as_posix()}", f"-isystem{(self.sdl / 'include').as_posix()}"]

    def kit_flags(self, p):
        ach = [f"-I{(p.parent / 'rl_achievements' / d).as_posix()}" for d in ("include", "third_party/cjson", "third_party/rcheevos/include", "third_party/rcheevos/src")]
        f = ["-O2", *self.flags()]
        if p.name == "rl_achievements_build.c":
            return f + ach
        return f + (["-std=c++20", "-fexceptions"] if p.suffix == ".cpp" else [*LOOSE, "-std=gnu17"]) + ["-include", (self.src / "port/base/linux/include/windows.h").as_posix()] * (p.parent.name != "linux")

    def app(self):
        """OUT/app: the program and its libraries as the AppImage holds them (scripts/build_release.py packs it)"""
        app = self.out / "app"
        shutil.rmtree(app, ignore_errors=True)
        (app / "usr/bin").mkdir(parents=True), (app / "usr/lib").mkdir()
        lib = app / "usr/lib"
        for src, to in ((self.out / "pmga2", app / "usr/bin/pmga2"), (next((self.sdl / "lib").glob("libSDL3.so.0.*")), lib / "libSDL3.so.0"),
                        (next((self.dxvk / "lib").glob("libdxvk_d3d11.so.0.*")), lib / "libdxvk_d3d11.so.0"), (next((self.dxvk / "lib").glob("libdxvk_dxgi.so.0.*")), lib / "libdxvk_dxgi.so.0")):
            shutil.copy2(src, to)
        self.zig_run(["cc", "-target", TARGET, "-O2", "-shared", "-fPIC", "-s", "-Wl,-soname,libiconv.so.2", REPO / "port/base/linux/lib/iconv_glibc.c", "-o", lib / "libiconv.so.2"], check=True)
        xma = self.root / "port/xma_decoder/build/linux"   # a separate work: port/xma_decoder/build.py --linux, FFmpeg's two libraries beside it
        for p in xma.glob("*.so*"):
            shutil.copy2(p, app / "usr/bin" / p.name)
        return 0

    def zig_rsp(self, args, name):
        """zig with its arguments from a file (too many for a command line); its words in OUT/name.log, the errors printed"""
        rsp = self.out / f"{name}.rsp"
        rsp.write_text("\n".join('"' + str(x).replace("\\", "/").replace('"', '\\"') + '"' for x in args[1:]), encoding="utf-8")
        r = self.zig_run([args[0], f"@{rsp}"], capture_output=True, text=True)
        (self.out / f"{name}.log").write_text(r.stderr, encoding="utf-8")
        print("\n".join([ln[:250] for ln in r.stderr.splitlines() if "error" in ln][:60]))
        return r.returncode

    def zig_run(self, args, **kw):
        env = dict(os.environ, ZIG_GLOBAL_CACHE_DIR=str(self.out / "zig-cache"), ZIG_LOCAL_CACHE_DIR=str(self.out / "zig-cache"))
        return subprocess.run([str(self.zig), *map(str, args)], env=env, creationflags=0x4000, **kw)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--root", type=pathlib.Path, default=REPO.parent)
    ap.add_argument("--check", action="store_true", help="compile the kit's files only, one by one, and print each one's errors")
    ap.add_argument("--only", nargs="*", default=[])
    ap.add_argument("--jobs", type=int, default=24)
    a = ap.parse_args()
    b = Build(a.root.resolve())
    b.out.mkdir(parents=True, exist_ok=True)
    t0 = time.time()
    gen, special, kit = b.sources()
    if a.check:
        from concurrent.futures import ThreadPoolExecutor
        (b.out / "chk").mkdir(exist_ok=True)

        def one(p):
            o = b.out / "chk" / (p.stem + ".o")
            r = b.zig_run(["c++" if p.suffix == ".cpp" else "cc", "-target", TARGET, "-mcpu=x86_64_v3", "-c", p, "-o", o, *b.kit_flags(p), "-ferror-limit=40"], capture_output=True, text=True)
            return p, r.returncode, r.stderr
        bad = 0
        with ThreadPoolExecutor(a.jobs) as ex:
            for p, rc, err in ex.map(one, [p for p in kit if not a.only or p.stem in a.only]):
                if rc:
                    bad += 1
                    print(f"== {p.name}: {len(re.findall(r'error:', err))} errors")
                    print("\n".join(ln[:230] for ln in err.splitlines() if "error:" in ln)[:3000])
        print(f"{len(kit)} kit files, {bad} with errors, {time.time() - t0:.0f} s")
        return bad != 0
    d3dcompile_table.make(b, REPO, KIT)
    g = ["-O2", *b.flags(), *LOOSE, "-std=gnu17", "-include", (b.src / "port/base/linux/include/intrin.h").as_posix()]
    args = ["build-exe", "-target", TARGET, "-mcpu=x86_64_v3", "-OReleaseFast", "-fstrip", "-fno-sanitize-c", "--name", "pmga2", f"-femit-bin={(b.out / 'pmga2').as_posix()}", "--stack", "67108864"]
    game = ["-cflags", *g, "--", *gen]   # the game's own 16,000 files: a library of their own, made again only when one of them or a header changed
    for p, d in special:
        game += ["-cflags", *g, *d, "--", p]
    lib, stamp = b.out / "libgame.a", b.out / "libgame.stamp"
    headers = [p for d in ("targets", "edits", "port/base/linux/include") for p in (b.src / d).rglob("*.h")]
    now = d3dcompile_table.hash_of("\n".join(map(str, game)) + "".join(f"{p.stat().st_mtime_ns}" for p in [*gen, *(p for p, _ in special)]) + "".join(p.read_text(encoding="utf-8", errors="replace") for p in sorted(headers)))
    if not lib.exists() or not stamp.exists() or stamp.read_text() != now:
        if b.zig_rsp(["build-lib", "-target", TARGET, "-mcpu=x86_64_v3", "-OReleaseFast", "-fstrip", "-fno-sanitize-c", "-static", "--name", "game", f"-femit-bin={lib.as_posix()}", *game, "-lc"], "game"):
            print("failed: the game's own code")
            return 1
        stamp.write_text(now)
    args += [lib]
    for p in kit:
        args += ["-cflags", *b.kit_flags(p), "--", p]
    args += [b.shaders(), b.hlsl(), "-lc", "-lc++", b.sdl / "lib/libSDL3.so.0.4.22", b.dxvk / "lib/libdxvk_d3d11.so.0.30101", b.dxvk / "lib/libdxvk_dxgi.so.0.30101", "-rpath", "$ORIGIN/../lib", "-rpath", "$ORIGIN"]
    code = b.zig_rsp(args, "build")
    print("built" if not code else "failed", f"{time.time() - t0:.0f} s")
    return code or b.app()


if __name__ == "__main__":
    sys.exit(main())
