@echo off
rem Builds tools\plugin_harness\harness.exe (x64). Run from an x64 Developer Command Prompt.
cd /d "%~dp0"
cl /nologo /EHsc /O2 /W3 /I"..\..\plugin_api\include" harness.cpp /Fe:harness.exe user32.lib
