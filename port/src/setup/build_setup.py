"""Builds the setup program (setup.c and its parts beside this file) into dist/pmga2_setup_v1.0-windows-x86_64.exe at the project's top.

The user, 2026-12-11: "Create a setup file named: pmga2_setup_v1.0-windows-x86_64.exe ... Use the user's provided game files only to make
the install." The setup carries only the port's own files; the game's files and its code image come from the user's copy at install time.
Steps: compile the bare program (MSVC, as build_launcher.py does), then run it with --pack to write the output: the bare program with these
packed after it (setup_pack.c):
    pmgaLauncher.exe                         the project's top (build it first: build_launcher.py)
    bin/pmga2.exe, SDL3.dll, xma_decoder.dll, nvngx_dlss.dll   port/build/x360 (DecompPipeline's gen_xbox.py build --game pmga2)
    bin/vcruntime140.dll                     Visual Studio's redistributable folder (SDL3.dll needs it; Microsoft allows it beside an app)
    licenses/                                SDL3's (vcpkg), NVIDIA's DLSS licence (the SDK folder in config.local.json "dlss_sdk"), a list
and the SHA-1 of decomp/image.bin, the image pmga2.exe was translated from: the setup refuses a copy whose default.xex gives another.
The disc's default.xex is encrypted: the setup gets this game's own key (the XEX's file key decrypted with the console key, xex.py
session_key), worked out here from game-data/default.xex and config.local.json's "xex_retail_key". Only that title key goes into the setup,
through an environment variable, never a command line, a log or a printout; the console key itself is not in the setup.
No FFmpeg is packed: the only FFmpeg here is a GPL build (port/xma_decoder/README.md, Licence); the setup asks for the user's own.

    py -3.12 port/src/setup/build_setup.py [--pipeline DecompPipeline] [--no-key] [--check OUTDIR]

--no-key is the public build (dist/public/): no title key in it, so it takes only a copy whose default.xex is already decrypted.

--check draws the window into OUTDIR/setup.bmp without showing it. An install test is setup.exe --install GAME DIR --log OUT.txt.
Nearest existing: port/src/launcher/build_launcher.py - the same compile; it has nothing to pack.
"""
import argparse
import hashlib
import json
import os
import pathlib
import shutil
import subprocess
import sys

HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parents[2]
NAME = "pmga2_setup_v1.0-windows-x86_64.exe"
SRCS = ["setup.c", "setup_disc.c", "setup_install.c", "setup_pack.c"]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--pipeline", default=str(ROOT / "DecompPipeline"))
    ap.add_argument("--no-key", action="store_true", help="no title key in the setup (the public release), into dist/public")
    ap.add_argument("--check", help="a folder for the window's picture")
    a = ap.parse_args()
    os.environ.setdefault("DECOMP_PROJECT", str(ROOT / "decomp"))   # core.paths wants a workspace
    sys.path.insert(0, a.pipeline)
    from core import check as core_check, paths  # noqa: E402
    cfg = paths.config()
    env = core_check.msvc_env(cfg)
    path = next((v for k, v in env.items() if k.upper() == "PATH"), "")
    cl, rc = shutil.which("cl.exe", path=path), shutil.which("rc.exe", path=path)
    if not cl or not rc:
        sys.exit("cl.exe or rc.exe not found in the Visual Studio environment")
    obj = ROOT / "port" / "build" / "setup"
    obj.mkdir(parents=True, exist_ok=True)
    stub = obj / "setup_stub.exe"
    r = subprocess.run([rc, "/nologo", f"/fo{obj / 'setup.res'}", str(HERE / "setup.rc")], env=env, cwd=HERE, capture_output=True, text=True)
    if r.returncode:
        sys.exit(f"rc failed: {(r.stdout + r.stderr).strip()}")
    r = subprocess.run([cl, "/nologo", "/O1", "/W4", "/MT", "/DUNICODE", "/D_UNICODE", f"/Fo{obj}\\", *[str(HERE / s) for s in SRCS], str(obj / "setup.res"),
                        "/link", "/SUBSYSTEM:WINDOWS", "/MANIFEST:NO", f"/OUT:{stub}"], env=env, capture_output=True, text=True)
    out = (r.stdout + r.stderr).strip()
    if out:
        print(out)
    if r.returncode:
        sys.exit(f"cl failed ({r.returncode})")

    x360 = ROOT / "port" / "build" / "x360"
    dlss = pathlib.Path(cfg.get("dlss_sdk") or "")
    redist = next((v for k, v in env.items() if k.upper() == "VCTOOLSREDISTDIR"), "")
    vcrt = next(iter(sorted(pathlib.Path(redist).glob("x64/Microsoft.VC*.CRT/vcruntime140.dll"))), None) if redist else None
    sdl_lic = x360 / "vcpkg_installed" / "x64-windows" / "share" / "sdl3" / "copyright"
    files = {
        "pmgaLauncher.exe": ROOT / "pmgaLauncher.exe",
        "bin\\pmga2.exe": x360 / "pmga2.exe",
        "bin\\SDL3.dll": x360 / "SDL3.dll",
        "bin\\xma_decoder.dll": x360 / "xma_decoder.dll",
        "bin\\nvngx_dlss.dll": x360 / "nvngx_dlss.dll",
        "bin\\vcruntime140.dll": vcrt,
        "licenses\\SDL3.txt": sdl_lic,
        "licenses\\NVIDIA_DLSS.txt": dlss / "LICENSE.txt",
    }
    missing = [k for k, v in files.items() if not v or not pathlib.Path(v).is_file()]
    if missing:
        sys.exit("missing: " + ", ".join(missing))
    if (HERE.parent / "launcher" / "launcher.c").stat().st_mtime > files["pmgaLauncher.exe"].stat().st_mtime:
        sys.exit("pmgaLauncher.exe is older than launcher.c: run build_launcher.py first")
    lst = obj / "licenses_README.txt"
    lst.write_text("Libraries included with the PC version and their licences:\r\n\r\n"
                   "SDL3.dll - Simple DirectMedia Layer 3 (zlib licence): SDL3.txt\r\n"
                   "nvngx_dlss.dll - NVIDIA DLSS, distributed under the NVIDIA DLSS SDK licence: NVIDIA_DLSS.txt\r\n"
                   "vcruntime140.dll - the Microsoft Visual C++ runtime, redistributed under Visual Studio's licence terms\r\n"
                   "xma_decoder.dll - the XMA sound decoder of this project. It uses FFmpeg's DLLs when you give the setup your own\r\n"
                   "  FFmpeg folder; those are copied from your folder and carry FFmpeg's own licence.\r\n", encoding="utf-8", newline="")
    files["licenses\\README.txt"] = lst
    img = ROOT / "decomp" / "image.bin"
    sha1 = hashlib.sha1(img.read_bytes()).hexdigest()
    want = json.loads((ROOT / "decomp" / "image.json").read_text()).get("loaded_sha1")
    if want and want != sha1:
        sys.exit(f"decomp/image.bin's SHA-1 {sha1} is not image.json's loaded_sha1 {want}")
    sys.path.insert(0, str(pathlib.Path(a.pipeline) / "targets" / "xbox360_ppc" / "tools"))
    import xex  # noqa: E402  (DecompPipeline's XEX reader)
    master = None if a.no_key else xex.retail_key(pathlib.Path(a.pipeline))
    x = xex.Xex((ROOT / "game-data" / "default.xex").read_bytes())
    penv = {k: v for k, v in os.environ.items() if k.upper() != "PMGA2_TITLE_KEY"}
    if x.encryption == xex.ENC_NORMAL:
        if not master and not a.no_key:   # still built: that setup takes only an unencrypted default.xex (an extracted copy, decrypted)
            print("warning: no xex_retail_key in config.local.json, so no title key: the setup will refuse an encrypted (retail disc) default.xex")
    if x.encryption == xex.ENC_NORMAL and master:
        tk = x.session_key(master)
        if x._expand(x.payload(master))[:2] != b"MZ":
            sys.exit("the title key does not decrypt game-data/default.xex")
        penv["PMGA2_TITLE_KEY"] = tk.hex()
    dist = ROOT / "dist" / "public" if a.no_key else ROOT / "dist"
    dist.mkdir(parents=True, exist_ok=True)
    exe = dist / NAME
    r = subprocess.run([str(stub), "--pack", str(exe), sha1, *[f"{k}={v}" for k, v in files.items()]], env=penv)
    rep = pathlib.Path(str(exe) + ".txt")
    if rep.exists():
        print(rep.read_text(encoding="utf-8", errors="replace"))
        rep.unlink()
    if r.returncode:
        sys.exit(f"packing failed ({r.returncode})")
    print(f"built {exe} ({exe.stat().st_size / 1e6:.1f} MB), image SHA-1 {sha1}")
    if a.check:
        d = pathlib.Path(a.check)
        d.mkdir(parents=True, exist_ok=True)
        sn = subprocess.run([str(exe), "--snapshot", str(d / "setup.bmp")])
        print(f"snapshot exit {sn.returncode}")
        sys.exit(sn.returncode)


if __name__ == "__main__":
    main()
