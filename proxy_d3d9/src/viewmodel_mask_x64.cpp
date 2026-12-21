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
extern "C" bool NcpPluginWantsViewmodelPassX64();                        // core_plugin_api_x64.cpp
extern "C" void NcpPluginRaiseViewmodelPassX64(void* device, void* view); // core_plugin_api_x64.cpp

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

// ---- Plugin side (Core API v7) ----------------------------------------------------------------------------------
// The same moment serves plugins: a mask texture of the gun (white where it is), built here once per frame for every
// plugin, and the viewmodel-pass callbacks, raised right after it with the depth buffer still holding only the gun.
bool g_pluginsWant = false;             // a plugin asked for the pass or the mask (the hook is installed for them)
bool g_maskWanted = false;              // a plugin asked for the mask at least once
IDirect3DTexture9* g_mask = nullptr;    // A8R8G8B8, the depth buffer's size
ULONGLONG g_maskStampMs = 0;
void* g_passView = nullptr;             // the view being drawn, while the plugin callbacks run

// A quad at depth 0.99 (about 400 units at the game's near plane of 4: past any gun, and nothing else is in the
// depth buffer yet) passes a GREATER test only where the gun is nearer. Fixed function, white from the texture
// factor: no shader needed.
void BuildMask(IDirect3DDevice9* dev)
{
    IDirect3DSurface9 *ds = nullptr, *rt = nullptr, *maskSurf = nullptr;
    if (FAILED(dev->GetDepthStencilSurface(&ds)) || !ds) return;
    D3DSURFACE_DESC d = {};
    if (FAILED(ds->GetDesc(&d)) || d.MultiSampleType != D3DMULTISAMPLE_NONE) { ds->Release(); return; }
    if (g_mask) {
        D3DSURFACE_DESC m = {};
        g_mask->GetLevelDesc(0, &m);
        if (m.Width != d.Width || m.Height != d.Height) { g_mask->Release(); g_mask = nullptr; }
    }
    if (!g_mask) {
        if (FAILED(dev->CreateTexture(d.Width, d.Height, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &g_mask, nullptr)) || !g_mask) {
            ds->Release();
            return;
        }
        char b[160];
        sprintf_s(b, "plugin gun mask created: %ux%u.", d.Width, d.Height);
        Log(b);
    }
    IDirect3DStateBlock9* saved = nullptr;
    if (FAILED(dev->CreateStateBlock(D3DSBT_ALL, &saved)) || !saved) { ds->Release(); return; }
    dev->GetRenderTarget(0, &rt);
    g_mask->GetSurfaceLevel(0, &maskSurf);
    dev->SetRenderTarget(0, maskSurf);
    dev->SetDepthStencilSurface(ds);
    dev->Clear(0, nullptr, D3DCLEAR_TARGET, 0, 1.0f, 0);
    dev->SetRenderState(D3DRS_ZENABLE, TRUE);
    dev->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    dev->SetRenderState(D3DRS_ZFUNC, D3DCMP_GREATER);
    dev->SetRenderState(D3DRS_STENCILENABLE, FALSE);
    dev->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
    dev->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    dev->SetRenderState(D3DRS_COLORWRITEENABLE, 0xF);
    dev->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
    dev->SetRenderState(D3DRS_FOGENABLE, FALSE);
    dev->SetRenderState(D3DRS_TEXTUREFACTOR, 0xFFFFFFFF);
    dev->SetVertexShader(nullptr);
    dev->SetPixelShader(nullptr);
    dev->SetTexture(0, nullptr);
    dev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    dev->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TFACTOR);
    dev->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    dev->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TFACTOR);
    dev->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    const float w = static_cast<float>(d.Width) - 0.5f, h = static_cast<float>(d.Height) - 0.5f, z = 0.99f;
    const float quad[4][4] = { { -0.5f, -0.5f, z, 1 }, { w, -0.5f, z, 1 }, { -0.5f, h, z, 1 }, { w, h, z, 1 } };
    dev->SetFVF(D3DFVF_XYZRHW);
    dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, quad, sizeof(quad[0]));
    dev->SetRenderTarget(0, rt);
    dev->SetDepthStencilSurface(ds);
    saved->Apply();
    saved->Release();
    if (maskSurf) maskSurf->Release();
    if (rt) rt->Release();
    ds->Release();
    g_maskStampMs = GetTickCount64();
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
    if (g_pluginsWant) {
        IDirect3DDevice9* dev = static_cast<IDirect3DDevice9*>(GetLastKnownRenderDevice());
        if (dev) {
            if (g_maskWanted) BuildMask(dev); // before the callbacks, so nothing they draw gets into the mask
            if (NcpPluginWantsViewmodelPassX64()) {
                g_passView = view;
                NcpPluginRaiseViewmodelPassX64(dev, view);
                g_passView = nullptr;
            }
        }
    }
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
    if (g_mask) { g_mask->Release(); g_mask = nullptr; }
    g_maskStampMs = 0;
    if (g_snap) { g_snap->Release(); g_snap = nullptr; }
    g_snapStampMs = 0;
}

// The gun mask for plugins: this frame's (built within the last 100 ms), with a reference added, or null.
extern "C" void* NcpAcquireViewmodelMaskX64()
{
    g_maskWanted = true;
    if (!g_mask || GetTickCount64() - g_maskStampMs > 100) return nullptr;
    g_mask->AddRef();
    return g_mask;
}

// The view the game is drawing, while a viewmodel-pass callback runs; null otherwise.
extern "C" void* NcpViewmodelPassViewX64() { return g_passView; }

extern "C" void InstallViewmodelHookX64();
extern "C" void NcpEnsureViewmodelHookForPluginsX64(bool mask)
{
    g_pluginsWant = true;
    if (mask) g_maskWanted = true;
    InstallViewmodelHookX64();
}

extern "C" void InstallViewmodelHookX64()
{
    static bool s_done = false;
    if (s_done || !(g_modConfig.rayTracingEnabled || g_pluginsWant)) return;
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
