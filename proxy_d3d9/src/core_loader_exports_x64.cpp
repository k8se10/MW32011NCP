// Core-mod exports the loader (d3d9.dll, loader/) calls -- 2026-12-08 architecture split. x64 only.
//
// The loader hosts the plugin API and the update checker, but the game window, the text/glyph renderer and the
// on-screen modals belong to this core mod, so the loader reaches them through these exports (resolved with
// GetProcAddress, each optional: a loader that finds one missing degrades instead of failing). The D3D9 backend and
// Direct3DCreate9 events are exported from dllmain.cpp. Plain C types only -- this is a DLL boundary.

#include <windows.h>
#include "overlay_hud.h"
#include "mw3ncp_plugin_api.h"
#include "mod_config.h"

extern "C" HWND GetGameWindow();                                                   // d3d9_hook.cpp
extern "C" void SetPluginTextGlyphColorOverride(MW3NCP_ColorOverrideFn callback);  // overlay_hud.cpp

extern "C" __declspec(dllexport) void* NcpCore_GetGameWindow()
{
    return static_cast<void*>(GetGameWindow());
}

extern "C" __declspec(dllexport) void NcpCore_SetTextGlyphColorOverride(MW3NCP_ColorOverrideFn callback)
{
    SetPluginTextGlyphColorOverride(callback);
}

// Tagged modals -- see overlay_hud.h (ShowTaggedModal). flags: 1 = cancelable (Esc/B), 2 = busy (no input closes it).
// TakeChoice: 0 = none yet, 1 = confirmed (Enter/Space/click/A), 2 = cancelled (Esc/B).
extern "C" __declspec(dllexport) void NcpCore_ModalShow(int tag, const char* text, unsigned flags)
{
    ShowTaggedModal(tag, text, flags);
}

extern "C" __declspec(dllexport) int NcpCore_ModalUpdate(int tag, const char* text, unsigned flags)
{
    return UpdateTaggedModal(tag, text, flags) ? 1 : 0;
}

extern "C" __declspec(dllexport) void NcpCore_ModalClose(int tag)
{
    CloseTaggedModal(tag);
}

extern "C" __declspec(dllexport) int NcpCore_ModalTakeChoice(int tag)
{
    return static_cast<int>(TakeTaggedModalChoice(tag));
}

extern "C" __declspec(dllexport) int NcpCore_ModalIsShownOrQueued(int tag)
{
    return IsTaggedModalShownOrQueued(tag) ? 1 : 0;
}

// 1 in the main menu with no level loaded or loading: where updates and add-ons are offered and got ready.
extern "C" bool TryGetClcStateX64(int* outValue);
extern "C" __declspec(dllexport) int NcpCore_AtMainMenu()
{
    int state = -1;
    return !TryGetClcStateX64(&state) || state == 0 ? 1 : 0; // (Multiplayer: not known there, so it is not waited for)
}

// Release status of this version from the repo's versions.json, e.g. "LTS" -- shown in the watermark and launch toast.
extern "C" __declspec(dllexport) void NcpCore_SetVersionStatus(const char* label)
{
    SetVersionStatusLabel(label);
}
