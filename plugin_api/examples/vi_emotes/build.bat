@echo off
rem Builds vi_emotes.dll (x64). Run from an x64 Developer Command Prompt, then copy it to <game>\plugins\ and set
rem [Plugins] Enabled=1.
cl /nologo /std:c++17 /EHsc /O2 /MT /W3 /LD /I"..\..\include" /I"..\common" vi_emotes.cpp /Fe:vi_emotes.dll /link /DEBUG user32.lib gdi32.lib ole32.lib winhttp.lib bcrypt.lib xaudio2.lib windowscodecs.lib
