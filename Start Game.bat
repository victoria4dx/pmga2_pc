@echo off
rem PAC-MAN and the Ghostly Adventures 2: starts the development build. pmga2.exe needs nothing from this file: started by itself it finds the
rem project's game (decomp\image.bin and game-data\) and data\settings.txt, which pmga2_Launcher.exe and the game's PC Settings write.
rem Arguments given to this file go to the game.
if not exist "%~dp0port\build\x360\pmga2.exe" (
  echo The game is not built yet: run DecompPipeline's targets/xbox360_ppc/port/tools/gen_xbox.py build --game pmga2 first.
  pause
  exit /b 1
)
start "" "%~dp0port\build\x360\pmga2.exe" %*
