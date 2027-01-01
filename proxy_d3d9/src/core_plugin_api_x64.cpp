// Core API for plugins (plugin API v2, 2026-12-11) -- x64 only. The NCP-level half of the plugin API: config, live
// controller/game state, input, UI and events. The contract is plugin_api/include/mw3ncp_core_api.h and
// plugin_api/docs/core-api.md. The loader (d3d9.dll) hands the table to plugins through api->GetCoreApi(), which calls
// the NcpCore_GetCoreApi export at the bottom of this file. Everything that needs the hook file's internals goes
// through the small NcpBridge_* functions defined at the end of analog_input_hooks_x64.cpp.

#include <atomic>
#include <windows.h>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <intrin.h>
#include <map>
#include <memory>
#include <string>
#include <vector>
#include "mw3ncp_core_api.h"
#include "../../plugin_api/include/mw3ncp_nsp_events.h"
#include "mod_config.h"
#include "config_overrides.h"
#include "level_build_x64.h"
#include "ncp_version.h"
#include "controller_input.h"
#include "game_exe_detect.h"
#include "overlay_hud.h"
#include "rt_debug_x64.h" // RtCameraX64, RtGetEngineCameraX64
#include "map_data_x64.h"
#include "native_hook_iw5_x64.h"

extern "C" HWND GetGameWindow();                 // d3d9_hook.cpp
extern "C" void NcpSetPluginUiCaptureX64(int on); // d3d9_hook.cpp
extern "C" int NcpGetUiMouseX64(int* x, int* y, int* width, int* height, int* left, int* right, int* wheel);
extern "C" void RequestPluginSceneAccessX64();    // rt_ao_x64.cpp
extern "C" bool GetDustSceneCameraX64(RtCameraX64* out); // rt_ao_x64.cpp
extern "C" void NcpEnsureViewmodelHookForPluginsX64(bool mask); // viewmodel_mask_x64.cpp
extern "C" void* NcpAcquireViewmodelMaskX64();
extern "C" void* NcpViewmodelPassViewX64();
extern "C" void* AcquireEngineFloatZTextureX64(); // rt_ao_x64.cpp
extern "C" bool IsMenuActiveX64_Exported();      // analog_input_hooks_x64.cpp
extern "C" int NcpBridge_IsGameplayPaused();     // analog_input_hooks_x64.cpp
extern "C" int NcpBridge_IsInSurvival();
extern "C" int TryGetStableFocusedGroupAndIndex_Exported(char* outGroupName, int outGroupNameSize, int* outDepth,
                                                           int* outIndex, int* outSiblingCount); // analog_input_hooks.cpp
extern "C" int TryGetManualGlyphPositionX64_Exported(const char* groupName, int depth, int index, int siblingCount,
                                                        float* outX, float* outY); // analog_input_hooks.cpp
extern "C" void NcpSetSwallowMouseClicksX64(int on); // d3d9_hook.cpp
extern "C" int GetGameplayHintDrawPositionX64_Exported(const char* slotName, const char* roleName, float* outTextX,
                                                           float* outTextY, float* outIconX, float* outIconY); // overlay_hud.cpp
extern "C" int GetGameplayHintNudgeX64_Exported(const char* slotName, const char* roleName, float* outTextNudgeX,
                                                   float* outTextNudgeY, float* outIconNudgeX,
                                                   float* outIconNudgeY); // overlay_hud.cpp
extern "C" void SetGameplayHintNudgeX64_Exported(const char* slotName, const char* roleName, float textNudgeX,
                                                    float textNudgeY, float iconNudgeX, float iconNudgeY); // overlay_hud.cpp
extern "C" void TriggerSelfMemoryDumpX64();        // d3d9_hook.cpp
extern void TriggerSelfSamplingProfileX64();   // self_sampling_profiler_x64.cpp
extern void TriggerGpuCaptureX64();            // renderdoc_capture_x64.cpp
extern "C" int SetAiSpawnDisabledX64_Exported(int on);   // analog_input_hooks.cpp
extern "C" int GetAiSpawnDisabledX64_Exported();          // analog_input_hooks.cpp
extern "C" int NcpBridge_DispatchBind(int caseNumber);
extern "C" void* NcpBridge_GetAddress(const char* name);
extern void LogFromController(const char* msg);  // dllmain.cpp

namespace {

// Callbacks and subscribers have no count limit. Each list is replaced whole on change (copy on write), so dispatch
// only takes a shared lock long enough to copy one pointer and never allocates.
template <typename Fn>
struct Slot {
    explicit Slot(Fn callback, const char* topicName = "") : cb(callback), topic(topicName) {}
    const Fn cb;
    const std::string topic;
    volatile LONG active = 1;  // cleared on removal
    volatile LONG running = 0; // calls in progress; removal waits for them
    volatile LONG inMenus = 0; // scene passes: called while a menu is open, too
};
template <typename Fn> using SlotList = std::vector<std::shared_ptr<Slot<Fn>>>;

template <typename Fn>
struct Registry {
    SRWLOCK lock = SRWLOCK_INIT;
    std::shared_ptr<const SlotList<Fn>> list;
    volatile LONG count = 0; // lets the hot paths skip everything when empty

    std::shared_ptr<const SlotList<Fn>> Snapshot()
    {
        AcquireSRWLockShared(&lock);
        std::shared_ptr<const SlotList<Fn>> copy = list;
        ReleaseSRWLockShared(&lock);
        return copy;
    }
};

Registry<MW3NCP_FrameCallback> g_frameCallbacks;
Registry<MW3NCP_GscNotifyCallback> g_gscCallbacks;
Registry<MW3NCP_DeviceResetCallback> g_resetCallbacks;
Registry<MW3NCP_FrameCallback> g_sceneCallbacks;
Registry<MW3NCP_FrameCallback> g_viewmodelCallbacks;
thread_local bool t_inScenePass = false;
thread_local bool t_inViewmodelPass = false;

struct RunningScope { const void* slot; RunningScope* outer; };
thread_local RunningScope* t_running = nullptr; // slots this thread is inside, to allow self-removal

// After removal returns, the callback is not running on another thread and will not be started again.
template <typename Fn>
void Retire(Slot<Fn>& slot)
{
    InterlockedExchange(&slot.active, 0);
    for (const RunningScope* s = t_running; s; s = s->outer) {
        if (s->slot == &slot) return; // removed from inside its own call: nothing to wait for
    }
    const DWORD start = GetTickCount();
    while (InterlockedCompareExchange(&slot.running, 0, 0) != 0) {
        if (GetTickCount() - start > 2000) { // never deadlock the game on a plugin that holds a callback open
            LogFromController("[plugin-api] a callback was still running 2 s after removal");
            return;
        }
        Sleep(0);
    }
}

template <typename Fn>
int AddSlot(Registry<Fn>& registry, Fn callback, const char* topic)
{
    if (!callback) return 0;
    int result = 0;
    AcquireSRWLockExclusive(&registry.lock);
    bool duplicate = false;
    if (registry.list) {
        for (const auto& s : *registry.list) duplicate = duplicate || (s->cb == callback && s->topic == topic);
    }
    if (!duplicate) {
        auto next = registry.list ? std::make_shared<SlotList<Fn>>(*registry.list) : std::make_shared<SlotList<Fn>>();
        next->push_back(std::make_shared<Slot<Fn>>(callback, topic));
        InterlockedExchange(&registry.count, static_cast<LONG>(next->size()));
        registry.list = next;
        result = 1;
    }
    ReleaseSRWLockExclusive(&registry.lock);
    return result;
}

// topic == nullptr removes the callback from every topic (used when it faults).
template <typename Fn>
int RemoveSlot(Registry<Fn>& registry, Fn callback, const char* topic)
{
    if (!callback) return 0;
    SlotList<Fn> removed;
    AcquireSRWLockExclusive(&registry.lock);
    if (registry.list) {
        auto next = std::make_shared<SlotList<Fn>>();
        for (const auto& s : *registry.list) {
            if (s->cb == callback && (!topic || s->topic == topic)) removed.push_back(s);
            else next->push_back(s);
        }
        if (!removed.empty()) {
            InterlockedExchange(&registry.count, static_cast<LONG>(next->size()));
            registry.list = next;
        }
    }
    ReleaseSRWLockExclusive(&registry.lock);
    for (const auto& s : removed) Retire(*s);
    return removed.empty() ? 0 : 1;
}

// SEH and C++ objects cannot share a function, so the guarded calls live on their own.
bool CallFrame(MW3NCP_FrameCallback cb, void* device)
{
    __try { cb(device); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool CallGsc(MW3NCP_GscNotifyCallback cb, const char* name, unsigned int ownerId)
{
    __try { cb(name, ownerId); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// Runs one call with the slot marked busy. False means the callback faulted.
template <typename Fn, typename Call>
bool Dispatch(Slot<Fn>& slot, Call call)
{
    bool ok = true;
    InterlockedIncrement(&slot.running); // before checking active, so removal cannot miss this call
    if (InterlockedCompareExchange(&slot.active, 0, 0) != 0) {
        RunningScope scope = { &slot, t_running };
        t_running = &scope;
        ok = call(slot.cb);
        t_running = scope.outer;
    }
    InterlockedDecrement(&slot.running);
    return ok;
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
    return static_cast<int>(ConfigOverrides_ReadInt(section, key, defaultValue, path));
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
    return ConfigOverrides_ReadString(section, key, defaultValue ? defaultValue : "", out, outSize, path);
}

int Core_ConfigSetString(const char* section, const char* key, const char* value)
{
    char path[MAX_PATH];
    if (!section || !key || !ConfigPath(path, sizeof(path))) return 0;
    return WritePrivateProfileStringA(section, key, value, path) ? 1 : 0;
}

int Core_ConfigOverride(const char* section, const char* key, const char* value) { return ConfigOverrides_Set(section, key, value) ? 1 : 0; }
void Core_ConfigOverridesClear() { ConfigOverrides_Clear(); }

// ---- levels built on the player's PC (v9) ----
int Core_StartLevelBuild(const char* folder, const char* levels, unsigned int needMb)
{
    return GetDetectedGameExecutable() == GameExecutable::SP && LevelBuild::Start(folder, levels, needMb) ? 1 : 0;
}
int Core_GetLevelBuild(int* percent, char* text, unsigned int textSize) { return static_cast<int>(LevelBuild::Get(percent, text, textSize)); }
void Core_CancelLevelBuild() { LevelBuild::Cancel(); }

std::atomic<bool> g_movesWithCamera{ false };
void Core_SetMovesWithCamera(int on) { g_movesWithCamera = on != 0; }

// ---- live state ----
int Core_GetControllerState(MW3NCP_ControllerState* out)
{
    if (!out) return 0;
    memset(out, 0, sizeof(*out));
    if (g_modConfig.disableControllerInputX64) return 0; // the player gave it no controller, or it belongs to the other copy (second_copy.h)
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
int Core_AddFrameCallback(MW3NCP_FrameCallback cb) { return AddSlot(g_frameCallbacks, cb, ""); }
int Core_RemoveFrameCallback(MW3NCP_FrameCallback cb) { return RemoveSlot(g_frameCallbacks, cb, nullptr); }
int Core_AddGscNotifyCallback(MW3NCP_GscNotifyCallback cb) { return AddSlot(g_gscCallbacks, cb, ""); }
int Core_RemoveGscNotifyCallback(MW3NCP_GscNotifyCallback cb) { return RemoveSlot(g_gscCallbacks, cb, nullptr); }

void* Core_GetNcpAddress(const char* name) { return name ? NcpBridge_GetAddress(name) : nullptr; }

int Core_AddDeviceResetCallback(MW3NCP_DeviceResetCallback cb) { return AddSlot(g_resetCallbacks, cb, ""); }
int Core_RemoveDeviceResetCallback(MW3NCP_DeviceResetCallback cb) { return RemoveSlot(g_resetCallbacks, cb, nullptr); }

// ---- world space (v3) ----

int Core_RequestSceneAccess()
{
    if (GetDetectedGameExecutable() != GameExecutable::SP) return 0;
    RequestPluginSceneAccessX64();
    return 1;
}
int Core_AddScenePassCallback(MW3NCP_FrameCallback cb) { return AddSlot(g_sceneCallbacks, cb, ""); }
int Core_RemoveScenePassCallback(MW3NCP_FrameCallback cb) { return RemoveSlot(g_sceneCallbacks, cb, nullptr); }
int Core_SetScenePassInMenus(MW3NCP_FrameCallback cb, int on)
{
    const auto list = g_sceneCallbacks.Snapshot();
    if (!cb || !list) return 0;
    for (const auto& s : *list) {
        if (s->cb != cb) continue;
        InterlockedExchange(&s->inMenus, on ? 1 : 0);
        return 1;
    }
    return 0;
}

// ---- the first-person pass (v7) ----

int Core_GetSceneCamera(MW3NCP_Camera* out);

int Core_AddViewmodelPassCallback(MW3NCP_FrameCallback cb)
{
    if (!cb || GetDetectedGameExecutable() != GameExecutable::SP) return 0;
    NcpEnsureViewmodelHookForPluginsX64(false);
    return AddSlot(g_viewmodelCallbacks, cb, "");
}
int Core_RemoveViewmodelPassCallback(MW3NCP_FrameCallback cb) { return RemoveSlot(g_viewmodelCallbacks, cb, nullptr); }

// The view starts with the engine's GfxViewParms: view (+0x00), projection (+0x40), view-projection (+0x80) matrices.
bool ReadPassMatrices(const void* view, float* out48)
{
    __try {
        const float* p = static_cast<const float*>(view);
        for (int i = 0; i < 48; ++i) out48[i] = p[i];
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

int Core_GetPassView(MW3NCP_PassView* out)
{
    const void* view = NcpViewmodelPassViewX64();
    if (!out || !view || !t_inViewmodelPass) return 0;
    float m[48];
    if (!ReadPassMatrices(view, m)) return 0;
    const float* proj = m + 16;
    for (float f : m) if (!(f == f) || f > 1e9f || f < -1e9f) return 0;
    if (fabsf(proj[11] - 1.0f) > 1e-3f || fabsf(proj[15]) > 1e-3f || proj[0] <= 0 || proj[5] <= 0) return 0;
    memcpy(out->view, m, sizeof(out->view));
    memcpy(out->projection, m + 16, sizeof(out->projection));
    memcpy(out->viewProjection, m + 32, sizeof(out->viewProjection));
    out->cameraRelative = fabsf(m[12]) + fabsf(m[13]) + fabsf(m[14]) < 0.01f ? 1 : 0;
    MW3NCP_Camera cam;
    if (Core_GetSceneCamera(&cam)) memcpy(out->cameraOrigin, cam.origin, sizeof(out->cameraOrigin));
    else { if (out->cameraRelative) return 0; out->cameraOrigin[0] = out->cameraOrigin[1] = out->cameraOrigin[2] = 0; }
    return 1;
}

void* Core_AcquireViewmodelMask()
{
    if (GetDetectedGameExecutable() != GameExecutable::SP) return nullptr;
    NcpEnsureViewmodelHookForPluginsX64(true);
    return NcpAcquireViewmodelMaskX64();
}

int Core_GetSceneCamera(MW3NCP_Camera* out)
{
    if (!out) return 0;
    RtCameraX64 c = {};
    // The camera captured while the main view drew; inside a scene pass the live engine camera is that view too.
    if (!GetDustSceneCameraX64(&c) && !((t_inScenePass || t_inViewmodelPass) && RtGetEngineCameraX64(c))) return 0;
    for (int i = 0; i < 3; ++i) {
        out->origin[i] = c.origin[i];
        out->right[i] = c.right[i];
        out->up[i] = c.up[i];
        out->forward[i] = c.fwd[i];
    }
    out->tanHalfFovX = c.tanX;
    out->tanHalfFovY = c.tanY;
    return 1;
}

void* Core_AcquireSceneDepthTexture() { return AcquireEngineFloatZTextureX64(); }

// ---- the loaded map (v3) ----

static_assert(sizeof(MW3NCP_MapEntity) == sizeof(MapEntityX64), "entity layout");
static_assert(sizeof(MW3NCP_MapLight) == sizeof(MapLightX64), "light layout");
static_assert(sizeof(MW3NCP_MapHit) == sizeof(MapHitX64), "hit layout");

int Core_RequestMapData()
{
    if (GetDetectedGameExecutable() != GameExecutable::SP) return 0;
    MapDataRequestX64();
    return 1;
}
int Core_GetMapState() { return MapDataStateX64(); }
int Core_GetMapName(char* out, int size)
{
    if (!out || size <= 0) return 0;
    strncpy_s(out, static_cast<size_t>(size), MapDataLevelNameX64(), _TRUNCATE);
    return static_cast<int>(strlen(out));
}
int Core_GetMapEntityCount() { return MapDataEntityCountX64(); }
int Core_GetMapEntity(int index, MW3NCP_MapEntity* out)
{
    return out && MapDataEntityX64(index, *reinterpret_cast<MapEntityX64*>(out));
}
int Core_GetMapLightCount() { return MapDataLightCountX64(); }
int Core_GetMapLight(int index, MW3NCP_MapLight* out)
{
    return out && MapDataLightX64(index, *reinterpret_cast<MapLightX64*>(out));
}
int Core_RaycastMap(const float* origin, const float* direction, float maxDistance, MW3NCP_MapHit* out)
{
    return origin && direction && out &&
           MapDataRaycastX64(origin, direction, maxDistance, *reinterpret_cast<MapHitX64*>(out));
}

// ---- a plugin's menu (v3) ----

void Core_SetUiCapture(int on) { NcpSetPluginUiCaptureX64(on); }
int Core_GetUiMouse(MW3NCP_UiMouse* out)
{
    return out && NcpGetUiMouseX64(&out->x, &out->y, &out->width, &out->height, &out->leftDown, &out->rightDown,
                                   &out->wheel);
}

// ---- NativeHookIW5 (v4) ----

int Core_AddPmoveTickListener(MW3NCP_PmoveTickCallback callback)
{
    return NativeHookIW5_AddPmoveTickListener(reinterpret_cast<NativeHookIW5_PmoveTickListener>(callback));
}
int Core_RemovePmoveTickListener(MW3NCP_PmoveTickCallback callback)
{
    return NativeHookIW5_RemovePmoveTickListener(reinterpret_cast<NativeHookIW5_PmoveTickListener>(callback));
}

// ---- Glyph calibration (v5) ----

int Core_GetFocusedGlyphHint(char* outGroupName, int outGroupNameSize, int* outDepth, int* outIndex,
                              int* outSiblingCount)
{
    return TryGetStableFocusedGroupAndIndex_Exported(outGroupName, outGroupNameSize, outDepth, outIndex,
                                                       outSiblingCount);
}
int Core_GetManualGlyphPosition(const char* groupName, int depth, int index, int siblingCount, float* outX,
                                 float* outY)
{
    return TryGetManualGlyphPositionX64_Exported(groupName, depth, index, siblingCount, outX, outY);
}
void Core_SetSwallowMouseClicks(int on) { NcpSetSwallowMouseClicksX64(on); }

int Core_GetGameplayHintDrawPosition(const char* slotName, const char* roleName, float* outTextX, float* outTextY,
                                      float* outIconX, float* outIconY)
{
    return GetGameplayHintDrawPositionX64_Exported(slotName, roleName, outTextX, outTextY, outIconX, outIconY);
}
int Core_GetGameplayHintNudge(const char* slotName, const char* roleName, float* outTextNudgeX,
                               float* outTextNudgeY, float* outIconNudgeX, float* outIconNudgeY)
{
    return GetGameplayHintNudgeX64_Exported(slotName, roleName, outTextNudgeX, outTextNudgeY, outIconNudgeX,
                                               outIconNudgeY);
}
void Core_SetGameplayHintNudge(const char* slotName, const char* roleName, float textNudgeX, float textNudgeY,
                                float iconNudgeX, float iconNudgeY)
{
    SetGameplayHintNudgeX64_Exported(slotName, roleName, textNudgeX, textNudgeY, iconNudgeX, iconNudgeY);
}

// ---- Dev capture triggers (v6) ----

void Core_TriggerSelfMemoryDump() { TriggerSelfMemoryDumpX64(); }
void Core_TriggerSelfSamplingProfile() { TriggerSelfSamplingProfileX64(); }
void Core_TriggerGpuCapture() { TriggerGpuCaptureX64(); }
int Core_SetAiSpawnDisabled(int on) { return SetAiSpawnDisabledX64_Exported(on); }
int Core_GetAiSpawnDisabled() { return GetAiSpawnDisabledX64_Exported(); }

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

constexpr unsigned int kMaxMessageSize = 4096;

Registry<MW3NCP_PluginMessageCallback> g_messageSubs;

bool CallMessage(MW3NCP_PluginMessageCallback cb, const char* topic, const void* data, unsigned int size, const char* sender)
{
    __try { cb(topic, data, size, sender); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

int Core_PluginMessageSubscribe(const char* topic, MW3NCP_PluginMessageCallback cb)
{
    if (!topic || !topic[0] || !cb) return 0;
    return AddSlot(g_messageSubs, cb, topic);
}

int Core_PluginMessageUnsubscribe(const char* topic, MW3NCP_PluginMessageCallback cb)
{
    if (!topic || !cb) return 0;
    return RemoveSlot(g_messageSubs, cb, topic);
}

int Core_PluginMessagePublish(const char* topic, const void* data, unsigned int size)
{
    if (!topic || !topic[0] || size > kMaxMessageSize || (size && !data)) return 0;

    char sender[MAX_PATH];
    ResolveCallerModuleName(_ReturnAddress(), sender, sizeof(sender));

    // Delivered from a snapshot with no lock held: a subscriber may itself subscribe, unsubscribe or publish.
    const auto subs = g_messageSubs.Snapshot();
    if (!subs) return 1;
    for (const auto& s : *subs) {
        if (s->topic != topic && s->topic != "*") continue;
        if (!Dispatch(*s, [&](MW3NCP_PluginMessageCallback cb) { return CallMessage(cb, topic, data, size, sender); })) {
            // Same policy as a faulting frame or script-notify callback: drop it everywhere.
            RemoveSlot(g_messageSubs, s->cb, nullptr);
            LogFromController("[plugin-api] a plugin message subscriber faulted and was removed");
        }
    }
    return 1;
}

constexpr unsigned int kMaxBlobSize = 65536;

std::map<std::string, std::vector<unsigned char>> g_blobs; // no limit on the number of entries
SRWLOCK g_blobLock = SRWLOCK_INIT;

unsigned int Core_SharedBlobGet(const char* name, void* out, unsigned int outSize)
{
    if (!name || !name[0]) return 0;
    unsigned int realSize = 0;
    AcquireSRWLockShared(&g_blobLock);
    const auto it = g_blobs.find(name);
    if (it != g_blobs.end()) {
        realSize = static_cast<unsigned int>(it->second.size());
        if (out && outSize) memcpy(out, it->second.data(), realSize < outSize ? realSize : outSize);
    }
    ReleaseSRWLockShared(&g_blobLock);
    return realSize;
}

// size 0 deletes; returns 1 only if something was stored or deleted.
int Core_SharedBlobSet(const char* name, const void* data, unsigned int size)
{
    if (!name || !name[0] || size > kMaxBlobSize || (size && !data)) return 0;
    int result = 0;
    AcquireSRWLockExclusive(&g_blobLock);
    try {
        if (size == 0) {
            result = g_blobs.erase(name) ? 1 : 0;
        } else {
            const unsigned char* bytes = static_cast<const unsigned char*>(data);
            g_blobs[name].assign(bytes, bytes + size);
            result = 1;
        }
    } catch (...) { // out of memory: report failure rather than throw into the plugin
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
    &Core_AddDeviceResetCallback,
    &Core_RemoveDeviceResetCallback,
    &Core_RequestSceneAccess,
    &Core_AddScenePassCallback,
    &Core_RemoveScenePassCallback,
    &Core_GetSceneCamera,
    &Core_AcquireSceneDepthTexture,
    &Core_RequestMapData,
    &Core_GetMapState,
    &Core_GetMapName,
    &Core_GetMapEntityCount,
    &Core_GetMapEntity,
    &Core_GetMapLightCount,
    &Core_GetMapLight,
    &Core_RaycastMap,
    &Core_SetUiCapture,
    &Core_GetUiMouse,
    &Core_AddPmoveTickListener,
    &Core_RemovePmoveTickListener,
    &Core_GetFocusedGlyphHint,
    &Core_GetManualGlyphPosition,
    &Core_SetSwallowMouseClicks,
    &Core_GetGameplayHintDrawPosition,
    &Core_GetGameplayHintNudge,
    &Core_SetGameplayHintNudge,
    &Core_TriggerSelfMemoryDump,
    &Core_TriggerSelfSamplingProfile,
    &Core_TriggerGpuCapture,
    &Core_SetAiSpawnDisabled,
    &Core_GetAiSpawnDisabled,
    &Core_AddViewmodelPassCallback,
    &Core_RemoveViewmodelPassCallback,
    &Core_GetPassView,
    &Core_AcquireViewmodelMask,
    &Core_ConfigOverride,
    &Core_ConfigOverridesClear,
    &Core_StartLevelBuild,
    &Core_GetLevelBuild,
    &Core_CancelLevelBuild,
    &Core_SetMovesWithCamera,
    &Core_SetScenePassInMenus,
};

} // namespace

// The main mod listens to the security plugin's events and tells the player when a protection actually acted.
// Log-only events (the firewall's default mode) are not shown: they would only be noise while the thresholds are
// being proven. At most one notice every 15 seconds, so an attack cannot bury the screen. Only a message that
// really came from the greenlit security plugin is believed.
void OnNspEventForPlayer(const char* /*topic*/, const void* data, unsigned int size, const char* sender)
{
    if (!data || size < sizeof(MW3NCP_NspEvent) || !sender || _stricmp(sender, "mw32011nsp_security.dll") != 0) return;
    const MW3NCP_NspEvent* ev = static_cast<const MW3NCP_NspEvent*>(data);
    if (!ev->enforced || ev->kind == 0 || ev->kind >= MW3NCP_NSP_KIND_COUNT) return;

    static ULONGLONG s_lastShownMs = 0;
    const ULONGLONG now = GetTickCount64();
    if (s_lastShownMs != 0 && now - s_lastShownMs < 15000) return;
    s_lastShownMs = now;

    static const char* const kWhat[MW3NCP_NSP_KIND_COUNT] = {
        "", "a Steam P2P packet", "a lobby data packet", "a member-join packet",
        "a fragmented packet", "an oversized copy", "a request flood (dropped)"
    };
    char text[160];
    sprintf_s(text, "Security: blocked a malformed or hostile %s (%u this session).", kWhat[ev->kind], ev->totalOfKind);
    ShowOverlayMessage(text, 6000);
    LogFromController(text);
}

extern "C" bool PluginMovesWithCameraX64() { return g_movesWithCamera; }

extern "C" __declspec(dllexport) const MW3NCP_CoreAPI* NcpCore_GetCoreApi()
{
    static bool s_subscribed = false;
    if (!s_subscribed) {
        s_subscribed = true;
        Core_PluginMessageSubscribe(MW3NCP_TOPIC_NSP_EVENT, &OnNspEventForPlayer);
    }
    return &g_coreApi;
}

// Raised from Hook_EndScene (overlay_hud.cpp), just before the game's real EndScene.
extern "C" void NcpPluginRaiseFrameX64(void* device)
{
    if (g_frameCallbacks.count == 0) return;
    const auto list = g_frameCallbacks.Snapshot();
    if (!list) return;
    for (const auto& s : *list) {
        if (!Dispatch(*s, [device](MW3NCP_FrameCallback cb) { return CallFrame(cb, device); })) {
            // A plugin that faults is removed so one bad plugin cannot take the frame down every frame.
            Core_RemoveFrameCallback(s->cb);
            LogFromController("[plugin-api] a frame callback faulted and was removed");
        }
    }
}

// Raised from Hook_Reset (before the real Reset) and after the engine recreates its device.
extern "C" void NcpPluginRaiseDeviceResetX64(void* device)
{
    if (g_resetCallbacks.count == 0) return;
    const auto list = g_resetCallbacks.Snapshot();
    if (!list) return;
    for (const auto& s : *list) {
        // Same shape as a frame callback (one device pointer), so the same guarded call.
        if (!Dispatch(*s, [device](MW3NCP_DeviceResetCallback cb) { return CallFrame(cb, device); })) {
            Core_RemoveDeviceResetCallback(s->cb);
            LogFromController("[plugin-api] a device-reset callback faulted and was removed");
        }
    }
}

// Raised between the 3D scene and the HUD (overlay_hud.cpp).
extern "C" void NcpPluginRaiseScenePassX64(void* device, bool menuOpen)
{
    if (g_sceneCallbacks.count == 0) return;
    const auto list = g_sceneCallbacks.Snapshot();
    if (!list) return;
    t_inScenePass = true;
    for (const auto& s : *list) {
        if (menuOpen && !s->inMenus) continue;
        if (!Dispatch(*s, [device](MW3NCP_FrameCallback cb) { return CallFrame(cb, device); })) {
            Core_RemoveScenePassCallback(s->cb);
            LogFromController("[plugin-api] a scene-pass callback faulted and was removed");
        }
    }
    t_inScenePass = false;
}

// Raised right after the game draws the first-person gun and hands (viewmodel_mask_x64.cpp).
extern "C" bool NcpPluginWantsViewmodelPassX64() { return g_viewmodelCallbacks.count != 0; }
extern "C" void NcpPluginRaiseViewmodelPassX64(void* device, void* /*view*/)
{
    if (g_viewmodelCallbacks.count == 0) return;
    const auto list = g_viewmodelCallbacks.Snapshot();
    if (!list) return;
    t_inViewmodelPass = true;
    for (const auto& s : *list) {
        if (!Dispatch(*s, [device](MW3NCP_FrameCallback cb) { return CallFrame(cb, device); })) {
            Core_RemoveViewmodelPassCallback(s->cb);
            LogFromController("[plugin-api] a viewmodel-pass callback faulted and was removed");
        }
    }
    t_inViewmodelPass = false;
}

// Raised from Hook_VmNotify (analog_input_hooks_x64.cpp) for every notify whose name resolves.
extern "C" void NcpPluginRaiseGscNotifyX64(const char* name, unsigned int ownerId)
{
    if (g_gscCallbacks.count == 0) return;
    const auto list = g_gscCallbacks.Snapshot();
    if (!list) return;
    for (const auto& s : *list) {
        if (!Dispatch(*s, [&](MW3NCP_GscNotifyCallback cb) { return CallGsc(cb, name, ownerId); })) {
            Core_RemoveGscNotifyCallback(s->cb);
            LogFromController("[plugin-api] a GSC notify callback faulted and was removed");
        }
    }
}
