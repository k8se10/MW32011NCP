// MW32011NCP loader -- ships as d3d9.dll beside iw5sp.exe/iw5mp.exe (x64 only). Added 2026-12-08.
//
// ARCHITECTURE. The game imports d3d9.dll, and Windows loads it from the exe's own folder first, so this DLL gets
// code execution at startup. It is deliberately thin:
//   1. Finish any interrupted update install and clean up after a finished one (update_checker.cpp).
//   2. Load the core mod, plugins\mw32011ncp.dll (controller support, visual enhancements, overlay -- the old
//      monolithic d3d9.dll minus this file's jobs), and ask it which real d3d9 to forward to
//      (NcpCore_LoadRealD3D9: DXVK when GraphicsApi=Vulkan is allowed, else the system one). Without the core, the
//      system d3d9.dll is used, so the game still runs.
//   3. Forward every d3d9 export to that real module (forward_stubs_x64.asm), except Direct3DCreate9, which raises
//      the MW3NCP_OnBeforeDirect3DCreate9 / MW3NCP_OnDirect3DCreate9 events around the real call (the core hooks
//      CreateDevice from there).
//   4. Host the plugin API (its own MinHook instance) and load plugins, including the netcode security plugin,
//      plugins\mw32011nsp_security.dll -- an independent peer of the core: each works with or without the other.
//   5. In the background, read the repo's versions.json: show this version's status (LTS, Archived...) in game and
//      offer a newer release (update_checker.cpp).
// The core and plugins are separate DLLs loaded from DllMain, as the monolithic DLL already loaded DXVK from its own
// DllMain. The frozen x86 line is still a single monolithic d3d9.dll built from proxy_d3d9/.

#include <windows.h>
#include <cstdio>
#include <cstdarg>
#include <share.h>
#include <cstring>

#include "loader_common.h"
#include "restart_game.h"
#include "ncp_version.h"
#include "second_copy.h"
#include "MinHook.h"

struct IDirect3D9;

// Resolved real exports, read by forward_stubs_x64.asm (EXTERN g_real_X:QWORD) -- extern "C", file scope, so the
// assembler's undecorated names match (an anonymous namespace here was a real link failure once, 2026-09-03).
extern "C" {
void* g_real_D3DPERF_BeginEvent = nullptr;
void* g_real_D3DPERF_EndEvent = nullptr;
void* g_real_D3DPERF_GetStatus = nullptr;
void* g_real_D3DPERF_QueryRepeatFrame = nullptr;
void* g_real_D3DPERF_SetMarker = nullptr;
void* g_real_D3DPERF_SetOptions = nullptr;
void* g_real_D3DPERF_SetRegion = nullptr;
void* g_real_DebugSetLevel = nullptr;
void* g_real_DebugSetMute = nullptr;
void* g_real_Direct3D9EnableMaximizedWindowedModeShim = nullptr;
void* g_real_Direct3DCreate9Ex = nullptr;
void* g_real_Direct3DCreate9On12 = nullptr;
void* g_real_Direct3DCreate9On12Ex = nullptr;
void* g_real_Direct3DShaderValidatorCreate9 = nullptr;
void* g_real_PSGPError = nullptr;
void* g_real_PSGPSampleTexture = nullptr;

// Fallbacks for an export the loaded d3d9 doesn't have (possible with a third-party DXVK build), so the forwarder
// never jumps to address 0.
INT_PTR WINAPI MissingD3D9ExportReturnZero() { return 0; }
long WINAPI MissingDirect3DCreate9Ex(UINT, void** out) { if (out) *out = nullptr; return static_cast<long>(0x8876086AL); }
long WINAPI MissingDirect3DCreate9On12Ex(UINT, void*, UINT, void** out) { if (out) *out = nullptr; return static_cast<long>(0x8876086AL); }
} // extern "C"

namespace ncp_loader {

CoreExports g_core = {};

namespace {

CRITICAL_SECTION g_logLock;
FILE* g_logFile = nullptr;
char g_gameDir[MAX_PATH] = {};
HMODULE g_realD3D9 = nullptr;
typedef IDirect3D9* (WINAPI* Direct3DCreate9_t)(UINT);
Direct3DCreate9_t g_realDirect3DCreate9 = nullptr;

// Bump with the core's kNcpCoreInterfaceVersion (proxy_d3d9/src/dllmain.cpp) when the NcpCore_* contract changes.
constexpr int kExpectedCoreInterfaceVersion = 1;

void InitGameDir()
{
    GetModuleFileNameA(nullptr, g_gameDir, MAX_PATH);
    char* slash = strrchr(g_gameDir, '\\');
    if (slash) slash[1] = '\0';
}

void LoadCore()
{
    char configPath[MAX_PATH];
    sprintf_s(configPath, "%smw3ncp_config.ini", g_gameDir);
    // Default 1 -- unchanged behavior for everyone who's never touched this key. Added 2026-12-12
    // (direct instruction: "add config toggles for our internal secured plugins individually so
    // people can use nsp without ncp on and vice versa", then "ncp itself has to be toggleable with
    // that too" -- same [Plugins] section as the greenlit-plugin toggles below, not a separate
    // [General] key, since this is the other half of the identical ask) so a player can run just
    // the netcode security plugin (see plugin_host.cpp's own matching NetcodeSecurityEnabled key)
    // on an otherwise-vanilla game, with no controller/visual-enhancement core mod running at all --
    // "so people can use security if they want vanilla." NCP and NSP are already independent peers
    // at the code level (loader_main.cpp's own header comment, "each works with or without the
    // other") -- this just exposes that as a real config switch instead of "delete the DLL
    // yourself." Read directly here, in the loader, since the core mod that would normally parse
    // this file hasn't loaded yet (that's the whole point of the switch).
    if (GetPrivateProfileIntA("Plugins", "NcpCoreEnabled", 1, configPath) == 0) {
        Log("core mod disabled via [Plugins] NcpCoreEnabled=0 in mw3ncp_config.ini -- running without it "
            "(system d3d9, plugins only)");
        return;
    }

    char path[MAX_PATH];
    sprintf_s(path, "%splugins\\mw32011ncp.dll", g_gameDir);
    if (GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES) {
        Log("core mod not found (%s) -- running without it (system d3d9, plugins only)", path);
        return;
    }
    HMODULE h = LoadLibraryExA(path, nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!h) {
        Log("LoadLibrary failed for the core mod (err=%lu) -- running without it", GetLastError());
        return;
    }
    auto ifaceVersion = reinterpret_cast<int (*)()>(GetProcAddress(h, "NcpCore_InterfaceVersion"));
    const int v = ifaceVersion ? ifaceVersion() : 0;
    if (v != kExpectedCoreInterfaceVersion) {
        // A core built for a different loader. Its hooks are already installed (they run from its DllMain), so it
        // stays loaded, but nothing else of it is used; the update checker repairs a mismatched pair.
        Log("core mod interface version %d, this loader expects %d -- core left inert (reinstall the release zip)",
            v, kExpectedCoreInterfaceVersion);
        return;
    }
    g_core.module = h;
    g_core.log = reinterpret_cast<void (*)(const char*)>(GetProcAddress(h, "NcpCore_Log"));
    g_core.getGameWindow = reinterpret_cast<void* (*)()>(GetProcAddress(h, "NcpCore_GetGameWindow"));
    g_core.setTextGlyphColorOverride = reinterpret_cast<void (*)(MW3NCP_ColorOverrideFn)>(
        GetProcAddress(h, "NcpCore_SetTextGlyphColorOverride"));
    g_core.modalShow = reinterpret_cast<void (*)(int, const char*, unsigned)>(GetProcAddress(h, "NcpCore_ModalShow"));
    g_core.modalUpdate = reinterpret_cast<int (*)(int, const char*, unsigned)>(GetProcAddress(h, "NcpCore_ModalUpdate"));
    g_core.modalClose = reinterpret_cast<void (*)(int)>(GetProcAddress(h, "NcpCore_ModalClose"));
    g_core.modalTakeChoice = reinterpret_cast<int (*)(int)>(GetProcAddress(h, "NcpCore_ModalTakeChoice"));
    g_core.modalIsShownOrQueued = reinterpret_cast<int (*)(int)>(GetProcAddress(h, "NcpCore_ModalIsShownOrQueued"));
    g_core.atMainMenu = reinterpret_cast<int (*)()>(GetProcAddress(h, "NcpCore_AtMainMenu"));
    g_core.setVersionStatus = reinterpret_cast<void (*)(const char*)>(GetProcAddress(h, "NcpCore_SetVersionStatus"));
    g_core.getCoreApi = reinterpret_cast<const MW3NCP_CoreAPI* (*)()>(GetProcAddress(h, "NcpCore_GetCoreApi"));
    RegisterEventModule(h);

    auto coreVersion = reinterpret_cast<const char* (*)()>(GetProcAddress(h, "NcpCore_GetVersion"));
    Log("core mod loaded (version %s)", coreVersion ? coreVersion() : "?");

    auto loadReal = reinterpret_cast<HMODULE (*)()>(GetProcAddress(h, "NcpCore_LoadRealD3D9"));
    if (loadReal) g_realD3D9 = loadReal();
    if (!g_realD3D9) Log("core mod did not provide a real d3d9 -- falling back to the system one");
}

void LoadSystemD3D9()
{
    char path[MAX_PATH];
    UINT n = GetSystemDirectoryA(path, MAX_PATH);
    if (n == 0 || n >= MAX_PATH - 12) return;
    strcat_s(path, "\\d3d9.dll");
    g_realD3D9 = LoadLibraryA(path);
    Log("system d3d9 %s (%s)", g_realD3D9 ? "loaded" : "FAILED to load", path);
}

bool ResolveRealExports()
{
    struct Entry { const char* name; void** slot; };
    Entry entries[] = {
        { "D3DPERF_BeginEvent", &g_real_D3DPERF_BeginEvent },
        { "D3DPERF_EndEvent", &g_real_D3DPERF_EndEvent },
        { "D3DPERF_GetStatus", &g_real_D3DPERF_GetStatus },
        { "D3DPERF_QueryRepeatFrame", &g_real_D3DPERF_QueryRepeatFrame },
        { "D3DPERF_SetMarker", &g_real_D3DPERF_SetMarker },
        { "D3DPERF_SetOptions", &g_real_D3DPERF_SetOptions },
        { "D3DPERF_SetRegion", &g_real_D3DPERF_SetRegion },
        { "DebugSetLevel", &g_real_DebugSetLevel },
        { "DebugSetMute", &g_real_DebugSetMute },
        { "Direct3D9EnableMaximizedWindowedModeShim", &g_real_Direct3D9EnableMaximizedWindowedModeShim },
        { "Direct3DCreate9Ex", &g_real_Direct3DCreate9Ex },
        { "Direct3DCreate9On12", &g_real_Direct3DCreate9On12 },
        { "Direct3DCreate9On12Ex", &g_real_Direct3DCreate9On12Ex },
        { "Direct3DShaderValidatorCreate9", &g_real_Direct3DShaderValidatorCreate9 },
        { "PSGPError", &g_real_PSGPError },
        { "PSGPSampleTexture", &g_real_PSGPSampleTexture },
    };
    for (auto& e : entries) {
        *e.slot = reinterpret_cast<void*>(GetProcAddress(g_realD3D9, e.name));
        if (*e.slot) continue;
        Log("WARNING: real d3d9 has no export '%s' -- callers get a 'not available' stub", e.name);
        if (e.slot == &g_real_Direct3DCreate9Ex) *e.slot = reinterpret_cast<void*>(&MissingDirect3DCreate9Ex);
        else if (e.slot == &g_real_Direct3DCreate9On12Ex) *e.slot = reinterpret_cast<void*>(&MissingDirect3DCreate9On12Ex);
        else *e.slot = reinterpret_cast<void*>(&MissingD3D9ExportReturnZero);
    }
    g_realDirect3DCreate9 = reinterpret_cast<Direct3DCreate9_t>(GetProcAddress(g_realD3D9, "Direct3DCreate9"));
    if (!g_realDirect3DCreate9) {
        Log("FATAL: real d3d9 has no Direct3DCreate9 -- the game cannot start D3D9");
        return false;
    }
    return true;
}

} // namespace

void Log(const char* fmt, ...)
{
    char line[1024];
    va_list args;
    va_start(args, fmt);
    vsnprintf_s(line, sizeof(line), _TRUNCATE, fmt, args);
    va_end(args);
    EnterCriticalSection(&g_logLock);
    if (g_logFile) {
        SYSTEMTIME t;
        GetLocalTime(&t);
        fprintf(g_logFile, "[%02u:%02u:%02u.%03u] %s\n", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, line);
        fflush(g_logFile);
    }
    LeaveCriticalSection(&g_logLock);
}

const char* GameDir()
{
    return g_gameDir;
}

void* FindGameWindow()
{
    if (g_core.getGameWindow) {
        if (void* w = g_core.getGameWindow()) return w;
    }
    struct Search { DWORD pid; HWND found; } search = { GetCurrentProcessId(), nullptr };
    EnumWindows([](HWND hwnd, LPARAM lp) -> BOOL {
        auto* s = reinterpret_cast<Search*>(lp);
        DWORD pid = 0;
        GetWindowThreadProcessId(hwnd, &pid);
        if (pid != s->pid || !IsWindowVisible(hwnd) || GetWindow(hwnd, GW_OWNER)) return TRUE;
        s->found = hwnd;
        return FALSE;
    }, reinterpret_cast<LPARAM>(&search));
    return search.found;
}

} // namespace ncp_loader

using namespace ncp_loader;

extern "C" __declspec(dllexport) IDirect3D9* WINAPI Direct3DCreate9(UINT SDKVersion)
{
    RaiseBeforeDirect3DCreate9();
    if (!g_realDirect3DCreate9) return nullptr;
    IDirect3D9* real = g_realDirect3DCreate9(SDKVersion);
    if (real) RaiseDirect3DCreate9(real, 0);
    return real;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID reserved)
{
    switch (reason) {
    case DLL_PROCESS_ATTACH: {
        DisableThreadLibraryCalls(hModule);
        InitializeCriticalSection(&g_logLock);
        restart_game::WaitForPrevious(); // opened again by itself: the old game goes first, and with it its hold on every file
        InitGameDir();
        char logPath[MAX_PATH];
        sprintf_s(logPath, "%sncp_loader%s.log", g_gameDir, SecondCopy::Tag());
        g_logFile = _fsopen(logPath, "w", _SH_DENYWR);
        Log("MW32011NCP loader %s starting (%s)", kModVersionString, g_gameDir);

        if (!SecondCopy::IsSecond()) { FinishPendingUpdateWork(); PrepareAddons(); }
        LoadCore();
        PublishCachedVersionStatus();
        if (!g_realD3D9) LoadSystemD3D9();
        if (!g_realD3D9 || !ResolveRealExports()) return FALSE;

        MH_STATUS mh = MH_Initialize();
        if (mh != MH_OK && mh != MH_ERROR_ALREADY_INITIALIZED) Log("MH_Initialize failed (%d) -- plugin hooks will fail", mh);
        LoadPlugins();
        if (!SecondCopy::IsSecond()) StartUpdateChecker();
        break;
    }
    case DLL_PROCESS_DETACH:
        if (!SecondCopy::IsSecond()) StartEndedNormally(); // a crash does not come through here
        if (reserved) break; // process exit: other threads are already gone, skip cleanup
        UnloadPlugins();
        break;
    }
    return TRUE;
}
