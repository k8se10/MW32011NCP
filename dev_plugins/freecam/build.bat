@echo off
rem Builds freecam.dll (x64, dev-only). Run from an x64 Developer Command Prompt.
rem Copy the result to <game>\plugins\ and set [Plugins] Enabled=1 -- never ship this.
cl /nologo /O2 /LD /I"..\..\plugin_api\include" freecam.c /Fe:freecam.dll /link /DEBUG user32.lib
