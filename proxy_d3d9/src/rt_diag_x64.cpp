// rt_diag_x64.cpp -- developer-only render diagnostics for the ray tracing work (2026-12-09).
//
// Inert unless a file named dump_shaders.txt exists beside the game exe when the device is created.
// One run of a level with it present records what the sun-shadow, spot-shadow, lightmap-bounce and
// alpha-test work needs, so those steps don't each need their own game launch:
//   * every unique pixel and vertex shader the game creates, as raw bytecode in shader_dump\ (disassemble
//     offline with: fxc -dumpbin file.bin), plus its constant table (sampler and constant names with
//     register numbers) for shaders that mention shadow or lightmap names or use texkill;
//   * for the first draws of each shadow/lightmap shader: the texture bound at every sampler (size,
//     format, usage), the render target size and viewport, and the pixel and vertex shader constants
//     (shadow lookup matrices, sun direction and colour, cascade parameters, lightmap scale);
//   * per-600-frame counters: draws using shadow shaders, lightmap shaders, texkill shaders and alpha test.
// Everything is written to proxy_d3d9.log lines tagged [rt-diag] and files under shader_dump\.
#include <windows.h>
#include <d3d9.h>
#include <cstdio>
#include <cstring>
#include <cstdint>
#include <cctype>
#include "../third_party/minhook/include/MinHook.h"

extern void LogFromController(const char* msg);
extern "C" bool RtSunShadowWantsHooksX64(); // rt_sunshadow_x64.cpp // dllmain.cpp

namespace {

constexpr int kVtGetRenderTarget = 38;
constexpr int kVtSetRenderState = 57;
constexpr int kVtDrawIndexedPrimitive = 82;
constexpr int kVtCreateVertexShader = 91;
constexpr int kVtCreatePixelShader = 106;
constexpr int kVtSetPixelShader = 107;

constexpr uint8_t kFlagShadow = 1, kFlagLightmap = 2, kFlagClip = 4;
constexpr int kMaxPs = 16384;
constexpr int kMaxInspections = 48;

struct PsInfo { void* ptr; uint32_t hash; uint8_t flags; uint8_t inspected; };
PsInfo g_ps[kMaxPs];
int g_psCount = 0;
SRWLOCK g_lock = SRWLOCK_INIT;

uint32_t g_seenHashes[kMaxPs * 2];
int g_seenCount = 0;
int g_loggedShaders = 0;
int g_inspections = 0;

volatile uint8_t g_curFlags = 0;
volatile uint32_t g_curHash = 0;
volatile int g_alphaTestOn = 0;
volatile long g_draws = 0, g_shadowDraws = 0, g_lightmapDraws = 0, g_clipDraws = 0, g_alphaDraws = 0;
long g_frame = 0;

typedef HRESULT(WINAPI* CreateShader_t)(void*, const DWORD*, void**);
typedef HRESULT(WINAPI* SetPixelShader_t)(void*, void*);
typedef HRESULT(WINAPI* SetRenderState_t)(void*, DWORD, DWORD);
typedef HRESULT(WINAPI* DrawIndexedPrimitive_t)(void*, D3DPRIMITIVETYPE, INT, UINT, UINT, UINT, UINT);
CreateShader_t g_origCreatePs = nullptr, g_origCreateVs = nullptr;
SetPixelShader_t g_origSetPs = nullptr;
SetRenderState_t g_origSetRs = nullptr;
DrawIndexedPrimitive_t g_origDraw = nullptr;
bool g_installed = false;

void Log(const char* msg)
{
    char buf[1100];
    sprintf_s(buf, "[rt-diag] %s", msg);
    LogFromController(buf);
}

uint32_t Fnv(const uint8_t* p, size_t n)
{
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < n; ++i) { h ^= p[i]; h *= 16777619u; }
    return h;
}

bool ContainsNoCase(const char* hay, const char* needle)
{
    const size_t n = strlen(needle);
    for (const char* p = hay; *p; ++p) {
        size_t k = 0;
        while (k < n && p[k] && tolower(static_cast<unsigned char>(p[k])) == needle[k]) ++k;
        if (k == n) return true;
    }
    return false;
}

// Length in DWORDs of a compiled shader (up to and including the end token), or 0 if it doesn't look valid.
size_t ShaderLengthDwords(const DWORD* t)
{
    for (size_t i = 1; i < 200000; ) {
        const DWORD tok = t[i];
        const DWORD op = tok & 0xFFFF;
        if (op == 0xFFFF) return i + 1;
        if (op == 0xFFFE) { i += 1 + ((tok >> 16) & 0x7FFF); continue; }
        i += 1 + ((tok >> 24) & 0xF);
    }
    return 0;
}

void WriteBlob(const char* path, const void* data, size_t n)
{
    FILE* f = nullptr;
    if (fopen_s(&f, path, "wb") == 0 && f) { fwrite(data, 1, n, f); fclose(f); }
}

// Walks the shader once: finds texkill, and the constant table. Returns flags and appends a text listing.
uint8_t AnalyzeShader(const DWORD* t, size_t len, char* listing, size_t listingCap, char* flaggedNames, size_t flaggedCap)
{
    uint8_t flags = 0;
    listing[0] = 0; flaggedNames[0] = 0;
    size_t li = 0, fi = 0;
    for (size_t i = 1; i < len; ) {
        const DWORD tok = t[i];
        const DWORD op = tok & 0xFFFF;
        if (op == 0xFFFF) break;
        if (op == 0xFFFE) {
            const size_t cl = (tok >> 16) & 0x7FFF;
            if (cl >= 6 && t[i + 1] == 0x42415443u) { // 'CTAB'
                const uint8_t* base = reinterpret_cast<const uint8_t*>(&t[i + 2]);
                const size_t bytes = (cl - 1) * 4;
                const DWORD* h = reinterpret_cast<const DWORD*>(base);
                const DWORD count = h[3], infoOff = h[4];
                if (count < 512 && infoOff + count * 20 <= bytes) {
                    for (DWORD c = 0; c < count; ++c) {
                        const uint8_t* ci = base + infoOff + c * 20;
                        const DWORD nameOff = *reinterpret_cast<const DWORD*>(ci);
                        const WORD set = *reinterpret_cast<const WORD*>(ci + 4);
                        const WORD idx = *reinterpret_cast<const WORD*>(ci + 6);
                        const WORD cnt = *reinterpret_cast<const WORD*>(ci + 8);
                        if (nameOff >= bytes) continue;
                        const char* name = reinterpret_cast<const char*>(base + nameOff);
                        if (strnlen(name, bytes - nameOff) >= bytes - nameOff) continue;
                        const bool sampler = (set == 3);
                        if (li + 80 < listingCap)
                            li += sprintf_s(listing + li, listingCap - li, "%s %s %c%u(%u)\n", sampler ? "sampler" : "const  ", name, sampler ? 's' : 'c', idx, cnt);
                        const bool shadowName = ContainsNoCase(name, "shadow") || ContainsNoCase(name, "sun") || ContainsNoCase(name, "cascade");
                        const bool lmName = ContainsNoCase(name, "lightmap") || ContainsNoCase(name, "lmap");
                        if (shadowName) flags |= kFlagShadow;
                        if (lmName) flags |= kFlagLightmap;
                        if ((shadowName || lmName || sampler) && fi + 48 < flaggedCap)
                            fi += sprintf_s(flaggedNames + fi, flaggedCap - fi, "%s@%c%u ", name, sampler ? 's' : 'c', idx);
                    }
                }
            }
            i += 1 + cl;
            continue;
        }
        if (op == 0x0041) flags |= kFlagClip; // D3DSIO_TEXKILL
        i += 1 + ((tok >> 24) & 0xF);
    }
    return flags;
}

void RegisterPs(void* ptr, uint32_t hash, uint8_t flags)
{
    AcquireSRWLockExclusive(&g_lock);
    if (g_psCount < kMaxPs) g_ps[g_psCount++] = { ptr, hash, flags, 0 };
    ReleaseSRWLockExclusive(&g_lock);
}

PsInfo* FindPs(void* ptr)
{
    // Hot path: linear scan from the newest entry back, taken under a shared lock.
    for (int i = g_psCount - 1; i >= 0; --i)
        if (g_ps[i].ptr == ptr) return &g_ps[i];
    return nullptr;
}

bool SeenBefore(uint32_t hash)
{
    for (int i = 0; i < g_seenCount; ++i) if (g_seenHashes[i] == hash) return true;
    if (g_seenCount < kMaxPs * 2) g_seenHashes[g_seenCount++] = hash;
    return false;
}

HRESULT WINAPI Hook_CreateShader(CreateShader_t orig, bool isPixel, void* This, const DWORD* fn, void** out)
{
    const HRESULT hr = orig(This, fn, out);
    if (FAILED(hr) || !fn || !out || !*out) return hr;
    __try {
        const size_t len = ShaderLengthDwords(fn);
        if (!len) return hr;
        const uint8_t* bytes = reinterpret_cast<const uint8_t*>(fn);
        const uint32_t hash = Fnv(bytes, len * 4);
        uint8_t flags = 0;
        AcquireSRWLockExclusive(&g_lock);
        const bool seen = SeenBefore(hash ^ (isPixel ? 0 : 0x80000000u));
        ReleaseSRWLockExclusive(&g_lock);
        char listing[6000], flagged[900];
        flags = AnalyzeShader(fn, len, listing, sizeof(listing), flagged, sizeof(flagged));
        if (isPixel) RegisterPs(*out, hash, flags);
        if (seen) return hr;
        CreateDirectoryA("shader_dump", nullptr);
        char path[96];
        sprintf_s(path, "shader_dump\\%s_%08x.bin", isPixel ? "ps" : "vs", hash);
        WriteBlob(path, bytes, len * 4);
        if (isPixel && (flags & (kFlagShadow | kFlagLightmap | kFlagClip)) && listing[0]) {
            sprintf_s(path, "shader_dump\\ps_%08x.ctab.txt", hash);
            WriteBlob(path, listing, strlen(listing));
            if (g_loggedShaders < 250) {
                ++g_loggedShaders;
                char line[1000];
                sprintf_s(line, "ps %08x %zu bytes flags(shadow=%d lightmap=%d texkill=%d): %s", hash, len * 4,
                          (flags & kFlagShadow) != 0, (flags & kFlagLightmap) != 0, (flags & kFlagClip) != 0, flagged);
                Log(line);
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return hr;
}

HRESULT WINAPI Hook_CreatePixelShader(void* This, const DWORD* fn, void** out) { return Hook_CreateShader(g_origCreatePs, true, This, fn, out); }
HRESULT WINAPI Hook_CreateVertexShader(void* This, const DWORD* fn, void** out) { return Hook_CreateShader(g_origCreateVs, false, This, fn, out); }

HRESULT WINAPI Hook_SetPixelShader(void* This, void* ps)
{
    uint8_t flags = 0; uint32_t hash = 0;
    if (ps) {
        AcquireSRWLockShared(&g_lock);
        const PsInfo* i = FindPs(ps);
        if (i) { flags = i->flags; hash = i->hash; }
        ReleaseSRWLockShared(&g_lock);
    }
    g_curFlags = flags; g_curHash = hash;
    return g_origSetPs(This, ps);
}

HRESULT WINAPI Hook_SetRenderState(void* This, DWORD state, DWORD value)
{
    if (state == 15) g_alphaTestOn = value ? 1 : 0; // D3DRS_ALPHATESTENABLE
    return g_origSetRs(This, state, value);
}

const char* FmtName(D3DFORMAT f)
{
    switch (f) {
    case D3DFMT_A8R8G8B8: return "A8R8G8B8"; case D3DFMT_X8R8G8B8: return "X8R8G8B8"; case D3DFMT_R32F: return "R32F";
    case D3DFMT_D24S8: return "D24S8"; case D3DFMT_D24X8: return "D24X8"; case D3DFMT_D16: return "D16"; case D3DFMT_L8: return "L8";
    case D3DFMT_A16B16G16R16F: return "A16B16G16R16F"; case D3DFMT_A32B32G32R32F: return "A32B32G32R32F";
    case D3DFMT_G16R16F: return "G16R16F"; case D3DFMT_R16F: return "R16F"; case D3DFMT_A2R10G10B10: return "A2R10G10B10";
    case D3DFMT_DXT1: return "DXT1"; case D3DFMT_DXT5: return "DXT5"; case D3DFMT_A8: return "A8";
    default: return "other";
    }
}

void InspectDraw(void* This, uint32_t hash, uint8_t flags)
{
    IDirect3DDevice9* dev = static_cast<IDirect3DDevice9*>(This);
    char line[1000];
    int n = sprintf_s(line, "draw with ps %08x (shadow=%d lightmap=%d): ", hash, (flags & kFlagShadow) != 0, (flags & kFlagLightmap) != 0);
    for (DWORD s = 0; s < 16 && n < 900; ++s) {
        IDirect3DBaseTexture9* tex = nullptr;
        if (FAILED(dev->GetTexture(s, &tex)) || !tex) continue;
        if (tex->GetType() == D3DRTYPE_TEXTURE) {
            D3DSURFACE_DESC d{};
            static_cast<IDirect3DTexture9*>(tex)->GetLevelDesc(0, &d);
            n += sprintf_s(line + n, sizeof(line) - n, "s%lu=%ux%u %s%s; ", s, d.Width, d.Height, FmtName(d.Format),
                           (d.Usage & D3DUSAGE_DEPTHSTENCIL) ? " depth" : ((d.Usage & D3DUSAGE_RENDERTARGET) ? " rt" : ""));
        } else {
            n += sprintf_s(line + n, sizeof(line) - n, "s%lu=type%d; ", s, static_cast<int>(tex->GetType()));
        }
        tex->Release();
    }
    IDirect3DSurface9* rt = nullptr;
    D3DVIEWPORT9 vp{};
    dev->GetViewport(&vp);
    if (SUCCEEDED(dev->GetRenderTarget(0, &rt)) && rt) {
        D3DSURFACE_DESC d{}; rt->GetDesc(&d);
        n += sprintf_s(line + n, sizeof(line) - n, "rt0=%ux%u %s ", d.Width, d.Height, FmtName(d.Format));
        rt->Release();
    }
    sprintf_s(line + n, sizeof(line) - n, "viewport=%lux%lu@%lu,%lu", vp.Width, vp.Height, vp.X, vp.Y);
    Log(line);

    // Constants: PS c0..c127 and VS c0..c255 as rows of floats.
    static float ps[128 * 4], vs[256 * 4];
    char path[96];
    sprintf_s(path, "shader_dump\\draw_%08x_%d.txt", hash, g_inspections);
    FILE* f = nullptr;
    if (fopen_s(&f, path, "w") == 0 && f) {
        if (SUCCEEDED(dev->GetPixelShaderConstantF(0, ps, 128))) {
            fprintf(f, "# pixel shader constants\n");
            for (int r = 0; r < 128; ++r) fprintf(f, "ps c%d: %g %g %g %g\n", r, ps[r * 4], ps[r * 4 + 1], ps[r * 4 + 2], ps[r * 4 + 3]);
        }
        if (SUCCEEDED(dev->GetVertexShaderConstantF(0, vs, 256))) {
            fprintf(f, "# vertex shader constants\n");
            for (int r = 0; r < 256; ++r) fprintf(f, "vs c%d: %g %g %g %g\n", r, vs[r * 4], vs[r * 4 + 1], vs[r * 4 + 2], vs[r * 4 + 3]);
        }
        fclose(f);
    }
}

HRESULT WINAPI Hook_DrawIndexedPrimitive(void* This, D3DPRIMITIVETYPE t, INT bv, UINT mi, UINT nv, UINT si, UINT pc)
{
    InterlockedIncrement(&g_draws);
    const uint8_t flags = g_curFlags;
    if (flags) {
        if (flags & kFlagShadow) InterlockedIncrement(&g_shadowDraws);
        if (flags & kFlagLightmap) InterlockedIncrement(&g_lightmapDraws);
        if (flags & kFlagClip) InterlockedIncrement(&g_clipDraws);
        if ((flags & (kFlagShadow | kFlagLightmap)) && g_inspections < kMaxInspections) {
            const uint32_t hash = g_curHash;
            AcquireSRWLockShared(&g_lock);
            PsInfo* i = nullptr;
            for (int k = g_psCount - 1; k >= 0; --k) if (g_ps[k].hash == hash) { i = &g_ps[k]; break; }
            const bool first = i && i->inspected < 2;
            if (first) ++i->inspected;
            ReleaseSRWLockShared(&g_lock);
            if (first) { ++g_inspections; __try { InspectDraw(This, hash, flags); } __except (EXCEPTION_EXECUTE_HANDLER) {} }
        }
    }
    if (g_alphaTestOn) InterlockedIncrement(&g_alphaDraws);
    return g_origDraw(This, t, bv, mi, nv, si, pc);
}

bool Hook(void* target, void* detour, void** orig, const char* name)
{
    if (MH_CreateHook(target, detour, orig) != MH_OK || MH_EnableHook(target) != MH_OK) {
        char b[96]; sprintf_s(b, "hook %s failed", name); Log(b);
        return false;
    }
    return true;
}

} // namespace

extern "C" void InstallRtDiagX64(void* realDevice)
{
    if (g_installed || !realDevice) return;
    if (GetFileAttributesA("dump_shaders.txt") == INVALID_FILE_ATTRIBUTES) return;
    // RT sun shadows hook CreatePixelShader and SetPixelShader themselves, and MinHook allows one hook per function:
    // with sun shadows on, the shader dump yields to them (remove RayTracedSunShadows or the key's prerequisites to dump).
    if (RtSunShadowWantsHooksX64()) {
        Log("dump_shaders.txt found, but RT sun shadows need the pixel shader hooks; shader diagnostics are off this session.");
        return;
    }
    g_installed = true;
    void** vt = *reinterpret_cast<void***>(realDevice);
    bool ok = Hook(vt[kVtCreatePixelShader], reinterpret_cast<void*>(&Hook_CreatePixelShader), reinterpret_cast<void**>(&g_origCreatePs), "CreatePixelShader");
    ok &= Hook(vt[kVtCreateVertexShader], reinterpret_cast<void*>(&Hook_CreateVertexShader), reinterpret_cast<void**>(&g_origCreateVs), "CreateVertexShader");
    ok &= Hook(vt[kVtSetPixelShader], reinterpret_cast<void*>(&Hook_SetPixelShader), reinterpret_cast<void**>(&g_origSetPs), "SetPixelShader");
    ok &= Hook(vt[kVtSetRenderState], reinterpret_cast<void*>(&Hook_SetRenderState), reinterpret_cast<void**>(&g_origSetRs), "SetRenderState");
    ok &= Hook(vt[kVtDrawIndexedPrimitive], reinterpret_cast<void*>(&Hook_DrawIndexedPrimitive), reinterpret_cast<void**>(&g_origDraw), "DrawIndexedPrimitive");
    Log(ok ? "dump_shaders.txt found: shader and draw diagnostics installed (files go to shader_dump\\)."
           : "dump_shaders.txt found but some hooks failed; see lines above.");
}

// Called once per frame from EndScene.
extern "C" void RtDiagOnFrameEndX64()
{
    if (!g_installed) return;
    if (++g_frame % 600 != 0) return;
    char b[300];
    sprintf_s(b, "frame %ld: draws %ld, shadow-shader draws %ld, lightmap-shader draws %ld, texkill-shader draws %ld, alpha-test draws %ld; %d unique shaders seen, %d draw inspections done.",
              g_frame, g_draws, g_shadowDraws, g_lightmapDraws, g_clipDraws, g_alphaDraws, g_seenCount, g_inspections);
    Log(b);
    g_draws = g_shadowDraws = g_lightmapDraws = g_clipDraws = g_alphaDraws = 0;
}
