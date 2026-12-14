# PAC-MAN and the Ghostly Adventures 2: PC version

An unofficial native Windows version of the Xbox 360 game, made by translating the game's own program to C and building it for PC
with a new Direct3D 11 and SDL3 base.

**No game files are included. You need your own copy of the Xbox 360 game.**

This is a fan project. It is not connected with or endorsed by Bandai Namco, Microsoft or NVIDIA. PAC-MAN and all related names and
artwork belong to their owners.

## What it adds

- Any resolution and aspect ratio, including 21:9 and 32:9 with a wider view rather than a stretched one
- 30, 60, 120 or unlimited frames per second, with the game's speed unchanged
- MSAA, FXAA, NVIDIA DLSS and DLAA, HDR output, sharper and softer shadows, field of view
- HUD centred or at the screen's edges, or hidden
- Stereo 3D output
- A launcher for all of the settings

## Install

Download `pmga2_setup_v1.0-windows-x86_64.exe` from [Releases](../../releases) and run it. It asks for:

1. **Your copy of the game:** the `default.xex` in a folder of the game's extracted files. It must already be decrypted. The setup
   contains no decryption key and will refuse an encrypted one, including an untouched disc image. This project cannot supply keys or
   game files.
2. **A folder to install to.** It must be new or empty, with about 4.5 GB free. The result is portable.
3. **Your FFmpeg 8 folder (optional)** with `avcodec-62.dll`, `avutil-60.dll` and `swresample-6.dll`. Without it, the music and
   voices are silent.

The setup checks that your copy is the version this was made from before it writes anything. Windows may warn that the file is from an
unknown publisher, because it is not signed.

**Needs:** 64-bit Windows 10 or 11 and a Direct3D 11 graphics card. DLSS needs an NVIDIA RTX card. AVX-512 is used where the CPU has it.

## What is in this repository

| Folder | What |
|---|---|
| `DecompPipeline/` | The translator, the judge that checks translated code against the original, and the port base. A changed copy of [GeneralAtrox/DecompPipeline](https://github.com/GeneralAtrox/DecompPipeline) (MIT) |
| `DecompPipeline/targets/xbox360_ppc/port/games/pmga2/` | What is specific to this game: its settings and hand-written replacements |
| `port/src/launcher`, `port/src/setup` | The launcher and the setup program |
| `port/xma_decoder/` | The sound decoder, which uses FFmpeg's DLLs |
| `port/checks/` | The regression check: plays the game without a window and checks the picture |
| `port/BRINGUP_NOTES.md`, `DecompPipeline/docs/proofs/` | How each problem was found and fixed, with pictures |
| `decomp/` | The workspace settings for this game |

Left out on purpose: the game's files and program, the C translated from it, its shaders, recordings of its sound, saves, and keys.
The translated C is made again from your own copy.

## Build it yourself

You need Windows, Visual Studio 2022 (C++), Python 3.12, Ghidra 12 with JDK 21, vcpkg, and your own copy of the game. The DLSS SDK is
optional. This takes hours and a lot of disk space; it has only been done on the author's PC so far.

1. Put the paths to your tools in `DecompPipeline/config.local.json` (`ghidra_home`, `java_home`, `vcvars`, `vcpkg`, `dlss_sdk`).
   Git ignores that file. `DecompPipeline/docs/NEW_GAME.md` has the machine setup.
2. Put the game's extracted files in `game-data/`. The workspace in `decomp/` (the program image, the function catalogue and the
   shaders) is made from its `default.xex` by `DecompPipeline/tools/AutoOnboard/autoonboard.py`, with `--console xbox360`.
3. Build the sound decoder: `py -3.12 port/xma_decoder/build.py`
4. Translate, then build the game, from `DecompPipeline/`:

   ```
   py -3.12 targets/xbox360_ppc/port/tools/gen_xbox.py translate --all --game pmga2 --ws ../decomp --out ../port/build/x360
   py -3.12 targets/xbox360_ppc/port/tools/gen_xbox.py build --game pmga2 --ws ../decomp --out ../port/build/x360 --xma-dll ../port/xma_decoder/build/xma_decoder.dll
   ```
5. Build the launcher and the setup: `py -3.12 port/src/launcher/build_launcher.py`, then `py -3.12 port/src/setup/build_setup.py --no-key`

Some shaders are made by the game while it plays. The build uses any gathered in `decomp/shader_capture/`, which is not published;
`port/BRINGUP_NOTES.md` says how to collect them.

There is no automatic build on GitHub, because building needs the game.

## Licences

- `DecompPipeline/` is MIT (`DecompPipeline/LICENSE`), with the third-party parts in it under their own licences.
- The setup program installs SDL3 (zlib licence), NVIDIA DLSS (NVIDIA's SDK licence) and the Microsoft Visual C++ runtime; their
  licences are in the installed `licenses` folder.
