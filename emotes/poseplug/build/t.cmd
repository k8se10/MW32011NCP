@call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
cd /d "%~dp0"
cl /nologo /std:c++20 /EHsc /O2 /W4 /WX /D_CRT_SECURE_NO_WARNINGS /Fetest_core.exe ..\test\test_core.cpp || exit /b 1
cl /nologo /std:c++20 /EHsc /O2 /W4 /WX /D_CRT_SECURE_NO_WARNINGS /Fetest_v3.exe ..\test\test_v3.cpp || exit /b 1
cl /nologo /std:c++20 /EHsc /O2 /W4 /WX /D_CRT_SECURE_NO_WARNINGS /Fetest_v4.exe ..\test\test_v4.cpp || exit /b 1
