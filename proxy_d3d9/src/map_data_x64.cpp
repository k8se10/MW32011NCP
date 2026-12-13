// See map_data_x64.h.
#include "map_data_x64.h"

#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>

extern void LogFromController(const char* msg);       // dllmain.cpp
extern "C" bool TryGetInLevelFlagX64(int* outValue);  // analog_input_hooks_x64.cpp
extern "C" uintptr_t RtCurrentWorldX64();             // rt_scene_x64.cpp
extern "C" int CollectLoadedAssetsX64(int assetType, void** out, int max); // image_asset_pool_x64.cpp

namespace {

// Asset types (IW5 XAssetType).
constexpr int kAssetComWorld = 0x0F, kAssetMapEnts = 0x13, kAssetAddonMapEnts = 0x2D;

struct Node {
    float lo[3], hi[3];
    uint32_t first, count; // count > 0: leaf over order[first..]; otherwise children at first and first + 1
};

struct Tree {
    std::vector<Node> nodes;
    std::vector<uint32_t> order;
};

struct Data {
    char name[64] = {};
    std::vector<MapEntityX64> entities;
    std::vector<MapLightX64> lights;
    MapGeometryX64 geometry;
    std::vector<Tree> meshTrees;
    Tree instanceTree;
    volatile LONG ready = 0;
};

SRWLOCK g_lock = SRWLOCK_INIT;
std::shared_ptr<Data> g_data;
volatile LONG g_requested = 0;
uintptr_t g_builtWorld = 0;

std::shared_ptr<Data> Current()
{
    AcquireSRWLockShared(&g_lock);
    std::shared_ptr<Data> d = g_data;
    ReleaseSRWLockShared(&g_lock);
    return d;
}

void Publish(std::shared_ptr<Data> d)
{
    AcquireSRWLockExclusive(&g_lock);
    g_data.swap(d);
    ReleaseSRWLockExclusive(&g_lock);
}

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
bool SafeRead(uintptr_t addr, T& out) { return SafeCopy(&out, reinterpret_cast<const void*>(addr), sizeof(T)); }

std::string ReadName(uintptr_t pointerAt)
{
    uintptr_t p = 0;
    char text[64] = {};
    if (!SafeRead(pointerAt, p) || !p) return "";
    for (int i = 0; i < 63; ++i)
        if (!SafeRead(p + i, text[i]) || !text[i]) break;
    return text;
}

// ---- entities ---------------------------------------------------------------------------------------------------
// The entity text is blocks of `{ key "value" }` lines, where a key is a number (the engine's id for the name).
constexpr int kKeyClassname = 1668, kKeyOrigin = 1669, kKeyModel = 1670, kKeyTarget = 1672, kKeyTargetname = 1673,
              kKeyAngles = 1677;

void ParseEntities(const std::string& text, std::vector<MapEntityX64>& out)
{
    MapEntityX64 e = {};
    bool inside = false;
    size_t at = 0;
    while (at < text.size() && out.size() < 20000) {
        size_t end = text.find('\n', at);
        if (end == std::string::npos) end = text.size();
        const std::string line = text.substr(at, end - at);
        at = end + 1;
        if (line.empty()) continue;
        if (line[0] == '{') { e = {}; inside = true; continue; }
        if (line[0] == '}') {
            if (inside && e.classname[0]) out.push_back(e);
            inside = false;
            continue;
        }
        const size_t open = line.find('"'), close = line.rfind('"');
        if (!inside || open == std::string::npos || close <= open) continue;
        const int key = atoi(line.c_str());
        const std::string value = line.substr(open + 1, close - open - 1);
        auto text64 = [&](char (&field)[64]) { strncpy_s(field, value.c_str(), _TRUNCATE); };
        if (key == kKeyClassname) text64(e.classname);
        else if (key == kKeyTargetname) text64(e.targetname);
        else if (key == kKeyTarget) text64(e.target);
        else if (key == kKeyModel) text64(e.model);
        else if (key == kKeyOrigin)
            e.hasOrigin = sscanf_s(value.c_str(), "%f %f %f", &e.origin[0], &e.origin[1], &e.origin[2]) == 3;
        else if (key == kKeyAngles)
            sscanf_s(value.c_str(), "%f %f %f", &e.angles[0], &e.angles[1], &e.angles[2]);
    }
}

// MapEnts and AddonMapEnts both start {name, entityString, numEntityChars}.
void GatherEntities(const char* levelName, Data& data)
{
    for (const int type : { kAssetMapEnts, kAssetAddonMapEnts }) {
        void* assets[16] = {};
        const int count = CollectLoadedAssetsX64(type, assets, 16);
        for (int i = 0; i < count; ++i) {
            const uintptr_t a = reinterpret_cast<uintptr_t>(assets[i]);
            if (type == kAssetMapEnts && _stricmp(ReadName(a).c_str(), levelName) != 0) continue;
            uintptr_t chars = 0;
            int length = 0;
            if (!SafeRead(a + 8, chars) || !SafeRead(a + 16, length) || !chars || length <= 0 || length > 8 << 20)
                continue;
            std::string text(static_cast<size_t>(length), '\0');
            if (SafeCopy(&text[0], reinterpret_cast<const void*>(chars), text.size())) ParseEntities(text, data.entities);
        }
    }
}

// ---- lights -----------------------------------------------------------------------------------------------------
struct RawLight { // ComPrimaryLight up to the fields used here
    uint8_t type, canUseShadowMap, exponent, unused;
    float color[3], dir[3], up[3], origin[3];
    float radius, cosOuter, cosInner;
};

bool Plausible(const RawLight& l)
{
    const float* v = l.color;
    for (int i = 0; i < 15; ++i)
        if (!std::isfinite(v[i]) || std::fabs(v[i]) > 1.0e7f) return false;
    return l.type <= 8 && l.radius >= 0.0f;
}

void GatherLights(const char* levelName, Data& data)
{
    void* assets[8] = {};
    const int count = CollectLoadedAssetsX64(kAssetComWorld, assets, 8);
    for (int i = 0; i < count; ++i) {
        const uintptr_t a = reinterpret_cast<uintptr_t>(assets[i]);
        if (_stricmp(ReadName(a).c_str(), levelName) != 0) continue;
        uint32_t lightCount = 0;
        uintptr_t lights = 0;
        if (!SafeRead(a + 12, lightCount) || !SafeRead(a + 16, lights) || !lights || !lightCount || lightCount > 4096)
            continue;
        // The record ends in a pointer, so its size depends on how that pointer is aligned: take the size at which
        // every record reads as a light.
        for (const size_t stride : { size_t(84), size_t(88) }) {
            std::vector<MapLightX64> found;
            bool good = true;
            for (uint32_t n = 0; n < lightCount && good; ++n) {
                RawLight r = {};
                good = SafeRead(lights + n * stride, r) && Plausible(r);
                if (!good || !r.type) continue; // type 0 is the engine's empty slot
                MapLightX64 l = {};
                l.type = r.type;
                for (int k = 0; k < 3; ++k) {
                    l.color[k] = r.color[k];
                    l.origin[k] = r.origin[k];
                    l.direction[k] = r.dir[k];
                }
                l.radius = r.radius;
                l.cosHalfFovOuter = r.cosOuter;
                l.cosHalfFovInner = r.cosInner;
                found.push_back(l);
            }
            if (good) { data.lights = std::move(found); return; }
        }
    }
}

// ---- search trees -----------------------------------------------------------------------------------------------
struct Box { float lo[3], hi[3]; };

void Grow(Box& b, const float* p)
{
    for (int k = 0; k < 3; ++k) {
        b.lo[k] = (std::min)(b.lo[k], p[k]);
        b.hi[k] = (std::max)(b.hi[k], p[k]);
    }
}
constexpr Box kEmpty = { { 1e30f, 1e30f, 1e30f }, { -1e30f, -1e30f, -1e30f } };

void BuildTree(const std::vector<Box>& boxes, Tree& tree)
{
    const uint32_t count = static_cast<uint32_t>(boxes.size());
    tree.order.resize(count);
    for (uint32_t i = 0; i < count; ++i) tree.order[i] = i;
    if (!count) return;
    tree.nodes.reserve(count);
    tree.nodes.push_back({});
    struct Job { uint32_t node, first, count; };
    std::vector<Job> jobs = { { 0, 0, count } };
    while (!jobs.empty()) {
        const Job job = jobs.back();
        jobs.pop_back();
        Box bounds = kEmpty, centers = kEmpty;
        for (uint32_t i = job.first; i < job.first + job.count; ++i) {
            const Box& b = boxes[tree.order[i]];
            Grow(bounds, b.lo);
            Grow(bounds, b.hi);
            const float c[3] = { b.lo[0] + b.hi[0], b.lo[1] + b.hi[1], b.lo[2] + b.hi[2] };
            Grow(centers, c);
        }
        Node& node = tree.nodes[job.node];
        memcpy(node.lo, bounds.lo, sizeof(node.lo));
        memcpy(node.hi, bounds.hi, sizeof(node.hi));
        if (job.count <= 4) {
            node.first = job.first;
            node.count = job.count;
            continue;
        }
        int axis = 0;
        for (int k = 1; k < 3; ++k)
            if (centers.hi[k] - centers.lo[k] > centers.hi[axis] - centers.lo[axis]) axis = k;
        const uint32_t half = job.count / 2;
        auto begin = tree.order.begin() + job.first;
        std::nth_element(begin, begin + half, begin + job.count, [&](uint32_t a, uint32_t b) {
            return boxes[a].lo[axis] + boxes[a].hi[axis] < boxes[b].lo[axis] + boxes[b].hi[axis];
        });
        const uint32_t left = static_cast<uint32_t>(tree.nodes.size());
        node.first = left;
        node.count = 0;
        tree.nodes.push_back({});
        tree.nodes.push_back({}); // `node` is not used past this point
        jobs.push_back({ left, job.first, half });
        jobs.push_back({ left + 1, job.first + half, job.count - half });
    }
}

bool HitsBox(const Node& n, const float o[3], const float inv[3], float limit)
{
    float tmin = 0.0f, tmax = limit;
    for (int k = 0; k < 3; ++k) {
        float a = (n.lo[k] - o[k]) * inv[k], b = (n.hi[k] - o[k]) * inv[k];
        if (a > b) std::swap(a, b);
        tmin = (std::max)(tmin, a);
        tmax = (std::min)(tmax, b);
    }
    return tmin <= tmax;
}

template <typename Leaf>
void Walk(const Tree& tree, const float o[3], const float d[3], const float& limit, Leaf&& leaf)
{
    if (tree.nodes.empty()) return;
    float inv[3];
    for (int k = 0; k < 3; ++k) inv[k] = 1.0f / (std::fabs(d[k]) > 1e-9f ? d[k] : 1e-9f);
    uint32_t stack[64];
    int top = 0;
    stack[top++] = 0;
    while (top) {
        const Node& n = tree.nodes[stack[--top]];
        if (!HitsBox(n, o, inv, limit)) continue;
        if (n.count) {
            for (uint32_t i = n.first; i < n.first + n.count; ++i) leaf(tree.order[i]);
        } else if (top + 2 <= 64) {
            stack[top++] = n.first;
            stack[top++] = n.first + 1;
        }
    }
}

void Sub(const float a[3], const float b[3], float out[3]) { for (int k = 0; k < 3; ++k) out[k] = a[k] - b[k]; }
void Cross(const float a[3], const float b[3], float out[3])
{
    out[0] = a[1] * b[2] - a[2] * b[1];
    out[1] = a[2] * b[0] - a[0] * b[2];
    out[2] = a[0] * b[1] - a[1] * b[0];
}
float Dot(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

// Nearest triangle of a mesh closer than `best`; writes the unnormalised local normal.
void HitMesh(const MapGeometryX64::Mesh& mesh, const Tree& tree, const float o[3], const float d[3], float& best,
             float normal[3], bool& hit)
{
    Walk(tree, o, d, best, [&](uint32_t tri) {
        const float* a = &mesh.positions[mesh.indices[tri * size_t(3)] * size_t(3)];
        const float* b = &mesh.positions[mesh.indices[tri * size_t(3) + 1] * size_t(3)];
        const float* c = &mesh.positions[mesh.indices[tri * size_t(3) + 2] * size_t(3)];
        float e1[3], e2[3], p[3], s[3], q[3];
        Sub(b, a, e1);
        Sub(c, a, e2);
        Cross(d, e2, p);
        const float det = Dot(e1, p);
        if (std::fabs(det) < 1e-8f) return;
        Sub(o, a, s);
        const float u = Dot(s, p) / det;
        if (u < 0.0f || u > 1.0f) return;
        Cross(s, e1, q);
        const float v = Dot(d, q) / det;
        if (v < 0.0f || u + v > 1.0f) return;
        const float t = Dot(e2, q) / det;
        if (t <= 0.01f || t >= best) return;
        best = t;
        hit = true;
        Cross(e1, e2, normal);
    });
}

void ToWorld(const MapGeometryX64::Instance& in, const float local[3], float out[3])
{
    for (int r = 0; r < 3; ++r)
        out[r] = in.origin[r] + in.scale * (local[0] * in.axis[0][r] + local[1] * in.axis[1][r] +
                                            local[2] * in.axis[2][r]);
}

DWORD WINAPI BuildThread(void* param)
{
    std::unique_ptr<std::shared_ptr<Data>> holder(static_cast<std::shared_ptr<Data>*>(param));
    Data& data = **holder;
    MapGeometryX64& g = data.geometry;
    data.meshTrees.resize(g.meshes.size());
    std::vector<Box> meshBounds(g.meshes.size(), kEmpty);
    size_t triangles = 0;
    for (size_t m = 0; m < g.meshes.size(); ++m) {
        const MapGeometryX64::Mesh& mesh = g.meshes[m];
        std::vector<Box> boxes(mesh.indices.size() / 3, kEmpty);
        for (size_t i = 0; i < boxes.size(); ++i)
            for (int k = 0; k < 3; ++k) {
                const float* p = &mesh.positions[mesh.indices[i * 3 + k] * size_t(3)];
                Grow(boxes[i], p);
                Grow(meshBounds[m], p);
            }
        BuildTree(boxes, data.meshTrees[m]);
        triangles += boxes.size();
    }
    std::vector<Box> placed(g.instances.size(), kEmpty);
    for (size_t i = 0; i < g.instances.size(); ++i) {
        const Box& b = meshBounds[g.instances[i].mesh];
        for (int corner = 0; corner < 8; ++corner) {
            const float local[3] = { corner & 1 ? b.hi[0] : b.lo[0], corner & 2 ? b.hi[1] : b.lo[1],
                                     corner & 4 ? b.hi[2] : b.lo[2] };
            float world[3];
            ToWorld(g.instances[i], local, world);
            Grow(placed[i], world);
        }
    }
    BuildTree(placed, data.instanceTree);
    InterlockedExchange(&data.ready, 1);
    char line[300];
    sprintf_s(line, "[map-data] '%s' ready: %zu entities, %zu lights, %zu meshes (%zu triangles), %zu placements.",
              data.name, data.entities.size(), data.lights.size(), g.meshes.size(), triangles, g.instances.size());
    LogFromController(line);
    return 0;
}

} // namespace

extern "C" void MapDataRequestX64() { InterlockedExchange(&g_requested, 1); }

extern "C" void MapDataFrameTickX64()
{
    if (!g_requested) return;
    int inLevel = 0;
    const uintptr_t world = (TryGetInLevelFlagX64(&inLevel) && inLevel > 0) ? RtCurrentWorldX64() : 0;
    if (world == g_builtWorld) return;
    g_builtWorld = world;
    if (!world) { Publish(nullptr); return; }

    auto data = std::make_shared<Data>();
    if (!RtGatherMapGeometryX64(world, data->geometry, data->name, sizeof(data->name))) {
        LogFromController("[map-data] the level's geometry could not be read; no map data for this level.");
        Publish(nullptr);
        return;
    }
    GatherEntities(data->name, *data);
    GatherLights(data->name, *data);
    Publish(data);
    auto* holder = new std::shared_ptr<Data>(data);
    HANDLE thread = CreateThread(nullptr, 0, &BuildThread, holder, 0, nullptr);
    if (thread) {
        SetThreadPriority(thread, THREAD_PRIORITY_BELOW_NORMAL);
        CloseHandle(thread);
    } else {
        delete holder;
    }
}

int MapDataStateX64()
{
    const auto d = Current();
    return !d ? 0 : d->ready ? 2 : 1;
}

const char* MapDataLevelNameX64()
{
    static thread_local char name[64];
    const auto d = Current();
    strcpy_s(name, d ? d->name : "");
    return name;
}

int MapDataEntityCountX64()
{
    const auto d = Current();
    return d ? static_cast<int>(d->entities.size()) : 0;
}

bool MapDataEntityX64(int index, MapEntityX64& out)
{
    const auto d = Current();
    if (!d || index < 0 || index >= static_cast<int>(d->entities.size())) return false;
    out = d->entities[index];
    return true;
}

int MapDataLightCountX64()
{
    const auto d = Current();
    return d ? static_cast<int>(d->lights.size()) : 0;
}

bool MapDataLightX64(int index, MapLightX64& out)
{
    const auto d = Current();
    if (!d || index < 0 || index >= static_cast<int>(d->lights.size())) return false;
    out = d->lights[index];
    return true;
}

bool MapDataRaycastX64(const float origin[3], const float direction[3], float maxDistance, MapHitX64& out)
{
    const auto d = Current();
    if (!d || !d->ready || maxDistance <= 0.0f) return false;
    float dir[3] = { direction[0], direction[1], direction[2] };
    const float length = std::sqrt(Dot(dir, dir));
    if (!(length > 1e-6f)) return false;
    for (float& v : dir) v /= length;

    const MapGeometryX64& g = d->geometry;
    float best = maxDistance, normal[3] = {};
    bool isModel = false, any = false;
    if (!g.meshes.empty()) HitMesh(g.meshes[0], d->meshTrees[0], origin, dir, best, normal, any);
    Walk(d->instanceTree, origin, dir, best, [&](uint32_t i) {
        const MapGeometryX64::Instance& in = g.instances[i];
        if (!(std::fabs(in.scale) > 1e-6f)) return;
        // into the model's space; the ray parameter stays in world units
        float rel[3], o[3], v[3], n[3];
        Sub(origin, in.origin, rel);
        for (int k = 0; k < 3; ++k) {
            o[k] = Dot(rel, in.axis[k]) / in.scale;
            v[k] = Dot(dir, in.axis[k]) / in.scale;
        }
        bool hit = false;
        HitMesh(g.meshes[in.mesh], d->meshTrees[in.mesh], o, v, best, n, hit);
        if (!hit) return;
        for (int r = 0; r < 3; ++r) normal[r] = n[0] * in.axis[0][r] + n[1] * in.axis[1][r] + n[2] * in.axis[2][r];
        isModel = any = true;
    });
    if (!any) return false;
    float n = std::sqrt(Dot(normal, normal));
    if (Dot(normal, dir) > 0.0f) n = -n;
    for (int k = 0; k < 3; ++k) {
        out.position[k] = origin[k] + dir[k] * best;
        out.normal[k] = n != 0.0f ? normal[k] / n : 0.0f;
    }
    out.distance = best;
    out.isStaticModel = isModel;
    return true;
}
