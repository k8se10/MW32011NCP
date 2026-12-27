@echo off
setlocal
set VS="C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat"
if not exist %VS% set VS="C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat"
call %VS% >nul || exit /b 1

if not exist ..\third_party\include mkdir ..\third_party\include
copy /Y ..\third_party\minhook\MinHook.h ..\third_party\include\MinHook.h >nul

lib /nologo /def:..\third_party\vicehook\ViceHook.def /machine:x64 /out:ViceHook.lib || exit /b 1

cl /nologo /c /O2 /MT /W3 /I..\third_party\minhook ^
   ..\third_party\minhook\buffer.c ^
   ..\third_party\minhook\hook.c ^
   ..\third_party\minhook\trampoline.c ^
   ..\third_party\minhook\hde\hde64.c || exit /b 1

cl /nologo /c /O2 /EHsc /MT /std:c++20 /W4 /WX /DWIN32_LEAN_AND_MEAN /DNOMINMAX ^
   ..\src\pose_engine.cpp ^
   ..\src\emote_runtime.cpp ^
   ..\src\wheel_hud.cpp ^
   ..\src\addon_main.cpp || exit /b 1

link /nologo /DLL /OUT:VIEmotes.asi ^
   pose_engine.obj emote_runtime.obj wheel_hud.obj addon_main.obj ^
   buffer.obj hook.obj trampoline.obj hde64.obj ^
   ViceHook.lib user32.lib || exit /b 1

echo BUILD OK: VIEmotes.asi
