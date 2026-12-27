// Turns prepared prop meshes into models the engine draws like its own: lit, shadowed and posed as part of an object.
//
// The engine finds a surface's vertices through the buffers of the file ("zone") it was loaded from, and its material
// through a list of indices into the engine's own material pool. So the props get one zone record the engine is not
// using, holding this plugin's buffers, and a few materials taken from that pool the way the engine takes them, cloned
// from the body's own material. Background: re_notes/vi_emotes_props_format.md, "MW3 side".
//
// Threads: GPU objects are made and freed in OnGpu (render thread). Engine structures are written in Refresh and Make
// (the game's main thread, where the engine also sorts its materials).
#pragma once
#include <d3d9.h>
#include "game.hpp"
#include "prop_data.hpp"

namespace propgpu {

using game::At;
using game::Put;
using game::u8;
using vip::V3;

constexpr int kZone = 32;                        // the last zone record, which the engine fills last
constexpr UINT kVertexRoom = 65536, kIndexRoom = 65536 * 6;
constexpr int kMaxMaterials = 16, kIdleFrames = 300;

// ---- Engine addresses ------------------------------------------------------------------------------------------------

inline u8* g_zone;                  // our zone record
inline u8* g_materials;             // the material pool's entries, 0x80 each; the free list's head is just before
inline unsigned short* g_sorted;    // pool indices in draw order
inline unsigned* g_sortedCount;
inline u8* g_sortKeys;              // one per sorted material
inline volatile long *g_dbReaders, *g_dbWriters;
inline bool g_ready = false;

inline bool Resolve()
{
    using game::Rip;
    u8* zone = game::Scan("prop buffers", "44 0F B6 D1 48 8D 0D ?? ?? ?? ?? 49 C1 E2 08 49 8B 84 0A F8 00 00 00 49 89 00 49 2B 94 0A C0 00 00 00");
    u8* pool = game::Scan("prop materials", "8B C1 48 8D 0D ?? ?? ?? ?? 48 C1 E0 07 48 03 C1 C3");
    u8* sort = game::Scan("material order", "40 53 56 57 41 57 48 83 EC 28 33 DB 4C 89 6C 24 60 45 33 C9 89 1D ?? ?? ?? ?? 45 33 C0 48 8D 15");
    if (!zone || !pool || !sort) return false;
    u8* zones = Rip(zone, 4, "\x48\x8D\x0D", 3, 7);
    g_materials = Rip(pool, 2, "\x48\x8D\x0D", 3, 7);
    g_sortedCount = reinterpret_cast<unsigned*>(Rip(sort, 0x14, "\x89\x1D", 2, 6));
    g_sorted = reinterpret_cast<unsigned short*>(Rip(sort, 0x33, "\x4C\x8D\x3D", 3, 7));
    g_sortKeys = Rip(sort, 0x76, "\x4C\x8D\x35", 3, 7);
    // The sort lists the materials through a function that takes the asset lock as a reader first.
    u8* list = Rip(sort, 0x27, "\xE8", 1, 5);
    if (list && *list == 0xE9) list = Rip(list, 0, "\xE9", 1, 5);
    g_dbReaders = reinterpret_cast<volatile long*>(list ? Rip(list, 0x20, "\xF0\xFF\x05", 3, 7) : nullptr);
    g_dbWriters = reinterpret_cast<volatile long*>(list ? Rip(list, 0x27, "\x8B\x05", 2, 6) : nullptr);
    if (!zones || !g_materials || !g_sortedCount || !g_sorted || !g_sortKeys || !g_dbReaders || !g_dbWriters) return false;
    g_zone = zones + kZone * 0x100;
    return g_ready = true;
}

inline bool ZoneIsOurs() { return g_zone[8] == 0; } // the record's name: the engine gives every file it loads one

// ---- Meshes on the GPU -----------------------------------------------------------------------------------------------

struct Gpu {
    std::shared_ptr<const props::Mesh> mesh;
    std::atomic<int> state{0}; // 1 ready, 2 failed
    UINT firstVertex = 0, firstIndex = 0;
    IDirect3DTexture9* colour = nullptr;
    int idle = 0;
    std::shared_ptr<const props::Motion> motion; // for a prop that moves by itself
    float posedAt = -1;                          // main thread
    std::mutex lock;                             // guards the two below
    std::vector<props::Vertex> moved;
    bool fresh = false;

    // Main thread: the vertices for this moment of the emote. The render thread puts them in the buffer.
    void Pose(float time, bool loops)
    {
        if (!motion || state != 1 || time == posedAt) return;
        posedAt = time;
        std::vector<props::Affine> joints;
        std::vector<props::Vertex> verts;
        if (motion->Pose(*mesh, time, loops, joints)) props::Skin(*mesh, joints, verts);
        else verts = mesh->verts;
        std::lock_guard<std::mutex> l(lock);
        moved.swap(verts);
        fresh = true;
    }
};
typedef std::shared_ptr<Gpu> GpuPtr;
inline std::mutex g_gpuLock; // guards g_gpu
inline std::vector<GpuPtr> g_gpu;
inline IDirect3DVertexBuffer9* g_vb;
inline IDirect3DIndexBuffer9* g_ib;
inline u8 *g_vertexCopy, *g_indexCopy; // the engine wants the data in memory too, at the same offsets
inline IDirect3DTexture9 *g_flatNormal, *g_dullSpecular;
inline std::atomic<bool> g_shared{false}; // the buffers and the two plain textures exist
inline bool g_gpuFailed = false;

inline GpuPtr Upload(std::shared_ptr<const props::Mesh> mesh, std::shared_ptr<const props::Motion> motion) // any thread
{
    auto g = std::make_shared<Gpu>();
    g->motion = std::move(motion);
    g->mesh = std::move(mesh);
    std::lock_guard<std::mutex> l(g_gpuLock);
    g_gpu.push_back(g);
    return g;
}

inline IDirect3DTexture9* Texture(IDirect3DDevice9* dev, const std::vector<props::Mip>& mips)
{
    IDirect3DTexture9* t = nullptr;
    if (FAILED(dev->CreateTexture(mips[0].width, mips[0].height, static_cast<UINT>(mips.size()), 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &t, nullptr))) return nullptr;
    for (UINT i = 0; i < mips.size(); ++i) {
        D3DLOCKED_RECT r;
        if (FAILED(t->LockRect(i, &r, nullptr, 0))) { t->Release(); return nullptr; }
        for (int y = 0; y < mips[i].height; ++y)
            memcpy(static_cast<u8*>(r.pBits) + static_cast<size_t>(y) * r.Pitch, &mips[i].bgra[static_cast<size_t>(y) * mips[i].width], static_cast<size_t>(mips[i].width) * 4);
        t->UnlockRect(i);
    }
    return t;
}
inline IDirect3DTexture9* Plain(IDirect3DDevice9* dev, uint32_t colour)
{
    return Texture(dev, { { 4, 4, std::vector<uint32_t>(16, colour) }, { 2, 2, std::vector<uint32_t>(4, colour) }, { 1, 1, std::vector<uint32_t>(1, colour) } });
}

inline bool MakeShared(IDirect3DDevice9* dev)
{
    g_vertexCopy = static_cast<u8*>(VirtualAlloc(nullptr, kVertexRoom * sizeof(props::Vertex), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    g_indexCopy = static_cast<u8*>(VirtualAlloc(nullptr, kIndexRoom * 2, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    if (!g_vertexCopy || !g_indexCopy ||
        FAILED(dev->CreateVertexBuffer(kVertexRoom * sizeof(props::Vertex), D3DUSAGE_WRITEONLY, 0, D3DPOOL_MANAGED, &g_vb, nullptr)) ||
        FAILED(dev->CreateIndexBuffer(kIndexRoom * 2, D3DUSAGE_WRITEONLY, D3DFMT_INDEX16, D3DPOOL_MANAGED, &g_ib, nullptr))) return false;
    g_flatNormal = Plain(dev, 0x808080FF); // flat whether x is read from red or from alpha
    g_dullSpecular = Plain(dev, 0x50202020);
    return g_flatNormal && g_dullSpecular;
}

// First gap of `need` between the ready meshes.
inline UINT FindRoom(UINT need, UINT room, bool vertices)
{
    std::vector<std::pair<UINT, UINT>> used;
    for (const GpuPtr& g : g_gpu)
        if (g->state == 1) used.push_back(vertices ? std::make_pair(g->firstVertex, static_cast<UINT>(g->mesh->verts.size()))
                                                   : std::make_pair(g->firstIndex, static_cast<UINT>(g->mesh->indices.size())));
    std::sort(used.begin(), used.end());
    UINT at = 0;
    for (const auto& u : used) {
        if (u.first >= at + need) return at;
        at = std::max(at, u.first + u.second);
    }
    return at + need <= room ? at : UINT_MAX;
}

inline bool Fill(IDirect3DDevice9* dev, Gpu& g)
{
    const props::Mesh& m = *g.mesh;
    const UINT nv = static_cast<UINT>(m.verts.size()), ni = static_cast<UINT>(m.indices.size());
    const UINT v = FindRoom(nv, kVertexRoom, true), i = FindRoom(ni, kIndexRoom, false);
    if (v == UINT_MAX || i == UINT_MAX) return false;
    const UINT vb = nv * sizeof(props::Vertex), ib = ni * 2;
    memcpy(g_vertexCopy + v * sizeof(props::Vertex), m.verts.data(), vb);
    memcpy(g_indexCopy + i * 2, m.indices.data(), ib);
    void* p;
    if (FAILED(g_vb->Lock(v * sizeof(props::Vertex), vb, &p, 0))) return false;
    memcpy(p, m.verts.data(), vb);
    g_vb->Unlock();
    if (FAILED(g_ib->Lock(i * 2, ib, &p, 0))) return false;
    memcpy(p, m.indices.data(), ib);
    g_ib->Unlock();
    g.colour = Texture(dev, m.colour);
    g.firstVertex = v;
    g.firstIndex = i;
    return g.colour != nullptr;
}

inline void PutMoved(Gpu& g)
{
    std::vector<props::Vertex> v;
    {
        std::lock_guard<std::mutex> l(g.lock);
        if (!g.fresh) return;
        v.swap(g.moved);
        g.fresh = false;
    }
    const UINT at = g.firstVertex * sizeof(props::Vertex), size = static_cast<UINT>(v.size() * sizeof(props::Vertex));
    memcpy(g_vertexCopy + at, v.data(), size);
    void* p;
    if (FAILED(g_vb->Lock(at, size, &p, 0))) return;
    memcpy(p, v.data(), size);
    g_vb->Unlock();
}

// Render thread, every frame.
inline void OnGpu(IDirect3DDevice9* dev)
{
    if (!g_ready || g_gpuFailed) return;
    std::lock_guard<std::mutex> l(g_gpuLock);
    if (!g_shared) {
        if (g_gpu.empty()) return;
        if (!MakeShared(dev)) {
            g_gpuFailed = true;
            game::g_api->Log("[vi_emotes] the props' graphics buffers could not be made: no props this session");
            for (const GpuPtr& g : g_gpu) g->state = 2;
            return;
        }
        g_shared = true;
    }
    // Unused ones go first, and only long after the last frame that could still be drawing them.
    for (size_t i = 0; i < g_gpu.size();) {
        Gpu& g = *g_gpu[i];
        g.idle = g_gpu[i].use_count() == 1 ? g.idle + 1 : 0;
        if (g.idle < kIdleFrames) { ++i; continue; }
        if (g.colour) g.colour->Release();
        g_gpu.erase(g_gpu.begin() + i);
    }
    for (const GpuPtr& g : g_gpu) if (g->state == 1 && g->motion) PutMoved(*g);
    for (const GpuPtr& g : g_gpu)
        if (g->state == 0) {
            if (Fill(dev, *g)) g->state = 1;
            else if (g->idle == 0) continue; // no room yet: try again as older ones go
            break; // one a frame
        }
}

// ---- Materials -------------------------------------------------------------------------------------------------------

struct Image { alignas(8) u8 raw[0x28]; };
struct Material {
    u8* entry = nullptr; // in the engine's pool, ours for the rest of the session
    alignas(16) u8 textures[0x30];
    Image images[3];
    char name[32], imageName[3][40];
    bool used = false;
    int cooling = 0; // frames until the last draw with the old contents is certainly over
};
inline Material g_material[kMaxMaterials];

// One entry from the engine's free list, under its asset lock as a writer.
inline u8* TakePoolEntry()
{
    bool locked = false;
    for (int i = 0; i < 200 && !locked; ++i) {
        if (*g_dbReaders == 0) {
            if (InterlockedIncrement(g_dbWriters) == 1 && *g_dbReaders == 0) { locked = true; break; }
            InterlockedDecrement(g_dbWriters);
        }
        Sleep(0);
    }
    if (!locked) return nullptr; // a level is loading: later
    u8** head = reinterpret_cast<u8**>(g_materials - 8);
    u8* e = *head;
    const size_t at = e ? static_cast<size_t>(e - g_materials) : 1;
    if (e && at % 0x80 == 0 && at / 0x80 < 0x1260) *head = *reinterpret_cast<u8**>(e);
    else e = nullptr;
    InterlockedDecrement(g_dbWriters);
    return e;
}

constexpr int kDrawSurf = 0x10, kTextureCount = 0x56, kTechniques = 0x60, kTextureTable = 0x68;
enum : u8 { kColourMap = 2, kNormalMap = 5, kSpecularMap = 8 };

// An ordinary lit, solid material of the body with a colour, a normal and a specular map and nothing else.
inline const u8* Donor(const game::XModels& body)
{
    for (u8* model : body.models) {
        u8* const* list = At<u8* const*>(model, 0x58);
        for (int s = 0; list && s < At<u8>(model, 0x0A); ++s) {
            const u8* m = list[s];
            if (!m || At<u8>(m, kTextureCount) != 3 || At<u8>(m, 9) != 1 || !At<void*>(m, kTechniques)) continue;
            const u8* t = At<const u8*>(m, kTextureTable);
            unsigned kinds = 0;
            for (int i = 0; t && i < 3; ++i) if (At<void*>(t, i * 0x10 + 8)) kinds |= 1u << (t[i * 0x10 + 7] & 31);
            if (kinds == (1u << kColourMap | 1u << kNormalMap | 1u << kSpecularMap)) return m;
        }
    }
    return nullptr;
}

// Puts the material in the engine's draw order. The engine rebuilds that list whenever a file has loaded, without ours.
inline bool Enlist(Material& m)
{
    const unsigned short index = static_cast<unsigned short>((m.entry - g_materials) / 0x80);
    const unsigned at = static_cast<unsigned>(At<unsigned long long>(m.entry, kDrawSurf) >> 29 & 0xFFF), count = *g_sortedCount;
    if (at < count && g_sorted[at] == index) return true;
    if (!count || count >= 0xFF0) return false;
    g_sorted[count] = index;
    g_sortKeys[count] = At<u8>(m.entry, 9);
    Put(m.entry, kDrawSurf, (At<unsigned long long>(m.entry, kDrawSurf) & ~(0xFFFull << 29)) | static_cast<unsigned long long>(count) << 29);
    *g_sortedCount = count + 1;
    return true;
}

inline bool Room(size_t models)
{
    return models <= static_cast<size_t>(std::count_if(g_material, g_material + kMaxMaterials, [](const Material& m) { return !m.used && !m.cooling; }));
}

inline Material* MakeMaterial(const u8* donor, IDirect3DTexture9* colour, int width, int height, int levels)
{
    for (Material& m : g_material) {
        if (m.used || m.cooling) continue;
        if (!m.entry && !(m.entry = TakePoolEntry())) return nullptr;
        memcpy(m.entry, donor, 0x80);
        memcpy(m.textures, At<const u8*>(donor, kTextureTable), sizeof(m.textures));
        const int n = static_cast<int>(&m - g_material);
        sprintf_s(m.name, "ncp_prop_%d", n);
        for (int i = 0; i < 3; ++i) {
            const u8 kind = m.textures[i * 0x10 + 7];
            Image& img = m.images[i];
            memcpy(img.raw, At<const u8*>(m.textures, i * 0x10 + 8), sizeof(img.raw));
            sprintf_s(m.imageName[i], "ncp_prop_%d_%d", n, kind);
            const bool own = kind == kColourMap;
            Put<void*>(img.raw, 0, own ? colour : kind == kNormalMap ? g_flatNormal : g_dullSpecular);
            Put<u8>(img.raw, 0xB, static_cast<u8>(At<u8>(img.raw, 0xB) & ~0x10)); // nothing left to load
            Put<unsigned short>(img.raw, 0x14, static_cast<unsigned short>(own ? width : 4));
            Put<unsigned short>(img.raw, 0x16, static_cast<unsigned short>(own ? height : 4));
            Put<u8>(img.raw, 0x1A, static_cast<u8>(own ? levels : 3));
            Put<const char*>(img.raw, 0x20, m.imageName[i]);
            Put<void*>(m.textures, i * 0x10 + 8, img.raw);
        }
        Put<const char*>(m.entry, 0, m.name);
        Put<void*>(m.entry, kTextureTable, m.textures);
        Put(m.entry, kDrawSurf, At<unsigned long long>(donor, kDrawSurf) | 0xFFFull << 29); // not in the order yet
        if (!Enlist(m)) return nullptr;
        m.used = true;
        return &m;
    }
    return nullptr;
}

// ---- Models ----------------------------------------------------------------------------------------------------------

struct Model { // a one-bone, one-surface model, in the engine's layouts
    GpuPtr gpu;
    Material* material;
    alignas(16) u8 xmodel[0x1A0];
    alignas(16) u8 surface[0x58];
    alignas(8) u8 surfaces[0x30]; // the surface list the detail level points at
    alignas(8) u8 vertList[0x10];
    game::BoneMatrix bind = { {}, {}, 2.0f };
    float boneInfo[7];
    u8* materials[1];
    unsigned short boneName[4] = {}, mipRadius[4] = {};

    ~Model() { material->used = false; material->cooling = kIdleFrames; } // main thread
    Model(GpuPtr g, Material* m, const u8* donor) : gpu(std::move(g)), material(m)
    {
        const props::Mesh& mesh = *gpu->mesh;
        const unsigned short nv = static_cast<unsigned short>(mesh.verts.size()), nt = static_cast<unsigned short>(mesh.indices.size() / 3);
        const int bone0 = static_cast<int>(0x80000000u);

        memset(vertList, 0, sizeof(vertList)); // bone 0, first triangle 0
        Put(vertList, 2, nv);
        Put(vertList, 6, nt);

        memset(surface, 0, sizeof(surface));
        Put(surface, 2, nv);
        Put(surface, 4, nt);
        Put<u8>(surface, 6, kZone);
        Put<float>(surface, 0x0C, 1.0f);
        Put<void*>(surface, 0x10, g_indexCopy + static_cast<size_t>(gpu->firstIndex) * 2);
        Put<void*>(surface, 0x28, g_vertexCopy + static_cast<size_t>(gpu->firstVertex) * sizeof(props::Vertex));
        Put<unsigned>(surface, 0x30, 1);
        Put<void*>(surface, 0x38, vertList);
        Put(surface, 0x40, bone0);

        memset(surfaces, 0, sizeof(surfaces));
        Put<const char*>(surfaces, 0, material->name);
        Put<void*>(surfaces, 8, surface);
        Put<unsigned short>(surfaces, 0x10, 1);
        Put(surfaces, 0x14, bone0);

        const V3 mid = (mesh.lo + mesh.hi) * 0.5f, half = (mesh.hi - mesh.lo) * 0.5f;
        const float radius = vip::len(half) + vip::len(mid);
        const float box[6] = { mid.x, mid.y, mid.z, half.x, half.y, half.z };
        memcpy(boneInfo, box, sizeof(box));
        boneInfo[6] = radius * radius;
        boneName[0] = At<unsigned short>(game::g_emptyString, 0);
        materials[0] = material->entry;

        memcpy(xmodel, donor, sizeof(xmodel)); // a real character model, for the fields not set here
        Put<const char*>(xmodel, 0, material->name);
        Put<u8>(xmodel, 8, 1);
        Put<u8>(xmodel, 9, 1);
        Put<u8>(xmodel, 0xA, 1);
        memset(xmodel + 0x10, 0, 24); // bones that do not scale
        Put<void*>(xmodel, 0x28, boneName);
        for (int at : { 0x30, 0x38, 0x40, 0x48 }) Put<void*>(xmodel, at, nullptr); // only for bones with a parent
        Put<void*>(xmodel, 0x50, &bind);
        Put<void*>(xmodel, 0x58, materials);
        memset(xmodel + 0x60, 0, 4 * 0x38);
        Put<float>(xmodel, 0x60, 1000000.0f); // one detail level at every distance
        Put<unsigned short>(xmodel, 0x64, 1);
        Put<void*>(xmodel, 0x68, surfaces);
        Put(xmodel, 0x70, bone0);
        Put<void*>(xmodel, 0x88, surface);
        Put<u8>(xmodel, 0x140, 0); // most detailed level loaded
        Put<u8>(xmodel, 0x141, 1);
        Put<u8>(xmodel, 0x142, 0xFF); // no collision
        Put<void*>(xmodel, 0x148, nullptr);
        Put<int>(xmodel, 0x150, 0);
        Put<int>(xmodel, 0x154, 0);
        Put<void*>(xmodel, 0x158, boneInfo);
        Put<float>(xmodel, 0x160, radius);
        memcpy(xmodel + 0x164, box, sizeof(box));
        Put<void*>(xmodel, 0x180, mipRadius);
        Put<void*>(xmodel, 0x188, nullptr);
        Put<void*>(xmodel, 0x190, nullptr);
    }
    Model(const Model&) = delete;
    Model& operator=(const Model&) = delete;
    float Radius() const { return At<float>(xmodel, 0x160); }
};

// Main thread, before anything is added to the scene. False: nothing of ours may be drawn this frame.
inline bool Refresh(const std::vector<std::shared_ptr<Model>>& live)
{
    for (Material& m : g_material) if (m.cooling) --m.cooling;
    if (!g_ready || !g_shared || !ZoneIsOurs()) return false;
    Put<void*>(g_zone, 0xB0, g_vertexCopy);
    Put<void*>(g_zone, 0xC0, g_indexCopy);
    Put<void*>(g_zone, 0xF0, g_vb);
    Put<void*>(g_zone, 0xF8, g_ib);
    for (const auto& m : live) if (!Enlist(*m->material)) return false;
    return true;
}

inline std::shared_ptr<Model> Make(const GpuPtr& g, const game::XModels& body)
{
    const u8* donor = Donor(body);
    if (!g_ready || !donor || g->state != 1 || !ZoneIsOurs()) return nullptr;
    const props::Mip& top = g->mesh->colour[0];
    Material* m = MakeMaterial(donor, g->colour, top.width, top.height, static_cast<int>(g->mesh->colour.size()));
    return m ? std::make_shared<Model>(g, m, body.models[0]) : nullptr;
}

} // namespace propgpu
