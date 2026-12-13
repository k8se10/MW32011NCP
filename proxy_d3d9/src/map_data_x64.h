// What the loaded map contains, read from the game's own assets on the CPU: entity list, placed lights and
// collision-style queries against the render geometry. Needs no ray tracing and no GPU. Game units, Z up.
#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

struct MapEntityX64 {
    char classname[64];
    char targetname[64];
    char target[64];
    char model[64];
    float origin[3];
    float angles[3];
    int hasOrigin;
};

struct MapLightX64 {
    int type; // engine GfxLightType: 1 sun (directional), 2 spot, 3 omni
    float color[3];
    float origin[3];
    float direction[3];
    float radius;
    float cosHalfFovOuter, cosHalfFovInner;
};

struct MapHitX64 {
    float position[3];
    float normal[3]; // faces the ray origin
    float distance;
    int isStaticModel; // 0 = world brush surface
};

// The map's render geometry as placed triangles: world surfaces plus every static model placement.
struct MapGeometryX64 {
    struct Mesh {
        std::vector<float> positions; // xyz, local space
        std::vector<uint32_t> indices;
    };
    struct Instance {
        int mesh;
        float origin[3];
        float axis[3][3];
        float scale;
    };
    std::vector<Mesh> meshes; // meshes[0] is the world, placed as it is
    std::vector<Instance> instances;
};

// Reads the loaded world's triangles (rt_scene_x64.cpp).
bool RtGatherMapGeometryX64(uintptr_t world, MapGeometryX64& out, char* levelName, size_t levelNameSize);

// Once per frame; does nothing until something asked for map data. Gathering runs on a worker thread.
extern "C" void MapDataRequestX64();
extern "C" void MapDataFrameTickX64();

int MapDataStateX64(); // 0 no level, 1 loading, 2 ready
const char* MapDataLevelNameX64();
int MapDataEntityCountX64();
bool MapDataEntityX64(int index, MapEntityX64& out);
int MapDataLightCountX64();
bool MapDataLightX64(int index, MapLightX64& out);
bool MapDataRaycastX64(const float origin[3], const float direction[3], float maxDistance, MapHitX64& out);
