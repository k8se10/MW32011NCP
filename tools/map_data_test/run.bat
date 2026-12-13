@echo off
cd /d "%~dp0"
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul
cl /nologo /EHsc /O2 /std:c++17 /D_CRT_SECURE_NO_WARNINGS test.cpp ..\..\proxy_d3d9\src\map_data_x64.cpp /Fe:map_data_test.exe && .\map_data_test.exe
