@echo off
rem Builds and runs the offline test of the engine-drawn button icons. %1 = path to iw5sp.exe
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul
cd /d "%~dp0"
set OUT=%TEMP%\ncp_engine_glyph_test
if not exist "%OUT%" mkdir "%OUT%"
set MH=..\..\proxy_d3d9\third_party\minhook
cl /nologo /std:c++20 /EHsc /O2 /W3 /DWIN32_LEAN_AND_MEAN /Fo"%OUT%\\" /Fe"%OUT%\engine_glyph_test.exe" engine_glyph_test.cpp %MH%\src\buffer.c %MH%\src\hook.c %MH%\src\trampoline.c %MH%\src\hde\hde64.c /I%MH%\include /link /FIXED:NO || exit /b 1
"%OUT%\engine_glyph_test.exe" %1 ..\..\assets\button_glyphs "%OUT%\icons.bmp"
