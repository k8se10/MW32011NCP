@echo off
rem Builds hello_ncp.dll (x64). Run from an x64 Developer Command Prompt.
cl /nologo /O2 /LD /I"..\..\include" hello_ncp.c /Fe:hello_ncp.dll /link /DEBUG
