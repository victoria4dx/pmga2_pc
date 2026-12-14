"""build.py [--ffmpeg DIR]: builds xma_decoder.dll and xma_test.exe into build/ with Visual Studio's x64 compiler (found by vswhere), at Idle priority.

DIR is the folder of FFmpeg 8's avcodec-62.dll, avutil-60.dll and swresample-6.dll (default C:\\tools). It is compiled in as the last place the DLL
looks for them (after its own folder and XMA_DECODER_FFMPEG); nothing of FFmpeg is copied or linked at build time.

Nearest existing: DecompPipeline's core.check.msvc_env, which needs a pipeline project; this folder is a separate work outside that repository.
"""
import argparse
import os
import pathlib
import shutil
import subprocess
import sys

HERE = pathlib.Path(__file__).resolve().parent
IDLE = 0x40


def vs_env():
    vswhere = pathlib.Path(os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)")) / "Microsoft Visual Studio" / "Installer" / "vswhere.exe"
    root = subprocess.run([str(vswhere), "-latest", "-products", "*", "-property", "installationPath"], capture_output=True, text=True, check=True).stdout.strip()
    vcvars = pathlib.Path(root) / "VC" / "Auxiliary" / "Build" / "vcvars64.bat"
    out = subprocess.run(f'"{vcvars}" >nul && set', shell=True, capture_output=True, text=True, check=True, creationflags=IDLE).stdout
    return dict(line.split("=", 1) for line in out.splitlines() if "=" in line)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--ffmpeg", default=r"C:\tools")
    a = ap.parse_args()
    env = vs_env()
    out = HERE / "build"
    out.mkdir(exist_ok=True)
    ff = a.ffmpeg.replace("\\", "\\\\")
    cl = shutil.which("cl.exe", path=next(v for k, v in env.items() if k.upper() == "PATH"))
    common = [cl, "/nologo", "/O2", "/W4", f'/DFFMPEG_DIR="{ff}"']
    steps = [common + ["/LD", str(HERE / "xma_decoder.c"), "/Fe:" + str(out / "xma_decoder.dll"), "/link", "/NOLOGO"],
             common + [str(HERE / "xma_test.c"), "/Fe:" + str(out / "xma_test.exe"), "/link", "/NOLOGO"]]
    for cmd in steps:
        r = subprocess.run(cmd, cwd=out, env=env, capture_output=True, text=True, creationflags=IDLE)
        sys.stdout.write(r.stdout + r.stderr)
        if r.returncode:
            sys.exit(r.returncode)
    print("built", out / "xma_decoder.dll", "and", out / "xma_test.exe")


if __name__ == "__main__":
    main()
