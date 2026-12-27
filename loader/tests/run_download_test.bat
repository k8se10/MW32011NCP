@echo off
rem See download_test.cpp. Usage: run_download_test.bat url size sha256
setlocal
set ROOT=%~dp0..\..
set OUT=%TEMP%\ncp_download_test
if not exist "%OUT%" mkdir "%OUT%"
if not defined VCINSTALLDIR call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul
cd /d "%OUT%"
cl /nologo /EHsc /std:c++17 /MT /W3 /I"%ROOT%\proxy_d3d9\src" /I"%ROOT%\plugin_api\include" /FI"%ROOT%\proxy_d3d9\src\ncp_safe_sprintf.h" "%ROOT%\loader\tests\download_test.cpp" /Fe:download_test.exe /link winhttp.lib bcrypt.lib user32.lib >build.log || (type build.log & exit /b 1)
.\download_test.exe "%OUT%" %1 %2 %3
