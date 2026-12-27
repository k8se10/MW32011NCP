@echo off
rem Run from a 64-bit Visual Studio command prompt.
cd /d "%~dp0"
cl /nologo /O2 /MT /c minhook\src\buffer.c minhook\src\hook.c minhook\src\trampoline.c minhook\src\hde\hde64.c
cl /nologo /std:c++20 /EHsc /O2 /W4 /MT /LD /Fevi-miku-fx.asi plugin.cpp buffer.obj hook.obj trampoline.obj hde64.obj user32.lib /link /NOLOGO
