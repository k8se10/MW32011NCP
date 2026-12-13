// viewmodel_mask_x64.cpp -- the first-person weapon's exact silhouette (2026-12-13).
//
// RB_DrawView draws the weapon and arms as their own list, first in the lit pass, right after the scene target is
// cleared (FUN_1401b1d40, the only list function that applies r_fog_depthhack_scale, "Fog color scale for viewmodel";
// re_notes/x64_migration/viewmodel_draw_identification.md). So when that function returns, the depth buffer holds the
// weapon and nothing else. This hooks it, and copies the depth there (the fork's CopyBoundDepthStencil: recorded in
// DXVK's own command stream, no flush, no engine state touched). The ray-traced composite leaves those pixels alone,
// and sun-shadow shaders bound inside the list keep the engine's original.
#include <windows.h>
#include <d3d9.h>
#include <cstdio>
#include <cstdint>
#include "../third_party/minhook/include/MinHook.h"
#include "mod_config.h"
#include "signature_scan.h"
#include "dxvk_interop_x64.h"

extern void LogFromController(const char* msg);
void* GetLastKnownRenderDevice();

namespace {
constexpr const char* kViewmodelListSig =
    "48 89 5C 24 08 48 89 74 24 10 57 B8 60 18 00 00 E8 ?? ?? ?? ?? 48 2B E0 48 8B DA 49 8B F0 48 8D 91 40 03 00 00 "
    "48 8B F9 48 8D 4C 24 40 41 B8 01 00 00 00 E8 ?? ?? ?? ?? 8B 97 D0 09 00 00 48 8D 4C 24 40 E8 ?? ?? ?? ?? 48 8D 97 "
    "50 01 00 00 48 8D 4C 24 40 E8 ?? ?? ?? ?? 48 8B 05";

typedef void (*DrawList_t)(void* view, void* list, void* state, void* extra);
DrawList_t g_orig = nullptr;
bool g_inList = false;
IDirect3DSurface9* g_snap = nullptr;
IDirect3DDevice9* g_snapDevice = nullptr;
D3DSURFACE_DESC g_snapDesc = {};
ULONGLONG g_snapStampMs = 0;
unsigned long long g_calls = 0;
ULONGLONG g_lastListMs = 0;          // when the viewmodel list last ran
const char* g_snapFail = "no snapshot yet"; // why the last snapshot attempt did not produce a copy (null = it did)

void Log(const char* m)
{
    char b[260];
    sprintf_s(b, "[viewmodel] %s", m);
    LogFromController(b);
}

bool Wanted()
{
    return g_modConfig.rayTracingEnabled && g_modConfig.rayTracedAO && g_modConfig.rayTracingCompositeMidFrame;
}

void Snapshot()
{
    IDirect3DDevice9* dev = static_cast<IDirect3DDevice9*>(GetLastKnownRenderDevice());
    if (!dev) return;
    g_snapFail = "no depth-stencil bound, or it is multisampled";
    IDirect3DSurface9* ds = nullptr;
    if (FAILED(dev->GetDepthStencilSurface(&ds)) || !ds) return;
    D3DSURFACE_DESC d = {};
    const HRESULT dhr = ds->GetDesc(&d);
    ds->Release();
    if (FAILED(dhr) || d.MultiSampleType != D3DMULTISAMPLE_NONE) return;
    if (g_snap && (g_snapDevice != dev || d.Width != g_snapDesc.Width || d.Height != g_snapDesc.Height || d.Format != g_snapDesc.Format)) {
        g_snap->Release();
        g_snap = nullptr;
    }
    if (!g_snap) {
        if (FAILED(dev->CreateDepthStencilSurface(d.Width, d.Height, d.Format, D3DMULTISAMPLE_NONE, 0, FALSE, &g_snap, nullptr)) || !g_snap) return;
        g_snapDevice = dev;
        g_snapDesc = d;
        char b[160];
        sprintf_s(b, "weapon depth snapshot surface created: %ux%u (%.0f MB).", d.Width, d.Height, d.Width * d.Height * 4.0 / 1048576.0);
        Log(b);
    }
    g_snapFail = "snapshot surface or depth copy failed";
    ID3D9VkExtTessellationX64* ext = nullptr;
    if (FAILED(dev->QueryInterface(IID_ID3D9VkExtTessellation_X64, reinterpret_cast<void**>(&ext))) || !ext) return;
    if (SUCCEEDED(ext->CopyBoundDepthStencil(g_snap))) { g_snapStampMs = GetTickCount64(); g_snapFail = nullptr; }
    ext->Release();
}

void Hook_ViewmodelList(void* view, void* list, void* state, void* extra)
{
    g_inList = true;
    g_orig(view, list, state, extra);
    g_inList = false;
    ++g_calls;
    g_lastListMs = GetTickCount64();
    if (g_calls == 1 || g_calls == 2000) {
        char b[120];
        sprintf_s(b, "viewmodel list drawn %llu time(s).", g_calls);
        Log(b);
    }
    if (Wanted()) Snapshot();
}
} // namespace

extern "C" bool RtInViewmodelListX64() { return g_inList; }

// The weapon-only depth copy made this frame, or null.
extern "C" void* RtGetWeaponDepthSurfaceX64()
{
    return (g_snap && GetTickCount64() - g_snapStampMs < 100) ? g_snap : nullptr;
}

// Why there is no fresh weapon-only copy (for the composite's fallback log line).
extern "C" void RtDescribeWeaponDepthX64(char* out, size_t size)
{
    const ULONGLONG now = GetTickCount64();
    snprintf(out, size, "viewmodel list last ran %llu ms ago, last copy %llu ms ago%s%s", g_lastListMs ? now - g_lastListMs : 0ull,
             g_snapStampMs ? now - g_snapStampMs : 0ull, g_snapFail ? ", last attempt: " : "", g_snapFail ? g_snapFail : "");
}

// Default-pool surface: must not outlive a device Reset.
extern "C" void RtReleaseViewmodelResourcesX64()
{
    if (g_snap) { g_snap->Release(); g_snap = nullptr; }
    g_snapStampMs = 0;
}

extern "C" void InstallViewmodelHookX64()
{
    static bool s_done = false;
    if (s_done || !g_modConfig.rayTracingEnabled) return;
    s_done = true;
    const SigScan::Result r = SigScan::FindPatternInMainModule(kViewmodelListSig);
    if (!r.found) { Log("viewmodel list signature not found; the composite falls back to the depth threshold mask."); return; }
    void* target = reinterpret_cast<void*>(r.address);
    if (MH_CreateHook(target, reinterpret_cast<void*>(&Hook_ViewmodelList), reinterpret_cast<void**>(&g_orig)) != MH_OK ||
        MH_EnableHook(target) != MH_OK) {
        Log("viewmodel list hook failed.");
        return;
    }
    Log("viewmodel list hooked.");
}
