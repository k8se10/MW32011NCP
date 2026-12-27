@echo off
rem Builds vi_emotes.dll (x64), which ships with NCP. tools\package_release.ps1 signs it and puts it into the zip. To try a build
rem of your own, copy it to <game>\plugins\ and set [Plugins] Enabled=1 (it is not signed then).
cd /d "%~dp0"
if not defined VSCMD_VER call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul
cl /nologo /std:c++17 /EHsc /O2 /MT /W3 /LD /I"..\..\plugin_api\include" /I"..\..\plugin_api\examples\common" vi_emotes.cpp /Fe:vi_emotes.dll /link /DEBUG user32.lib gdi32.lib ole32.lib winhttp.lib bcrypt.lib xaudio2.lib windowscodecs.lib
