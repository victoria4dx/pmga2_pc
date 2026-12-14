# xma_decoder.dll

Xbox 360 XMA decoding for the DecompPipeline Xbox 360 port kit (interface 1: `runtime/xb_xma_dll.c` / `xb_xma_dll.h`). It is a separate work,
kept outside the MIT DecompPipeline repository as that repository's `targets/xbox360_ppc/port/README.md` ("Not here") requires.

It contains no FFmpeg code. At run time it loads FFmpeg 8's own DLLs (`avcodec-62.dll`, `avutil-60.dll`, and the `swresample-6.dll` that
avcodec needs) and drives their WMA Pro decoder, whose frames are XMA's. How a frame is decoded is described at the top of `xma_decoder.c`.

## Build

    py -3.12 build.py [--ffmpeg C:\tools]

Builds `build\xma_decoder.dll` and `build\xma_test.exe` with Visual Studio's x64 compiler (found with vswhere), at Idle priority. Nothing
of FFmpeg is linked or copied at build time.

The DLL looks for FFmpeg's DLLs in its own folder first, then the folder named by `XMA_DECODER_FFMPEG`, then the `--ffmpeg` folder given to
the build. Without them the kit runs and XMA voices stay silent.

Put it beside the port's exe with the kit's build:

    py -3.12 targets/xbox360_ppc/port/tools/gen_xbox.py build --game pmga2 ... --xma-dll <project>\port\xma_decoder\build\xma_decoder.dll

## Check

`XMA_DECODER_DUMP=<folder>` makes the DLL write each voice's packets to `<folder>\voice_<n>_<rate>_<channels>.xma` as the kit consumes
them. `xma_test.exe FILE.xma RATE CHANNELS [OUT.wav]` then decodes such a file two ways, through this DLL frame by frame as the kit drives
it, and through FFmpeg's own XMA2 decoder on whole packets, and prints how closely they agree.

## Licence

The FFmpeg DLLs this loads carry FFmpeg's licence. The ones on this machine (`C:\tools`, FFmpeg 8) are a GPL v3 build (`--enable-gpl
--enable-version3`, with libx264). That is fine for local play. A package that ships this DLL with FFmpeg must include FFmpeg's licence,
notices and the source of that build. With a GPL build, the GPL's terms would then reach the package, so a package should use an LGPL build of
FFmpeg instead (for example one configured with only the WMA Pro decoder enabled).
