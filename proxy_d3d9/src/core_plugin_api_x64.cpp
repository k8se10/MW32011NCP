// Core API for plugins (plugin API v2, 2026-12-11) -- x64 only. The NCP-level half of the plugin API: config, live
// controller/game state, input, UI and events. The contract is plugin_api/include/mw3ncp_core_api.h and
// plugin_api/docs/core-api.md. The loader (d3d9.dll) hands the table to plugins through api->GetCoreApi(), which calls
// the NcpCore_GetCoreApi export at the bottom of this file. Everything that needs the hook file's internals goes
// through the small NcpBridge_* functions defined at the end of analog_input_hooks_x64.cpp.

#include <windows.h>
#include <cstdio>
#include <cstring>
#include "mw3ncp_core_api.h"
#include "mod_config.h"
#include "ncp_version.h"
#include "controller_input.h"
#include "game_exe_detect.h"
#include "overlay_hud.h"

extern "C" HWND GetGameWindow();                 // d3d9_hook.cpp
extern "C" bool IsMenuActiveX64_Exported();      // analog_input_hooks_x64.cpp
extern "C" int NcpBridge_IsGameplayPaused();     // analog_input_hooks_x64.cpp
extern "C" int NcpBridge_IsInSurvival();
extern "C" int NcpBridge_DispatchBind(int caseNumber);
extern "C" void* NcpBridge_GetAddress(const char* name);
extern void LogFromController(const char* msg);  // dllmain.cpp

namespace {

constexpr int kMaxCallbacks = 16;
MW3NCP_FrameCallback g_frameCallbacks[kMaxCallbacks] = {};
MW3NCP_GscNotifyCallback g_gscCallbacks[kMaxCallbacks] = {};
volatile LONG g_frameCallbackCount = 0; // slots in use (non-null), so the hot paths skip the loop when empty
volatile LONG g_gscCallbackCount = 0;
SRWLOCK g_callbackLock = SRWLOCK_INIT;

template <typename Fn>
int AddCallback(Fn* table, volatile LONG* count, Fn callback)
{
    if (!callback) return 0;
    int result = 0;
    AcquireSRWLockExclusive(&g_callbackLock);
    bool duplicate = false;
    int freeSlot = -1;
    for (int i = 0; i < kMaxCallbacks; ++i) {
        if (table[i] == callback) duplicate = true;
        else if (!table[i] && freeSlot < 0) freeSlot = i;
    }
    if (!duplicate && freeSlot >= 0) {
        table[freeSlot] = callback;
        InterlockedIncrement(count);
        result = 1;
    }
    ReleaseSRWLockExclusive(&g_callbackLock);
    return result;
}

template <typename Fn>
int RemoveCallback(Fn* table, volatile LONG* count, Fn callback)
{
    if (!callback) return 0;
    int result = 0;
    AcquireSRWLockExclusive(&g_callbackLock);
    for (int i = 0; i < kMaxCallbacks; ++i) {
        if (table[i] == callback) {
            table[i] = nullptr;
            InterlockedDecrement(count);
            result = 1;
            break;
        }
    }
    ReleaseSRWLockExclusive(&g_callbackLock);
    return result;
}

// ---- identity ----
const char* Core_GetVersion() { return kModVersionString; }
int Core_IsReleaseBuild() { return kIsReleaseBuild ? 1 : 0; }
int Core_GetGameExecutable()
{
    switch (GetDetectedGameExecutable()) {
        case GameExecutable::SP: return MW3NCP_GAME_SP;
        case GameExecutable::MP: return MW3NCP_GAME_MP;
        default: return MW3NCP_GAME_UNKNOWN;
    }
}

// ---- config ----
bool ConfigPath(char* out, size_t outSize)
{
    if (!GetModuleFileNameA(nullptr, out, static_cast<DWORD>(outSize))) return false; // this EXE's own directory
    char* lastSlash = strrchr(out, '\\');
    if (lastSlash) *(lastSlash + 1) = '\0';
    strcat_s(out, outSize, "mw3ncp_config.ini");
    return true;
}

int Core_ConfigGetInt(const char* section, const char* key, int defaultValue)
{
    char path[MAX_PATH];
    if (!section || !key || !ConfigPath(path, sizeof(path))) return defaultValue;
    return static_cast<int>(GetPrivateProfileIntA(section, key, defaultValue, path));
}

unsigned long Core_ConfigGetString(const char* section, const char* key, const char* defaultValue, char* out,
                                   unsigned long outSize)
{
    if (!out || outSize == 0) return 0;
    out[0] = '\0';
    char path[MAX_PATH];
    if (!section || !key || !ConfigPath(path, sizeof(path))) {
        if (defaultValue) strncpy_s(out, outSize, defaultValue, _TRUNCATE);
        return static_cast<unsigned long>(strlen(out));
    }
    return GetPrivateProfileStringA(section, key, defaultValue ? defaultValue : "", out, outSize, path);
}

int Core_ConfigSetString(const char* section, const char* key, const char* value)
{
    char path[MAX_PATH];
    if (!section || !key || !ConfigPath(path, sizeof(path))) return 0;
    return WritePrivateProfileStringA(section, key, value, path) ? 1 : 0;
}

// ---- live state ----
int Core_GetControllerState(MW3NCP_ControllerState* out)
{
    if (!out) return 0;
    memset(out, 0, sizeof(*out));
    if (!Controller_IsConnected()) return 0;
    out->connected = 1;
    unsigned short buttons = 0;
    unsigned char lt = 0, rt = 0;
    if (Controller_GetRawButtonsAndTriggers(buttons, lt, rt)) {
        out->buttons = buttons;
        out->leftTrigger = lt;
        out->rightTrigger = rt;
    }
    Controller_GetLeftStick(out->leftX, out->leftY);
    Controller_GetRightStick(out->rightX, out->rightY);
    return 1;
}

int Core_IsMenuActive() { return IsMenuActiveX64_Exported() ? 1 : 0; }
int Core_IsGameplayPaused() { return NcpBridge_IsGameplayPaused(); }
int Core_IsInSurvivalMode() { return NcpBridge_IsInSurvival(); }

// ---- input ----
int Core_SendKey(unsigned int virtualKey, int down)
{
    HWND hwnd = GetGameWindow();
    if (!hwnd || virtualKey == 0 || virtualKey > 0xFF) return 0;
    const UINT scan = MapVirtualKeyA(virtualKey, MAPVK_VK_TO_VSC);
    const LPARAM downLParam = 0x00000001 | (static_cast<LPARAM>(scan) << 16);
    const LPARAM upLParam = 0xC0000001 | (static_cast<LPARAM>(scan) << 16);
    return PostMessageA(hwnd, down ? WM_KEYDOWN : WM_KEYUP, virtualKey, down ? downLParam : upLParam) ? 1 : 0;
}

int Core_DispatchBind(int caseNumber) { return NcpBridge_DispatchBind(caseNumber); }

// ---- UI ----
void Core_ShowToast(const char* text, unsigned long durationMs)
{
    if (!text) return;
    ShowOverlayMessage(text, durationMs ? durationMs : 4000);
}
void Core_ModalShow(int tag, const char* text, unsigned int flags) { if (text) ShowTaggedModal(tag, text, flags); }
int Core_ModalUpdate(int tag, const char* text, unsigned int flags) { return text && UpdateTaggedModal(tag, text, flags) ? 1 : 0; }
void Core_ModalClose(int tag) { CloseTaggedModal(tag); }
int Core_ModalTakeChoice(int tag) { return static_cast<int>(TakeTaggedModalChoice(tag)); }

// ---- events ----
int Core_AddFrameCallback(MW3NCP_FrameCallback cb) { return AddCallback(g_frameCallbacks, &g_frameCallbackCount, cb); }
int Core_RemoveFrameCallback(MW3NCP_FrameCallback cb) { return RemoveCallback(g_frameCallbacks, &g_frameCallbackCount, cb); }
int Core_AddGscNotifyCallback(MW3NCP_GscNotifyCallback cb) { return AddCallback(g_gscCallbacks, &g_gscCallbackCount, cb); }
int Core_RemoveGscNotifyCallback(MW3NCP_GscNotifyCallback cb) { return RemoveCallback(g_gscCallbacks, &g_gscCallbackCount, cb); }

void* Core_GetNcpAddress(const char* name) { return name ? NcpBridge_GetAddress(name) : nullptr; }

MW3NCP_CoreAPI g_coreApi = {
    MW3NCP_CORE_API_VERSION,
    static_cast<unsigned int>(sizeof(MW3NCP_CoreAPI)),
    &Core_GetVersion,
    &Core_IsReleaseBuild,
    &Core_GetGameExecutable,
    &Core_ConfigGetInt,
    &Core_ConfigGetString,
    &Core_ConfigSetString,
    &Core_GetControllerState,
    &Core_IsMenuActive,
    &Core_IsGameplayPaused,
    &Core_IsInSurvivalMode,
    &Core_SendKey,
    &Core_DispatchBind,
    &Core_ShowToast,
    &Core_ModalShow,
    &Core_ModalUpdate,
    &Core_ModalClose,
    &Core_ModalTakeChoice,
    &Core_AddFrameCallback,
    &Core_RemoveFrameCallback,
    &Core_AddGscNotifyCallback,
    &Core_RemoveGscNotifyCallback,
    &Core_GetNcpAddress,
};

} // namespace

extern "C" __declspec(dllexport) const MW3NCP_CoreAPI* NcpCore_GetCoreApi()
{
    return &g_coreApi;
}

// Raised from Hook_EndScene (overlay_hud.cpp), just before the game's real EndScene.
extern "C" void NcpPluginRaiseFrameX64(void* device)
{
    if (g_frameCallbackCount == 0) return;
    for (int i = 0; i < kMaxCallbacks; ++i) {
        MW3NCP_FrameCallback cb = g_frameCallbacks[i];
        if (!cb) continue;
        __try { cb(device); } __except (EXCEPTION_EXECUTE_HANDLER) {
            // A plugin that faults is removed so one bad plugin cannot take the frame down every frame.
            Core_RemoveFrameCallback(cb);
            LogFromController("[plugin-api] a frame callback faulted and was removed");
        }
    }
}

// Raised from Hook_VmNotify (analog_input_hooks_x64.cpp) for every notify whose name resolves.
extern "C" void NcpPluginRaiseGscNotifyX64(const char* name, unsigned int ownerId)
{
    if (g_gscCallbackCount == 0) return;
    for (int i = 0; i < kMaxCallbacks; ++i) {
        MW3NCP_GscNotifyCallback cb = g_gscCallbacks[i];
        if (!cb) continue;
        __try { cb(name, ownerId); } __except (EXCEPTION_EXECUTE_HANDLER) {
            Core_RemoveGscNotifyCallback(cb);
            LogFromController("[plugin-api] a GSC notify callback faulted and was removed");
        }
    }
}
