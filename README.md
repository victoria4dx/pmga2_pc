# PAC-MAN and the Ghostly Adventures 2: PC version

An unofficial native PC version of the Xbox 360 game, for Windows and Linux. It is made by translating the game's own program to C and building
it for PC on a new Direct3D 11 and SDL3 base. It is not an emulator.

<a href="https://recomplauncher.com"><picture><source media="(prefers-color-scheme: dark)" srcset="https://recomplauncher.com/assets/press/launcher/badge-light.svg"><img alt="Get it on RecompLauncher" src="https://recomplauncher.com/assets/press/launcher/badge-dark.svg" height="48"></picture></a>

**No game files are included. You need your own copy of the Xbox 360 game.**

| | |
|---|---|
| ![The main menu](port/pictures/main_menu_frame1200.png) | ![The first level](port/pictures/level1_plaza_exit_frame8300.png) |

This is a fan project. It is not connected with or endorsed by Bandai Namco, Microsoft or NVIDIA. PAC-MAN and all related names and
artwork belong to their owners.

## What you need

- **Your own copy of the Xbox 360 game**, in one of these forms:
  - its disc image (`.iso`), together with the Xbox 360 retail key, because the disc is encrypted, or
  - a folder of its extracted files, already decrypted, with `default.xex` in it.
- **About 5 GB free.**
- **Windows:** 64-bit Windows 10 or 11 and a Direct3D 11 graphics card.
- **Linux:** a 64-bit system with glibc 2.35 or later (Ubuntu 22.04's age), a processor with AVX2, and a graphics driver with Vulkan 1.4: Mesa 25.1 or
  later, or NVIDIA 575 or later.

This project cannot supply game files or keys. Your copy is only read, never changed. The key is used for that one step and is not stored.
Setup refuses a copy that is not the version this was made from, or has files missing.

## How to play

### Windows

1. Download `pmga2_pc-v1.0.0-Windows-x64.zip` from [Releases](../../releases) and unpack it anywhere. There is nothing to install.
2. Start `pmga2_Launcher.exe` and choose your copy. If it is encrypted, the launcher asks for the key. It then makes the game's files from your
   copy, once.
3. Press **Play**. After that you can also start `pmga2.exe` by itself: it uses the settings you saved.

A mouse, the keyboard or a controller does all of this. Windows may warn that the programs are from an unknown publisher, because they are not signed.

### Linux

1. Download `pmga2_pc-v1.0.0-Linux-x64.AppImage` from [Releases](../../releases) and make it executable (`chmod +x`).
2. Start it and choose your copy on its setup screen, with a controller, the keyboard or a mouse.
3. The game starts when setup is done, and from then on whenever you start the AppImage. Its settings are in the game: **PC Settings** in the main menu.

The Linux version is new. It was made and tested without a real Linux PC, in a virtual one with no graphics card, so please report what does not work.
It has no separate launcher, NVIDIA DLSS or Leia SR output.

### RecompLauncher

Choose your copy (and the key, for an `.iso`) on the game's page. RecompLauncher runs the same setup and shows the same settings.

### Your files

`settings.txt`, `saves`, `logs` and the game's files are all in one folder. To update, replace the program and keep that folder.

| | Where |
|---|---|
| Windows | `data`, beside the programs |
| Linux | `~/.local/share/pmga2_pc`, or a folder named `data` beside the AppImage if you make one |

## What it adds

**Picture**
- Any resolution and aspect ratio, including 21:9 and 32:9 with a wider view rather than a stretched one
- 30, 60, 120 or unlimited frames per second, with the game's speed unchanged
- MSAA, FXAA, HDR output, sharper and softer shadows, field of view
- NVIDIA DLSS and DLAA on RTX cards (Windows, [see below](#nvidia-dlss))
- HUD centred, at the screen's edges, or hidden
- Stereo 3D for 3D televisions, glasses and Leia SR displays (Acer SpatialLabs, Samsung Odyssey 3D), with strength, depth, convergence and HUD
  distance (Ctrl or Alt with the arrow keys while playing), and optional automatic convergence that follows the camera and cutscenes

**Sound and controllers**
- Surround sound on 5.1 and 7.1 speakers, with a fuller mix that uses the centre, the subwoofer and the back speakers
- Shooting with the triggers in the flying levels
- HD rumble, haptics and trigger effects on the DualSense and Flydigi Apex 5 (Windows; other controllers use their ordinary motors)

**The rest**
- The game's own achievements, kept with your saves: **Achievements** in PC Settings lists them, and RecompLauncher shows them when you play from it
- A launcher for all of the settings, light or dark as Windows is set (Windows)
- The same settings inside the game: **PC Settings** in the main menu and in a level's pause menu, with **Exit Game** below it
- Cheats, in PC Settings: infinite health and infinite lives

### NVIDIA DLSS

NVIDIA's file for it is not part of the download. RecompLauncher can add it for you. Without RecompLauncher, put your own `nvngx_dlss.dll` beside
`pmga2.exe`; NVIDIA publishes it in its [DLSS repository](https://github.com/NVIDIA/DLSS) under `lib/Windows_x86_64/rel`. Then choose DLSS in the settings.

## What is in this repository

| Folder | What |
|---|---|
| `DecompPipeline/` | The translator, the judge that checks translated code against the original, and the port base. A changed copy of [GeneralAtrox/DecompPipeline](https://github.com/GeneralAtrox/DecompPipeline) (MIT) |
| `DecompPipeline/targets/xbox360_ppc/port/games/pmga2/` | What is specific to this game: its settings and hand-written replacements |
| `DecompPipeline/port/base/linux/` | What the Linux build has in place of Windows |
| `port/src/launcher/` | The Windows launcher, with the page that sets the game up |
| `port/xma_decoder/` | The sound decoder, and the build of the small FFmpeg it uses |
| `port/checks/` | The regression check: plays the game without a window and checks the picture |
| `port/BRINGUP_NOTES.md`, `DecompPipeline/docs/proofs/` | How each problem was found and fixed, with pictures |
| `scripts/` | Makes the releases, with their `recomplauncher.json` |
| `decomp/` | The workspace settings for this game |

Left out on purpose: the game's files and program, the C translated from it, its shaders, recordings of its sound, saves, and keys. The translated C
is made again from your own copy: [BUILDING.md](BUILDING.md) says how. There is no automatic build on GitHub, because building needs the game.

## Licences

- `DecompPipeline/` is MIT (`DecompPipeline/LICENSE`), with the third-party parts in it under their own licences.
- Built into the game: Dear ImGui (MIT), and [Recomp Achievements](https://github.com/elripalda/RecompAchievements) under its own licence, with rcheevos and cJSON (MIT).
- Beside it in the releases, each with its licence in the `licenses` folder: SDL3 (zlib) and FFmpeg (LGPL 2.1 or later); on Windows RenHDrum (MIT) with Opus (BSD)
  and the Microsoft Visual C++ runtime; on Linux DXVK (zlib).
- FFmpeg is built with only the decoders the game's sound needs and without its GPL parts. Its complete source, with the build script, is the
  `ffmpeg-source` file of the same release.
