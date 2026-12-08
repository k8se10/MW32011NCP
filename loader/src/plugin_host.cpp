// Plugin API host (2026-12-08; moved here from proxy_d3d9/src/plugin_loader.cpp when the loader split from the core).
// Same API v1 contract as before -- see mw3ncp_plugin_api.h and PLUGIN_API.md. The loader has its own MinHook
// instance for InstallHook/RemoveHook; the core mod keeps its own for its hooks (they never target the same function).

#include <windows.h>
#include <cstdio>
#include <cstring>

#include "loader_common.h"
#include "MinHook.h"

namespace ncp_loader {
namespace {

constexpr int kMaxPlugins = 32;
HMODULE g_plugins[kMaxPlugins] = {};
MW3NCP_PluginShutdownFn g_shutdownFns[kMaxPlugins] = {};
int g_pluginCount = 0;

// Modules receiving the Direct3DCreate9 events: the core plus every loaded plugin.
constexpr int kMaxEventModules = kMaxPlugins + 1;
MW3NCP_OnBeforeDirect3DCreate9Fn g_beforeFns[kMaxEventModules] = {};
MW3NCP_OnDirect3DCreate9Fn g_afterFns[kMaxEventModules] = {};
int g_eventModuleCount = 0;

// Greenlit plugins: load even with [Plugins] Enabled=0 (first-party, shipped in the release zip).
constexpr const char* kTrustedPluginFilenames[] = { "mw32011nsp_security.dll" };
constexpr const char* kCorePluginFilename = "mw32011ncp.dll"; // loaded by loader_main.cpp, not as an API plugin

bool IsTrusted(const char* filename)
{
    for (const char* t : kTrustedPluginFilenames) {
        if (_stricmp(filename, t) == 0) return true;
    }
    return false;
}

int Api_InstallHook(void* target, void* detour, void** outOriginal)
{
    if (!target || !detour) return 0;
    MH_STATUS s = MH_CreateHook(target, detour, outOriginal);
    if (s != MH_OK) {
        Log("[plugin-api] InstallHook(%p) failed: MH_CreateHook = %d", target, static_cast<int>(s));
        return 0;
    }
    s = MH_EnableHook(target);
    if (s != MH_OK) {
        Log("[plugin-api] InstallHook(%p) failed: MH_EnableHook = %d", target, static_cast<int>(s));
        MH_RemoveHook(target);
        return 0;
    }
    return 1;
}

int Api_RemoveHook(void* target)
{
    if (!target) return 0;
    MH_DisableHook(target);
    return MH_RemoveHook(target) == MH_OK ? 1 : 0;
}

int Api_ReadMemory(const void* addr, void* out, unsigned long size)
{
    if (!addr || !out || size == 0) return 0;
    __try {
        memcpy(out, addr, size);
        return 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

int Api_WriteMemory(void* addr, const void* buffer, unsigned long size)
{
    if (!addr || !buffer || size == 0) return 0;
    __try {
        memcpy(addr, buffer, size);
        return 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

void Api_Log(const char* msg)
{
    if (!msg) return;
    if (g_core.log) g_core.log(msg); // keeps plugin lines in proxy_d3d9.log beside the core's, as before the split
    else Log("%s", msg);
}

void* Api_GetGameWindow() { return FindGameWindow(); }
void* Api_GetGameModuleBase() { return reinterpret_cast<void*>(GetModuleHandleA(nullptr)); }

void Api_SetTextGlyphColorOverride(MW3NCP_ColorOverrideFn callback)
{
    if (g_core.setTextGlyphColorOverride) g_core.setTextGlyphColorOverride(callback); // the core draws all text
}

MW3NCP_PluginAPI g_api = {
    MW3NCP_PLUGIN_API_VERSION,
    &Api_InstallHook,
    &Api_RemoveHook,
    &Api_ReadMemory,
    &Api_WriteMemory,
    &Api_Log,
    &Api_GetGameWindow,
    &Api_GetGameModuleBase,
    &Api_SetTextGlyphColorOverride,
};

void TryLoadOnePlugin(const char* fullPath)
{
    HMODULE h = LoadLibraryExA(fullPath, nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!h) {
        Log("[plugin-loader] LoadLibrary failed for \"%s\" (err=%lu)", fullPath, GetLastError());
        return;
    }
    auto init = reinterpret_cast<MW3NCP_PluginInitFn>(GetProcAddress(h, "MW3NCP_PluginInit"));
    if (!init) {
        Log("[plugin-loader] \"%s\" exports no MW3NCP_PluginInit -- not a plugin, unloading", fullPath);
        FreeLibrary(h);
        return;
    }
    Log("[plugin-loader] \"%s\" loaded, calling MW3NCP_PluginInit (host apiVersion=%u)", fullPath, MW3NCP_PLUGIN_API_VERSION);
    if (!init(&g_api)) {
        Log("[plugin-loader] \"%s\" rejected the host API -- unloading", fullPath);
        FreeLibrary(h);
        return;
    }
    RegisterEventModule(h);
    if (g_pluginCount >= kMaxPlugins) {
        Log("[plugin-loader] \"%s\" initialized, but %d plugins are already tracked -- no shutdown call", fullPath, kMaxPlugins);
        return;
    }
    g_plugins[g_pluginCount] = h;
    g_shutdownFns[g_pluginCount] = reinterpret_cast<MW3NCP_PluginShutdownFn>(GetProcAddress(h, "MW3NCP_PluginShutdown"));
    ++g_pluginCount;
    Log("[plugin-loader] \"%s\" initialized", fullPath);
}

} // namespace

void RegisterEventModule(HMODULE module)
{
    if (!module || g_eventModuleCount >= kMaxEventModules) return;
    g_beforeFns[g_eventModuleCount] = reinterpret_cast<MW3NCP_OnBeforeDirect3DCreate9Fn>(
        GetProcAddress(module, "MW3NCP_OnBeforeDirect3DCreate9"));
    g_afterFns[g_eventModuleCount] = reinterpret_cast<MW3NCP_OnDirect3DCreate9Fn>(
        GetProcAddress(module, "MW3NCP_OnDirect3DCreate9"));
    if (g_beforeFns[g_eventModuleCount] || g_afterFns[g_eventModuleCount]) ++g_eventModuleCount;
}

void RaiseBeforeDirect3DCreate9()
{
    for (int i = 0; i < g_eventModuleCount; ++i) {
        if (g_beforeFns[i]) g_beforeFns[i]();
    }
}

void RaiseDirect3DCreate9(void* d3d9, int isEx)
{
    for (int i = 0; i < g_eventModuleCount; ++i) {
        if (g_afterFns[i]) g_afterFns[i](d3d9, isEx);
    }
}

void LoadPlugins()
{
    char configPath[MAX_PATH];
    sprintf_s(configPath, "%smw3ncp_config.ini", GameDir());
    const bool enabled = GetPrivateProfileIntA("Plugins", "Enabled", 0, configPath) != 0;

    char pattern[MAX_PATH];
    sprintf_s(pattern, "%splugins\\*.dll", GameDir());
    WIN32_FIND_DATAA fd = {};
    HANDLE find = FindFirstFileA(pattern, &fd);
    if (find == INVALID_HANDLE_VALUE) {
        Log("[plugin-loader] no plugins folder or no .dll files in it");
        return;
    }
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        if (_stricmp(fd.cFileName, kCorePluginFilename) == 0) continue;
        const bool trusted = IsTrusted(fd.cFileName);
        if (!trusted && !enabled) continue;
        if (trusted) Log("[plugin-loader] \"%s\" is greenlit -- loading regardless of [Plugins] Enabled (%d)", fd.cFileName, enabled ? 1 : 0);
        char fullPath[MAX_PATH];
        sprintf_s(fullPath, "%splugins\\%s", GameDir(), fd.cFileName);
        TryLoadOnePlugin(fullPath);
    } while (FindNextFileA(find, &fd));
    FindClose(find);
    Log("[plugin-loader] done -- %d plugin(s) loaded", g_pluginCount);
}

void UnloadPlugins()
{
    for (int i = 0; i < g_pluginCount; ++i) {
        if (g_shutdownFns[i]) g_shutdownFns[i]();
    }
    Api_SetTextGlyphColorOverride(nullptr);
}

} // namespace ncp_loader
