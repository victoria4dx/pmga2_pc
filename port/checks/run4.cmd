@echo off
rem run4.cmd [options...]: the port with no window at BelowNormal, every option passed through (give --log and --seconds yourself)
for %%d in ("%~dp0..\..") do set TOP=%%~fd
set XB_GAME_DIR=%TOP%\game-data
if not defined XB_EXE set XB_EXE=pmga2.exe
cd /d %TOP%\port\build\x360
start "" /belownormal /b /wait %XB_EXE% --headless --size 1280x720 --image %TOP%\decomp\image.bin --entry 822f7078 %*
