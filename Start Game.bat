@echo off
rem PAC-MAN and the Ghostly Adventures 2: starts the port in a window. Same shape as the pipeline's other ports
rem (tools/AutoOnboard/onboard_dc_boot.py START_BAT): the data folder data\ beside this file holds logs, settings.txt and saves.
rem The Xbox 360 kit reads the game's code from decomp\image.bin and its files from game-data\ (both beside this file), and
rem starts at the image's entry 822f7078. The build is port\build\x360 (DecompPipeline's gen_xbox.py build); its folder must be
rem the working folder, for the compiled shaders, SDL3.dll and the XMA decoder. Arguments given to this file come after
rem these (a check adds --headless). pmgaLauncher.exe beside this file (port\src\launcher) sets the graphics settings in data\settings.txt
rem first (display, resolution, frame rate, depth of field, vertical sync) and starts the game the same way.
cd /d "%~dp0port\build\x360" 2>nul
if not exist "%~dp0port\build\x360\pmga2.exe" (
  echo The port is not built yet: run DecompPipeline's targets/xbox360_ppc/port/tools/gen_xbox.py build --game pmga2 first.
  pause
  exit /b 1
)
if not exist "%~dp0decomp\image.bin" (
  echo No decomp\image.bin beside Start Game.bat: the game's code, made from default.xex when the project was set up.
  pause
  exit /b 1
)
if not exist "%~dp0game-data\" (
  echo No game-data folder beside Start Game.bat: the game's files, extracted from its package.
  pause
  exit /b 1
)
rem pmga2.exe is a console program: its console (the log's echo) starts minimised beside the game's window
start "PAC-MAN and the Ghostly Adventures 2" /min "%~dp0port\build\x360\pmga2.exe" --image "%~dp0decomp\image.bin" --entry 822f7078 --game-dir "%~dp0game-data" --data-directory "%~dp0data" %*
