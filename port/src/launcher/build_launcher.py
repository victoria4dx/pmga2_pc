"""Builds the launcher (launcher.c beside this file, with launcher.rc's icon) into pmgaLauncher.exe at the project's top, beside Start Game.bat, with the Visual Studio
compiler DecompPipeline's builds use (core.check.msvc_env). Then checks it without a window: --selftest (the settings file read, changed and
written back) and --snapshot (the window drawn into a picture, never shown).

    py -3.12 port/src/launcher/build_launcher.py [--pipeline DecompPipeline] [--check OUTDIR]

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


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--pipeline", default=str(ROOT / "DecompPipeline"))
    ap.add_argument("--check", help="a folder for the self-test's report and the window's picture")
    a = ap.parse_args()
    os.environ.setdefault("DECOMP_PROJECT", str(ROOT / "decomp"))   # core.paths wants a workspace
    sys.path.insert(0, a.pipeline)
    from core import check as core_check, paths  # noqa: E402
    env = core_check.msvc_env(paths.config())
    cl = shutil.which("cl.exe", path=next((v for k, v in env.items() if k.upper() == "PATH"), ""))
    if not cl:
        sys.exit("cl.exe not found in the Visual Studio environment")
    obj = ROOT / "port" / "build" / "launcher"
    obj.mkdir(parents=True, exist_ok=True)
    exe = ROOT / "pmgaLauncher.exe"   # the user, 2026-12-11: "Rename the launcher to pmgaLauncher.exe" (was Launcher.exe)
    rc = shutil.which("rc.exe", path=next((v for k, v in env.items() if k.upper() == "PATH"), ""))
    if not rc:
        sys.exit("rc.exe not found in the Visual Studio environment")
    res = obj / "launcher.res"   # launcher.rc: the Pac-Man icon (resource 1)
    r = subprocess.run([rc, "/nologo", f"/fo{res}", str(HERE / "launcher.rc")], env=env, cwd=HERE, capture_output=True, text=True)
    if r.returncode:
        sys.exit(f"rc failed ({r.returncode}): {(r.stdout + r.stderr).strip()}")
    cmd = [cl, "/nologo", "/O1", "/W4", "/MT", "/DUNICODE", "/D_UNICODE", f"/Fo{obj}\\", str(HERE / "launcher.c"), str(res),
           "/link", "/SUBSYSTEM:WINDOWS", "/MANIFEST:EMBED", f"/OUT:{exe}"]   # the manifest inside the exe: no .manifest file beside it
    r = subprocess.run(cmd, env=env, capture_output=True, text=True)
    out = (r.stdout + r.stderr).strip()
    if out:
        print(out)
    if r.returncode:
        sys.exit(f"cl failed ({r.returncode})")
    print(f"built {exe}")
    if a.check:
        d = pathlib.Path(a.check)
        d.mkdir(parents=True, exist_ok=True)
        st = subprocess.run([str(exe), "--selftest", str(d / "selftest.txt")])
        print((d / "selftest.txt").read_text())
        sn = subprocess.run([str(exe), "--snapshot", str(d / "launcher.bmp")])
        print(f"selftest exit {st.returncode}, snapshot exit {sn.returncode}")
        sys.exit(st.returncode or sn.returncode)


if __name__ == "__main__":
    main()
