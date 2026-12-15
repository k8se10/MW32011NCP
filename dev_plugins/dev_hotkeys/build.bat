@echo off
rem Builds dev_hotkeys.dll (x64, dev-only). Run from an x64 Developer Command Prompt.
rem Copy the result to <game>\plugins\ and set [Plugins] Enabled=1 -- never ship this.
cl /nologo /O2 /LD /I"..\..\plugin_api\include" dev_hotkeys.c /Fe:dev_hotkeys.dll /link /DEBUG user32.lib
