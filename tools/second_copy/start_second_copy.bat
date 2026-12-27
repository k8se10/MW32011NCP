@echo off
rem Starts a second copy of Campaign / Special Ops / Survival beside the one that is running, for testing with two players on
rem one PC. Start the first copy from Steam with -ncp1 in its launch options (keyboard and mouse); this one takes the controller.
rem It plays on a copy of your save, which is deleted when it closes. Put this file in the game folder, or give the folder: %1
setlocal
if not "%~1"=="" (cd /d "%~1") else (cd /d "%~dp0")
if not exist iw5sp.exe echo iw5sp.exe is not here. Put this file in the game folder. & pause & exit /b 1
set SteamAppId=42680
set SteamGameId=42680
start "" iw5sp.exe -ncp2 +set r_displayMode windowed +set r_mode 1280x720 +set vid_xpos 40 +set vid_ypos 40
