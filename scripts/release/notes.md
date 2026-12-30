Fixes the launcher and the game freezing for 30 seconds or more at their start on some PCs.

It happened with a connected USB device that does not answer when Windows asks its name, such as some wireless keyboards' adapters. The game and the launcher now look for such a device first and wait one second at most. While one is connected, a controller that works only through DirectInput is not seen: disconnect the device, or set the environment variable `SDL_JOYSTICK_DIRECTINPUT=1`.

Nothing else in the game has changed. To update, unpack the new files over the old ones, or on Linux replace the AppImage. Your setup, settings and saves stay.

**No game files are included. You need your own copy of the Xbox 360 game**: its disc image (`.iso`) with the Xbox 360 retail key, or a decrypted folder with `default.xex`.

| Download | For |
|---|---|
| `pmga2_pc-v1.0.1-Windows-x64.zip` | Windows 10 and 11, 64-bit. Unpack it and start `pmga2_Launcher.exe` |
| `pmga2_pc-v1.0.1-Linux-x64.AppImage` | 64-bit Linux with Vulkan 1.4 (Mesa 25.1 or NVIDIA 575 or later). Make it executable and start it |
| `pmga2_pc-v1.0.1-ffmpeg-source.zip` | The source of the FFmpeg libraries in both. Not needed to play |

The Linux version only changes its number. It has only been tested in a virtual PC without a graphics card.
