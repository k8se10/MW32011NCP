// freecam -- dev-only noclip camera, the first mover of the dev_plugins/ convention (2026-12-15).
//
// F6 flies the player with the engine's own noclip movement (SP only). This used to be a [Developer] config key
// baked into the core mod itself (always present in every shipped build, even though off by default); it was
// moved out here specifically so the shipped core mod contains no noclip/godmode logic at all -- a feature class
// a modified copy of the release DLL could otherwise re-enable on its own. The only place this behavior can come
// from now is this plugin, which is never built into a release zip (see dev_plugins/README.md).
//
// Mechanism: registers a listener on NativeHookIW5's Pmove-tick broker (Core API v4, AddPmoveTickListener). The
// core mod's own single MinHook detour on the engine's per-tick movement call relays to this listener right
// before and right after the real call; this plugin does its own SEH-guarded read/write of the tick's player-
// state pointer through the Process API, exactly like the core mod's hooks already do elsewhere -- the core mod
// itself never touches pm_type for this.
//
// Build: dev_plugins\freecam\build.bat (x64 Developer Command Prompt). Copy freecam.dll to <game>\plugins\ and
// set [Plugins] Enabled=1 (puts NCP in UNSECURED MODE -- see plugin_api/docs/safety.md). Never ship this.

#include <windows.h>
#include "mw3ncp_plugin_api.h"
#include "mw3ncp_core_api.h"

static const MW3NCP_PluginAPI* g_api;
static const MW3NCP_CoreAPI* g_core;

static int g_on;
static int g_keyHeld;
static int g_restorePending;
static int g_restoreType;

// pm_type (playerState +4): 2 = no-collision flight, following the view, for exactly the duration of one real
// call -- the same mechanism and offset the x64 core mod used before this moved out (known from RE, not guessed).
static const int kPmTypeNoclip = 2;

static void OnPmoveTick(int phase, unsigned long long playerStatePtr)
{
    if (phase == 0) {
        const int keyDown = (GetAsyncKeyState(VK_F6) & 0x8000) != 0 && GetForegroundWindow() == g_api->GetGameWindow();
        if (keyDown && !g_keyHeld) {
            g_on = !g_on;
            g_core->ShowToast(g_on ? "Free camera on (F6)" : "Free camera off", 2000);
        }
        g_keyHeld = keyDown;
        g_restorePending = 0;
        if (!g_on) return;

        void* ps = NULL;
        if (!g_api->ReadMemory((const void*)(uintptr_t)playerStatePtr, &ps, sizeof(ps)) || !ps) return;
        int pmType = 0;
        if (!g_api->ReadMemory((const char*)ps + 4, &pmType, sizeof(pmType))) return;
        if (pmType != 0 && pmType != 1) return; // leave dead/scripted states alone, same as the old core code did
        g_restoreType = pmType;
        if (g_api->WriteMemoryProtected((char*)ps + 4, &kPmTypeNoclip, sizeof(kPmTypeNoclip))) g_restorePending = 1;
    } else {
        if (!g_restorePending) return;
        g_restorePending = 0;
        void* ps = NULL;
        if (!g_api->ReadMemory((const void*)(uintptr_t)playerStatePtr, &ps, sizeof(ps)) || !ps) return;
        int cur = 0;
        if (g_api->ReadMemory((const char*)ps + 4, &cur, sizeof(cur)) && cur == kPmTypeNoclip) {
            g_api->WriteMemoryProtected((char*)ps + 4, &g_restoreType, sizeof(g_restoreType));
        }
    }
}

__declspec(dllexport) int MW3NCP_PluginInit(const MW3NCP_PluginAPI* api)
{
    if (!api || api->apiVersion < 2) return 0;
    g_api = api;
    g_core = api->GetCoreApi();
    if (!g_core || g_core->coreApiVersion < 4) {
        api->Log("[freecam] needs NCP core API v4 or newer -- not loaded");
        return 0;
    }
    g_core->AddPmoveTickListener(&OnPmoveTick);
    g_core->ShowToast("freecam loaded (dev plugin) -- F6 toggles noclip flight", 4000);
    return 1;
}

__declspec(dllexport) void MW3NCP_PluginShutdown(void)
{
    if (!g_core) return;
    g_core->RemovePmoveTickListener(&OnPmoveTick);
}
