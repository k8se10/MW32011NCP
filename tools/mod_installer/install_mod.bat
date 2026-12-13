@echo off
rem Drag a mod folder or .zip onto this file to install it.
if "%~1"=="" (echo Drag a mod folder or .zip onto this file.& pause & exit /b 1)
python "%~dp0ncp_mod.py" install "%~1"
pause
