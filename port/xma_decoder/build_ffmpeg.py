"""build_ffmpeg.py [--linux] [--source TAR.XZ] [--out DIR]: FFmpeg 8's avcodec-62.dll and avutil-60.dll with only the decoders xma_decoder.dll and its
check use (WMA Pro, XMA1, XMA2), under the LGPL 2.1 or later: no --enable-gpl, no --enable-version3, no --enable-nonfree, no outside library.

The release carries these (scripts/build_release.py) with FFmpeg's licence, and FFmpeg's unchanged source, this file and config.txt go beside
the release: together they are the complete source the LGPL asks for. The DLLs can be replaced by any other FFmpeg 8 build with the same names.
Needs MSYS2 (C:\\msys64, or MSYS2_ROOT) with its ucrt64 gcc and nasm, and make. The source is ffmpeg.org's ffmpeg-8.1.1.tar.xz, whose
SHA-256 is checked; its signature was checked against FFmpeg's release key (FCF986EA15E6E293A5644F10B4322F04D67658D8) on 2026-12-24.

--linux makes libavcodec.so.62 and libavutil.so.60 for Linux (glibc 2.35 or later) in port/build/ffmpeg-linux from the same source with the same
decoders; the compiler is then Zig's (port/third_party/zig), and MSYS2 gives the shell, make and nasm.

Nearest existing: build.py beside this file - it builds the decoder DLL with Visual Studio and takes nothing of FFmpeg.
"""
import argparse
import hashlib
import os
import pathlib
import shutil
import subprocess
import sys
import tarfile

HERE = pathlib.Path(__file__).resolve().parent
VERSION = "8.1.1"
SHA256 = "b6863adde98898f42602017462871b5f6333e65aec803fdd7a6308639c52edf3"
CONFIGURE = ["--prefix=/ffmpeg", "--target-os=mingw64", "--arch=x86_64", "--enable-shared", "--disable-static", "--disable-debug", "--disable-doc", "--disable-programs",
             "--disable-autodetect", "--disable-everything", "--disable-avdevice", "--disable-avformat", "--disable-avfilter", "--disable-swscale",
             "--disable-swresample", "--disable-network", "--enable-decoder=wmapro,xma1,xma2", "--disable-pthreads", "--enable-w32threads",
             "--extra-ldflags=-static-libgcc"]
LINUX = [c for c in CONFIGURE if not c.startswith(("--target-os", "--disable-pthreads", "--enable-w32threads", "--extra-ldflags"))] + [
    "--target-os=linux", "--enable-cross-compile", "--host-cc=gcc", "--cc=../zcc", "--ld=../zcc", "--ar=../zar", "--ranlib=../zranlib", "--nm=../znm", "--strip=true"]
NO_SYSCTL = "sed -i -e 's/HAVE_SYSCTL 1/HAVE_SYSCTL 0/' config.h"   # the C library still links it but has no header for it
LIBS = (("libavcodec", "libavcodec.so.62"), ("libavutil", "libavutil.so.60"))
# clock_gettime and nanosleep are MSYS2's libwinpthread-1.dll; without them FFmpeg uses Windows' own
NO_WINPTHREAD = "sed -i -e 's/HAVE_CLOCK_GETTIME 1/HAVE_CLOCK_GETTIME 0/' -e 's/HAVE_NANOSLEEP 1/HAVE_NANOSLEEP 0/' config.h"
DLLS = ("avcodec-62.dll", "avutil-60.dll")
BELOW_NORMAL = 0x4000


def linux(out, tree, bash, env, jobs):
    zig = next((HERE.parent / "third_party" / "zig").glob("*/zig.exe")).as_posix()
    zig = "/" + zig[0].lower() + zig[2:]
    env.update(ZIG_GLOBAL_CACHE_DIR=str(out / "zig-cache"), ZIG_LOCAL_CACHE_DIR=str(out / "zig-cache"))
    for name, what in (("zcc", 'cc -target x86_64-linux-gnu.2.35 -mcpu=x86_64 -s "$@"'), ("zar", 'ar "$@"'), ("zranlib", 'ranlib "$@"')):
        (out / name).write_text(f"#!/bin/sh\nexec {zig} {what}\n", newline="\n")
    (out / "znm").write_text('#!/bin/sh\nexec /ucrt64/bin/nm "$@"\n', newline="\n")
    script = f"set -e; ./configure {' '.join(LINUX)} > ../configure.log 2>&1; {NO_SYSCTL}; make -j{jobs} > ../make.log 2>&1"
    r = subprocess.run([str(bash), "-lc", script], cwd=tree, env=env, creationflags=BELOW_NORMAL)
    if r.returncode:
        for n in ("configure.log", "make.log"):
            if (out / n).is_file():
                print(f"--- {n}\n" + "\n".join((out / n).read_text(errors="replace").splitlines()[-15:]))
        sys.exit(r.returncode)
    cfg = (tree / "config.h").read_text()
    if any(f"#define CONFIG_{bad} 1" in cfg for bad in ("GPL", "VERSION3", "NONFREE")):
        sys.exit("not an LGPL 2.1 build")
    for d, n in LIBS:
        shutil.copyfile(tree / d / n, out / n)
    shutil.copyfile(tree / "COPYING.LGPLv2.1", out / "FFmpeg_LGPLv2.1.txt")
    (out / "config.txt").write_text(f"FFmpeg {VERSION}, unchanged source, SHA-256 {SHA256}\nBuilt by build_ffmpeg.py --linux with Zig's C compiler "
                                    f"(zcc: zig cc -target x86_64-linux-gnu.2.35 -mcpu=x86_64 -s):\n./configure {' '.join(LINUX)}\n{NO_SYSCTL}\nmake\n", encoding="utf-8")
    print("built", ", ".join(f"{n} ({(out / n).stat().st_size / 1e3:.0f} KB)" for _, n in LIBS), "in", out)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--source", default=str(HERE.parent / "third_party" / "ffmpeg" / f"ffmpeg-{VERSION}.tar.xz"))
    ap.add_argument("--out", default="")
    ap.add_argument("--linux", action="store_true")
    a = ap.parse_args()
    a.out = a.out or str(HERE.parent / "build" / ("ffmpeg-linux" if a.linux else "ffmpeg"))
    src, out = pathlib.Path(a.source), pathlib.Path(a.out).resolve()
    if not src.is_file():
        sys.exit(f"no {src}: download it from https://ffmpeg.org/releases/ffmpeg-{VERSION}.tar.xz")
    if hashlib.sha256(src.read_bytes()).hexdigest() != SHA256:
        sys.exit(f"{src.name} is not the FFmpeg {VERSION} source this was made for (its SHA-256 differs)")
    msys = pathlib.Path(os.environ.get("MSYS2_ROOT", r"C:\msys64"))
    bash = msys / "usr" / "bin" / "bash.exe"
    if not bash.is_file():
        sys.exit(f"no {bash}: install MSYS2, or set MSYS2_ROOT")
    tree = out / f"ffmpeg-{VERSION}"
    if not (tree / "configure").is_file():
        out.mkdir(parents=True, exist_ok=True)
        with tarfile.open(src) as t:
            t.extractall(out, filter="data")
    env = {k: v for k, v in os.environ.items() if k.upper() not in ("CC", "CFLAGS", "LDFLAGS")}
    env.update(MSYSTEM="UCRT64", CHERE_INVOKING="1", MSYS2_PATH_TYPE="minimal")
    jobs = max(1, (os.cpu_count() or 4) // 2)
    if a.linux:
        return linux(out, tree, bash, env, jobs)
    script = f"set -e; ./configure {' '.join(CONFIGURE)} > ../configure.log 2>&1; {NO_WINPTHREAD}; make -j{jobs} > ../make.log 2>&1; strip libavcodec/{DLLS[0]} libavutil/{DLLS[1]}"
    r = subprocess.run([str(bash), "-lc", script], cwd=tree, env=env, creationflags=BELOW_NORMAL)
    if r.returncode:
        for n in ("configure.log", "make.log"):
            if (out / n).is_file():
                print(f"--- {n}\n" + "\n".join((out / n).read_text(errors="replace").splitlines()[-15:]))
        sys.exit(r.returncode)
    cfg = (tree / "config.h").read_text()
    for bad in ("CONFIG_GPL 1", "CONFIG_VERSION3 1", "CONFIG_NONFREE 1"):
        if f"#define {bad}" in cfg:
            sys.exit(f"not an LGPL 2.1 build: {bad}")
    imports = subprocess.run([str(msys / "ucrt64" / "bin" / "objdump.exe"), "-p", f"libavcodec/{DLLS[0]}", f"libavutil/{DLLS[1]}"], cwd=tree, capture_output=True, text=True, check=True)
    for name in sorted({ln.split("DLL Name:")[1].strip() for ln in imports.stdout.splitlines() if "DLL Name:" in ln}):
        if not name.lower().startswith(("api-ms-win-", "kernel32", "bcrypt", "user32", "ole32", "advapi32", "shell32", "avutil-60")):
            sys.exit(f"the DLLs need {name}, which a player's PC does not have")   # MSYS2's own runtime
    shutil.copyfile(tree / "libavcodec" / DLLS[0], out / DLLS[0])
    shutil.copyfile(tree / "libavutil" / DLLS[1], out / DLLS[1])
    shutil.copyfile(tree / "COPYING.LGPLv2.1", out / "FFmpeg_LGPLv2.1.txt")
    (out / "config.txt").write_text(f"FFmpeg {VERSION}, unchanged source, SHA-256 {SHA256}\nBuilt by build_ffmpeg.py with MSYS2's ucrt64 gcc:\n"
                                    f"./configure {' '.join(CONFIGURE)}\n{NO_WINPTHREAD}\nmake\nstrip libavcodec/{DLLS[0]} libavutil/{DLLS[1]}\n", encoding="utf-8")
    print("built", ", ".join(f"{n} ({(out / n).stat().st_size / 1e3:.0f} KB)" for n in DLLS), "in", out)


if __name__ == "__main__":
    main()
