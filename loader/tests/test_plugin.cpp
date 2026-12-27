// A plugin for loader/tests/addon_test.cpp: hooks the test program's TestTarget and adds ADD to what it returns.
#include <windows.h>
#include "mw3ncp_plugin_api.h"
static int (*g_original)(int);
static int Detour(int a) { return g_original(a) + ADD; }
extern "C" __declspec(dllexport) int MW3NCP_PluginInit(const MW3NCP_PluginAPI* api)
{
    void* target = reinterpret_cast<void*>(GetProcAddress(static_cast<HMODULE>(api->GetGameModuleBase()), "TestTarget"));
    return api->apiVersion >= 3 && api->InstallHook(target, reinterpret_cast<void*>(&Detour), reinterpret_cast<void**>(&g_original));
}
