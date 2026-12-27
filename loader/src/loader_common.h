#pragma once
// Shared declarations for the MW32011NCP loader (d3d9.dll, x64 only). See loader_main.cpp for the architecture.

#include <windows.h>
#include "mw3ncp_plugin_api.h"
#include "mw3ncp_core_api.h"

namespace ncp_loader {

// Appends one line to ncp_loader.log beside the game exe (thread-safe, flushed per line; low volume).
void Log(const char* fmt, ...);

// Game install directory (the exe's folder), with a trailing backslash.
const char* GameDir();

// Optional exports of the core mod, plugins\mw32011ncp.dll (core_loader_exports_x64.cpp / dllmain.cpp there).
// Every pointer is null when the core is missing or doesn't export it -- callers must check.
struct CoreExports {
    HMODULE module;
    void (*log)(const char* msg);
    void* (*getGameWindow)();
    void (*setTextGlyphColorOverride)(MW3NCP_ColorOverrideFn callback);
    void (*modalShow)(int tag, const char* text, unsigned flags);
    int (*modalUpdate)(int tag, const char* text, unsigned flags);
    void (*modalClose)(int tag);
    int (*modalTakeChoice)(int tag);
    int (*modalIsShownOrQueued)(int tag);
    int (*atMainMenu)(); // 1 in the main menu, no level loaded or loading
    void (*setVersionStatus)(const char* label);
    const MW3NCP_CoreAPI* (*getCoreApi)();
};
extern CoreExports g_core;

// The game's main window: the core's tracked HWND when available, otherwise the first visible top-level window of
// this process (so a plugin still gets one with the core removed). May be null early in startup.
void* FindGameWindow();

// Plugin host (plugin_host.cpp). LoadPlugins scans plugins\*.dll (except the core, loaded separately) and initializes
// every greenlit plugin, plus any other when [Plugins] Enabled=1. MinHook must be initialized first.
void LoadPlugins();
void UnloadPlugins();
// Raised on the core and on every loaded plugin that exports the event (see mw3ncp_plugin_api.h).
void RaiseBeforeDirect3DCreate9();
void RaiseDirect3DCreate9(void* d3d9, int isEx);
// Registers a module (the core) for the Direct3DCreate9 events without treating it as an API plugin.
void RegisterEventModule(HMODULE module);

// True if <path>.sig is a valid first-party signature of the file (plugin_host.cpp). On success *outHold keeps the
// file write-locked; close it once the file has been used.
bool VerifyFirstPartySignature(const char* path, HANDLE* outHold);

// Update checker (update_checker.cpp).
// Called first thing in DllMain: finishes a staged update interrupted mid-install, and deletes files a finished
// update renamed aside. Touches only files listed in the update's own records.
void FinishPendingUpdateWork();
// Installed add-ons (update_checker.cpp). PrepareAddons, before anything loads: removes what was taken back, what is over
// and fix plugins this NCP version no longer needs, and counts starts that end early. StartEndedNormally: this one did not.
void PrepareAddons();
void StartEndedNormally();
// Whether a signed add-on may load now: its install record fits this NCP version, and the last starts went well.
bool AddonMayLoad(const char* fileName);
// Shows the status cached by the last check (e.g. "LTS") right away, if it was for this same version.
void PublishCachedVersionStatus();
// Starts the background check (no-op when [General] CheckForUpdates=0).
void StartUpdateChecker();

} // namespace ncp_loader
