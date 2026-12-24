# Building it yourself

This takes hours and a lot of disk space, and it has only been done on the author's PC so far. Both versions are built on Windows.

You need Visual Studio 2022 (C++), Python 3.12, Ghidra 12 with JDK 21, vcpkg, MSYS2 with its ucrt64 gcc, nasm and make, and your own copy of the game.
The DLSS SDK is optional.

## The game, for Windows

1. Put the paths to your tools in `DecompPipeline/config.local.json`: `ghidra_home`, `java_home`, `vcvars`, `vcpkg`, and optionally `dlss_sdk` (DLSS) and
   `renhdrum_dll` (HD rumble and trigger effects). Git ignores that file. `DecompPipeline/docs/NEW_GAME.md` has the machine setup.
2. Put the game's extracted files in `game-data/`. The workspace in `decomp/` (the program image, the function catalogue and the shaders) is made from its
   `default.xex` by `DecompPipeline/tools/AutoOnboard/autoonboard.py`, with `--console xbox360`.
3. Put FFmpeg's source, `ffmpeg-8.1.1.tar.xz` from https://ffmpeg.org/releases/, in `port/third_party/ffmpeg/`. Build it and the sound decoder:

   ```
   py -3.12 port/xma_decoder/build_ffmpeg.py
   py -3.12 port/xma_decoder/build.py
   ```
4. Translate, then build the game, from `DecompPipeline/`:

   ```
   py -3.12 targets/xbox360_ppc/port/tools/gen_xbox.py translate --all --game pmga2 --ws ../decomp --out ../port/build/x360
   py -3.12 targets/xbox360_ppc/port/tools/gen_xbox.py build --game pmga2 --ws ../decomp --out ../port/build/x360 --xma-dll ../port/xma_decoder/build/xma_decoder.dll
   ```
5. Build the launcher: `py -3.12 port/src/launcher/build_launcher.py`

Some shaders are made by the game while it plays. The build uses any gathered in `decomp/shader_capture/`, which is not published;
`port/BRINGUP_NOTES.md` says how to collect them.

## The game, for Linux

It is compiled on the same Windows PC, from the same translated C, after the Windows build. Unpack these in `port/third_party/`:

| Folder | What |
|---|---|
| `zig/` | [Zig](https://ziglang.org/download/) 0.17.1 for Windows, the compiler |
| `dxvk-native/` | [DXVK](https://github.com/doitsujin/dxvk/releases) native 3.1.1: Direct3D 11 on Vulkan |
| `sdl3-linux/x/` | SDL 3.4.22 for `linux-64`, from conda-forge's `sdl3` package |
| `appimage/runtime-x86_64` | The [AppImage runtime](https://github.com/AppImage/type2-runtime/releases) |
| `squashfs/` | `mksquashfs.exe` with its DLLs, from MSYS2's `squashfs-tools` |

```
py -3.12 port/xma_decoder/build_ffmpeg.py --linux
py -3.12 port/xma_decoder/build.py --linux
cd DecompPipeline
py -3.12 targets/xbox360_ppc/port/tools/build_linux.py
```

## The releases

`py -3.12 scripts/build_release.py` writes both to `dist/`. It stops if a key, a game file or a private path would be in one of them.
