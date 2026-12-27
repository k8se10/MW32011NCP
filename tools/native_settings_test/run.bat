@echo off
rem Builds and runs the offline test of NCP's settings pages. %1 = game folder, %2 = settings file (build tools\iw5oat first)
setlocal
if not defined VSCMD_VER call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul 2>nul
cd /d "%~dp0"
set OAT=%~dp0..\iw5oat
set OUT=%TEMP%\ncp_native_settings_test
if not exist "%OUT%" mkdir "%OUT%"
set INC=/I"%OAT%\src\Utils" /I"%OAT%\src\ZoneCommon" /I"%OAT%\src\Common" /I"%OAT%\src\ZoneLoading" /I"%OAT%\src\ObjCommon" /I"%OAT%\build\src\ObjCommon" /I"%OAT%\src\ZoneCode" /I"%OAT%\build\src\ZoneCode" /I"%OAT%\src\Cryptography" /I"%OAT%\thirdparty\json\single_include"
set LIBS=ZoneLoading.lib ZoneCommon.lib ObjCommon.lib ObjImage.lib Parser.lib Cryptography.lib Common.lib Utils.lib libtomcrypt.lib libtommath.lib lz4.lib lzx.lib minilzo.lib minizip.lib salsa20.lib zlib.lib user32.lib advapi32.lib
set LIBPATHS=/LIBPATH:"%OAT%\build\lib\Release_x64"
for /d %%d in ("%OAT%\build\lib\Release_x64\*") do call set LIBPATHS=%%LIBPATHS%% /LIBPATH:"%%d"
cl /nologo /std:c++latest /EHsc /O1 /MD /bigobj /w /DARCH_x64 /DNDEBUG /D_CRT_SECURE_NO_WARNINGS /DHAS_NLOHMANN_JSON /DZLIB_CONST /D__STDC_LIB_EXT1__ %INC% native_settings_test.cpp /Fo"%OUT%\\" /Fe"%OUT%\native_settings_test.exe" /link %LIBPATHS% %LIBS% || exit /b 1
"%OUT%\native_settings_test.exe" "%~1\zone\english\ui.ff" "" "%~2" "%OUT%\main.json" || exit /b 1
"%OUT%\native_settings_test.exe" "%~1\zone\english\common.ff" "_ingame" "%~2" "%OUT%\ingame.json" || exit /b 1
