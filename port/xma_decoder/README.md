# xma_decoder.dll

Xbox 360 XMA decoding for the DecompPipeline Xbox 360 port kit (interface 1: `runtime/xb_xma_dll.c` / `xb_xma_dll.h`). It is a separate work,
kept outside the MIT DecompPipeline repository as that repository's `targets/xbox360_ppc/port/README.md` ("Not here") requires.

It contains no FFmpeg code. At run time it loads FFmpeg 8's own DLLs (`avcodec-62.dll` and `avutil-60.dll`; a full
FFmpeg build needs its `swresample-6.dll` too) and drives their WMA Pro decoder, whose frames are XMA's. How a frame is decoded is described at the top of `xma_decoder.c`.

## Build

    py -3.12 build_ffmpeg.py
    py -3.12 build.py [--ffmpeg DIR]

`build_ffmpeg.py` makes the two FFmpeg DLLs, about 1.5 MB together, from FFmpeg 8.1.1's unchanged source (`port/third_party/ffmpeg/ffmpeg-8.1.1.tar.xz`,
from https://ffmpeg.org/releases/; its SHA-256 is checked) with only the WMA Pro, XMA1 and XMA2 decoders. It needs MSYS2 with its ucrt64 gcc,
make and nasm. They go to `port/build/ffmpeg/` with the licence and the options used.

`build.py` makes `build\xma_decoder.dll` and `build\xma_test.exe` with Visual Studio's x64 compiler (found with vswhere) and puts those two
DLLs beside them; the kit's build copies all three beside the game. Nothing of FFmpeg is linked into `xma_decoder.dll`.

The DLL looks for FFmpeg's DLLs in its own folder first, then the folder named by `XMA_DECODER_FFMPEG`, then the `--ffmpeg` folder given to
the build. Without them the kit runs and XMA voices stay silent.

Put it beside the port's exe with the kit's build:

    py -3.12 targets/xbox360_ppc/port/tools/gen_xbox.py build --game pmga2 ... --xma-dll <project>\port\xma_decoder\build\xma_decoder.dll

## Linux

`build_ffmpeg.py --linux` and `build.py --linux` make `xma_decoder.so`, `libavcodec.so.62` and `libavutil.so.60` in `build/linux/`, with Zig
(`port/third_party/zig/`) in place of the other compilers.

## Check

`XMA_DECODER_DUMP=<folder>` makes the DLL write each voice's packets to `<folder>\voice_<n>_<rate>_<channels>.xma` as the kit consumes
them. `xma_test.exe FILE.xma RATE CHANNELS [OUT.wav]` then decodes such a file two ways, through this DLL frame by frame as the kit drives
it, and through FFmpeg's own XMA2 decoder on whole packets, and prints how closely they agree.

## Licence

The release carries the FFmpeg DLLs from `build_ffmpeg.py`. FFmpeg is LGPL 2.1 or later unless its GPL parts are switched on, and they are not
here, so the LGPL applies: the licence text and the build options are in the release's `licenses` folder, FFmpeg's complete source with
the build script is a second file of the same release, and a player can put any other FFmpeg 8 build with the same DLL names in their place.
A full FFmpeg build from elsewhere is usually GPL; one of those works here too, but then the GPL's terms reach the package.
