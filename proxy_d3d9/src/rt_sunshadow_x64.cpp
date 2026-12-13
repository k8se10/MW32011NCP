// rt_sunshadow_x64.cpp -- ray-traced sun shadows, the engine side (2026-12-12).
//
// Design: re_notes/x64_migration/rt_design_dxvk.md section 5.3. The trace itself lives in rt_ao_x64.cpp (one extra
// ray per visible pixel toward the sun, written to a screen-sized visibility texture). This file makes the engine
// read that texture instead of its shadow map:
//   * CreatePixelShader: every sun-shadow pixel shader is rewritten by RtSunShadow::PatchSunShadowShader so its
//     shadow-map taps read a screen-space texture at sampler s5 (at vPos * c223); the patched shader is handed back
//     to the engine in place of the original.
//   * SetPixelShader: when a patched shader is bound, the visibility texture goes to s5 and c223 gets 1 / viewport
//     size. Secondary views (other aspect than the main one) get a 1x1 white texture, i.e. fully lit. When the
//     engine moves on to any other shader, its own s5 texture is put back (spot-light shadows share s5).
//   * SetTexture (a stage-5 filter called from texture_viewport_capture's shared hook): while a patched shader is
//     current, the engine's own s5 binding is swapped for ours, whichever order it sets state in.
//   * SetPixelShaderConstantF: the sun direction is the engine's `fogSunDir` constant; its register is read from each
//     shader's constant table and the value is captured as the engine sets it.
//
// Known limits of this first version (documented in PATCHNOTES): characters, vehicles and other dynamic objects are
// not in the ray-traced scene, so they neither cast nor receive these shadows (they are treated as lit); shadows are
// hard-edged. The whole feature is off by default and needs a game restart to switch (shaders are patched as the
// engine creates them).
#include <windows.h>
#include <d3d9.h>
#include <cstdio>
#include <cstring>
#include <cstdint>
#include <cmath>
#include <unordered_map>
#include <vector>
#include "../third_party/minhook/include/MinHook.h"
#include "mod_config.h"
#include "rt_sunshadow_patch.h"

extern void LogFromController(const char* msg);
extern "C" void RtSetSunDirectionX64(float x, float y, float z);       // rt_ao_x64.cpp
extern "C" void* RtGetSunVisibilityTextureX64(int* mainW, int* mainH); // rt_ao_x64.cpp

namespace {

constexpr int kVtCreatePixelShader = 106;
constexpr int kVtSetPixelShader = 107;
constexpr int kVtSetPixelShaderConstantF = 109;
constexpr int kVtSetTexture = 65;
constexpr DWORD kShadowStage = 5;
constexpr int kPatchConstReg = 223; // ps_3_0 has c0..c223; the engine never sets the last one

typedef HRESULT(WINAPI* CreatePs_t)(void*, const DWORD*, void**);
typedef HRESULT(WINAPI* SetPs_t)(void*, void*);
typedef HRESULT(WINAPI* SetPsF_t)(void*, UINT, const float*, UINT);

CreatePs_t g_origCreatePs = nullptr;
SetPs_t g_origSetPs = nullptr;
SetPsF_t g_origSetPsF = nullptr;

bool g_active = false;
struct PsInfo { bool patched; int fogSunReg; };
std::unordered_map<void*, PsInfo> g_ps;
SRWLOCK g_lock = SRWLOCK_INIT;

float g_psConst[224][4] = {};   // the last value the engine set for each pixel shader constant register
bool g_curPatched = false;
int g_curFogReg = -1;
void* g_engineS5 = nullptr;     // what the engine last bound at s5 (not ours)
void* g_boundS5 = nullptr;      // what we have bound at s5 for the current patched shader
bool g_internalSet = false;     // true while we call SetTexture ourselves
IDirect3DTexture9* g_white = nullptr;
bool g_dirLogged = false;
int g_patchedCount = 0, g_failedCount = 0;
float g_lastDir[3] = {};

void Log(const char* m)
{
    char b[240];
    sprintf_s(b, "[rt-sun] %s", m);
    LogFromController(b);
}

size_t ShaderLengthDwords(const DWORD* t)
{
    for (size_t i = 1; i < 200000;) {
        const DWORD tok = t[i];
        const DWORD op = tok & 0xFFFF;
        if (op == 0xFFFF) return i + 1;
        if (op == 0xFFFE) { i += 1 + ((tok >> 16) & 0x7FFF); continue; }
        i += 1 + ((tok >> 24) & 0xF);
    }
    return 0;
}

// Register index of a named constant in the shader's constant table, or -1.
int FindConstantRegister(const DWORD* t, size_t n, const char* name)
{
    for (size_t i = 1; i < n;) {
        const DWORD tok = t[i];
        const DWORD op = tok & 0xFFFF;
        if (op == 0xFFFF) break;
        if (op == 0xFFFE) {
            const size_t cnt = (tok >> 16) & 0x7FFF;
            if (cnt >= 8 && i + 1 + cnt <= n && t[i + 1] == 0x42415443u) { // 'CTAB'
                const uint8_t* base = reinterpret_cast<const uint8_t*>(&t[i + 2]);
                const size_t bytes = (cnt - 1) * 4;
                if (bytes < 28) return -1;
                uint32_t count = 0, infoOff = 0;
                memcpy(&count, base + 12, 4);
                memcpy(&infoOff, base + 16, 4);
                if (count > 512 || infoOff + static_cast<size_t>(count) * 20 > bytes) return -1;
                for (uint32_t k = 0; k < count; ++k) {
                    const uint8_t* ci = base + infoOff + k * 20;
                    uint32_t nameOff = 0;
                    uint16_t regSet = 0, regIdx = 0;
                    memcpy(&nameOff, ci, 4);
                    memcpy(&regSet, ci + 4, 2);
                    memcpy(&regIdx, ci + 6, 2);
                    if (nameOff >= bytes) continue;
                    const size_t maxLen = bytes - nameOff;
                    if (strnlen(reinterpret_cast<const char*>(base + nameOff), maxLen) == maxLen) continue;
                    if (strcmp(reinterpret_cast<const char*>(base + nameOff), name) == 0 && regSet == 2 /*D3DXRS_FLOAT4*/)
                        return regIdx;
                }
                return -1;
            }
            i += 1 + cnt;
            continue;
        }
        i += 1 + ((tok >> 24) & 0xF);
    }
    return -1;
}

// No SEH here, so it may use std::vector.
bool TryPatch(const DWORD* fn, size_t len, std::vector<uint32_t>& out)
{
    const uint32_t* t = reinterpret_cast<const uint32_t*>(fn);
    if (!RtSunShadow::IsSunShadowShader(t, len)) return false;
    return RtSunShadow::PatchSunShadowShader(t, len, kPatchConstReg, out);
}

// No SEH here (it holds a std::vector); the caller wraps it.
void InspectAndPatch(void* This, const DWORD* fn, size_t len, void** out, PsInfo& info, void*& result)
{
    info.fogSunReg = FindConstantRegister(fn, len, "fogSunDir");
    std::vector<uint32_t> patched;
    if (!g_active || !TryPatch(fn, len, patched)) return;
    void* np = nullptr;
    if (SUCCEEDED(g_origCreatePs(This, reinterpret_cast<const DWORD*>(patched.data()), &np)) && np) {
        static_cast<IUnknown*>(*out)->Release();
        *out = np;
        result = np;
        info.patched = true;
        ++g_patchedCount;
    } else {
        ++g_failedCount; // keep the original shader
    }
}

HRESULT WINAPI Hook_CreatePixelShader(void* This, const DWORD* fn, void** out)
{
    HRESULT hr = g_origCreatePs(This, fn, out);
    if (FAILED(hr) || !out || !*out || !fn) return hr;
    PsInfo info = { false, -1 };
    void* result = *out;
    __try {
        const size_t len = ShaderLengthDwords(fn);
        if (len) InspectAndPatch(This, fn, len, out, info, result);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        // keep whatever the engine got
    }
    {
        static bool s_fogLogged = false;
        if (info.fogSunReg >= 0 && !s_fogLogged) {
            s_fogLogged = true;
            char b[120];
            sprintf_s(b, "first pixel shader with a fogSunDir constant created (register c%d).", info.fogSunReg);
            Log(b);
        }
    }
    AcquireSRWLockExclusive(&g_lock);
    g_ps[result] = info;
    ReleaseSRWLockExclusive(&g_lock);
    if (info.patched && g_patchedCount <= 3) {
        char b[120];
        sprintf_s(b, "patched sun-shadow pixel shader #%d.", g_patchedCount);
        Log(b);
    }
    return hr;
}

// Reads the engine's fogSunDir straight from the device (the constants it set for the shader that is bound now).
void UpdateSunDirection(IDirect3DDevice9* dev)
{
    if (g_curFogReg < 0 || g_curFogReg >= 224 || !dev) return;
    static unsigned s_binds = 0;
    ++s_binds;
    if (g_dirLogged && (s_binds & 255u) != 0) return; // known: re-read now and then in case a script changes the light
    float v[4] = {};
    const HRESULT ghr = dev->GetPixelShaderConstantF(static_cast<UINT>(g_curFogReg), v, 1);
    static int s_getLogs = 0;
    if (s_getLogs < 4) {
        ++s_getLogs;
        char gb[200];
        sprintf_s(gb, "read fogSunDir (c%d) from the device: hr=0x%08lX value=(%.3f, %.3f, %.3f, %.3f).", g_curFogReg,
                  static_cast<unsigned long>(ghr), v[0], v[1], v[2], v[3]);
        Log(gb);
    }
    if (FAILED(ghr)) return;
    float x = v[0], y = v[1], z = v[2];
    const float len = sqrtf(x * x + y * y + z * z);
    static int s_rejectLogs = 0;
    if (!(len > 0.5f && len < 1.5f)) {
        if (s_rejectLogs < 3) {
            ++s_rejectLogs;
            char b[160];
            sprintf_s(b, "fogSunDir (c%d) is not a unit vector yet: (%.3f, %.3f, %.3f, %.3f).", g_curFogReg, v[0], v[1], v[2], v[3]);
            Log(b);
        }
        return;
    }
    x /= len; y /= len; z /= len;
    if (z < 0.0f) { x = -x; y = -y; z = -z; } // toward the sun, which is above the horizon
    if (fabsf(x - g_lastDir[0]) < 1e-4f && fabsf(y - g_lastDir[1]) < 1e-4f && fabsf(z - g_lastDir[2]) < 1e-4f) return;
    g_lastDir[0] = x; g_lastDir[1] = y; g_lastDir[2] = z;
    RtSetSunDirectionX64(x, y, z);
    if (!g_dirLogged) {
        g_dirLogged = true;
        char b[160];
        sprintf_s(b, "sun direction from the engine's fogSunDir constant (c%d): (%.3f, %.3f, %.3f).", g_curFogReg, x, y, z);
        Log(b);
    }
}

HRESULT WINAPI Hook_SetPixelShaderConstantF(void* This, UINT start, const float* data, UINT count)
{
    HRESULT hr = g_origSetPsF(This, start, data, count);
    if (data && start < 224 && start != static_cast<UINT>(kPatchConstReg)) {
        const UINT n = (start + count > 224) ? 224 - start : count;
        memcpy(g_psConst[start], data, n * 16);
    }
    return hr;
}

IDirect3DTexture9* GetWhiteTexture(IDirect3DDevice9* dev)
{
    if (g_white) return g_white;
    IDirect3DTexture9* t = nullptr;
    if (FAILED(dev->CreateTexture(1, 1, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &t, nullptr)) || !t) return nullptr;
    D3DLOCKED_RECT lr;
    if (SUCCEEDED(t->LockRect(0, &lr, nullptr, 0))) {
        *static_cast<uint32_t*>(lr.pBits) = 0xFFFFFFFFu;
        t->UnlockRect(0);
    }
    g_white = t;
    return g_white;
}

void SetS5(IDirect3DDevice9* dev, void* tex)
{
    g_internalSet = true;
    dev->SetTexture(kShadowStage, static_cast<IDirect3DBaseTexture9*>(tex));
    g_internalSet = false;
}

HRESULT WINAPI Hook_SetPixelShader(void* This, void* ps)
{
    HRESULT hr = g_origSetPs(This, ps);
    PsInfo info = { false, -1 };
    if (ps) {
        AcquireSRWLockShared(&g_lock);
        auto it = g_ps.find(ps);
        if (it != g_ps.end()) info = it->second;
        ReleaseSRWLockShared(&g_lock);
    }
    if (!g_active) return hr;
    {
        static unsigned s_calls = 0;
        ++s_calls;
        if (s_calls == 1 || s_calls == 2000 || s_calls == 200000) {
            char cb[160];
            sprintf_s(cb, "SetPixelShader hook calls so far: %u (this one: known=%d patched=%d fogReg=%d).", s_calls,
                      ps ? 1 : 0, info.patched ? 1 : 0, info.fogSunReg);
            Log(cb);
        }
    }
    g_curFogReg = info.fogSunReg;
    IDirect3DDevice9* dev = static_cast<IDirect3DDevice9*>(This);
    if (info.fogSunReg >= 0) UpdateSunDirection(dev);

    if (info.patched) {
        D3DVIEWPORT9 vp = {};
        void* use = nullptr;
        if (SUCCEEDED(dev->GetViewport(&vp)) && vp.Width > 0 && vp.Height > 0) {
            int mw = 0, mh = 0;
            void* vis = RtGetSunVisibilityTextureX64(&mw, &mh);
            // The main view has the aspect of the image the trace was made for; other views stay fully lit.
            const bool mainView = vis && mw > 0 && mh > 0 &&
                fabs(static_cast<double>(vp.Width) * mh - static_cast<double>(vp.Height) * mw) < 0.02 * vp.Height * mw;
            use = mainView ? vis : static_cast<void*>(GetWhiteTexture(dev));
            const float c[4] = { 1.0f / static_cast<float>(vp.Width), 1.0f / static_cast<float>(vp.Height), 0.0f, 0.0f };
            g_origSetPsF(This, kPatchConstReg, c, 1);
        } else {
            use = GetWhiteTexture(dev);
        }
        {
            static int s_patchedBinds = 0;
            if (s_patchedBinds < 4) {
                ++s_patchedBinds;
                char pb[200];
                sprintf_s(pb, "patched shader bound: viewport %lux%lu, visibility texture %s.", vp.Width, vp.Height,
                          use ? (use == g_white ? "white (lit)" : "the traced one") : "none");
                Log(pb);
            }
        }
        g_boundS5 = use;
        g_curPatched = true;
        if (use) SetS5(dev, use);
    } else if (g_curPatched) {
        g_curPatched = false;
        g_boundS5 = nullptr;
        SetS5(dev, g_engineS5); // give spot shadows (and anything else at s5) the engine's own texture back
    }
    return hr;
}

} // namespace

// Called from the shared SetTexture hook before the real call; returns the texture to actually bind.
extern "C" void* RtSunShadowSetTextureFilterX64(DWORD stage, void* texture)
{
    if (!g_active || stage != kShadowStage || g_internalSet) return texture;
    g_engineS5 = texture;
    return (g_curPatched && g_boundS5) ? g_boundS5 : texture;
}

extern "C" bool RtSunShadowWantsHooksX64()
{
    return g_modConfig.rayTracingEnabled && g_modConfig.rayTracedSunShadows && g_modConfig.rayTracedAO &&
           g_modConfig.graphicsApi == GraphicsApi::Vulkan;
}

extern "C" void InstallRtSunShadowHooksX64(void* realDevice)
{
    if (g_active || !realDevice || !RtSunShadowWantsHooksX64()) return;
    void** vt = *reinterpret_cast<void***>(realDevice);
    bool ok = true;
    auto hook = [&](void* target, void* detour, void** orig, const char* name) {
        if (MH_CreateHook(target, detour, orig) != MH_OK || MH_EnableHook(target) != MH_OK) {
            char b[96];
            sprintf_s(b, "hook %s failed; RT sun shadows stay off.", name);
            Log(b);
            ok = false;
        }
    };
    hook(vt[kVtCreatePixelShader], reinterpret_cast<void*>(&Hook_CreatePixelShader), reinterpret_cast<void**>(&g_origCreatePs), "CreatePixelShader");
    hook(vt[kVtSetPixelShader], reinterpret_cast<void*>(&Hook_SetPixelShader), reinterpret_cast<void**>(&g_origSetPs), "SetPixelShader");
    hook(vt[kVtSetPixelShaderConstantF], reinterpret_cast<void*>(&Hook_SetPixelShaderConstantF), reinterpret_cast<void**>(&g_origSetPsF), "SetPixelShaderConstantF");
    g_active = ok;
    Log(ok ? "RT sun shadow hooks installed (sun-shadow pixel shaders are patched as the engine creates them)."
           : "RT sun shadow hooks incomplete.");
}
