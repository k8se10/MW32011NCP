@echo off
rem Run from a 64-bit Visual Studio command prompt.
cd /d "%~dp0"
cl /nologo /std:c++20 /EHa /O2 /W4 /WX /permissive- /utf-8 /MT /LD /I..\..\third_party\vise\sdk\include /Fevi-emotes-pose.asi src\plugin.cpp /link /NOLOGO user32.lib
