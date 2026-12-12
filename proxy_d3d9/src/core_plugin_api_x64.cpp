// Core API for plugins (plugin API v2, 2026-12-11) -- x64 only. The NCP-level half of the plugin API: config, live
// controller/game state, input, UI and events. The contract is plugin_api/include/mw3ncp_core_api.h and
// plugin_api/docs/core-api.md. The loader (d3d9.dll) hands the table to plugins through api->GetCoreApi(), which calls
// the NcpCore_GetCoreApi export at the bottom of this file. Everything that needs the hook file's internals goes
// through the small NcpBridge_* functions defined at the end of analog_input_hooks_x64.cpp.

#include <windows.h>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <intrin.h>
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

// Calls currently running, per slot. Removal waits for them, so a plugin's callback is never
// still running (or started again) after Remove/Unsubscribe has returned to another thread.
volatile LONG g_frameRunning[kMaxCallbacks] = {};
volatile LONG g_gscRunning[kMaxCallbacks] = {};
struct RunningScope { volatile LONG* slot; RunningScope* outer; };
thread_local RunningScope* t_running = nullptr; // slots this thread is inside, to allow self-removal

void WaitForSlot(volatile LONG* running)
{
    for (const RunningScope* s = t_running; s; s = s->outer) {
        if (s->slot == running) return; // removed from inside its own call: nothing to wait for
    }
    const DWORD start = GetTickCount();
    while (InterlockedCompareExchange(running, 0, 0) != 0) {
        if (GetTickCount() - start > 2000) { // never deadlock the game on a plugin that holds a callback open
            LogFromController("[plugin-api] a callback was still running 2 s after removal");
            return;
        }
        Sleep(0);
    }
}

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
int RemoveCallback(Fn* table, volatile LONG* count, volatile LONG* running, Fn callback)
{
    if (!callback) return 0;
    int result = 0;
    int slot = -1;
    AcquireSRWLockExclusive(&g_callbackLock);
    for (int i = 0; i < kMaxCallbacks; ++i) {
        if (table[i] == callback) {
            table[i] = nullptr;
            InterlockedDecrement(count);
            result = 1;
            slot = i;
            break;
        }
    }
    ReleaseSRWLockExclusive(&g_callbackLock);
    if (slot >= 0) WaitForSlot(&running[slot]);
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
int Core_RemoveFrameCallback(MW3NCP_FrameCallback cb) { return RemoveCallback(g_frameCallbacks, &g_frameCallbackCount, g_frameRunning, cb); }
int Core_AddGscNotifyCallback(MW3NCP_GscNotifyCallback cb) { return AddCallback(g_gscCallbacks, &g_gscCallbackCount, cb); }
int Core_RemoveGscNotifyCallback(MW3NCP_GscNotifyCallback cb) { return RemoveCallback(g_gscCallbacks, &g_gscCallbackCount, g_gscRunning, cb); }

void* Core_GetNcpAddress(const char* name) { return name ? NcpBridge_GetAddress(name) : nullptr; }

// ---- plugin intercommunication (v2) ----

// The immediate caller's own module file name, e.g. "my_plugin.dll" -- UNCHANGED_REFCOUNT so this never pins a
// plugin DLL in memory just by it publishing a message (GetModuleHandleExA's FROM_ADDRESS flag would otherwise
// bump the module's reference count, which this function must not do as a side effect of identifying the caller).
void ResolveCallerModuleName(void* returnAddress, char* out, size_t outSize)
{
    out[0] = '\0';
    HMODULE mod = nullptr;
    const DWORD flags = GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT;
    if (!GetModuleHandleExA(flags, reinterpret_cast<LPCSTR>(returnAddress), &mod) || !mod) return;
    char path[MAX_PATH];
    if (!GetModuleFileNameA(mod, path, sizeof(path))) return;
    const char* base = strrchr(path, '\\');
    strncpy_s(out, outSize, base ? base + 1 : path, _TRUNCATE);
}

constexpr int kMaxMsgSubs = 32;
constexpr unsigned int kMaxMessageSize = 4096;

struct MsgSub {
    char topic[64];
    MW3NCP_PluginMessageCallback cb;
};
MsgSub g_msgSubs[kMaxMsgSubs] = {};
SRWLOCK g_msgLock = SRWLOCK_INIT;
volatile LONG g_msgRunning[kMaxMsgSubs] = {};

int Core_PluginMessageSubscribe(const char* topic, MW3NCP_PluginMessageCallback cb)
{
    if (!topic || !topic[0] || !cb) return 0;
    int result = 0;
    AcquireSRWLockExclusive(&g_msgLock);
    bool duplicate = false;
    int freeSlot = -1;
    for (int i = 0; i < kMaxMsgSubs; ++i) {
        if (g_msgSubs[i].cb == cb && strcmp(g_msgSubs[i].topic, topic) == 0) duplicate = true;
        else if (!g_msgSubs[i].cb && freeSlot < 0) freeSlot = i;
    }
    if (!duplicate && freeSlot >= 0) {
        strncpy_s(g_msgSubs[freeSlot].topic, topic, _TRUNCATE);
        g_msgSubs[freeSlot].cb = cb;
        result = 1;
    }
    ReleaseSRWLockExclusive(&g_msgLock);
    return result;
}

int Core_PluginMessageUnsubscribe(const char* topic, MW3NCP_PluginMessageCallback cb)
{
    if (!topic || !cb) return 0;
    int result = 0;
    int slot = -1;
    AcquireSRWLockExclusive(&g_msgLock);
    for (int i = 0; i < kMaxMsgSubs; ++i) {
        if (g_msgSubs[i].cb == cb && strcmp(g_msgSubs[i].topic, topic) == 0) {
            g_msgSubs[i].cb = nullptr;
            g_msgSubs[i].topic[0] = '\0';
            result = 1;
            slot = i;
            break;
        }
    }
    ReleaseSRWLockExclusive(&g_msgLock);
    if (slot >= 0) WaitForSlot(&g_msgRunning[slot]);
    return result;
}

int Core_PluginMessagePublish(const char* topic, const void* data, unsigned int size)
{
    if (!topic || !topic[0] || size > kMaxMessageSize || (size && !data)) return 0;

    char sender[MAX_PATH];
    ResolveCallerModuleName(_ReturnAddress(), sender, sizeof(sender));

    // Snapshot the matching subscribers under the lock, then invoke them with it released -- a subscriber may
    // itself call Subscribe/Unsubscribe/Publish, which would deadlock on a non-reentrant lock held across the call.
    MW3NCP_PluginMessageCallback matched[kMaxMsgSubs];
    int matchedSlot[kMaxMsgSubs];
    int matchCount = 0;
    AcquireSRWLockExclusive(&g_msgLock);
    for (int i = 0; i < kMaxMsgSubs; ++i) {
        if (g_msgSubs[i].cb && (strcmp(g_msgSubs[i].topic, topic) == 0 || strcmp(g_msgSubs[i].topic, "*") == 0)) {
            matchedSlot[matchCount] = i;
            matched[matchCount++] = g_msgSubs[i].cb;
        }
    }
    ReleaseSRWLockExclusive(&g_msgLock);

    for (int i = 0; i < matchCount; ++i) {
        const int s = matchedSlot[i];
        InterlockedIncrement(&g_msgRunning[s]);
        if (g_msgSubs[s].cb != matched[i]) { // unsubscribed since the snapshot
            InterlockedDecrement(&g_msgRunning[s]);
            continue;
        }
        RunningScope scope = { &g_msgRunning[s], t_running };
        t_running = &scope;
        __try {
            matched[i](topic, data, size, sender);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            // Find this callback's own topic again (it may have moved slots) and remove every subscription of
            // its, same policy as a faulting frame/GSC callback: one bad plugin cannot take every publish down.
            AcquireSRWLockExclusive(&g_msgLock);
            for (int j = 0; j < kMaxMsgSubs; ++j) {
                if (g_msgSubs[j].cb == matched[i]) { g_msgSubs[j].cb = nullptr; g_msgSubs[j].topic[0] = '\0'; }
            }
            ReleaseSRWLockExclusive(&g_msgLock);
            LogFromController("[plugin-api] a plugin message subscriber faulted and was removed");
        }
        t_running = scope.outer;
        InterlockedDecrement(&g_msgRunning[s]);
    }
    return 1;
}

constexpr int kMaxBlobs = 32;
constexpr unsigned int kMaxBlobSize = 65536;

struct SharedBlob {
    char name[64];
    unsigned char* data;
    unsigned int size;
};
SharedBlob g_blobs[kMaxBlobs] = {};
SRWLOCK g_blobLock = SRWLOCK_INIT;

unsigned int Core_SharedBlobGet(const char* name, void* out, unsigned int outSize)
{
    if (!name || !name[0]) return 0;
    unsigned int realSize = 0;
    AcquireSRWLockExclusive(&g_blobLock);
    for (int i = 0; i < kMaxBlobs; ++i) {
        if (g_blobs[i].data && strcmp(g_blobs[i].name, name) == 0) {
            realSize = g_blobs[i].size;
            if (out && outSize) {
                memcpy(out, g_blobs[i].data, realSize < outSize ? realSize : outSize);
            }
            break;
        }
    }
    ReleaseSRWLockExclusive(&g_blobLock);
    return realSize;
}

int Core_SharedBlobSet(const char* name, const void* data, unsigned int size)
{
    if (!name || !name[0] || size > kMaxBlobSize || (size && !data)) return 0;
    int result = 0;
    AcquireSRWLockExclusive(&g_blobLock);
    int existing = -1, freeSlot = -1;
    for (int i = 0; i < kMaxBlobs; ++i) {
        if (g_blobs[i].data && strcmp(g_blobs[i].name, name) == 0) existing = i;
        else if (!g_blobs[i].data && freeSlot < 0) freeSlot = i;
    }
    if (size == 0) {
        // Delete: only a real success if the entry actually existed.
        if (existing >= 0) {
            free(g_blobs[existing].data);
            g_blobs[existing].data = nullptr;
            g_blobs[existing].size = 0;
            g_blobs[existing].name[0] = '\0';
            result = 1;
        }
    } else {
        int slot = existing >= 0 ? existing : freeSlot;
        if (slot >= 0) {
            unsigned char* buf = static_cast<unsigned char*>(malloc(size));
            if (buf) {
                memcpy(buf, data, size);
                free(g_blobs[slot].data);
                g_blobs[slot].data = buf;
                g_blobs[slot].size = size;
                strncpy_s(g_blobs[slot].name, name, _TRUNCATE);
                result = 1;
            }
        }
    }
    ReleaseSRWLockExclusive(&g_blobLock);
    return result;
}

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
    &Core_PluginMessageSubscribe,
    &Core_PluginMessageUnsubscribe,
    &Core_PluginMessagePublish,
    &Core_SharedBlobGet,
    &Core_SharedBlobSet,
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
        InterlockedIncrement(&g_frameRunning[i]); // before reading the slot, so removal cannot miss us
        MW3NCP_FrameCallback cb = g_frameCallbacks[i];
        if (cb) {
            RunningScope scope = { &g_frameRunning[i], t_running };
            t_running = &scope;
            __try { cb(device); } __except (EXCEPTION_EXECUTE_HANDLER) {
                // A plugin that faults is removed so one bad plugin cannot take the frame down every frame.
                Core_RemoveFrameCallback(cb);
                LogFromController("[plugin-api] a frame callback faulted and was removed");
            }
            t_running = scope.outer;
        }
        InterlockedDecrement(&g_frameRunning[i]);
    }
}

// Raised from Hook_VmNotify (analog_input_hooks_x64.cpp) for every notify whose name resolves.
extern "C" void NcpPluginRaiseGscNotifyX64(const char* name, unsigned int ownerId)
{
    if (g_gscCallbackCount == 0) return;
    for (int i = 0; i < kMaxCallbacks; ++i) {
        InterlockedIncrement(&g_gscRunning[i]);
        MW3NCP_GscNotifyCallback cb = g_gscCallbacks[i];
        if (cb) {
            RunningScope scope = { &g_gscRunning[i], t_running };
            t_running = &scope;
            __try { cb(name, ownerId); } __except (EXCEPTION_EXECUTE_HANDLER) {
                Core_RemoveGscNotifyCallback(cb);
                LogFromController("[plugin-api] a GSC notify callback faulted and was removed");
            }
            t_running = scope.outer;
        }
        InterlockedDecrement(&g_gscRunning[i]);
    }
}
