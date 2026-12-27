@call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul 2>nul
cd /d "%~dp0"
cl /nologo /std:c++20 /EHa /O2 /W4 /WX /permissive- /utf-8 /MT /LD /I..\..\third_party\vise\sdk\include /Fevi-emotes-pose.asi ..\src\plugin.cpp /link /NOLOGO user32.lib
