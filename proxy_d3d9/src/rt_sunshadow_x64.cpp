// rt_sunshadow_x64.cpp -- ray-traced sun shadows, the engine side (2026-12-12).
//
// Design: re_notes/x64_migration/rt_design_dxvk.md section 5.3. The trace itself lives in rt_ao_x64.cpp (one extra
// ray per visible pixel toward the sun, written to a screen-sized visibility texture). This file makes the engine
// read that texture instead of its shadow map:
//   * CreatePixelShader: every sun-shadow pixel shader gets a second, patched copy (RtSunShadow::PatchSunShadowShader)
//     whose shadow-map taps read a screen-space texture at sampler s5 (at vPos * c223).
//   * SetPixelShader: when a patched shader is bound, the visibility texture goes to s5 and c223 gets 1 / viewport
//     size. The engine keeps its ORIGINAL shaders: the patched copy is only swapped in at bind time while a fresh
//     trace exists and the view is the main one, so with no trace the game runs exactly as before. When the engine
//     moves on to any other shader, its own s5 texture is put back (spot-light shadows share s5).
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
#include "rt_debug_x64.h"

extern void LogFromController(const char* msg);
extern "C" void RtSetSunDirectionX64(float x, float y, float z);       // rt_ao_x64.cpp
extern "C" void* RtGetSunVisibilityTextureX64(int* mainW, int* mainH); // rt_ao_x64.cpp
extern "C" bool RtInViewmodelListX64();                               // viewmodel_mask_x64.cpp
extern "C" bool RtGetSunTraceCameraX64(RtCameraX64* out);               // rt_ao_x64.cpp

namespace {

constexpr int kVtCreatePixelShader = 106;
constexpr int kVtCreateVertexShader = 91;
constexpr int kVtSetVertexShader = 92;
constexpr int kVtSetPixelShader = 107;
constexpr int kVtSetPixelShaderConstantF = 109;
constexpr int kVtSetTexture = 65;
constexpr DWORD kShadowStage = 5;
constexpr int kPatchConstBase = 221; // c221..c223: the reprojection rows (ps_3_0 has c0..c223; the engine never sets these)

typedef HRESULT(WINAPI* CreatePs_t)(void*, const DWORD*, void**);
typedef HRESULT(WINAPI* SetPs_t)(void*, void*);
typedef HRESULT(WINAPI* SetPsF_t)(void*, UINT, const float*, UINT);
typedef HRESULT(WINAPI* CreateVs_t)(void*, const DWORD*, void**);
typedef HRESULT(WINAPI* SetVs_t)(void*, void*);

CreatePs_t g_origCreatePs = nullptr;
SetPs_t g_origSetPs = nullptr;
SetPsF_t g_origSetPsF = nullptr;
CreateVs_t g_origCreateVs = nullptr;
SetVs_t g_origSetVs = nullptr;
std::unordered_map<void*, int> g_vsLookupReg; // vertex shader -> register of its shadowLookupMatrix (first of 4)
SRWLOCK g_vsLock = SRWLOCK_INIT;
int g_curVsLookupReg = -1;

bool g_active = false;
struct PsInfo { void* variant; int fogSunReg; }; // variant = the patched copy of a sun-shadow shader (the engine keeps the original)
std::unordered_map<void*, PsInfo> g_ps;
SRWLOCK g_lock = SRWLOCK_INIT;

float g_psConst[224][4] = {};   // the last value the engine set for each pixel shader constant register
bool g_curPatched = false;
int g_curFogReg = -1;
void* g_engineS5 = nullptr;     // what the engine last bound at s5 (not ours)
void* g_boundS5 = nullptr;      // what we have bound at s5 for the current patched shader
bool g_internalSet = false;     // true while we call SetTexture ourselves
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
    return RtSunShadow::PatchSunShadowShader(t, len, kPatchConstBase, out);
}

// No SEH here (it holds a std::vector); the caller wraps it.
void InspectAndPatch(void* This, const DWORD* fn, size_t len, void** out, PsInfo& info, void*& result)
{
    info.fogSunReg = FindConstantRegister(fn, len, "fogSunDir");
    std::vector<uint32_t> patched;
    if (!g_active || !TryPatch(fn, len, patched)) return;
    void* np = nullptr;
    if (SUCCEEDED(g_origCreatePs(This, reinterpret_cast<const DWORD*>(patched.data()), &np)) && np) {
        info.variant = np; // the engine keeps the original; the variant is swapped in at bind time while a trace is live
        ++g_patchedCount;
    } else {
        ++g_failedCount; // keep the original shader
    }
}

HRESULT WINAPI Hook_CreatePixelShader(void* This, const DWORD* fn, void** out)
{
    HRESULT hr = g_origCreatePs(This, fn, out);
    if (FAILED(hr) || !out || !*out || !fn) return hr;
    PsInfo info = { nullptr, -1 };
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
    if (info.variant && g_patchedCount <= 3) {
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

HRESULT WINAPI Hook_CreateVertexShader(void* This, const DWORD* fn, void** out)
{
    HRESULT hr = g_origCreateVs(This, fn, out);
    if (FAILED(hr) || !out || !*out || !fn) return hr;
    int reg = -1;
    __try {
        const size_t len = ShaderLengthDwords(fn);
        if (len) reg = FindConstantRegister(fn, len, "shadowLookupMatrix");
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        reg = -1;
    }
    if (reg >= 0) {
        AcquireSRWLockExclusive(&g_vsLock);
        g_vsLookupReg[*out] = reg;
        ReleaseSRWLockExclusive(&g_vsLock);
    }
    return hr;
}

HRESULT WINAPI Hook_SetVertexShader(void* This, void* vs)
{
    HRESULT hr = g_origSetVs(This, vs);
    int reg = -1;
    if (vs) {
        AcquireSRWLockShared(&g_vsLock);
        auto it = g_vsLookupReg.find(vs);
        if (it != g_vsLookupReg.end()) reg = it->second;
        ReleaseSRWLockShared(&g_vsLock);
    }
    g_curVsLookupReg = reg;
    return hr;
}

// The sun is an orthographic shadow projection, so the third row of its lookup matrix (the depth axis) is the sun
// direction up to scale and sign. Read while a sun-shadow pixel shader is being bound, from the vertex shader bound with it.
void UpdateSunDirectionFromShadowMatrix(IDirect3DDevice9* dev)
{
    if (g_curVsLookupReg < 0 || g_curVsLookupReg + 4 > 256 || !dev) return;
    static unsigned s_binds = 0;
    ++s_binds;
    if (g_dirLogged && (s_binds & 1023u) != 0) return;
    float m[4][4] = {};
    const HRESULT hr = dev->GetVertexShaderConstantF(static_cast<UINT>(g_curVsLookupReg), &m[0][0], 4);
    static int s_logs = 0;
    auto len3 = [](const float* r) { return sqrtf(r[0] * r[0] + r[1] * r[1] + r[2] * r[2]); };
    const float l0 = len3(m[0]), l1 = len3(m[1]), l2 = len3(m[2]);
    if (s_logs < 4) {
        ++s_logs;
        char b[240];
        sprintf_s(b, "sun shadow matrix (vs c%d) hr=0x%08lX rows: (%.4f %.4f %.4f %.4f) (%.4f %.4f %.4f %.4f) (%.4f %.4f %.4f %.4f).",
                  g_curVsLookupReg, static_cast<unsigned long>(hr), m[0][0], m[0][1], m[0][2], m[0][3], m[1][0], m[1][1],
                  m[1][2], m[1][3], m[2][0], m[2][1], m[2][2], m[2][3]);
        Log(b);
    }
    if (FAILED(hr) || !(l0 > 1e-9f) || !(l1 > 1e-9f) || !(l2 > 1e-9f)) return;
    // An orthographic sun matrix has mutually perpendicular axis rows; anything else is not the sun's matrix.
    auto dot3 = [](const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
    if (fabsf(dot3(m[0], m[2])) > 0.05f * l0 * l2 || fabsf(dot3(m[1], m[2])) > 0.05f * l1 * l2 || fabsf(dot3(m[0], m[1])) > 0.05f * l0 * l1)
        return;
    float x = m[2][0] / l2, y = m[2][1] / l2, z = m[2][2] / l2;
    if (z < 0.0f) { x = -x; y = -y; z = -z; } // toward the sun, which is above the horizon
    if (fabsf(x - g_lastDir[0]) < 1e-4f && fabsf(y - g_lastDir[1]) < 1e-4f && fabsf(z - g_lastDir[2]) < 1e-4f) return;
    g_lastDir[0] = x; g_lastDir[1] = y; g_lastDir[2] = z;
    RtSetSunDirectionX64(x, y, z);
    if (!g_dirLogged) {
        g_dirLogged = true;
        char b[160];
        sprintf_s(b, "sun direction from the sun shadow matrix: (%.3f, %.3f, %.3f).", x, y, z);
        Log(b);
    }
}

HRESULT WINAPI Hook_SetPixelShaderConstantF(void* This, UINT start, const float* data, UINT count)
{
    HRESULT hr = g_origSetPsF(This, start, data, count);
    if (data && start < static_cast<UINT>(kPatchConstBase)) {
        const UINT n = (start + count > static_cast<UINT>(kPatchConstBase)) ? static_cast<UINT>(kPatchConstBase) - start : count;
        memcpy(g_psConst[start], data, n * 16);
    }
    return hr;
}

void SetS5(IDirect3DDevice9* dev, void* tex)
{
    g_internalSet = true;
    dev->SetTexture(kShadowStage, static_cast<IDirect3DBaseTexture9*>(tex));
    g_internalSet = false;
}

// The three constants the patched shaders use to turn their sun coordinate s (= worldRel * sunMatrix, camera-relative world
// position, see the vertex shaders: the same register feeds the clip transform and the fog distance) into a screen position
// in the camera the visibility texture was traced from:
//   sun matrix rows r_i . p + t_i = s_i  =>  p = sum_i a_i (s_i - t_i), a_i = r_i / |r_i|^2   (the rows are orthogonal)
//   p is relative to the lit pass's camera; relative to the trace camera it is p + (O_lit - O_trace)
//   x_v, y_v, z_v = right / up / fwd of the trace camera dotted with that;  uv = 0.5 + 0.5 x_v/(z_v tanX), 0.5 - 0.5 y_v/(z_v tanY)
// All three are of the form (dot3(s, row.xyz) + row.w) so the shader needs only dp3/add, one rcp and one mul.
bool ComputeReprojection(IDirect3DDevice9* dev, float outC[3][4])
{
    if (g_curVsLookupReg < 0 || g_curVsLookupReg + 4 > 256 || !dev) return false;
    float m[4][4] = {};
    if (FAILED(dev->GetVertexShaderConstantF(static_cast<UINT>(g_curVsLookupReg), &m[0][0], 4))) return false;
    RtCameraX64 tc = {}, lc = {};
    if (!RtGetSunTraceCameraX64(&tc) || !RtGetEngineCameraX64(lc)) return false;
    double a[3][3], t[3], len2[3];
    for (int i = 0; i < 3; ++i) {
        len2[i] = double(m[i][0]) * m[i][0] + double(m[i][1]) * m[i][1] + double(m[i][2]) * m[i][2];
        if (!(len2[i] > 1e-18)) return false;
        for (int k = 0; k < 3; ++k) a[i][k] = m[i][k] / len2[i];
        t[i] = m[i][3];
    }
    auto d3 = [](const double* u, const double* v) { return u[0] * v[0] + u[1] * v[1] + u[2] * v[2]; };
    auto row = [&](int i) { return a[i]; };
    // Orthogonality of the sun matrix rows (an orthographic sun projection): anything else is not the sun's matrix.
    for (int i = 0; i < 3; ++i)
        for (int j = i + 1; j < 3; ++j) {
            const double dij = double(m[i][0]) * m[j][0] + double(m[i][1]) * m[j][1] + double(m[i][2]) * m[j][2];
            if (fabs(dij) > 0.05 * sqrt(len2[i] * len2[j])) return false;
        }
    double c[3];
    for (int k = 0; k < 3; ++k)
        c[k] = -(a[0][k] * t[0] + a[1][k] * t[1] + a[2][k] * t[2]) + (double(lc.origin[k]) - double(tc.origin[k]));
    const double R[3] = { tc.right[0], tc.right[1], tc.right[2] }, U[3] = { tc.up[0], tc.up[1], tc.up[2] },
                 F[3] = { tc.fwd[0], tc.fwd[1], tc.fwd[2] };
    double cx[3], cy[3], cz[3];
    for (int i = 0; i < 3; ++i) { cx[i] = d3(row(i), R); cy[i] = d3(row(i), U); cz[i] = d3(row(i), F); }
    const double dx = d3(c, R), dy = d3(c, U), dz = d3(c, F);
    if (!(tc.tanX > 1e-3f) || !(tc.tanY > 1e-3f)) return false;
    const double kx = 0.5 / tc.tanX, ky = 0.5 / tc.tanY;
    for (int i = 0; i < 3; ++i) {
        outC[0][i] = float(0.5 * cz[i] + kx * cx[i]);
        outC[1][i] = float(0.5 * cz[i] - ky * cy[i]);
        outC[2][i] = float(cz[i]);
    }
    outC[0][3] = float(0.5 * dz + kx * dx);
    outC[1][3] = float(0.5 * dz - ky * dy);
    outC[2][3] = float(dz);
    for (int r = 0; r < 3; ++r)
        for (int q = 0; q < 4; ++q)
            if (!std::isfinite(outC[r][q])) return false;
    return true;
}

HRESULT WINAPI Hook_SetPixelShader(void* This, void* ps)
{
    HRESULT hr = g_origSetPs(This, ps);
    if (!g_active) return hr;
    PsInfo info = { nullptr, -1 };
    bool known = false;
    if (ps) {
        AcquireSRWLockShared(&g_lock);
        auto it = g_ps.find(ps);
        if (it != g_ps.end()) { info = it->second; known = true; }
        ReleaseSRWLockShared(&g_lock);
    }
    static unsigned s_calls = 0, s_known = 0, s_fog = 0, s_variant = 0;
    ++s_calls;
    if (known) ++s_known;
    if (info.fogSunReg >= 0) ++s_fog;
    if (info.variant) ++s_variant;
    if (s_calls == 2000 || s_calls == 200000 || s_calls == 2000000) {
        char cb[200];
        sprintf_s(cb, "SetPixelShader hook: %u binds, %u known shaders, %u with fogSunDir, %u sun-shadow shaders; patched shaders created %d, failed %d.",
                  s_calls, s_known, s_fog, s_variant, g_patchedCount, g_failedCount);
        Log(cb);
    }
    g_curFogReg = info.fogSunReg;
    IDirect3DDevice9* dev = static_cast<IDirect3DDevice9*>(This);
    if (info.fogSunReg >= 0) UpdateSunDirection(dev);

    bool useVariant = false;
    if (info.variant) UpdateSunDirectionFromShadowMatrix(dev);
    if (info.variant && !g_modConfig.rtSunShadowTestNoSwap && !RtInViewmodelListX64()) { // the weapon keeps the engine's own shadows
        // Only while a fresh trace exists, and only for the main view; otherwise the engine's own shader runs untouched.
        D3DVIEWPORT9 vp = {};
        int mw = 0, mh = 0;
        void* vis = RtGetSunVisibilityTextureX64(&mw, &mh);
        const bool gotVp = vis && mw > 0 && mh > 0 && SUCCEEDED(dev->GetViewport(&vp));
        if (gotVp) {
            // A first-person weapon is typically drawn with a squeezed depth range ("depth hack"); log the ranges seen.
            static float s_seenMin[6], s_seenMax[6];
            static int s_seen = 0;
            bool known = false;
            for (int q = 0; q < s_seen; ++q) known |= (s_seenMin[q] == vp.MinZ && s_seenMax[q] == vp.MaxZ);
            if (!known && s_seen < 6) {
                s_seenMin[s_seen] = vp.MinZ; s_seenMax[s_seen] = vp.MaxZ; ++s_seen;
                char zb[160];
                sprintf_s(zb, "sun-shadow draw with viewport %lux%lu depth range %.3f..%.3f%s.", vp.Width, vp.Height, vp.MinZ, vp.MaxZ,
                          (vp.MinZ != 0.0f || vp.MaxZ != 1.0f) ? " (not the standard 0..1: uses the engine's own shadows)" : "");
                Log(zb);
            }
        }
        if (gotVp && vp.Width > 0 && vp.Height > 0 && vp.MinZ == 0.0f && vp.MaxZ == 1.0f &&
            fabs(static_cast<double>(vp.Width) * mh - static_cast<double>(vp.Height) * mw) < 0.02 * vp.Height * mw) {
            static float s_lastC[3][4] = {};
            static ULONGLONG s_lastCMs = 0;
            float c[3][4];
            bool haveC = ComputeReprojection(dev, c);
            if (haveC) { memcpy(s_lastC, c, sizeof(c)); s_lastCMs = GetTickCount64(); }
            else if (s_lastCMs && GetTickCount64() - s_lastCMs < 100) { memcpy(c, s_lastC, sizeof(c)); haveC = true; } // same frame, a draw whose vertex shader had no lookup matrix
            if (!haveC) {
                // No usable sun matrix for this draw: the engine's own shader runs.
                if (g_curPatched) { g_curPatched = false; g_boundS5 = nullptr; SetS5(dev, g_engineS5); }
                return hr;
            }
            g_origSetPsF(This, kPatchConstBase, &c[0][0], 3);
            g_origSetPs(This, info.variant);
            g_boundS5 = vis;
            g_curPatched = true;
            SetS5(dev, vis);
            useVariant = true;
            static int s_patchedBinds = 0;
            if (s_patchedBinds < 3) {
                ++s_patchedBinds;
                char pb[160];
                sprintf_s(pb, "patched sun-shadow shader bound with the traced visibility texture (viewport %lux%lu).", vp.Width, vp.Height);
                Log(pb);
            }
        }
    }
    if (!useVariant && g_curPatched) {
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
    hook(vt[kVtCreateVertexShader], reinterpret_cast<void*>(&Hook_CreateVertexShader), reinterpret_cast<void**>(&g_origCreateVs), "CreateVertexShader");
    hook(vt[kVtSetVertexShader], reinterpret_cast<void*>(&Hook_SetVertexShader), reinterpret_cast<void**>(&g_origSetVs), "SetVertexShader");
    g_active = ok;
    Log(ok ? "RT sun shadow hooks installed (sun-shadow pixel shaders are patched as the engine creates them)."
           : "RT sun shadow hooks incomplete.");
}
