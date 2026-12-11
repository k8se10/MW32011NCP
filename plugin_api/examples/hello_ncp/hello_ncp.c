// hello_ncp -- the smallest plugin that uses both halves of the MW32011NCP plugin API.
//
//  * Process API: finds a code pattern in the game's main executable.
//  * Core API: reads the NCP version and game executable, shows a toast, and counts frames and GSC notifies with
//    callbacks; a modal shows the counts when you press the controller's Back button.
//
// It is harmless: it reads, counts and draws text. Build it with build.bat, copy hello_ncp.dll to <game>\plugins\ and
// set [Plugins] Enabled=1 (this puts NCP in UNSECURED MODE, see plugin_api/docs/safety.md).

#include <windows.h>
#include <stdio.h>
#include <string.h>
#include "mw3ncp_plugin_api.h"
#include "mw3ncp_core_api.h"

static const MW3NCP_PluginAPI* g_api;
static const MW3NCP_CoreAPI* g_core;
static volatile LONG g_frames;
static volatile LONG g_notifies;
static volatile LONG g_deaths;
static int g_backWasDown;
#define MODAL_TAG 0x10001 // plugin modal tags start at 0x10000

static void OnFrame(void* device)
{
    (void)device;
    InterlockedIncrement(&g_frames);

    // A modal answers by a choice we poll for; reading it consumes it.
    g_core->ModalTakeChoice(MODAL_TAG);

    MW3NCP_ControllerState pad;
    if (!g_core->GetControllerState(&pad)) return;
    const int backDown = (pad.buttons & 0x0020) != 0; // XINPUT_GAMEPAD_BACK
    if (backDown && !g_backWasDown) {
        char text[256];
        sprintf_s(text, sizeof(text),
                  "\x03" "hello_ncp\n\nFrames seen: %ld\nScript notifies seen: %ld\nDeath notifies: %ld\n\n"
                  "Enter / Space / Click to continue:",
                  (long)g_frames, (long)g_notifies, (long)g_deaths);
        g_core->ModalShow(MODAL_TAG, text, 0);
    }
    g_backWasDown = backDown;
}

static void OnGscNotify(const char* name, unsigned int ownerId)
{
    (void)ownerId;
    InterlockedIncrement(&g_notifies);
    if (name[0] == 'd' && strcmp(name, "death") == 0) InterlockedIncrement(&g_deaths); // cheap filter first
}

__declspec(dllexport) int MW3NCP_PluginInit(const MW3NCP_PluginAPI* api)
{
    char line[256];
    if (!api || api->apiVersion < 2) return 0; // needs plugin API 2

    g_api = api;
    g_core = api->GetCoreApi();
    if (!g_core) {
        api->Log("[hello_ncp] NCP core mod not installed, the Core API is unavailable");
        return 1; // still accept: the process API works without the core
    }

    sprintf_s(line, sizeof(line), "[hello_ncp] NCP %s, game=%d, core API v%u", g_core->GetVersion(),
              g_core->GetGameExecutable(), g_core->coreApiVersion);
    api->Log(line);

    // Process API: find the "MZ" header's own bytes as a trivially-true pattern, to show the call and the count.
    int matches = 0;
    void* hit = api->FindPattern(NULL, "4D 5A 90 00", &matches);
    sprintf_s(line, sizeof(line), "[hello_ncp] FindPattern(MZ header) -> %p (%d match(es))", hit, matches);
    api->Log(line);

    g_core->AddFrameCallback(&OnFrame);
    g_core->AddGscNotifyCallback(&OnGscNotify);
    g_core->ShowToast("hello_ncp loaded. Press Back for a stats window.", 5000);
    return 1;
}

__declspec(dllexport) void MW3NCP_PluginShutdown(void)
{
    if (!g_core) return;
    g_core->RemoveFrameCallback(&OnFrame);
    g_core->RemoveGscNotifyCallback(&OnGscNotify);
    g_core->ModalClose(MODAL_TAG);
}
