"""build.py [--ffmpeg DIR] [--linux]: builds xma_decoder.dll and xma_test.exe into build/ with Visual Studio's x64 compiler (found by vswhere), at Idle priority.

DIR is a folder with FFmpeg 8's avcodec-62.dll and avutil-60.dll to compile in as the last place the DLL looks for them (after its own folder and
XMA_DECODER_FFMPEG). By default there is none: build_ffmpeg.py's are copied beside the DLL when they have been built. Nothing of FFmpeg is linked at build time.

--linux makes build/linux/xma_decoder.so with Zig's compiler instead (glibc 2.35 or later) and puts build_ffmpeg.py --linux's two libraries beside it.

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


def linux():
    out, port = HERE / "build" / "linux", HERE.parent
    out.mkdir(parents=True, exist_ok=True)
    zig = next((port / "third_party" / "zig").glob("*/zig.exe"))
    env = dict(os.environ, ZIG_GLOBAL_CACHE_DIR=str(out / "zig-cache"), ZIG_LOCAL_CACHE_DIR=str(out / "zig-cache"))
    subprocess.run([str(zig), "cc", "-target", "x86_64-linux-gnu.2.35", "-mcpu=x86_64_v3", "-O2", "-Wall", "-shared", "-fPIC", "-s", "-fvisibility=hidden", str(HERE / "xma_decoder.c"),
                    "-o", str(out / "xma_decoder.so"), "-Wl,-soname,xma_decoder.so"], env=env, check=True, creationflags=IDLE)
    for name in ("libavutil.so.60", "libavcodec.so.62"):
        shutil.copy2(port / "build" / "ffmpeg-linux" / name, out / name)
    print("built", out / "xma_decoder.so")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--ffmpeg", default="")
    ap.add_argument("--linux", action="store_true")
    a = ap.parse_args()
    if a.linux:
        return linux()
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
    for name in ("avutil-60.dll", "avcodec-62.dll"):   # build_ffmpeg.py's, beside it
        if (HERE.parent / "build" / "ffmpeg" / name).is_file():
            shutil.copy2(HERE.parent / "build" / "ffmpeg" / name, out / name)
    print("built", out / "xma_decoder.dll", "and", out / "xma_test.exe")


if __name__ == "__main__":
    main()
