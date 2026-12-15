// ai_suppress -- F4 toggles ai_disableSpawn (blocks new AI from spawning; also an easy Survival round-skip,
// since the round-completion check appears to include "no more enemies queued to spawn"). Moved out of the
// core mod (2026-12-15) into dev_plugins/, same reasoning as every other tool here.
//
// The real dvar write is unchanged, in the core mod (SetAiSpawnDisabled/GetAiSpawnDisabled, Core API v6) --
// only the hotkey and the on-screen status readout moved. Build: dev_plugins\ai_suppress\build.bat. Copy
// ai_suppress.dll to <game>\plugins\ and set [Plugins] Enabled=1 (UNSECURED MODE). Never ship this.

#include <windows.h>
#include "mw3ncp_plugin_api.h"
#include "mw3ncp_core_api.h"

static const MW3NCP_PluginAPI* g_api;
static const MW3NCP_CoreAPI* g_core;
static int g_f4Held;

static void OnFrame(void* device)
{
    int f4Down;
    (void)device;
    if (GetForegroundWindow() != g_api->GetGameWindow()) return;

    f4Down = (GetAsyncKeyState(VK_F4) & 0x8000) != 0;
    if (f4Down && !g_f4Held) {
        int wasDisabled = g_core->GetAiSpawnDisabled();
        if (g_core->SetAiSpawnDisabled(!wasDisabled)) {
            g_core->ShowToast(g_core->GetAiSpawnDisabled() ? "AI spawn disabled (F4)" : "AI spawn restored (F4)",
                               2000);
        } else {
            g_core->ShowToast("AI spawn toggle failed (dvar write path unavailable)", 2000);
        }
    }
    g_f4Held = f4Down;
}

__declspec(dllexport) int MW3NCP_PluginInit(const MW3NCP_PluginAPI* api)
{
    if (!api || api->apiVersion < 2) return 0;
    g_api = api;
    g_core = api->GetCoreApi();
    if (!g_core || g_core->coreApiVersion < 6) {
        api->Log("[ai_suppress] needs NCP core API v6 or newer -- not loaded");
        return 0;
    }
    g_core->AddFrameCallback(&OnFrame);
    g_core->ShowToast("ai_suppress loaded (dev plugin) -- F4 toggles ai_disableSpawn", 4000);
    return 1;
}

__declspec(dllexport) void MW3NCP_PluginShutdown(void)
{
    if (!g_core) return;
    g_core->RemoveFrameCallback(&OnFrame);
}
