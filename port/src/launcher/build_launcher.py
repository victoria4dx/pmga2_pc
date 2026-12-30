"""Builds the launcher (the sources beside this file, listed in launcher.h, with launcher.rc's icon) into pmga2_Launcher.exe at the project's top,
beside Start Game.bat, with the Visual Studio compiler DecompPipeline's builds use (core.check.msvc_env). Then, with --check, tests it without a
window: --selftest (the settings file, every row with a controller's few actions, virtual controllers), --window-check (the window made, never shown) and pictures of each page, light and dark.

    py -3.12 port/src/launcher/build_launcher.py [--pipeline DecompPipeline] [--check OUTDIR] [--out EXE]

Nearest existing: DecompPipeline's targets/xbox360_ppc/port/tools/gen_xbox.py build (the port's own build; it builds the game, not a
separate program beside it).
"""
import argparse
import os
import pathlib
import shutil
import subprocess
import sys

HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parents[2]
SOURCES = ["launcher.cpp", "launcher_ui.cpp", "launcher_setup.cpp", "launcher_browse.cpp", "launcher_draw.cpp", "launcher_settings.c", "launcher_game.c", "launcher_pad.c"]
PAGES = ["display", "graphics", "hdr", "3d", "sound", "controller"]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--pipeline", default=str(ROOT / "DecompPipeline"))
    ap.add_argument("--check", help="a folder for the self-test's report and the pictures")
    ap.add_argument("--out", default=str(ROOT / "pmga2_Launcher.exe"), help="the program to write")   # the user, 2026-12-24: "Rename the launcher to pmga2_Launcher.exe"
    a = ap.parse_args()
    os.environ.setdefault("DECOMP_PROJECT", str(ROOT / "decomp"))   # core.paths wants a workspace
    sys.path.insert(0, a.pipeline)
    from core import check as core_check, paths  # noqa: E402
    env = core_check.msvc_env(paths.config())
    path = next((v for k, v in env.items() if k.upper() == "PATH"), "")
    cl, rc = shutil.which("cl.exe", path=path), shutil.which("rc.exe", path=path)
    if not cl or not rc:
        sys.exit("cl.exe or rc.exe not found in the Visual Studio environment")
    obj = ROOT / "port" / "build" / "launcher"
    base = pathlib.Path(a.pipeline).resolve() / "port" / "base"   # hid_silent.c: the game's own check for a USB device that does not answer
    obj.mkdir(parents=True, exist_ok=True)
    exe = pathlib.Path(a.out).resolve()
    res = obj / "launcher.res"   # launcher.rc: the Pac-Man icon (resource 1)
    r = subprocess.run([rc, "/nologo", f"/fo{res}", str(HERE / "launcher.rc")], env=env, cwd=HERE, capture_output=True, text=True)
    if r.returncode:
        sys.exit(f"rc failed ({r.returncode}): {(r.stdout + r.stderr).strip()}")
    cmd = [cl, "/nologo", "/O1", "/W4", "/MP", "/MT", "/utf-8", "/std:c++17", "/DUNICODE", "/D_UNICODE", f"/Fo{obj}\\", f"/I{base}", *(str(HERE / s) for s in SOURCES), str(base / "hid_silent.c"), str(res),
           "/link", "/SUBSYSTEM:WINDOWS", "/MANIFEST:EMBED", f"/OUT:{exe}"]   # the manifest inside the exe: no .manifest file beside it
    r = subprocess.run(cmd, env=env, capture_output=True, text=True)
    out = "\n".join(x for x in (r.stdout + r.stderr).splitlines() if x.strip() not in [*SOURCES, "hid_silent.c"] and x.strip() != "Generating Code...")
    if out:
        print(out)
    if r.returncode:
        sys.exit(f"cl failed ({r.returncode})")
    print(f"built {exe}")
    if a.check:
        d = pathlib.Path(a.check).resolve()
        d.mkdir(parents=True, exist_ok=True)
        code = subprocess.run([str(exe), "--selftest", str(d / "selftest.txt")]).returncode
        code |= subprocess.run([str(exe), "--window-check", str(d / "window.txt")]).returncode
        print((d / "selftest.txt").read_text() + (d / "window.txt").read_text())
        for theme in ("light", "dark"):
            for i, page in enumerate(PAGES):
                keys = " ".join(["LEFT"] * 3 + ["DOWN"] * i + ["OK"])   # from Play to the side bar, down to the page and into it
                code |= subprocess.run([str(exe), "--snapshot", str(d / f"{theme}_{page}.png"), "--theme", theme, "--do", keys, "--input", "pad" if i % 2 else "keys"]).returncode
            for page in ("ask", "key", "bad", "running"):
                code |= subprocess.run([str(exe), "--snapshot", str(d / f"{theme}_setup_{page}.png"), "--theme", theme, "--setup", page, *(["--size", "860x560"] if page == "bad" else [])]).returncode
            code |= subprocess.run([str(exe), "--snapshot", str(d / f"{theme}_setup_files.png"), "--theme", theme, "--setup", "ask", "--input", "pad", "--browse", str(ROOT / "README.md")]).returncode
            code |= subprocess.run([str(exe), "--snapshot", str(d / f"{theme}_setup_digits.png"), "--theme", theme, "--setup", "again", "--input", "pad", "--size", "860x560", "--do", "OK OK RIGHT OK DOWN"]).returncode
        print(f"exit {code}")
        sys.exit(code)


if __name__ == "__main__":
    main()
