@echo off
rem Signed add-ons, end to end without the game or the network (addon_test.cpp). Needs the signing key.
setlocal
set ROOT=%~dp0..\..
set OUT=%TEMP%\ncp_addon_test
if exist "%OUT%" rmdir /s /q "%OUT%"
mkdir "%OUT%\game" "%OUT%\pkg" "%OUT%\content\sub" "%OUT%\content\skipme" "%OUT%\hand\plugins"
if not defined VCINSTALLDIR call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul
cd /d "%OUT%"
echo extern "C" __declspec(dllexport) int MW3NCP_PluginInit(const void*) { return 1; } > dummy.cpp
cl /nologo /LD /MT dummy.cpp /Fe:dummy.dll >build.log || goto :fail
set PS=powershell -NoProfile -ExecutionPolicy Bypass -File
<nul set /p x=one> content\sub\a.txt
echo mine> content\mine.ini
echo no> content\skipme\b.txt
%PS% "%ROOT%\tools\package_addon.ps1" -Id dummy_addon -Name "Dummy" -About "A test." -Dll dummy.dll -Ncp "v0.0.7-x64.." -Content content -ContentTo dummy_files -Exclude skipme -OutDir pkg >pack.log || goto :fail
<nul set /p x=two> content\sub\a.txt
%PS% "%ROOT%\tools\package_addon.ps1" -Id dummy_addon -Name "Dummy" -About "A test." -Dll dummy.dll -Ncp "v0.0.7-x64.." -Content content -ContentTo dummy_files -Exclude skipme -OutDir pkg -Revision 2 >>pack.log || goto :fail
rem Packages the script would never make: validly signed zips with the wrong contents.
copy dummy.dll hand\plugins\dummy_addon.dll >nul
%SystemRoot%\System32\tar.exe -a -c -f pkg\unsigned_dll.zip -C hand plugins || goto :fail
%PS% "%ROOT%\tools\sign_first_party_plugin.ps1" -Dll "%OUT%\hand\plugins\dummy_addon.dll" >nul || goto :fail
copy dummy.dll hand\d3d9.dll >nul
%SystemRoot%\System32\tar.exe -a -c -f pkg\stray.zip -C hand plugins d3d9.dll || goto :fail
for %%Z in (unsigned_dll stray) do %PS% "%ROOT%\tools\sign_first_party_plugin.ps1" -Dll "%OUT%\pkg\%%Z.zip" >nul || goto :fail
set MH=%ROOT%\proxy_d3d9\third_party\minhook
cl /nologo /EHsc /std:c++17 /MT /W3 /I"%ROOT%\proxy_d3d9\src" /I"%MH%\include" /I"%MH%\src" /FI"%ROOT%\proxy_d3d9\src\ncp_safe_sprintf.h" "%ROOT%\loader\tests\addon_test.cpp" "%ROOT%\loader\src\plugin_host.cpp" "%MH%\src\buffer.c" "%MH%\src\hook.c" "%MH%\src\trampoline.c" "%MH%\src\hde\hde64.c" /Fe:addon_test.exe /link winhttp.lib bcrypt.lib user32.lib >build.log || goto :fail
.\addon_test.exe "%OUT%\game" "%OUT%\pkg" || exit /b 1
exit /b 0
:fail
echo FAILED to build or package. See %OUT%\build.log and pack.log
exit /b 1
