// Ray-traced lighting, step 2: the scene (world BLAS, static-model BLASes,
// TLAS). See rt_scene_x64.h for the overview.
#include "rt_scene_x64.h"

#include <windows.h>
#include <d3d9.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

#include "map_data_x64.h"
#include "mod_config.h"
#include "rt_device_x64.h"
#include "signature_scan.h"
#include "texture_upscale_dxt_codec.h"

extern void LogFromController(const char* msg);              // dllmain.cpp
extern "C" bool TryGetInLevelFlagX64(int* outValue);         // analog_input_hooks_x64.cpp

namespace {

// ---- Engine layout (x64 iw5sp.exe; iw5oat IW5_Assets.h, offsets printed from
// the real struct definitions and matched against the binary's drawers) ----
//
// The loaded GfxWorld pointer lives in a global the static-model drawer reads:
//   FUN_1401b3b80+0x120:  mov rax,[rip+disp32]   ; the GfxWorld*
//                         xor ebx,ebx
//                         mov rsi,[rax+0x340]    ; dpvs.smodelDrawInsts
//                         movzx ecx,word [r14+rbx*2+0xa]
//                         mov rdx,r13
//                         imul rcx,rcx,0x58      ; sizeof(GfxStaticModelDrawInst)
// One match in iw5sp.exe (and in iw5mp.exe, which RT doesn't use).
constexpr const char* kWorldPtrSig =
    "48 8B 05 ?? ?? ?? ?? 33 DB 48 8B B0 40 03 00 00 41 0F B7 4C 5E 0A 49 8B D5 48 6B C9 58";

// GfxWorld
constexpr size_t kWorldName = 0x000;
constexpr size_t kWorldDraw = 0x078;          // GfxWorldDraw (embedded)
constexpr size_t kWorldChecksum = 0x1A0;
constexpr size_t kWorldDpvs = 0x2B8;          // GfxWorldDpvsStatic (embedded)
// GfxWorldDraw
constexpr size_t kDrawLightmapCount = 0x038;  // int
constexpr size_t kDrawLightmapPrimaryTextures = 0x048; // GfxTexture* (one D3D9 texture pointer each)
constexpr size_t kDrawLightmapSecondaryTextures = 0x050; // same, the secondary lightmaps
constexpr size_t kDrawVertexCount = 0x068;    // u32
constexpr size_t kDrawVertices = 0x070;       // GfxWorldVertex*
constexpr size_t kDrawIndexCount = 0x098;     // u32
constexpr size_t kDrawIndices = 0x0A0;        // u16*
constexpr size_t kWorldVertexStride = 44;     // xyz at +0
constexpr size_t kWorldVertexLmapCoord = 28;  // float[2]: xyz 12, binormalSign 4, color 4, texCoord 8
// GfxWorldDpvsStatic
constexpr size_t kDpvsSmodelCount = 0x000;    // u32
constexpr size_t kDpvsLitOpaqueBegin = 0x00C; // u32, index into surfaces
constexpr size_t kDpvsLitOpaqueEnd = 0x010;
constexpr size_t kDpvsSurfaces = 0x078;       // GfxSurface*
constexpr size_t kDpvsSmodelDrawInsts = 0x088; // GfxStaticModelDrawInst*
// GfxSurface (0x20): srfTriangles_t at +0
constexpr size_t kSurfaceStride = 0x20;
constexpr size_t kTrisFirstVertex = 0x04;     // u32
constexpr size_t kTrisVertexCount = 0x08;     // u16
constexpr size_t kTrisTriCount = 0x0A;        // u16
constexpr size_t kTrisBaseIndex = 0x0C;       // u32
constexpr size_t kSurfaceLightmapIndex = 0x18; // u8 (GfxSurfaceLightingAndFlags.fields.lightmapIndex)
// GfxStaticModelDrawInst (0x58): placement {origin[3], axis[3][3], scale} at +0
constexpr size_t kSmodelStride = 0x58;
constexpr size_t kSmodelModel = 0x38;         // XModel*
// XModel
constexpr size_t kXModelName = 0x000;
constexpr size_t kXModelLodInfo = 0x060;      // XModelLodInfo[], stride 0x38
constexpr size_t kLodNumSurfs = 0x04;         // u16
constexpr size_t kLodSurfs = 0x28;            // XSurface*
// XSurface (0x58)
constexpr size_t kXSurfaceStride = 0x58;
constexpr size_t kXSurfVertCount = 0x02;      // u16
constexpr size_t kXSurfTriCount = 0x04;       // u16
constexpr size_t kXSurfTriIndices = 0x10;     // u16[3]*
constexpr size_t kXSurfVerts0 = 0x28;         // GfxPackedVertex* (32 bytes, xyz at +0, model space)
constexpr size_t kPackedVertexStride = 32;

// Sanity caps: anything beyond these is treated as bad data, not a level.
constexpr uint32_t kMaxWorldVerts = 8u * 1024 * 1024;
constexpr uint32_t kMaxWorldIndices = 24u * 1024 * 1024;
constexpr uint32_t kMaxSmodels = 65536;
constexpr uint32_t kMaxModelSurfs = 64;
constexpr uint32_t kMaxModels = 8192;
constexpr int kMaxLightmaps = 64;
constexpr size_t kMaxLightmapBytes = 256u * 1024 * 1024; // decoded lightmap pixels, all maps together

void LogScene(const char* msg)
{
    char buf[700];
    sprintf_s(buf, "[rt-scene] %s", msg);
    LogFromController(buf);
}

// SEH-guarded copy out of game memory (no C++ objects in this frame).
bool SafeCopy(void* dst, const void* src, size_t n)
{
    if (!src) return false;
    __try {
        memcpy(dst, src, n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

template <typename T>
bool SafeRead(uintptr_t addr, T& out)
{
    return SafeCopy(&out, reinterpret_cast<const void*>(addr), sizeof(T));
}

// ---- Resolved once ----------------------------------------------------------
bool g_sigTried = false;
uintptr_t g_worldSlot = 0; // address of the GfxWorld* global

bool ResolveWorldSlot()
{
    if (g_sigTried) return g_worldSlot != 0;
    g_sigTried = true;
    SigScan::Result r = SigScan::FindPatternInMainModule(kWorldPtrSig);
    char buf[300];
    if (!r.found) {
        LogScene("World pointer signature not found in this build; ray tracing has no scene this session.");
        return false;
    }
    g_worldSlot = SigScan::ResolveRipRelative(r.address, 7);
    sprintf_s(buf, "World pointer resolved: instruction at %p, global at %p.",
        reinterpret_cast<void*>(r.address), reinterpret_cast<void*>(g_worldSlot));
    LogScene(buf);
    return g_worldSlot != 0;
}

// ---- Scene state ------------------------------------------------------------
struct AccelX64
{
    VkAccelerationStructureKHR handle = VK_NULL_HANDLE;
    VkDeviceAddress address = 0;
    VkDeviceSize offset = 0; // in the shared storage buffer
    VkDeviceSize size = 0;
};

struct SceneX64
{
    bool built = false;
    VkDevice device = VK_NULL_HANDLE;
    RtBufferX64 blasStorage;   // all BLASes, sub-allocated
    RtBufferX64 tlasStorage;
    RtBufferX64 instances;     // host-visible, kept for later per-frame updates
    RtBufferX64 geometry;      // the BLAS input (positions + u32 indices), kept so shaders can fetch triangles
    RtBufferX64 geomTable;     // per instance custom index: {vertex address, index address} (4 x u32)
    RtBufferX64 masks;         // cut-out alpha masks: one uvec4 {offset, w, h, threshold} per mask, then the bytes
    RtBufferX64 gi;            // lightmap data for bounce light (see BuildGiData); empty when unavailable
    AccelX64 worldBlas;
    std::vector<AccelX64> modelBlas;
    AccelX64 tlas;
    uint32_t instanceCount = 0;
};

SceneX64 g_scene;

struct WorldIdentity
{
    uintptr_t world = 0;
    uintptr_t name = 0;
    uint32_t checksum = 0;
    bool operator==(const WorldIdentity& o) const
    {
        return world == o.world && name == o.name && checksum == o.checksum;
    }
};

WorldIdentity g_builtFor;
WorldIdentity g_failedFor; // don't retry a level that failed until it changes
bool g_deviceMismatchLogged = false;

void DestroyAccel(AccelX64& a)
{
    const RtVulkanX64& vk = GetRtVulkanX64();
    if (a.handle && IsRayTracingAvailableX64())
        vk.destroyAccelerationStructure(vk.device, a.handle, nullptr);
    a = AccelX64{};
}

// Every GPU use of the scene (builds, the debug view) waits for its own fence
// before returning, so freeing immediately is safe. Passes that keep work in
// flight across frames must be idle before this runs.
// Wind shelter map for the dust pass (2026-12-09): a coarse 3D grid, one byte per voxel, 255 where wind-blown
// dust can reach (open sky above and upwind) down to 0 under a roof or in the lee of a wall. Built at level
// load from the same geometry as the ray tracing scene, sampled by dust_volume.hlsl.
struct ExposureGrid
{
    std::vector<uint8_t> v;
    std::vector<uint8_t> solid;
    float windX = 0, windY = 0;
    int n[3] = { 0, 0, 0 };
    float org[3] = { 0, 0, 0 };
    float cell = 64.0f;
    unsigned version = 0;
    bool valid = false;
    IDirect3DVolumeTexture9* tex = nullptr;
    unsigned texVersion = 0;
};
ExposureGrid g_exposure;

void TeardownScene(const char* reason)
{
    g_exposure.valid = false;
    g_exposure.solid.clear();
    if (!g_scene.built && !g_scene.blasStorage.buffer && !g_scene.tlasStorage.buffer) return;
    if (g_scene.device == GetRtVulkanX64().device) {
        DestroyAccel(g_scene.tlas);
        for (AccelX64& a : g_scene.modelBlas) DestroyAccel(a);
        DestroyAccel(g_scene.worldBlas);
        RtDestroyBufferX64(g_scene.masks);
        RtDestroyBufferX64(g_scene.gi);
        RtDestroyBufferX64(g_scene.geomTable);
        RtDestroyBufferX64(g_scene.geometry);
        RtDestroyBufferX64(g_scene.instances);
        RtDestroyBufferX64(g_scene.tlasStorage);
        RtDestroyBufferX64(g_scene.blasStorage);
    }
    // else: the device that owned them is gone, and its objects with it.
    g_scene = SceneX64{};
    g_builtFor = WorldIdentity{};
    char buf[200];
    sprintf_s(buf, "Scene released (%s).", reason);
    LogScene(buf);
}

// ---- Gather (CPU copies of zone data) ---------------------------------------
struct GeomX64
{
    std::vector<float> positions; // xyz
    std::vector<uint32_t> indices;
    // World only: lightmap coordinates (2 floats per vertex, parallel to positions) and the
    // lightmap index of each triangle (parallel to indices / 3).
    std::vector<float> lmUV;
    std::vector<uint8_t> triLm;
    // Alpha testing (2026-12-13): texture coordinates (2 floats per vertex) and, per triangle, 0 = opaque or
    // 1 + the cut-out mask it is tested against. SortCutouts puts the opaque triangles first.
    std::vector<float> uv;
    std::vector<uint32_t> triMask;
    uint32_t firstCutout = 0;
    uint32_t VertexCount() const { return static_cast<uint32_t>(positions.size() / 3); }
    uint32_t TriCount() const { return static_cast<uint32_t>(indices.size() / 3); }
};

// ---- Alpha-tested ("cut-out") materials -------------------------------------
// Leaves, grass and wire are flat cards whose see-through parts the game discards by alpha test. The rays read no
// textures, so those cards were solid. For each such material a small copy of its colour map's alpha is kept; the
// shader tests a candidate hit against it and lets the ray pass through see-through texels.
// Layout and offsets: re_notes/x64_migration/alpha_tested_rays.md.
constexpr size_t kSurfaceMaterial = 0x10;         // GfxSurface.material
constexpr size_t kXModelMaterialHandles = 0x58;   // Material**
constexpr size_t kLodSurfIndex = 0x06;            // u16, into materialHandles
constexpr size_t kMaterialName = 0x00;
constexpr size_t kMaterialStateBitsEntry = 0x20;  // u8[54], 0xFF = technique not used
constexpr size_t kMaterialTextureCount = 0x56;
constexpr size_t kMaterialTextureTable = 0x68;    // MaterialTextureDef[], 0x10 each: semantic +0x07, image +0x08
constexpr size_t kMaterialStateBitsTable = 0x78;  // GfxStateBits[], 8 bytes each
constexpr uint32_t kMaxMaskSide = 256;
constexpr size_t kMaxCutoutMaterials = 512;

size_t LightmapRowBytes(DWORD fmt, UINT w); // defined below

struct CutoutMask
{
    uint32_t w = 0, h = 0, threshold = 128;
    std::vector<uint8_t> alpha;
};
struct CutoutSet
{
    bool disabled = false;
    std::unordered_map<uintptr_t, uint32_t> byMaterial; // Material* -> 0 opaque, else 1 + mask index
    std::vector<CutoutMask> masks;
    uint32_t named = 0, unreadable = 0;
};

// Copies one mip level of a texture, rows tightly packed (SEH: no C++ objects here).
bool LockCopyMip(void* tex, UINT& w, UINT& h, DWORD& fmt, uint8_t*& bytes)
{
    bytes = nullptr;
    __try {
        IDirect3DBaseTexture9* base = static_cast<IDirect3DBaseTexture9*>(tex);
        if (base->GetType() != D3DRTYPE_TEXTURE) return false;
        IDirect3DTexture9* t = static_cast<IDirect3DTexture9*>(base);
        const DWORD levels = t->GetLevelCount();
        D3DSURFACE_DESC d = {};
        DWORD level = 0;
        for (; level < levels; ++level) {
            if (FAILED(t->GetLevelDesc(level, &d))) return false;
            if (d.Width <= kMaxMaskSide && d.Height <= kMaxMaskSide) break;
        }
        if (level == levels) { // no small mip: take the smallest there is
            level = levels - 1;
            if (FAILED(t->GetLevelDesc(level, &d))) return false;
        }
        const size_t rowBytes = LightmapRowBytes(d.Format, d.Width);
        const bool block = d.Format == D3DFMT_DXT1 || d.Format == D3DFMT_DXT3 || d.Format == D3DFMT_DXT5;
        if (!rowBytes || d.Width > 4096 || d.Height > 4096) return false;
        const size_t rows = block ? (d.Height + 3) / 4 : d.Height;
        D3DLOCKED_RECT lr = {};
        if (FAILED(t->LockRect(level, &lr, nullptr, D3DLOCK_READONLY)) || !lr.pBits) return false;
        uint8_t* buf = static_cast<uint8_t*>(malloc(rowBytes * rows));
        if (buf) {
            for (size_t y = 0; y < rows; ++y)
                memcpy(buf + y * rowBytes, static_cast<const uint8_t*>(lr.pBits) + y * lr.Pitch, rowBytes);
        }
        t->UnlockRect(level);
        w = d.Width; h = d.Height; fmt = d.Format; bytes = buf;
        return buf != nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool BuildMask(void* texture, CutoutMask& m)
{
    UINT w = 0, h = 0;
    DWORD fmt = 0;
    uint8_t* bytes = nullptr;
    if (!LockCopyMip(texture, w, h, fmt, bytes)) return false;
    uint8_t* rgba = nullptr;
    const uint8_t* src = nullptr;
    if (fmt == D3DFMT_DXT1 || fmt == D3DFMT_DXT3 || fmt == D3DFMT_DXT5) {
        const TextureUpscaleDxt::BlockFormat bf = fmt == D3DFMT_DXT1 ? TextureUpscaleDxt::BlockFormat::BC1
            : fmt == D3DFMT_DXT3 ? TextureUpscaleDxt::BlockFormat::BC2 : TextureUpscaleDxt::BlockFormat::BC3;
        rgba = TextureUpscaleDxt::DecodeToRGBA(bytes, w, h, bf);
        src = rgba;
    } else if (fmt == D3DFMT_A8R8G8B8) {
        src = bytes; // alpha is byte 3 here too
    }
    if (src) {
        const uint32_t step = (std::max)(1u, (std::max)(w, h) / kMaxMaskSide);
        m.w = (std::max)(1u, w / step);
        m.h = (std::max)(1u, h / step);
        m.alpha.resize(static_cast<size_t>(m.w) * m.h);
        for (uint32_t y = 0; y < m.h; ++y)
            for (uint32_t x = 0; x < m.w; ++x)
                m.alpha[static_cast<size_t>(y) * m.w + x] = src[(static_cast<size_t>(y) * step * w + static_cast<size_t>(x) * step) * 4 + 3];
    }
    free(rgba);
    free(bytes);
    return !m.alpha.empty();
}

// 0 = opaque (or unreadable), else 1 + mask index.
uint32_t MaskForMaterial(uintptr_t material, CutoutSet& set)
{
    if (set.disabled) return 0; // geometry only: no texture reads
    if (!material) return 0;
    auto found = set.byMaterial.find(material);
    if (found != set.byMaterial.end()) return found->second;
    uint32_t result = 0;
    uint8_t entries[54] = {}, textureCount = 0;
    uintptr_t textures = 0, stateBits = 0;
    if (SafeCopy(entries, reinterpret_cast<const void*>(material + kMaterialStateBitsEntry), sizeof(entries)) &&
        SafeRead(material + kMaterialTextureCount, textureCount) && SafeRead(material + kMaterialTextureTable, textures) &&
        SafeRead(material + kMaterialStateBitsTable, stateBits) && textures && stateBits && textureCount <= 32) {
        uint32_t loadBits = 1u << 11; // alpha test disabled
        for (uint8_t e : entries) {
            if (e == 0xFF) continue;
            if (!SafeRead(stateBits + static_cast<uintptr_t>(e) * 8, loadBits)) loadBits = 1u << 11;
            break;
        }
        const bool enabled = (loadBits & (1u << 11)) == 0;
        const uint32_t func = (loadBits >> 12) & 3u; // 1 = > 0, 3 = >= 128
        if (enabled && (func == 1 || func == 3) && set.masks.size() < kMaxCutoutMaterials) {
            for (uint32_t t = 0; t < textureCount; ++t) {
                const uintptr_t def = textures + static_cast<uintptr_t>(t) * 0x10;
                uint8_t semantic = 0;
                uintptr_t image = 0, texture = 0;
                if (!SafeRead(def + 0x07, semantic) || semantic != 2) continue; // colour map
                if (!SafeRead(def + 0x08, image) || !image || !SafeRead(image, texture) || !texture) break;
                CutoutMask mask;
                mask.threshold = func == 3 ? 128u : 1u;
                if (!BuildMask(reinterpret_cast<void*>(texture), mask)) break;
                // A card with no see-through texel stays opaque (cheaper for the rays).
                bool anyHole = false;
                for (uint8_t a : mask.alpha) if (a < mask.threshold) { anyHole = true; break; }
                if (!anyHole) break;
                set.masks.push_back(std::move(mask));
                result = static_cast<uint32_t>(set.masks.size());
                if (++set.named <= 40) {
                    uintptr_t namePtr = 0;
                    char name[96] = {}, line[200];
                    if (SafeRead(material + kMaterialName, namePtr) && namePtr) SafeCopy(name, reinterpret_cast<const void*>(namePtr), sizeof(name) - 1);
                    sprintf_s(line, "Cut-out material: %s (%s, mask %ux%u).", name, func == 3 ? ">=128" : ">0",
                              set.masks.back().w, set.masks.back().h);
                    LogScene(line);
                }
                break;
            }
        }
    } else {
        ++set.unreadable;
    }
    set.byMaterial.emplace(material, result);
    return result;
}

float HalfToFloat(uint16_t h); // defined with the lightmap decoding below

// Opaque triangles first, cut-out ones after (they become the BLAS's second, non-opaque geometry).
void SortCutouts(GeomX64& g)
{
    const uint32_t tris = g.TriCount();
    if (g.triMask.size() != tris) { g.triMask.assign(tris, 0); }
    std::vector<uint32_t> idx, mask;
    std::vector<uint8_t> lm;
    idx.reserve(g.indices.size());
    mask.reserve(tris);
    const bool haveLm = g.triLm.size() == tris;
    for (int pass = 0; pass < 2; ++pass) {
        for (uint32_t t = 0; t < tris; ++t) {
            if ((g.triMask[t] != 0) != (pass == 1)) continue;
            idx.insert(idx.end(), g.indices.begin() + t * 3, g.indices.begin() + t * 3 + 3);
            mask.push_back(g.triMask[t]);
            if (haveLm) lm.push_back(g.triLm[t]);
        }
        if (pass == 0) g.firstCutout = static_cast<uint32_t>(mask.size());
    }
    g.indices.swap(idx);
    g.triMask.swap(mask);
    if (haveLm) g.triLm.swap(lm);
}

// World: every surface in the lit-opaque range, one geometry, u32 indices into
// a copy of the whole world vertex array. Index base is checked, not assumed:
// the BSP drawer binds a per-surface vertex window at &vertices[firstVertex],
// so indices should be relative to firstVertex; if they all fit as absolute
// indices instead, that interpretation is used and logged.
bool GatherWorld(uintptr_t world, GeomX64& out, CutoutSet& cutouts, char* report, size_t reportSize)
{
    const uintptr_t draw = world + kWorldDraw;
    const uintptr_t dpvs = world + kWorldDpvs;
    uint32_t vertexCount = 0, indexCount = 0, opaqueBegin = 0, opaqueEnd = 0;
    uintptr_t vertices = 0, indices = 0, surfaces = 0;
    if (!SafeRead(draw + kDrawVertexCount, vertexCount) || !SafeRead(draw + kDrawVertices, vertices) ||
        !SafeRead(draw + kDrawIndexCount, indexCount) || !SafeRead(draw + kDrawIndices, indices) ||
        !SafeRead(dpvs + kDpvsLitOpaqueBegin, opaqueBegin) || !SafeRead(dpvs + kDpvsLitOpaqueEnd, opaqueEnd) ||
        !SafeRead(dpvs + kDpvsSurfaces, surfaces)) {
        sprintf_s(report, reportSize, "world header unreadable");
        return false;
    }
    if (!vertices || !indices || !surfaces || vertexCount == 0 || vertexCount > kMaxWorldVerts ||
        indexCount == 0 || indexCount > kMaxWorldIndices || opaqueEnd <= opaqueBegin ||
        opaqueEnd - opaqueBegin > 1000000) {
        sprintf_s(report, reportSize, "world header implausible (verts %u, indices %u, opaque surfaces %u..%u)",
            vertexCount, indexCount, opaqueBegin, opaqueEnd);
        return false;
    }

    std::vector<uint8_t> rawVerts(static_cast<size_t>(vertexCount) * kWorldVertexStride);
    std::vector<uint16_t> rawIndices(indexCount);
    const uint32_t surfaceCount = opaqueEnd - opaqueBegin;
    std::vector<uint8_t> rawSurfaces(static_cast<size_t>(surfaceCount) * kSurfaceStride);
    if (!SafeCopy(rawVerts.data(), reinterpret_cast<const void*>(vertices), rawVerts.size()) ||
        !SafeCopy(rawIndices.data(), reinterpret_cast<const void*>(indices), rawIndices.size() * 2) ||
        !SafeCopy(rawSurfaces.data(), reinterpret_cast<const void*>(surfaces + opaqueBegin * kSurfaceStride),
                  rawSurfaces.size())) {
        sprintf_s(report, reportSize, "world vertex/index/surface data unreadable");
        return false;
    }

    // Decide the index base over all surfaces first.
    uint64_t relativeBad = 0, absoluteBad = 0, skipped = 0;
    for (uint32_t s = 0; s < surfaceCount; ++s) {
        const uint8_t* srf = rawSurfaces.data() + static_cast<size_t>(s) * kSurfaceStride;
        uint32_t firstVertex, baseIndex;
        uint16_t vcount, tcount;
        memcpy(&firstVertex, srf + kTrisFirstVertex, 4);
        memcpy(&vcount, srf + kTrisVertexCount, 2);
        memcpy(&tcount, srf + kTrisTriCount, 2);
        memcpy(&baseIndex, srf + kTrisBaseIndex, 4);
        if (static_cast<uint64_t>(firstVertex) + vcount > vertexCount ||
            static_cast<uint64_t>(baseIndex) + tcount * 3ull > indexCount) {
            ++skipped;
            continue;
        }
        for (uint32_t i = 0; i < tcount * 3u; ++i) {
            uint16_t idx = rawIndices[baseIndex + i];
            if (idx >= vcount) ++relativeBad;
            if (idx < firstVertex || idx >= firstVertex + vcount) ++absoluteBad;
        }
    }
    bool relative;
    if (relativeBad == 0) relative = true;
    else if (absoluteBad == 0) relative = false;
    else {
        sprintf_s(report, reportSize, "world indices fit neither base (%llu bad as relative, %llu as absolute)",
            static_cast<unsigned long long>(relativeBad), static_cast<unsigned long long>(absoluteBad));
        return false;
    }

    out.positions.resize(static_cast<size_t>(vertexCount) * 3);
    out.lmUV.resize(static_cast<size_t>(vertexCount) * 2);
    out.uv.resize(static_cast<size_t>(vertexCount) * 2);
    for (uint32_t v = 0; v < vertexCount; ++v) {
        const uint8_t* vert = rawVerts.data() + static_cast<size_t>(v) * kWorldVertexStride;
        memcpy(&out.positions[static_cast<size_t>(v) * 3], vert, 12);
        memcpy(&out.lmUV[static_cast<size_t>(v) * 2], vert + kWorldVertexLmapCoord, 8);
        memcpy(&out.uv[static_cast<size_t>(v) * 2], vert + 20, 8); // texCoord float2
    }

    for (uint32_t s = 0; s < surfaceCount; ++s) {
        const uint8_t* srf = rawSurfaces.data() + static_cast<size_t>(s) * kSurfaceStride;
        uint32_t firstVertex, baseIndex;
        uint16_t vcount, tcount;
        memcpy(&firstVertex, srf + kTrisFirstVertex, 4);
        memcpy(&vcount, srf + kTrisVertexCount, 2);
        memcpy(&tcount, srf + kTrisTriCount, 2);
        memcpy(&baseIndex, srf + kTrisBaseIndex, 4);
        if (static_cast<uint64_t>(firstVertex) + vcount > vertexCount ||
            static_cast<uint64_t>(baseIndex) + tcount * 3ull > indexCount)
            continue;
        const uint32_t add = relative ? firstVertex : 0;
        for (uint32_t i = 0; i < tcount * 3u; ++i)
            out.indices.push_back(add + rawIndices[baseIndex + i]);
        out.triLm.insert(out.triLm.end(), tcount, srf[kSurfaceLightmapIndex]);
        uintptr_t material = 0;
        memcpy(&material, srf + kSurfaceMaterial, sizeof(material));
        out.triMask.insert(out.triMask.end(), tcount, MaskForMaterial(material, cutouts));
    }
    sprintf_s(report, reportSize, "%u opaque surfaces (%llu skipped), %u vertices, %u triangles, indices %s "
        "to firstVertex", surfaceCount, static_cast<unsigned long long>(skipped), vertexCount, out.TriCount(),
        relative ? "relative" : "absolute");
    return out.TriCount() > 0;
}

// One static model at LOD 0: all surfaces concatenated into one geometry.
bool GatherModel(uintptr_t xmodel, GeomX64& out, CutoutSet& cutouts)
{
    uint16_t numSurfs = 0;
    uint16_t surfIndex = 0;
    uintptr_t materials = 0;
    SafeRead(xmodel + kXModelLodInfo + kLodSurfIndex, surfIndex);
    SafeRead(xmodel + kXModelMaterialHandles, materials);
    uintptr_t surfs = 0;
    if (!SafeRead(xmodel + kXModelLodInfo + kLodNumSurfs, numSurfs) ||
        !SafeRead(xmodel + kXModelLodInfo + kLodSurfs, surfs) ||
        !surfs || numSurfs == 0 || numSurfs > kMaxModelSurfs)
        return false;
    for (uint32_t s = 0; s < numSurfs; ++s) {
        const uintptr_t surf = surfs + static_cast<uintptr_t>(s) * kXSurfaceStride;
        uint16_t vcount = 0, tcount = 0;
        uintptr_t tris = 0, verts = 0;
        if (!SafeRead(surf + kXSurfVertCount, vcount) || !SafeRead(surf + kXSurfTriCount, tcount) ||
            !SafeRead(surf + kXSurfTriIndices, tris) || !SafeRead(surf + kXSurfVerts0, verts))
            return false;
        if (!vcount || !tcount || !tris || !verts) continue;
        std::vector<uint8_t> rawVerts(static_cast<size_t>(vcount) * kPackedVertexStride);
        std::vector<uint16_t> rawTris(static_cast<size_t>(tcount) * 3);
        if (!SafeCopy(rawVerts.data(), reinterpret_cast<const void*>(verts), rawVerts.size()) ||
            !SafeCopy(rawTris.data(), reinterpret_cast<const void*>(tris), rawTris.size() * 2))
            return false;
        for (uint16_t idx : rawTris)
            if (idx >= vcount) return false; // bad data: skip the model
        const uint32_t base = out.VertexCount();
        for (uint32_t v = 0; v < vcount; ++v) {
            float p[3];
            memcpy(p, rawVerts.data() + static_cast<size_t>(v) * kPackedVertexStride, 12);
            out.positions.insert(out.positions.end(), p, p + 3);
            uint32_t packed;
            memcpy(&packed, rawVerts.data() + static_cast<size_t>(v) * kPackedVertexStride + 20, 4);
            out.uv.push_back(HalfToFloat(static_cast<uint16_t>(packed >> 16)));
            out.uv.push_back(HalfToFloat(static_cast<uint16_t>(packed & 0xFFFF)));
        }
        for (uint16_t idx : rawTris) out.indices.push_back(base + idx);
        uintptr_t material = 0;
        if (materials) SafeRead(materials + static_cast<uintptr_t>(surfIndex + s) * sizeof(uintptr_t), material);
        out.triMask.insert(out.triMask.end(), tcount, MaskForMaterial(material, cutouts));
    }
    return out.TriCount() > 0;
}

struct SmodelInst
{
    float origin[3];
    float axis[3][3];
    float scale;
    uint32_t modelSlot;
};

// ---- Build ------------------------------------------------------------------
VkDeviceSize AlignUp(VkDeviceSize v, VkDeviceSize a) { return (v + a - 1) & ~(a - 1); }

struct BlasBuild
{
    VkAccelerationStructureGeometryKHR geometry[2];
    VkAccelerationStructureBuildGeometryInfoKHR info;
    VkAccelerationStructureBuildRangeInfoKHR range[2];
    AccelX64* target;
};

struct RecordCtx
{
    std::vector<BlasBuild>* blas;
    VkAccelerationStructureBuildGeometryInfoKHR* tlasInfo;
    VkAccelerationStructureBuildRangeInfoKHR* tlasRange;
};

void RecordBuilds(VkCommandBuffer cmd, void* p)
{
    const RtVulkanX64& vk = GetRtVulkanX64();
    RecordCtx* c = static_cast<RecordCtx*>(p);
    VkMemoryBarrier asBarrier = { VK_STRUCTURE_TYPE_MEMORY_BARRIER };
    asBarrier.srcAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
    asBarrier.dstAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR |
                              VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
    // One shared scratch buffer, so builds run one after another.
    for (BlasBuild& b : *c->blas) {
        b.info.pGeometries = b.geometry;
        const VkAccelerationStructureBuildRangeInfoKHR* ranges = b.range;
        vk.cmdBuildAccelerationStructures(cmd, 1, &b.info, &ranges);
        vk.cmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
            VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR, 0, 1, &asBarrier, 0, nullptr, 0, nullptr);
    }
    const VkAccelerationStructureBuildRangeInfoKHR* tlasRanges = c->tlasRange;
    vk.cmdBuildAccelerationStructures(cmd, 1, c->tlasInfo, &tlasRanges);
}

bool CreateAccel(const RtBufferX64& storage, VkDeviceSize offset, VkDeviceSize size,
                 VkAccelerationStructureTypeKHR type, AccelX64& out)
{
    const RtVulkanX64& vk = GetRtVulkanX64();
    VkAccelerationStructureCreateInfoKHR ci = { VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR };
    ci.buffer = storage.buffer;
    ci.offset = offset;
    ci.size = size;
    ci.type = type;
    if (vk.createAccelerationStructure(vk.device, &ci, nullptr, &out.handle) != VK_SUCCESS) {
        out.handle = VK_NULL_HANDLE;
        return false;
    }
    VkAccelerationStructureDeviceAddressInfoKHR ai = {
        VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR };
    ai.accelerationStructure = out.handle;
    out.address = vk.getAccelerationStructureDeviceAddress(vk.device, &ai);
    out.offset = offset;
    out.size = size;
    return true;
}

VkAccelerationStructureGeometryKHR TriangleGeometry(VkDeviceAddress verts, uint32_t vertexCount,
                                                    VkDeviceAddress indices)
{
    VkAccelerationStructureGeometryKHR g = { VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR };
    g.geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR;
    g.flags = VK_GEOMETRY_OPAQUE_BIT_KHR; // the cut-out geometry clears this, so rays can alpha-test it
    VkAccelerationStructureGeometryTrianglesDataKHR& t = g.geometry.triangles;
    t.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR;
    t.vertexFormat = VK_FORMAT_R32G32B32_SFLOAT;
    t.vertexData.deviceAddress = verts;
    t.vertexStride = 12;
    t.maxVertex = vertexCount ? vertexCount - 1 : 0;
    t.indexType = VK_INDEX_TYPE_UINT32;
    t.indexData.deviceAddress = indices;
    return g;
}

// ---- Lightmaps for bounce light ---------------------------------------------
// The world's baked lightmaps hold the level's lighting, occlusion included. They are read
// once at level start (a CPU copy of each D3D9 texture's top mip), decoded to HDR RGB9E5 and
// packed into one buffer beside the per-vertex lightmap UVs and the per-triangle lightmap
// index, so the AO trace can ask "how bright is the surface that blocked this ray".
// The encoding of the engine's lightmaps is not confirmed: 8-bit formats are decoded as
// value^2 (a gamma-style encoding is assumed), float formats as they are. The log prints what
// was read so the assumption can be checked against the picture.
uint32_t PackRgb9e5(float r, float g, float b)
{
    const float kMax = 65408.0f; // (511/512) * 2^16
    auto fix = [&](float v) { return (v > 0.0f) ? (v < kMax ? v : kMax) : 0.0f; }; // NaN -> 0
    r = fix(r); g = fix(g); b = fix(b);
    const float m = (std::max)(r, (std::max)(g, b));
    if (m <= 0.0f) return 0;
    int e = (std::max)(-16, static_cast<int>(std::floor(std::log2(m)))) + 1 + 15;
    float denom = std::exp2(static_cast<float>(e - 24));
    if (std::floor(m / denom + 0.5f) >= 512.0f) { ++e; denom *= 2.0f; }
    auto q = [&](float v) { return static_cast<uint32_t>((std::min)(511.0f, std::floor(v / denom + 0.5f))); };
    return q(r) | (q(g) << 9) | (q(b) << 18) | (static_cast<uint32_t>(e) << 27);
}

float HalfToFloat(uint16_t h)
{
    const uint32_t sign = (h >> 15) & 1u, exp = (h >> 10) & 31u, man = h & 1023u;
    float v;
    if (exp == 0) v = std::ldexp(static_cast<float>(man), -24);
    else if (exp == 31) v = 65504.0f; // inf/nan: clamp
    else v = std::ldexp(static_cast<float>(man | 1024u), static_cast<int>(exp) - 25);
    return sign ? -v : v;
}

typedef HRESULT(WINAPI* GetLevelDescFn)(void*, UINT, D3DSURFACE_DESC*);
typedef HRESULT(WINAPI* LockRectFn)(void*, UINT, D3DLOCKED_RECT*, const RECT*, DWORD);
typedef HRESULT(WINAPI* UnlockRectFn)(void*, UINT);

size_t LightmapRowBytes(DWORD fmt, UINT w)
{
    switch (fmt) {
    case D3DFMT_DXT1: return static_cast<size_t>((w + 3) / 4) * 8;
    case D3DFMT_DXT3:
    case D3DFMT_DXT5: return static_cast<size_t>((w + 3) / 4) * 16;
    case D3DFMT_A8R8G8B8:
    case D3DFMT_X8R8G8B8: return static_cast<size_t>(w) * 4;
    case D3DFMT_L8: return static_cast<size_t>(w); // one grey channel
    case D3DFMT_A16B16G16R16F: return static_cast<size_t>(w) * 8;
    default: return 0;
    }
}

// Copies a texture's top mip, rows tightly packed. 0 = ok; 1 = description failed; 2 = unsupported
// format (fmt is set); 3 = bad size; 4 = LockRect failed (hr set); 5 = exception.
int LockCopyTexture(void* tex, UINT& w, UINT& h, DWORD& fmt, uint8_t*& bytes, HRESULT& hr)
{
    bytes = nullptr;
    uint8_t* buf = nullptr;
    __try {
        void** vt = *reinterpret_cast<void***>(tex);
        D3DSURFACE_DESC d = {};
        hr = reinterpret_cast<GetLevelDescFn>(vt[17])(tex, 0, &d);
        if (FAILED(hr)) return 1;
        w = d.Width; h = d.Height; fmt = d.Format;
        const size_t rowBytes = LightmapRowBytes(fmt, w);
        if (!rowBytes) return 2;
        if (w == 0 || h == 0 || w > 8192 || h > 8192) return 3;
        const size_t rows = (fmt == D3DFMT_DXT1 || fmt == D3DFMT_DXT3 || fmt == D3DFMT_DXT5) ? (h + 3) / 4 : h;
        D3DLOCKED_RECT lr = {};
        hr = reinterpret_cast<LockRectFn>(vt[19])(tex, 0, &lr, nullptr, D3DLOCK_READONLY);
        if (FAILED(hr) || !lr.pBits) return 4;
        buf = static_cast<uint8_t*>(malloc(rowBytes * rows));
        if (buf) {
            const size_t pitch = lr.Pitch > 0 && static_cast<size_t>(lr.Pitch) >= rowBytes ? lr.Pitch : rowBytes;
            for (size_t r = 0; r < rows; ++r)
                memcpy(buf + r * rowBytes, static_cast<const uint8_t*>(lr.pBits) + r * pitch, rowBytes);
        }
        reinterpret_cast<UnlockRectFn>(vt[20])(tex, 0);
        bytes = buf;
        return 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        free(buf);
        bytes = nullptr;
        return 5;
    }
}

struct LightmapPixels
{
    uint32_t w = 0, h = 0;
    DWORD fmt = 0;
    std::vector<uint32_t> px; // RGB9E5
    double meanRaw = 0.0, meanRadiance = 0.0, meanAlpha = 0.0;
};

bool DecodeLightmap(DWORD fmt, UINT w, UINT h, const uint8_t* bytes, LightmapPixels& out)
{
    out.w = w; out.h = h; out.fmt = fmt;
    out.px.assign(static_cast<size_t>(w) * h, 0);
    uint8_t* rgba = nullptr;
    bool eightBit = true;
    if (fmt == D3DFMT_DXT1 || fmt == D3DFMT_DXT3 || fmt == D3DFMT_DXT5) {
        const TextureUpscaleDxt::BlockFormat bf = fmt == D3DFMT_DXT1 ? TextureUpscaleDxt::BlockFormat::BC1
            : fmt == D3DFMT_DXT3 ? TextureUpscaleDxt::BlockFormat::BC2 : TextureUpscaleDxt::BlockFormat::BC3;
        rgba = TextureUpscaleDxt::DecodeToRGBA(bytes, w, h, bf);
        if (!rgba) return false;
    }
    double sumRaw = 0, sumRad = 0, sumA = 0;
    const size_t n = static_cast<size_t>(w) * h;
    for (size_t i = 0; i < n; ++i) {
        float r, g, b, a = 1.0f;
        if (rgba) {
            r = rgba[i * 4] / 255.0f; g = rgba[i * 4 + 1] / 255.0f; b = rgba[i * 4 + 2] / 255.0f;
            a = rgba[i * 4 + 3] / 255.0f;
        } else if (fmt == D3DFMT_A16B16G16R16F) {
            eightBit = false;
            uint16_t hv[4];
            memcpy(hv, bytes + i * 8, 8);
            r = HalfToFloat(hv[0]); g = HalfToFloat(hv[1]); b = HalfToFloat(hv[2]); a = HalfToFloat(hv[3]);
        } else if (fmt == D3DFMT_L8) {
            r = g = b = bytes[i] / 255.0f;
        } else { // A8R8G8B8 / X8R8G8B8: bytes are B, G, R, A
            b = bytes[i * 4] / 255.0f; g = bytes[i * 4 + 1] / 255.0f; r = bytes[i * 4 + 2] / 255.0f;
            a = bytes[i * 4 + 3] / 255.0f;
        }
        sumRaw += (r + g + b) / 3.0; sumA += a;
        if (eightBit) { r *= r; g *= g; b *= b; }
        sumRad += (r + g + b) / 3.0;
        out.px[i] = PackRgb9e5(r, g, b);
    }
    free(rgba);
    out.meanRaw = sumRaw / static_cast<double>(n);
    out.meanRadiance = sumRad / static_cast<double>(n);
    out.meanAlpha = sumA / static_cast<double>(n);
    return true;
}

// Format and size of a texture's top mip without locking it; false if unreadable.
bool DescribeTexture(void* tex, UINT& w, UINT& h, DWORD& fmt)
{
    __try {
        void** vt = *reinterpret_cast<void***>(tex);
        D3DSURFACE_DESC d = {};
        if (FAILED(reinterpret_cast<GetLevelDescFn>(vt[17])(tex, 0, &d))) return false;
        w = d.Width; h = d.Height; fmt = d.Format;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Developer diagnostics (2026-12-09): with dump_shaders.txt beside the exe, lightmaps are saved as TGA images
// under shader_dump\\ so the encoding (and what the secondary map holds) can be checked by eye.
bool DevDumpEnabled()
{
    static int s_state = -1;
    if (s_state < 0) s_state = GetFileAttributesA("dump_shaders.txt") != INVALID_FILE_ATTRIBUTES ? 1 : 0;
    return s_state == 1;
}

void DumpLightmapImage(const char* tag, int index, UINT w, UINT h, DWORD fmt, const uint8_t* bytes)
{
    CreateDirectoryA("shader_dump", nullptr);
    char path[120];
    uint8_t* rgba = nullptr;
    bool freeRgba = false;
    if (fmt == D3DFMT_DXT1 || fmt == D3DFMT_DXT3 || fmt == D3DFMT_DXT5) {
        const TextureUpscaleDxt::BlockFormat bf = fmt == D3DFMT_DXT1 ? TextureUpscaleDxt::BlockFormat::BC1
            : fmt == D3DFMT_DXT3 ? TextureUpscaleDxt::BlockFormat::BC2 : TextureUpscaleDxt::BlockFormat::BC3;
        rgba = TextureUpscaleDxt::DecodeToRGBA(bytes, w, h, bf);
        freeRgba = rgba != nullptr;
    } else if (fmt == D3DFMT_A8R8G8B8 || fmt == D3DFMT_X8R8G8B8 || fmt == D3DFMT_L8 || fmt == D3DFMT_A8) {
        rgba = static_cast<uint8_t*>(malloc(static_cast<size_t>(w) * h * 4));
        freeRgba = rgba != nullptr;
        for (size_t i = 0; rgba && i < static_cast<size_t>(w) * h; ++i) {
            if (fmt == D3DFMT_L8 || fmt == D3DFMT_A8) { rgba[i*4] = rgba[i*4+1] = rgba[i*4+2] = bytes[i]; rgba[i*4+3] = 255; }
            else { rgba[i*4] = bytes[i*4+2]; rgba[i*4+1] = bytes[i*4+1]; rgba[i*4+2] = bytes[i*4]; rgba[i*4+3] = bytes[i*4+3]; }
        }
    }
    FILE* f = nullptr;
    if (!rgba) { // unknown layout: keep the raw bytes
        sprintf_s(path, "shader_dump\\lightmap_%s_%d_%ux%u_fmt%lu.bin", tag, index, w, h, static_cast<unsigned long>(fmt));
        const size_t n = LightmapRowBytes(fmt, w) * h;
        if (fopen_s(&f, path, "wb") == 0 && f) { fwrite(bytes, 1, n, f); fclose(f); }
        return;
    }
    sprintf_s(path, "shader_dump\\lightmap_%s_%d.tga", tag, index);
    if (fopen_s(&f, path, "wb") == 0 && f) {
        uint8_t hdr[18] = { 0, 0, 2, 0,0,0,0,0, 0,0, 0,0, static_cast<uint8_t>(w & 255), static_cast<uint8_t>(w >> 8),
                            static_cast<uint8_t>(h & 255), static_cast<uint8_t>(h >> 8), 24, 0x20 };
        fwrite(hdr, 1, 18, f);
        for (size_t i = 0; i < static_cast<size_t>(w) * h; ++i) { const uint8_t px[3] = { rgba[i*4+2], rgba[i*4+1], rgba[i*4] }; fwrite(px, 1, 3, f); }
        fclose(f);
    }
    if (freeRgba) free(rgba);
}

// NR Stage 2 (2026-12-12), [Developer] LightmapTestMarkEnabled, off by default: locks a texture for
// WRITE (no D3DLOCK_READONLY, unlike LockCopyTexture above) and overwrites its top mip in place.
bool LockWriteTexture(void* tex, const uint8_t* rowPacked, size_t rowBytes, UINT rows)
{
    __try {
        void** vt = *reinterpret_cast<void***>(tex);
        D3DLOCKED_RECT lr = {};
        HRESULT hr = reinterpret_cast<LockRectFn>(vt[19])(tex, 0, &lr, nullptr, 0);
        if (FAILED(hr) || !lr.pBits) return false;
        const size_t pitch = lr.Pitch > 0 && static_cast<size_t>(lr.Pitch) >= rowBytes ? lr.Pitch : rowBytes;
        for (UINT r = 0; r < rows; ++r)
            memcpy(static_cast<uint8_t*>(lr.pBits) + r * pitch, rowPacked + r * rowBytes, rowBytes);
        reinterpret_cast<UnlockRectFn>(vt[20])(tex, 0);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Overwrites lightmap index 0's SECONDARY texture (the real bounce-radiance + direction map, see
// baked_rt_lighting.md item 1) with an unmistakable magenta/yellow checker, in place -- same texture
// object the engine already owns, so there is no pointer swap and no lifetime/refcount risk. Proves a
// lightmap swap really reaches the screen before Stage 3 attempts an actual bake. One-shot per level
// load; never enable for normal play.
void ApplyLightmapTestMarkX64(uintptr_t world)
{
    if (!g_modConfig.lightmapTestMarkEnabled) return;
    uintptr_t secArray = 0, st = 0;
    if (!SafeRead(world + kWorldDraw + kDrawLightmapSecondaryTextures, secArray) || !secArray ||
        !SafeRead(secArray, st) || !st) {
        LogScene("[lightmap-test-mark] lightmap 0 secondary texture unreadable, skipped");
        return;
    }
    UINT w = 0, h = 0;
    DWORD fmt = 0;
    if (!DescribeTexture(reinterpret_cast<void*>(st), w, h, fmt)) {
        LogScene("[lightmap-test-mark] could not describe lightmap 0 secondary texture, skipped");
        return;
    }
    std::vector<uint8_t> rgba(static_cast<size_t>(w) * h * 4);
    for (UINT y = 0; y < h; ++y) {
        for (UINT x = 0; x < w; ++x) {
            const bool a = ((x / 32u) + (y / 32u)) & 1u;
            uint8_t* px = &rgba[(static_cast<size_t>(y) * w + x) * 4];
            px[0] = 255; px[1] = a ? 0 : 255; px[2] = a ? 255 : 0; px[3] = 128; // magenta/yellow, mid alpha
        }
    }
    bool ok = false;
    if (fmt == D3DFMT_DXT1 || fmt == D3DFMT_DXT3 || fmt == D3DFMT_DXT5) {
        const TextureUpscaleDxt::BlockFormat bf = fmt == D3DFMT_DXT1 ? TextureUpscaleDxt::BlockFormat::BC1
            : fmt == D3DFMT_DXT3 ? TextureUpscaleDxt::BlockFormat::BC2 : TextureUpscaleDxt::BlockFormat::BC3;
        uint32_t outSize = 0;
        uint8_t* enc = TextureUpscaleDxt::EncodeFromRGBA(rgba.data(), w, h, bf, &outSize);
        if (enc) {
            ok = LockWriteTexture(reinterpret_cast<void*>(st), enc, LightmapRowBytes(fmt, w), (h + 3) / 4);
            free(enc);
        }
    } else if (fmt == D3DFMT_A8R8G8B8 || fmt == D3DFMT_X8R8G8B8) {
        std::vector<uint8_t> bgra(rgba.size());
        for (size_t i = 0; i < rgba.size(); i += 4) {
            bgra[i] = rgba[i + 2]; bgra[i + 1] = rgba[i + 1]; bgra[i + 2] = rgba[i]; bgra[i + 3] = rgba[i + 3];
        }
        ok = LockWriteTexture(reinterpret_cast<void*>(st), bgra.data(), LightmapRowBytes(fmt, w), h);
    } else {
        char sb[160];
        sprintf_s(sb, "[lightmap-test-mark] lightmap 0 secondary is an unsupported format (%lu) for a write, skipped",
            static_cast<unsigned long>(fmt));
        LogScene(sb);
        return;
    }
    char sb[160];
    sprintf_s(sb, "[lightmap-test-mark] lightmap 0 secondary (%ux%u, D3D format %lu): %s", w, h,
        static_cast<unsigned long>(fmt), ok ? "overwritten with test pattern" : "LockRect for write failed");
    LogScene(sb);
}

bool BuildGiData(uintptr_t world, const GeomX64& g, RtBufferX64& outBuf, char* report, size_t reportSize)
{
    if (g.lmUV.empty() || g.triLm.size() != g.TriCount()) {
        sprintf_s(report, reportSize, "no lightmap coordinates or per-triangle lightmap indices");
        return false;
    }
    int count = 0;
    uintptr_t texArray = 0;
    if (!SafeRead(world + kWorldDraw + kDrawLightmapCount, count) ||
        !SafeRead(world + kWorldDraw + kDrawLightmapPrimaryTextures, texArray) || !texArray || count <= 0 ||
        count > kMaxLightmaps) {
        sprintf_s(report, reportSize, "lightmap list unreadable or implausible (count %d)", count);
        return false;
    }

    {   // What the secondary lightmaps are (the primary may be a single grey channel).
        uintptr_t secArray = 0;
        if (SafeRead(world + kWorldDraw + kDrawLightmapSecondaryTextures, secArray) && secArray) {
            for (int i = 0; i < count && i < 3; ++i) {
                uintptr_t st = 0;
                UINT sw = 0, sh = 0;
                DWORD sf = 0;
                char sb[200];
                if (SafeRead(secArray + static_cast<uintptr_t>(i) * sizeof(uintptr_t), st) && st &&
                    DescribeTexture(reinterpret_cast<void*>(st), sw, sh, sf))
                    sprintf_s(sb, "Lightmap %d secondary: %ux%u, D3D format %lu.", i, sw, sh, static_cast<unsigned long>(sf));
                else
                    sprintf_s(sb, "Lightmap %d secondary: not readable.", i);
                LogScene(sb);
            }
            if (DevDumpEnabled()) {
                for (int i = 0; i < count && i < 8; ++i) {
                    uintptr_t st = 0;
                    UINT sw = 0, sh = 0; DWORD sf = 0; uint8_t* sbytes = nullptr; HRESULT shr = S_OK;
                    if (SafeRead(secArray + static_cast<uintptr_t>(i) * sizeof(uintptr_t), st) && st &&
                        LockCopyTexture(reinterpret_cast<void*>(st), sw, sh, sf, sbytes, shr) == 0 && sbytes)
                        DumpLightmapImage("secondary", i, sw, sh, sf, sbytes);
                    free(sbytes);
                }
            }
        }
    }
    {   // Triangles per lightmap index: which maps actually carry the level's surfaces.
        std::vector<uint32_t> perMap(static_cast<size_t>(count) + 1, 0);
        for (uint8_t v : g.triLm) ++perMap[v < count ? v : static_cast<size_t>(count)];
        char tb[400]; int n = sprintf_s(tb, "Triangles per lightmap index:");
        for (int i = 0; i <= count && i < 24; ++i) n += sprintf_s(tb + n, sizeof(tb) - n, " %d=%u", i, perMap[static_cast<size_t>(i)]);
        LogScene(tb);
    }

    std::vector<LightmapPixels> maps(static_cast<size_t>(count));
    size_t totalBytes = 0;
    int valid = 0, logged = 0;
    for (int i = 0; i < count; ++i) {
        uintptr_t tex = 0;
        if (!SafeRead(texArray + static_cast<uintptr_t>(i) * sizeof(uintptr_t), tex) || !tex) continue;
        UINT w = 0, h = 0;
        DWORD fmt = 0;
        uint8_t* bytes = nullptr;
        HRESULT hr = S_OK;
        const int rc = LockCopyTexture(reinterpret_cast<void*>(tex), w, h, fmt, bytes, hr);
        char buf[300];
        if (rc != 0 || !bytes) {
            if (logged++ < 6) {
                sprintf_s(buf, "Lightmap %d: not read (code %d, D3D format %lu, %ux%u, hr=0x%08lX).", i, rc,
                    static_cast<unsigned long>(fmt), w, h, static_cast<unsigned long>(hr));
                LogScene(buf);
            }
            free(bytes);
            continue;
        }
        if (totalBytes + static_cast<size_t>(w) * h * 4 > kMaxLightmapBytes) { free(bytes); break; }
        if (DevDumpEnabled() && i < 8) DumpLightmapImage("primary", i, w, h, fmt, bytes);
        if (DecodeLightmap(fmt, w, h, bytes, maps[static_cast<size_t>(i)])) {
            totalBytes += static_cast<size_t>(w) * h * 4;
            ++valid;
            if (logged++ < 6) {
                const LightmapPixels& m = maps[static_cast<size_t>(i)];
                sprintf_s(buf, "Lightmap %d: %ux%u, D3D format %lu, mean raw %.3f, mean radiance %.3f, mean alpha %.3f.",
                    i, w, h, static_cast<unsigned long>(fmt), m.meanRaw, m.meanRadiance, m.meanAlpha);
                LogScene(buf);
            }
        } else {
            maps[static_cast<size_t>(i)] = LightmapPixels{};
        }
        free(bytes);
    }
    if (valid == 0) {
        sprintf_s(report, reportSize, "none of %d lightmaps could be read (see the lines above)", count);
        return false;
    }

    // Layout: header (3 x uvec4), meta (count x uvec4), lightmap UVs, triangle lightmap bytes, pixels.
    const VkDeviceSize headerOff = 0;
    const VkDeviceSize metaOff = AlignUp(headerOff + 48, 16);
    const VkDeviceSize uvOff = AlignUp(metaOff + static_cast<VkDeviceSize>(count) * 16, 16);
    const VkDeviceSize triOff = AlignUp(uvOff + g.lmUV.size() * sizeof(float), 16);
    const VkDeviceSize pixOff = AlignUp(triOff + AlignUp(g.triLm.size(), 4) + 16, 16);
    VkDeviceSize pixCount = 0;
    std::vector<uint32_t> pixStart(maps.size());
    for (size_t i = 0; i < maps.size(); ++i) {
        pixStart[i] = static_cast<uint32_t>(pixCount);
        pixCount += maps[i].px.size();
    }
    const VkDeviceSize total = pixOff + pixCount * 4 + 16;
    if (!RtCreateBufferX64(total, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, true,
            outBuf, "RT lightmap data")) {
        sprintf_s(report, reportSize, "could not allocate %.1f MB for lightmap data", static_cast<double>(total) / 1048576.0);
        return false;
    }
    uint8_t* base = static_cast<uint8_t*>(outBuf.mapped);
    memset(base, 0, static_cast<size_t>(metaOff + static_cast<VkDeviceSize>(count) * 16));
    auto addr = [&](VkDeviceSize off) { return static_cast<uint64_t>(outBuf.address + off); };
    uint32_t hdr[12] = {};
    hdr[0] = static_cast<uint32_t>(addr(uvOff));  hdr[1] = static_cast<uint32_t>(addr(uvOff) >> 32);
    hdr[2] = static_cast<uint32_t>(addr(triOff)); hdr[3] = static_cast<uint32_t>(addr(triOff) >> 32);
    hdr[4] = static_cast<uint32_t>(addr(metaOff)); hdr[5] = static_cast<uint32_t>(addr(metaOff) >> 32);
    hdr[6] = static_cast<uint32_t>(addr(pixOff)); hdr[7] = static_cast<uint32_t>(addr(pixOff) >> 32);
    hdr[8] = static_cast<uint32_t>(count);
    memcpy(base + headerOff, hdr, sizeof(hdr));
    auto* meta = reinterpret_cast<uint32_t*>(base + metaOff);
    for (size_t i = 0; i < maps.size(); ++i) {
        meta[i * 4 + 0] = pixStart[i];
        meta[i * 4 + 1] = maps[i].w;
        meta[i * 4 + 2] = maps[i].h;
        meta[i * 4 + 3] = maps[i].px.empty() ? 0u : 1u;
        if (!maps[i].px.empty())
            memcpy(base + pixOff + static_cast<VkDeviceSize>(pixStart[i]) * 4, maps[i].px.data(), maps[i].px.size() * 4);
    }
    memcpy(base + uvOff, g.lmUV.data(), g.lmUV.size() * sizeof(float));
    memset(base + triOff, 0, static_cast<size_t>(AlignUp(g.triLm.size(), 4) + 16));
    memcpy(base + triOff, g.triLm.data(), g.triLm.size());
    sprintf_s(report, reportSize, "%d of %d lightmaps, %.1f MB", valid, count, static_cast<double>(total) / 1048576.0);
    return true;
}

// Works out how exposed to the wind each voxel is, for a wind blowing toward (wx, wy). Uses the solid map
// stored by BuildExposureGrid; rerun whenever the wind direction changes.
void ComputeExposure(float wx, float wy)
{
    g_exposure.valid = false;
    if (g_exposure.solid.empty()) return;
    LARGE_INTEGER freq, t0, t1;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t0);
    const int n[3] = { g_exposure.n[0], g_exposure.n[1], g_exposure.n[2] };
    const float cell = g_exposure.cell;
    const size_t N = g_exposure.solid.size();
    const std::vector<uint8_t>& solid = g_exposure.solid;
    auto at = [&](int x, int y, int z) { return (static_cast<size_t>(z) * n[1] + y) * n[0] + x; };
    // Exposure: open sky straight up, and open along the line up and into the wind (the default wind, +x +0.25y;
    // the wind points where the dust goes, so the line runs the other way).
    std::vector<uint8_t> e(N, 0);
    for (int z = 0; z < n[2]; ++z)
        for (int y = 0; y < n[1]; ++y)
            for (int x = 0; x < n[0]; ++x) {
                if (solid[at(x, y, z)]) continue;
                bool open = true;
                for (int k = 1; z + k < n[2] && open; ++k) if (solid[at(x, y, z + k)]) open = false;
                for (int k = 1; z + k < n[2] && open; ++k) {
                    const int xx = static_cast<int>(std::lround(x - wx * 0.5f * k)), yy = static_cast<int>(std::lround(y - wy * 0.5f * k));
                    if (xx < 0 || yy < 0 || xx >= n[0] || yy >= n[1]) break;
                    if (solid[at(xx, yy, z + k)]) open = false;
                }
                // Wind shadow: the nearest obstacle upwind (along a line rising one voxel per four) blocks the wind
                // right behind it; the calm pocket fills back in over about twelve voxels downwind.
                float lee = 1.0f;
                if (open) {
                    const int leeSteps = static_cast<int>(std::ceil(600.0f / cell)) + 1;
                    for (int k = 1; k <= leeSteps; ++k) {
                        const int xx = static_cast<int>(std::lround(x - wx * k)), yy = static_cast<int>(std::lround(y - wy * k));
                        const int zz = z + k / 4;
                        if (xx < 0 || yy < 0 || xx >= n[0] || yy >= n[1] || zz >= n[2]) break;
                        if (solid[at(xx, yy, zz)]) {
                            const float t = (std::min)(1.0f, (std::max)(0.0f, (static_cast<float>(k) - 1.0f) * cell / 500.0f));
                            lee = t * t * (3.0f - 2.0f * t);
                            break;
                        }
                    }
                }
                e[at(x, y, z)] = open ? static_cast<uint8_t>(255.0f * lee) : 0;
            }
    // Solid voxels take the best neighbouring value, so air hugging a wall isn't pulled toward zero by the wall.
    std::vector<uint8_t> filled(e);
    for (int z = 0; z < n[2]; ++z)
        for (int y = 0; y < n[1]; ++y)
            for (int x = 0; x < n[0]; ++x) {
                if (!solid[at(x, y, z)]) continue;
                uint8_t best = 0;
                const int d[6][3] = { {1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1} };
                for (auto& o : d) {
                    const int xx = x + o[0], yy = y + o[1], zz = z + o[2];
                    if (xx >= 0 && yy >= 0 && zz >= 0 && xx < n[0] && yy < n[1] && zz < n[2] && !solid[at(xx, yy, zz)]) best = (std::max)(best, e[at(xx, yy, zz)]);
                }
                filled[at(x, y, z)] = best;
            }
    // Air right beside a wall is calmer whichever way the wind blows (boundary layer, eddies at corners).
    for (int z = 0; z < n[2]; ++z)
        for (int y = 0; y < n[1]; ++y)
            for (int x = 0; x < n[0]; ++x) {
                if (solid[at(x, y, z)]) continue;
                const int d6[6][3] = { {1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1} };
                for (auto& o : d6) {
                    const int xx = x + o[0], yy = y + o[1], zz = z + o[2];
                    if (xx >= 0 && yy >= 0 && zz >= 0 && xx < n[0] && yy < n[1] && zz < n[2] && solid[at(xx, yy, zz)]) {
                        filled[at(x, y, z)] = static_cast<uint8_t>(filled[at(x, y, z)] * 0.55f);
                        break;
                    }
                }
            }
    // Soften the edges: three 3-tap passes along each axis.
    std::vector<uint8_t> b2(N);
    for (int pass = 0; pass < 3; ++pass)
        for (int axis = 0; axis < 3; ++axis) {
            const int step[3] = { axis == 0, axis == 1, axis == 2 };
            for (int z = 0; z < n[2]; ++z)
                for (int y = 0; y < n[1]; ++y)
                    for (int x = 0; x < n[0]; ++x) {
                        int sum = filled[at(x, y, z)], cnt = 1;
                        const int xa = x - step[0], ya = y - step[1], za = z - step[2], xb = x + step[0], yb = y + step[1], zb = z + step[2];
                        if (xa >= 0 && ya >= 0 && za >= 0) { sum += filled[at(xa, ya, za)]; ++cnt; }
                        if (xb < n[0] && yb < n[1] && zb < n[2]) { sum += filled[at(xb, yb, zb)]; ++cnt; }
                        b2[at(x, y, z)] = static_cast<uint8_t>(sum / cnt);
                    }
            filled.swap(b2);
        }

    size_t air = 0, exposed = 0;
    for (size_t i = 0; i < N; ++i) if (!solid[i]) { ++air; if (filled[i] > 128) ++exposed; }
    QueryPerformanceCounter(&t1);
    char buf[300];
    const double frac = air ? static_cast<double>(exposed) / static_cast<double>(air) : 0.0;
    sprintf_s(buf, "Dust shelter map: %dx%dx%d voxels of %.0f units, %.1f%% of open air exposed to the wind, built in %.0f ms.",
        n[0], n[1], n[2], static_cast<double>(cell), frac * 100.0,
        static_cast<double>(t1.QuadPart - t0.QuadPart) * 1000.0 / static_cast<double>(freq.QuadPart));
    LogScene(buf);
    if (frac < 0.02) { LogScene("Dust shelter map ignored: almost nothing is exposed (the level probably has a sky ceiling)."); return; }
    g_exposure.v.swap(filled);
    ++g_exposure.version;
    g_exposure.valid = true;
}

// Marks every voxel a triangle touches, by sampling it at under half a voxel spacing.
void BuildExposureGrid(const GeomX64& world, const std::vector<GeomX64>& models, const std::vector<SmodelInst>& insts)
{
    g_exposure.valid = false;
    g_exposure.solid.clear();
    if (world.positions.size() < 9) return;
    LARGE_INTEGER freq, t0, t1;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t0);

    // Bounds from the 1st to 99th percentile of the vertices, so far-off sky and backdrop geometry doesn't
    // stretch the grid and make every voxel huge. Anything outside the grid counts as open air.
    float mn[3], mx[3];
    for (int k = 0; k < 3; ++k) {
        std::vector<float> vals;
        for (size_t i = k; i < world.positions.size(); i += 3 * 7) vals.push_back(world.positions[i]);
        if (vals.size() < 16) return;
        const size_t cutLo = (k == 2) ? vals.size() / 100 : vals.size() / 100;
        const size_t cutHi = (k == 2) ? vals.size() / 1000 : vals.size() / 100;
        const size_t lo = cutLo, hi = vals.size() - 1 - cutHi;
        std::nth_element(vals.begin(), vals.begin() + lo, vals.end());
        mn[k] = vals[lo];
        std::nth_element(vals.begin(), vals.begin() + hi, vals.end());
        mx[k] = vals[hi];
    }
    if (!(mx[0] > mn[0]) || !(mx[1] > mn[1]) || !(mx[2] > mn[2])) return;
    mx[2] += 256.0f; // headroom above the highest surface

    float cell = 96.0f;
    int n[3];
    auto dims = [&](float c) { for (int k = 0; k < 3; ++k) n[k] = static_cast<int>(std::ceil((mx[k] - mn[k]) / c)) + 1; };
    dims(cell);
    while (static_cast<double>(n[0]) * n[1] * n[2] > 6.0e6 && cell < 1024.0f) { cell *= 1.25f; dims(cell); }
    if (static_cast<double>(n[0]) * n[1] * n[2] > 6.0e6 || n[0] > 2000 || n[1] > 2000 || n[2] > 2000) return;
    const size_t N = static_cast<size_t>(n[0]) * n[1] * n[2];
    std::vector<uint8_t> solid(N, 0);
    const float inv = 1.0f / cell;
    auto at = [&](int x, int y, int z) { return (static_cast<size_t>(z) * n[1] + y) * n[0] + x; };
    auto mark = [&](float x, float y, float z) {
        const int ix = static_cast<int>(std::floor((x - mn[0]) * inv)), iy = static_cast<int>(std::floor((y - mn[1]) * inv)),
                  iz = static_cast<int>(std::floor((z - mn[2]) * inv));
        if (ix >= 0 && iy >= 0 && iz >= 0 && ix < n[0] && iy < n[1] && iz < n[2]) solid[at(ix, iy, iz)] = 1;
    };
    long long budget = 80000000;
    auto tri = [&](const float* a, const float* b, const float* c) {
        auto len = [](const float* p, const float* q) { const float dx = p[0]-q[0], dy = p[1]-q[1], dz = p[2]-q[2]; return std::sqrt(dx*dx + dy*dy + dz*dz); };
        const float e = (std::max)(len(a, b), (std::max)(len(a, c), len(b, c)));
        const int m = (std::max)(1, (std::min)(240, static_cast<int>(std::ceil(e / (cell * 0.7f)))));
        for (int i = 0; i <= m; ++i)
            for (int j = 0; j <= m - i; ++j) {
                const float u = static_cast<float>(i) / m, v = static_cast<float>(j) / m;
                mark(a[0] + (b[0]-a[0])*u + (c[0]-a[0])*v, a[1] + (b[1]-a[1])*u + (c[1]-a[1])*v, a[2] + (b[2]-a[2])*u + (c[2]-a[2])*v);
                --budget;
            }
    };
    for (size_t t = 0; t + 2 < world.indices.size() && budget > 0; t += 3)
        tri(&world.positions[world.indices[t] * 3], &world.positions[world.indices[t + 1] * 3], &world.positions[world.indices[t + 2] * 3]);
    std::vector<float> tmp;
    for (const SmodelInst& si : insts) {
        if (budget <= 0 || si.modelSlot >= models.size()) break;
        const GeomX64& g = models[si.modelSlot];
        tmp.resize(g.positions.size());
        for (size_t i = 0; i + 2 < g.positions.size(); i += 3) {
            const float x = g.positions[i], y = g.positions[i + 1], z = g.positions[i + 2];
            for (int r = 0; r < 3; ++r) tmp[i + r] = si.origin[r] + si.scale * (si.axis[0][r] * x + si.axis[1][r] * y + si.axis[2][r] * z);
        }
        for (size_t t = 0; t + 2 < g.indices.size() && budget > 0; t += 3)
            tri(&tmp[g.indices[t] * 3], &tmp[g.indices[t + 1] * 3], &tmp[g.indices[t + 2] * 3]);
    }

    g_exposure.solid.swap(solid);
    memcpy(g_exposure.n, n, sizeof(n));
    memcpy(g_exposure.org, mn, sizeof(mn));
    g_exposure.cell = cell;
    g_exposure.windX = 0.970f; g_exposure.windY = 0.243f;
    ComputeExposure(g_exposure.windX, g_exposure.windY);
}

bool BuildScene(void* d3d9Device, uintptr_t world, const WorldIdentity& id)
{
    const RtVulkanX64& vk = GetRtVulkanX64();
    LARGE_INTEGER freq, t0, t1, t2;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t0);
    char buf[700];
    char report[300] = {};

    char levelName[64] = "?";
    uintptr_t namePtr = 0;
    if (SafeRead(world + kWorldName, namePtr) && namePtr) {
        SafeCopy(levelName, reinterpret_cast<const void*>(namePtr), sizeof(levelName) - 1);
        levelName[sizeof(levelName) - 1] = 0;
    }

    // World geometry.
    GeomX64 worldGeom;
    CutoutSet cutouts;
    if (!GatherWorld(world, worldGeom, cutouts, report, sizeof(report))) {
        sprintf_s(buf, "Level '%s': %s. No scene for this level.", levelName, report);
        LogScene(buf);
        return false;
    }

    // Static models: one BLAS per XModel, one instance per placement.
    std::vector<GeomX64> modelGeoms;
    std::vector<SmodelInst> insts;
    std::unordered_map<uintptr_t, int> modelSlot; // XModel* -> index in modelGeoms, -1 = unusable
    uint32_t smodelCount = 0;
    uintptr_t drawInsts = 0;
    uint32_t smodelSkipped = 0;
    // issue #46: "half the screen has no traced lighting" has two live-screenshot-confirmed causes --
    // moving objects (expected, not in the traced scene) and several static-looking props (bushes, a
    // tarp fence, chain-link, Humvee roofs, a pump jack base) that should be here but weren't checked
    // against whether they're even in this placement list at all. Name the first few distinct models
    // this loop actually drops, so a level reload can show whether those specific props are present
    // here and failing GatherModel, or never reach this list in the first place (a dynamic-entity
    // category this loop doesn't walk -- see known_issues_x64.md issue #46's newest round).
    constexpr uint32_t kMaxSkippedNamesLogged = 16;
    std::vector<std::string> skippedModelNames;
    if (SafeRead(world + kWorldDpvs + kDpvsSmodelCount, smodelCount) &&
        SafeRead(world + kWorldDpvs + kDpvsSmodelDrawInsts, drawInsts) &&
        drawInsts && smodelCount > 0 && smodelCount <= kMaxSmodels) {
        std::vector<uint8_t> rawInsts(static_cast<size_t>(smodelCount) * kSmodelStride);
        if (SafeCopy(rawInsts.data(), reinterpret_cast<const void*>(drawInsts), rawInsts.size())) {
            for (uint32_t i = 0; i < smodelCount; ++i) {
                const uint8_t* in = rawInsts.data() + static_cast<size_t>(i) * kSmodelStride;
                uintptr_t model;
                memcpy(&model, in + kSmodelModel, sizeof(model));
                if (!model) { ++smodelSkipped; continue; }
                auto it = modelSlot.find(model);
                int slot;
                if (it == modelSlot.end()) {
                    GeomX64 g;
                    if (modelGeoms.size() < kMaxModels && GatherModel(model, g, cutouts)) {
                        slot = static_cast<int>(modelGeoms.size());
                        modelGeoms.push_back(std::move(g));
                    } else {
                        slot = -1;
                        if (skippedModelNames.size() < kMaxSkippedNamesLogged) {
                            uintptr_t namePtr = 0;
                            char name[64] = "?";
                            if (SafeRead(model + kXModelName, namePtr) && namePtr) {
                                SafeCopy(name, reinterpret_cast<const void*>(namePtr), sizeof(name) - 1);
                                name[sizeof(name) - 1] = 0;
                            }
                            skippedModelNames.emplace_back(name);
                        }
                    }
                    modelSlot.emplace(model, slot);
                } else {
                    slot = it->second;
                }
                if (slot < 0) { ++smodelSkipped; continue; }
                SmodelInst si;
                memcpy(si.origin, in, sizeof(float) * 3);
                memcpy(si.axis, in + 12, sizeof(float) * 9);
                memcpy(&si.scale, in + 48, sizeof(float));
                si.modelSlot = static_cast<uint32_t>(slot);
                insts.push_back(si);
            }
        }
    }
    QueryPerformanceCounter(&t1);
    BuildExposureGrid(worldGeom, modelGeoms, insts);

    const uint32_t instanceCount = 1 + static_cast<uint32_t>(insts.size());
    if (instanceCount > vk.maxInstanceCount || worldGeom.TriCount() > vk.maxPrimitiveCount) {
        sprintf_s(buf, "Level '%s': %u instances / %u world triangles exceed the GPU's limits. No scene.",
            levelName, instanceCount, worldGeom.TriCount());
        LogScene(buf);
        return false;
    }

    // Upload all geometry into one host-visible input buffer.
    std::vector<GeomX64*> geoms;
    geoms.push_back(&worldGeom);
    for (GeomX64& g : modelGeoms) geoms.push_back(&g);
    for (GeomX64* g : geoms) SortCutouts(*g);
    std::vector<VkDeviceSize> vtxOff(geoms.size()), idxOff(geoms.size()), uvOff(geoms.size()), maskOff(geoms.size());
    VkDeviceSize inputSize = 0;
    for (size_t i = 0; i < geoms.size(); ++i) {
        vtxOff[i] = inputSize;
        inputSize = AlignUp(inputSize + geoms[i]->positions.size() * sizeof(float), 16);
        idxOff[i] = inputSize;
        inputSize = AlignUp(inputSize + geoms[i]->indices.size() * sizeof(uint32_t), 16);
        uvOff[i] = inputSize;
        inputSize = AlignUp(inputSize + geoms[i]->uv.size() * sizeof(float), 16);
        maskOff[i] = inputSize;
        inputSize = AlignUp(inputSize + geoms[i]->triMask.size() * sizeof(uint32_t), 16);
    }
    RtBufferX64 input;
    const VkBufferUsageFlags inputUsage = VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR |
                                          VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
    if (!RtCreateBufferX64(inputSize, inputUsage, true, input, "RT geometry input")) return false;
    for (size_t i = 0; i < geoms.size(); ++i) {
        memcpy(static_cast<uint8_t*>(input.mapped) + vtxOff[i], geoms[i]->positions.data(),
            geoms[i]->positions.size() * sizeof(float));
        memcpy(static_cast<uint8_t*>(input.mapped) + idxOff[i], geoms[i]->indices.data(),
            geoms[i]->indices.size() * sizeof(uint32_t));
        memcpy(static_cast<uint8_t*>(input.mapped) + uvOff[i], geoms[i]->uv.data(), geoms[i]->uv.size() * sizeof(float));
        memcpy(static_cast<uint8_t*>(input.mapped) + maskOff[i], geoms[i]->triMask.data(),
            geoms[i]->triMask.size() * sizeof(uint32_t));
    }

    // Size every BLAS.
    std::vector<BlasBuild> builds(geoms.size());
    SceneX64 scene;
    scene.device = vk.device;
    scene.modelBlas.resize(modelGeoms.size());
    VkDeviceSize storageSize = 0, scratchSize = 0;
    std::vector<VkDeviceSize> blasSize(geoms.size());
    for (size_t i = 0; i < geoms.size(); ++i) {
        BlasBuild& b = builds[i];
        // Geometry 0 = opaque triangles; geometry 1 (only if there are any) = cut-outs, which the rays get to test.
        const uint32_t opaqueTris = geoms[i]->firstCutout, cutTris = geoms[i]->TriCount() - geoms[i]->firstCutout;
        uint32_t counts[2] = {};
        uint32_t n = 0;
        if (opaqueTris) {
            b.geometry[n] = TriangleGeometry(input.address + vtxOff[i], geoms[i]->VertexCount(), input.address + idxOff[i]);
            counts[n++] = opaqueTris;
        }
        if (cutTris) {
            b.geometry[n] = TriangleGeometry(input.address + vtxOff[i], geoms[i]->VertexCount(),
                input.address + idxOff[i] + static_cast<VkDeviceSize>(opaqueTris) * 3 * sizeof(uint32_t));
            b.geometry[n].flags = 0;
            counts[n++] = cutTris;
        }
        b.info = { VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR };
        b.info.type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
        b.info.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR;
        b.info.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
        b.info.geometryCount = n;
        b.info.pGeometries = b.geometry;
        b.range[0] = {};
        b.range[1] = {};
        b.range[0].primitiveCount = counts[0];
        b.range[1].primitiveCount = counts[1];
        b.target = (i == 0) ? &scene.worldBlas : &scene.modelBlas[i - 1];
        VkAccelerationStructureBuildSizesInfoKHR sz = { VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR };
        vk.getAccelerationStructureBuildSizes(vk.device, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR,
            &b.info, counts, &sz);
        blasSize[i] = sz.accelerationStructureSize;
        storageSize = AlignUp(storageSize, 256) + sz.accelerationStructureSize;
        if (sz.buildScratchSize > scratchSize) scratchSize = sz.buildScratchSize;
    }

    const VkBufferUsageFlags storageUsage = VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR |
                                            VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
    if (!RtCreateBufferX64(storageSize, storageUsage, false, scene.blasStorage, "RT BLAS storage")) {
        RtDestroyBufferX64(input);
        return false;
    }
    VkDeviceSize off = 0;
    bool ok = true;
    for (size_t i = 0; i < geoms.size() && ok; ++i) {
        off = AlignUp(off, 256);
        ok = CreateAccel(scene.blasStorage, off, blasSize[i], VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR,
            *builds[i].target);
        builds[i].info.dstAccelerationStructure = builds[i].target->handle;
        off += blasSize[i];
    }

    // Instances: the world, then every static model placement.
    const VkBufferUsageFlags instUsage = VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR |
                                         VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
    if (ok) ok = RtCreateBufferX64(sizeof(VkAccelerationStructureInstanceKHR) * instanceCount, instUsage, true,
        scene.instances, "RT instances");
    if (ok) {
        auto* out = static_cast<VkAccelerationStructureInstanceKHR*>(scene.instances.mapped);
        VkAccelerationStructureInstanceKHR w = {};
        w.transform.matrix[0][0] = w.transform.matrix[1][1] = w.transform.matrix[2][2] = 1.0f;
        w.instanceCustomIndex = 0;
        w.mask = kRtMaskWorld;
        w.flags = VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR;
        w.accelerationStructureReference = scene.worldBlas.address;
        out[0] = w;
        for (size_t i = 0; i < insts.size(); ++i) {
            const SmodelInst& s = insts[i];
            VkAccelerationStructureInstanceKHR m = {};
            // world = origin + scale * (x*axis[0] + y*axis[1] + z*axis[2])
            for (int r = 0; r < 3; ++r) {
                m.transform.matrix[r][0] = s.axis[0][r] * s.scale;
                m.transform.matrix[r][1] = s.axis[1][r] * s.scale;
                m.transform.matrix[r][2] = s.axis[2][r] * s.scale;
                m.transform.matrix[r][3] = s.origin[r];
            }
            m.instanceCustomIndex = static_cast<uint32_t>(i + 1) & 0xFFFFFF;
            m.mask = kRtMaskStaticModel;
            m.flags = VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR;
            m.accelerationStructureReference = scene.modelBlas[s.modelSlot].address;
            out[i + 1] = m;
        }
    }

    // TLAS sizing.
    VkAccelerationStructureGeometryKHR tlasGeom = { VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR };
    tlasGeom.geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR;
    tlasGeom.geometry.instances.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR;
    tlasGeom.geometry.instances.arrayOfPointers = VK_FALSE;
    tlasGeom.geometry.instances.data.deviceAddress = scene.instances.address;
    VkAccelerationStructureBuildGeometryInfoKHR tlasInfo = { VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR };
    tlasInfo.type = VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR;
    tlasInfo.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR |
                     VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT_KHR;
    tlasInfo.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
    tlasInfo.geometryCount = 1;
    tlasInfo.pGeometries = &tlasGeom;
    VkAccelerationStructureBuildRangeInfoKHR tlasRange = {};
    tlasRange.primitiveCount = instanceCount;
    VkAccelerationStructureBuildSizesInfoKHR tlasSz = { VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR };
    if (ok) {
        vk.getAccelerationStructureBuildSizes(vk.device, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR,
            &tlasInfo, &instanceCount, &tlasSz);
        if (tlasSz.buildScratchSize > scratchSize) scratchSize = tlasSz.buildScratchSize;
        ok = RtCreateBufferX64(tlasSz.accelerationStructureSize, storageUsage, false, scene.tlasStorage,
            "RT TLAS storage") &&
             CreateAccel(scene.tlasStorage, 0, tlasSz.accelerationStructureSize,
                 VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR, scene.tlas);
        tlasInfo.dstAccelerationStructure = scene.tlas.handle;
    }

    // One scratch buffer (largest build), aligned per the device's minimum.
    RtBufferX64 scratch;
    const VkDeviceSize scratchAlign = vk.minScratchOffsetAlignment ? vk.minScratchOffsetAlignment : 256;
    if (ok) ok = RtCreateBufferX64(scratchSize + scratchAlign,
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, false, scratch, "RT scratch");
    if (ok) {
        const VkDeviceAddress scratchAddr = AlignUp(scratch.address, scratchAlign);
        for (BlasBuild& b : builds) b.info.scratchData.deviceAddress = scratchAddr;
        tlasInfo.scratchData.deviceAddress = scratchAddr;
    }

    RtSubmitResultX64 result = RtSubmitResultX64::Failed;
    if (ok) {
        RecordCtx ctx = { &builds, &tlasInfo, &tlasRange };
        result = RtSubmitAndWaitX64(d3d9Device, RecordBuilds, &ctx, "Scene build", 10000);
    }
    QueryPerformanceCounter(&t2);

    if (result == RtSubmitResultX64::TimedOut) {
        // The GPU may still be reading the input/scratch buffers: leak them
        // rather than free memory in use. The scene itself is not used.
        sprintf_s(buf, "Level '%s': scene build did not finish in time. Ray tracing has no scene for this level.",
            levelName);
        LogScene(buf);
        g_scene = SceneX64{};
        return false;
    }
    RtDestroyBufferX64(scratch);
    if (result != RtSubmitResultX64::Ok) {
        RtDestroyBufferX64(input);
        g_scene = std::move(scene);
        g_scene.built = false;
        TeardownScene("build failed");
        sprintf_s(buf, "Level '%s': scene build failed (see the lines above).", levelName);
        LogScene(buf);
        return false;
    }

    // Keep the geometry and describe where each instance's triangles live, so shaders can
    // fetch triangle vertices for normals. Instance i's custom index is its table slot; the
    // world is slot 0 and the geometry order is world, then unique models.
    scene.geometry = input;
    {
        const size_t headerWords = (cutouts.masks.size() + 1) * 4;
        std::vector<uint32_t> words(headerWords, 0);
        for (size_t i = 0; i < cutouts.masks.size(); ++i) {
            const CutoutMask& m = cutouts.masks[i];
            words[i * 4 + 0] = static_cast<uint32_t>(words.size()); // offset in words
            words[i * 4 + 1] = m.w;
            words[i * 4 + 2] = m.h;
            words[i * 4 + 3] = m.threshold;
            const size_t at = words.size();
            words.resize(at + (m.alpha.size() + 3) / 4, 0);
            memcpy(words.data() + at, m.alpha.data(), m.alpha.size());
        }
        if (!RtCreateBufferX64(words.size() * 4, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
                true, scene.masks, "RT cut-out masks")) {
            g_scene = std::move(scene);
            g_scene.built = false;
            TeardownScene("cut-out masks failed");
            return false;
        }
        memcpy(scene.masks.mapped, words.data(), words.size() * 4);
        uint64_t cutTris = 0;
        for (size_t i = 0; i < insts.size(); ++i) {
            const GeomX64& g = modelGeoms[insts[i].modelSlot];
            cutTris += g.TriCount() - g.firstCutout;
        }
        sprintf_s(buf, "Alpha testing: %zu cut-out material(s), masks %.2f MB; cut-out triangles: world %u, static models %llu "
            "(all placements); %u material(s) unreadable.", cutouts.masks.size(), words.size() * 4 / 1048576.0,
            worldGeom.TriCount() - worldGeom.firstCutout, static_cast<unsigned long long>(cutTris), cutouts.unreadable);
        LogScene(buf);
    }
    if (!RtCreateBufferX64(static_cast<VkDeviceSize>(instanceCount) * 48,
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, true,
            scene.geomTable, "RT geometry table")) {
        g_scene = std::move(scene);
        g_scene.built = false;
        TeardownScene("geometry table failed");
        return false;
    }
    {
        auto* tab = static_cast<uint32_t*>(scene.geomTable.mapped);
        auto put = [&](uint32_t slot, size_t geomIndex) {
            // Three uvec4 per instance: {vertices, indices}, {texture coords, per-triangle mask}, {first cut-out
            // triangle, 0, masks}. rt_debug.comp's GeomTable.
            const uint64_t addr[5] = { input.address + vtxOff[geomIndex], input.address + idxOff[geomIndex],
                                       input.address + uvOff[geomIndex], input.address + maskOff[geomIndex],
                                       scene.masks.address };
            uint32_t* e = tab + static_cast<size_t>(slot) * 12;
            for (int k = 0; k < 4; ++k) { e[k * 2] = static_cast<uint32_t>(addr[k]); e[k * 2 + 1] = static_cast<uint32_t>(addr[k] >> 32); }
            e[8] = geoms[geomIndex]->firstCutout;
            e[9] = 0;
            e[10] = static_cast<uint32_t>(addr[4]);
            e[11] = static_cast<uint32_t>(addr[4] >> 32);
        };
        put(0, 0);
        for (size_t i = 0; i < insts.size(); ++i) put(static_cast<uint32_t>(i + 1), insts[i].modelSlot + 1);
    }
    if (!g_modConfig.rayTracingBakedLightmaps) {
        LogScene("Lightmap data for bounce light: skipped (RayTracingBakedLightmaps=0); AO stays plain occlusion.");
    } else {
        char giReport[200] = {};
        if (BuildGiData(world, worldGeom, scene.gi, giReport, sizeof(giReport))) {
            sprintf_s(buf, "Lightmap data for bounce light: %s.", giReport);
        } else {
            RtDestroyBufferX64(scene.gi);
            sprintf_s(buf, "No lightmap data for bounce light (%s); AO stays plain occlusion.", giReport);
        }
        LogScene(buf);
    }
    scene.built = true;
    scene.instanceCount = instanceCount;
    g_scene = std::move(scene);
    g_builtFor = id;

    auto ms = [&](LARGE_INTEGER a, LARGE_INTEGER b) {
        return static_cast<double>(b.QuadPart - a.QuadPart) * 1000.0 / static_cast<double>(freq.QuadPart);
    };
    uint64_t modelTris = 0;
    for (const GeomX64& g : modelGeoms) modelTris += g.TriCount();
    sprintf_s(buf, "Level '%s' scene built. World: %s. Static models: %u placements (%u skipped), %zu unique "
        "models, %llu triangles. BLAS storage %.1f MB, TLAS %.1f MB, geometry kept for shaders %.1f MB. Gather %.1f ms, "
        "GPU build %.1f ms.", levelName, report, static_cast<unsigned>(insts.size()), smodelSkipped,
        modelGeoms.size(), static_cast<unsigned long long>(modelTris),
        static_cast<double>(storageSize) / 1048576.0, static_cast<double>(tlasSz.accelerationStructureSize) / 1048576.0,
        static_cast<double>(inputSize) / 1048576.0, ms(t0, t1), ms(t1, t2));
    LogScene(buf);
    if (!skippedModelNames.empty()) {
        std::string joined;
        for (size_t i = 0; i < skippedModelNames.size(); ++i) {
            if (i) joined += ", ";
            joined += skippedModelNames[i];
        }
        sprintf_s(buf, "Level '%s': first %zu distinct static model(s) dropped from the traced scene "
            "(GatherModel failed or the %u-model cap was hit): %s", levelName, skippedModelNames.size(),
            static_cast<unsigned>(kMaxModels), joined.c_str());
        LogScene(buf);
    }
    return true;
}

} // namespace

extern "C" uintptr_t RtCurrentWorldX64()
{
    uintptr_t world = 0;
    if (!ResolveWorldSlot() || !SafeRead(g_worldSlot, world)) return 0;
    return world;
}

bool RtGatherMapGeometryX64(uintptr_t world, MapGeometryX64& out, char* levelName, size_t levelNameSize)
{
    uintptr_t namePtr = 0;
    if (!SafeRead(world + kWorldName, namePtr) || !namePtr || levelNameSize < 2) return false;
    SafeCopy(levelName, reinterpret_cast<const void*>(namePtr), levelNameSize - 1);
    levelName[levelNameSize - 1] = 0;

    GeomX64 worldGeom;
    CutoutSet cutouts;
    cutouts.disabled = true;
    char report[300] = {};
    if (!GatherWorld(world, worldGeom, cutouts, report, sizeof(report))) return false;
    out.meshes.push_back({ std::move(worldGeom.positions), std::move(worldGeom.indices) });

    uint32_t smodelCount = 0;
    uintptr_t drawInsts = 0;
    if (!SafeRead(world + kWorldDpvs + kDpvsSmodelCount, smodelCount) ||
        !SafeRead(world + kWorldDpvs + kDpvsSmodelDrawInsts, drawInsts) || !drawInsts || !smodelCount ||
        smodelCount > kMaxSmodels)
        return true;
    std::vector<uint8_t> raw(static_cast<size_t>(smodelCount) * kSmodelStride);
    if (!SafeCopy(raw.data(), reinterpret_cast<const void*>(drawInsts), raw.size())) return true;
    std::unordered_map<uintptr_t, int> meshOf; // XModel* -> mesh index, -1 = unusable
    for (uint32_t i = 0; i < smodelCount; ++i) {
        const uint8_t* in = raw.data() + static_cast<size_t>(i) * kSmodelStride;
        uintptr_t model = 0;
        memcpy(&model, in + kSmodelModel, sizeof(model));
        if (!model) continue;
        auto it = meshOf.find(model);
        if (it == meshOf.end()) {
            GeomX64 g;
            int slot = -1;
            if (out.meshes.size() <= kMaxModels && GatherModel(model, g, cutouts)) {
                slot = static_cast<int>(out.meshes.size());
                out.meshes.push_back({ std::move(g.positions), std::move(g.indices) });
            }
            it = meshOf.emplace(model, slot).first;
        }
        if (it->second < 0) continue;
        MapGeometryX64::Instance inst = {};
        inst.mesh = it->second;
        memcpy(inst.origin, in, sizeof(float) * 3);
        memcpy(inst.axis, in + 12, sizeof(float) * 9);
        memcpy(&inst.scale, in + 48, sizeof(float));
        out.instances.push_back(inst);
    }
    return true;
}

// Dust pass: the shelter map as a volume texture (null if there is none for this level), plus the constants
// the shader needs: grid origin and 1 / (extent) per axis.
extern "C" void* RtGetDustExposureTextureX64(void* d3d9Device, float* origin3, float* invExtent3, float windX, float windY)
{
    if (g_exposure.solid.empty() || !d3d9Device) return nullptr;
    const float wl = std::sqrt(windX * windX + windY * windY);
    if (wl > 1e-3f) {
        windX /= wl; windY /= wl;
        if (!g_exposure.valid || std::fabs(windX - g_exposure.windX) > 0.03f || std::fabs(windY - g_exposure.windY) > 0.03f) {
            g_exposure.windX = windX; g_exposure.windY = windY;
            ComputeExposure(windX, windY);
        }
    }
    if (!g_exposure.valid) return nullptr;
    if (!g_exposure.tex || g_exposure.texVersion != g_exposure.version) {
        if (g_exposure.tex) { g_exposure.tex->Release(); g_exposure.tex = nullptr; }
        IDirect3DDevice9* dev = static_cast<IDirect3DDevice9*>(d3d9Device);
        IDirect3DVolumeTexture9* tex = nullptr;
        if (FAILED(dev->CreateVolumeTexture(g_exposure.n[0], g_exposure.n[1], g_exposure.n[2], 1, 0, D3DFMT_L8, D3DPOOL_MANAGED, &tex, nullptr)) || !tex) {
            LogScene("Dust shelter map: the volume texture could not be created; dust ignores shelter.");
            g_exposure.valid = false;
            return nullptr;
        }
        D3DLOCKED_BOX lb = {};
        if (SUCCEEDED(tex->LockBox(0, &lb, nullptr, 0))) {
            for (int z = 0; z < g_exposure.n[2]; ++z)
                for (int y = 0; y < g_exposure.n[1]; ++y)
                    memcpy(static_cast<uint8_t*>(lb.pBits) + static_cast<size_t>(z) * lb.SlicePitch + static_cast<size_t>(y) * lb.RowPitch,
                           &g_exposure.v[(static_cast<size_t>(z) * g_exposure.n[1] + y) * g_exposure.n[0]], static_cast<size_t>(g_exposure.n[0]));
            tex->UnlockBox(0);
        }
        g_exposure.tex = tex;
        g_exposure.texVersion = g_exposure.version;
        LogScene("Dust shelter map uploaded as a volume texture.");
    }
    for (int k = 0; k < 3; ++k) {
        origin3[k] = g_exposure.org[k];
        invExtent3[k] = 1.0f / (g_exposure.n[k] * g_exposure.cell);
    }
    return g_exposure.tex;
}

// NR Stage 2 test mark, once per loaded world, independent of ray tracing (it only needs the world pointer and the
// engine's own lightmap texture). Off unless [Developer] LightmapTestMarkEnabled=1.
static void LightmapTestMarkTick()
{
    if (!g_modConfig.lightmapTestMarkEnabled || !ResolveWorldSlot()) return;
    static WorldIdentity s_markedFor;
    int inLevel = 0;
    if (!TryGetInLevelFlagX64(&inLevel) || !inLevel) { s_markedFor = WorldIdentity{}; return; }
    uintptr_t world = 0;
    if (!SafeRead(g_worldSlot, world) || !world) return;
    WorldIdentity id;
    id.world = world;
    SafeRead(world + kWorldName, id.name);
    SafeRead(world + kWorldChecksum, id.checksum);
    if (id == s_markedFor) return;
    s_markedFor = id;
    ApplyLightmapTestMarkX64(world);
}

extern "C" void RtSceneFrameTickX64(void* d3d9Device)
{
    LightmapTestMarkTick();
    if (!IsRayTracingAvailableX64() || !d3d9Device) return;
    if (!ResolveWorldSlot()) return;

    int inLevel = 0;
    if (!TryGetInLevelFlagX64(&inLevel) || !inLevel) {
        if (g_scene.built) TeardownScene("left the level");
        return;
    }
    uintptr_t world = 0;
    if (!SafeRead(g_worldSlot, world) || !world) {
        if (g_scene.built) TeardownScene("no world loaded");
        return;
    }
    WorldIdentity id;
    id.world = world;
    SafeRead(world + kWorldName, id.name);
    SafeRead(world + kWorldChecksum, id.checksum);

    if (g_scene.built && id == g_builtFor) return;
    if (id == g_failedFor) return;
    if (g_scene.built) TeardownScene("level changed");

    // The handles cached at the first CreateDevice are not refreshed if the
    // game recreates its device; never build on a device that's gone.
    if (RtQueryVkDeviceOfD3D9X64(d3d9Device) != GetRtVulkanX64().device) {
        if (!g_deviceMismatchLogged) {
            g_deviceMismatchLogged = true;
            LogScene("The game recreated its device after ray tracing started; restart the game to use "
                "ray tracing again.");
        }
        g_failedFor = id;
        return;
    }

    if (!BuildScene(d3d9Device, world, id)) g_failedFor = id;
}

bool RtGetSceneGeometryTableX64(VkDeviceAddress* outAddress)
{
    if (!g_scene.built || !g_scene.geomTable.address) return false;
    if (outAddress) *outAddress = g_scene.geomTable.address;
    return true;
}

bool RtGetSceneLightmapDataX64(VkDeviceAddress* outAddress)
{
    if (!g_scene.built || !g_scene.gi.address) return false;
    if (outAddress) *outAddress = g_scene.gi.address;
    return true;
}

bool RtGetSceneTlasX64(VkAccelerationStructureKHR* outTlas, VkDeviceAddress* outAddress)
{
    if (!g_scene.built) return false;
    if (outTlas) *outTlas = g_scene.tlas.handle;
    if (outAddress) *outAddress = g_scene.tlas.address;
    return true;
}
