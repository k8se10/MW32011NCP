// dev_hotkeys -- F9 (full process memory dump), F10 (CPU sampling profile) and F11 (RenderDoc frame capture),
// moved out of the core mod (2026-12-15) into dev_plugins/, same reasoning as every other tool here: the
// shipped core mod should carry none of this, not even dormant behind a config key.
//
// The actual capture actions are unchanged, real, already-shipped functions in the core mod
// (TriggerSelfMemoryDumpX64/TriggerSelfSamplingProfileX64/TriggerGpuCaptureX64) -- only the hotkey-watching
// moved. Build: dev_plugins\dev_hotkeys\build.bat. Copy dev_hotkeys.dll to <game>\plugins\ and set
// [Plugins] Enabled=1 (UNSECURED MODE). Never ship this.

#include <windows.h>
#include "mw3ncp_plugin_api.h"
#include "mw3ncp_core_api.h"

static const MW3NCP_PluginAPI* g_api;
static const MW3NCP_CoreAPI* g_core;
static int g_f9Held, g_f10Held, g_f11Held;

static void OnFrame(void* device)
{
    int f9Down, f10Down, f11Down;
    (void)device;
    if (GetForegroundWindow() != g_api->GetGameWindow()) return;

    f9Down = (GetAsyncKeyState(VK_F9) & 0x8000) != 0;
    if (f9Down && !g_f9Held) {
        g_core->ShowToast("Memory dump triggered (F9)", 2000);
        g_core->TriggerSelfMemoryDump();
    }
    g_f9Held = f9Down;

    f10Down = (GetAsyncKeyState(VK_F10) & 0x8000) != 0;
    if (f10Down && !g_f10Held) {
        g_core->ShowToast("Sampling profile triggered (F10)", 2000);
        g_core->TriggerSelfSamplingProfile();
    }
    g_f10Held = f10Down;

    f11Down = (GetAsyncKeyState(VK_F11) & 0x8000) != 0;
    if (f11Down && !g_f11Held) {
        g_core->ShowToast("RenderDoc capture triggered (F11)", 2000);
        g_core->TriggerGpuCapture();
    }
    g_f11Held = f11Down;
}

__declspec(dllexport) int MW3NCP_PluginInit(const MW3NCP_PluginAPI* api)
{
    if (!api || api->apiVersion < 2) return 0;
    g_api = api;
    g_core = api->GetCoreApi();
    if (!g_core || g_core->coreApiVersion < 6) {
        api->Log("[dev_hotkeys] needs NCP core API v6 or newer -- not loaded");
        return 0;
    }
    g_core->AddFrameCallback(&OnFrame);
    g_core->ShowToast("dev_hotkeys loaded (dev plugin) -- F9 dump, F10 profile, F11 RenderDoc", 4000);
    return 1;
}

__declspec(dllexport) void MW3NCP_PluginShutdown(void)
{
    if (!g_core) return;
    g_core->RemoveFrameCallback(&OnFrame);
}
