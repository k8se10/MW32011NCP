@echo off
rem Builds and runs the tests that need no game. Run from anywhere.
setlocal
set ROOT=%~dp0..
set OUT=%TEMP%\ncp_offline_tests
if not exist "%OUT%" mkdir "%OUT%"
if not defined VCINSTALLDIR call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul
cd /d "%OUT%"
set CL_FLAGS=/nologo /EHsc /std:c++17 /O2 /Zi /D_CRT_SECURE_NO_WARNINGS

cl %CL_FLAGS% "%ROOT%\security\tests\firewall_logic_test.cpp" /Fe:firewall_test.exe >nul || goto :fail
.\firewall_test.exe || goto :fail

cl %CL_FLAGS% /FI"%ROOT%\proxy_d3d9\src\ncp_safe_sprintf.h" "%ROOT%\proxy_d3d9\tests\texture_cache_test.cpp" "%ROOT%\proxy_d3d9\src\texture_upscale_cache.cpp" "%ROOT%\proxy_d3d9\src\texture_upscale_compress.cpp" "%ROOT%\proxy_d3d9\src\texture_upscale_iwi_writer.cpp" "%ROOT%\proxy_d3d9\src\texture_upscale_dxt_codec.cpp" /Fe:texture_cache_test.exe >build.log || goto :fail
.\texture_cache_test.exe || goto :fail

rem Its own folder: it makes a main\ and a texture_upscale_cache\ beside itself.
if not exist precache mkdir precache
cl %CL_FLAGS% /DNCP_PRECACHE_SETTLE_MS=1500 /FI"%ROOT%\proxy_d3d9\src\ncp_safe_sprintf.h" "%ROOT%\proxy_d3d9\tests\texture_precache_test.cpp" "%ROOT%\proxy_d3d9\src\texture_precache_orchestrator.cpp" "%ROOT%\proxy_d3d9\src\texture_upscale_worker.cpp" "%ROOT%\proxy_d3d9\src\texture_upscale_cache.cpp" "%ROOT%\proxy_d3d9\src\texture_upscale_compress.cpp" "%ROOT%\proxy_d3d9\src\texture_upscale_iwi_writer.cpp" "%ROOT%\proxy_d3d9\src\texture_upscale_dxt_codec.cpp" /Fe:precache\texture_precache_test.exe >build.log || goto :fail
.\precache\texture_precache_test.exe || goto :fail

cl %CL_FLAGS% /FI"%ROOT%\proxy_d3d9\src\ncp_safe_sprintf.h" "%ROOT%\proxy_d3d9\tests\config_overrides_test.cpp" "%ROOT%\proxy_d3d9\src\config_overrides.cpp" "%ROOT%\proxy_d3d9\src\mod_config.cpp" /Fe:config_overrides_test.exe >build.log || goto :fail
.\config_overrides_test.exe || goto :fail

cl %CL_FLAGS% /std:c++17 "%ROOT%\proxy_d3d9\tests\second_copy_test.cpp" /Fe:second_copy_test.exe >build.log || goto :fail
.\second_copy_test.exe || goto :fail

cl %CL_FLAGS% "%ROOT%\proxy_d3d9\tests\short_messages_test.cpp" /Fe:short_messages_test.exe >build.log || goto :fail
.\short_messages_test.exe || goto :fail

set MH=%ROOT%\proxy_d3d9\third_party\minhook
cl %CL_FLAGS% /FI"%ROOT%\proxy_d3d9\src\ncp_safe_sprintf.h" "%ROOT%\proxy_d3d9\tests\iwd_read_cache_test.cpp" "%MH%\src\buffer.c" "%MH%\src\hook.c" "%MH%\src\trampoline.c" "%MH%\src\hde\hde64.c" /Fe:iwd_cache_test.exe >build.log || goto :fail
.\iwd_cache_test.exe || goto :fail

cl %CL_FLAGS% /I"%MH%\include" "%ROOT%\loader\tests\hook_chain_test.cpp" "%MH%\src\buffer.c" "%MH%\src\hook.c" "%MH%\src\trampoline.c" "%MH%\src\hde\hde64.c" /Fe:hook_chain_test.exe >build.log || goto :fail
.\hook_chain_test.exe || goto :fail

cl %CL_FLAGS% "%ROOT%\proxy_d3d9\tests\image_pool_logic_test.cpp" /Fe:image_pool_logic_test.exe >nul || goto :fail
.\image_pool_logic_test.exe || goto :fail

cl %CL_FLAGS% "%ROOT%\proxy_d3d9\tests\rt_sunshadow_patch_test.cpp" "%ROOT%\proxy_d3d9\src\rt_sunshadow_patch.cpp" /Fe:rt_sunshadow_patch_test.exe >nul || goto :fail
.\rt_sunshadow_patch_test.exe || goto :fail

echo All offline tests passed.
exit /b 0
:fail
echo Offline tests FAILED. Build output: %OUT%
exit /b 1
