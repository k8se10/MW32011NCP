// Offline test of proxy_d3d9/src/map_data_x64.cpp: a fake level and fake assets, raycasts checked against brute
// force, entity and light parsing checked against what was put in. No game needed. Build and run: run.bat
#include <windows.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include "../../proxy_d3d9/src/map_data_x64.h"

void LogFromController(const char* msg) { puts(msg); }

namespace {
int g_failures = 0;
void Check(bool ok, const char* what) { printf("  %s: %s\n", ok ? "ok" : "FAIL", what); g_failures += !ok; }
float Random(float lo, float hi) { return lo + (hi - lo) * (rand() / static_cast<float>(RAND_MAX)); }
MapGeometryX64 g_level;

struct FakeEnts { const char* name; const char* text; int length; };
struct FakeLight { unsigned char type, shadow, exponent, unused; float color[3], dir[3], up[3], origin[3];
                   float radius, cosOuter, cosInner, cosExpanded, rotation, translation; };
struct FakeComWorld { const char* name; int inUse; unsigned count; const void* lights; };

const char kEnts[] = "{\n1668 \"info_player_start_so\"\n1669 \"-1323.8 863.2 -432\"\n1677 \"0 20 0\"\n}\n"
                     "{\n1669 \"1 2 3\"\n1668 \"script_struct\"\n1673 \"so_claymore_loc\"\n1672 \"next\"\n}\n";
FakeEnts g_ents = { "maps/test.d3dbsp", kEnts, sizeof(kEnts) - 1 };
unsigned char g_lightBytes[84 * 3];
FakeComWorld g_comWorld = { "maps/test.d3dbsp", 1, 3, g_lightBytes };
}

extern "C" bool TryGetInLevelFlagX64(int* out) { *out = 1; return true; }
extern "C" uintptr_t RtCurrentWorldX64() { return 0x1234; }
extern "C" int CollectLoadedAssetsX64(int type, void** out, int)
{
    if (type == 0x13) { out[0] = &g_ents; return 1; }
    if (type == 0x0F) { out[0] = &g_comWorld; return 1; }
    return 0;
}
bool RtGatherMapGeometryX64(uintptr_t, MapGeometryX64& out, char* name, size_t size)
{
    strcpy_s(name, size, "maps/test.d3dbsp");
    out = g_level;
    return true;
}

namespace {
void Triangles(MapGeometryX64::Mesh& mesh, int count, float spread, float size)
{
    for (int i = 0; i < count; ++i) {
        float c[3] = { Random(-spread, spread), Random(-spread, spread), Random(-spread, spread) };
        for (int k = 0; k < 3; ++k) {
            mesh.indices.push_back(static_cast<uint32_t>(mesh.positions.size() / 3));
            for (int a = 0; a < 3; ++a) mesh.positions.push_back(c[a] + Random(-size, size));
        }
    }
}

float BruteForce(const float o[3], const float d[3], float best)
{
    auto mesh = [&](const MapGeometryX64::Mesh& m, const MapGeometryX64::Instance* in) {
        for (size_t t = 0; t < m.indices.size(); t += 3) {
            double v[3][3];
            for (int k = 0; k < 3; ++k) {
                const float* p = &m.positions[m.indices[t + k] * size_t(3)];
                for (int r = 0; r < 3; ++r)
                    v[k][r] = in ? in->origin[r] + in->scale * (p[0] * in->axis[0][r] + p[1] * in->axis[1][r] +
                                                                p[2] * in->axis[2][r])
                                 : p[r];
            }
            double e1[3], e2[3], s[3];
            for (int r = 0; r < 3; ++r) { e1[r] = v[1][r] - v[0][r]; e2[r] = v[2][r] - v[0][r]; s[r] = o[r] - v[0][r]; }
            const double p[3] = { d[1] * e2[2] - d[2] * e2[1], d[2] * e2[0] - d[0] * e2[2], d[0] * e2[1] - d[1] * e2[0] };
            const double det = e1[0] * p[0] + e1[1] * p[1] + e1[2] * p[2];
            if (fabs(det) < 1e-8) continue;
            const double u = (s[0] * p[0] + s[1] * p[1] + s[2] * p[2]) / det;
            const double q[3] = { s[1] * e1[2] - s[2] * e1[1], s[2] * e1[0] - s[0] * e1[2], s[0] * e1[1] - s[1] * e1[0] };
            const double w = (d[0] * q[0] + d[1] * q[1] + d[2] * q[2]) / det;
            const double hit = (e2[0] * q[0] + e2[1] * q[1] + e2[2] * q[2]) / det;
            if (u >= 0 && w >= 0 && u + w <= 1 && hit > 0.01 && hit < best) best = static_cast<float>(hit);
        }
    };
    mesh(g_level.meshes[0], nullptr);
    for (const auto& in : g_level.instances) mesh(g_level.meshes[in.mesh], &in);
    return best;
}
}

int main()
{
    srand(7);
    g_level.meshes.resize(3);
    Triangles(g_level.meshes[0], 1500, 2000.0f, 120.0f);
    Triangles(g_level.meshes[1], 60, 40.0f, 25.0f);
    Triangles(g_level.meshes[2], 90, 60.0f, 30.0f);
    for (int i = 0; i < 120; ++i) {
        MapGeometryX64::Instance in = {};
        in.mesh = 1 + i % 2;
        for (float& v : in.origin) v = Random(-1500, 1500);
        const float yaw = Random(0, 6.28f);
        in.axis[0][0] = cosf(yaw); in.axis[0][1] = sinf(yaw);
        in.axis[1][0] = -sinf(yaw); in.axis[1][1] = cosf(yaw);
        in.axis[2][2] = 1;
        in.scale = Random(0.5f, 3.0f);
        g_level.instances.push_back(in);
    }
    for (int i = 0; i < 3; ++i) {
        FakeLight l = {};
        l.type = static_cast<unsigned char>(i); // 0 is the engine's empty slot
        l.color[0] = 1.0f * i; l.origin[2] = 100.0f * i; l.radius = 300.0f * i;
        memcpy(g_lightBytes + i * 84, &l, sizeof(l) < 84 ? sizeof(l) : 84);
    }

    MapDataRequestX64();
    MapDataFrameTickX64();
    for (int i = 0; i < 500 && MapDataStateX64() != 2; ++i) Sleep(10);
    Check(MapDataStateX64() == 2, "the level loaded");

    MapEntityX64 e = {};
    Check(MapDataEntityCountX64() == 2, "two entities");
    Check(MapDataEntityX64(0, e) && !strcmp(e.classname, "info_player_start_so") && e.hasOrigin &&
          e.origin[2] == -432.0f && e.angles[1] == 20.0f, "first entity's class, origin and angles");
    Check(MapDataEntityX64(1, e) && !strcmp(e.targetname, "so_claymore_loc") && !strcmp(e.target, "next"),
          "second entity's names");
    MapLightX64 light = {};
    Check(MapDataLightCountX64() == 2 && MapDataLightX64(1, light) && light.type == 2 && light.radius == 600.0f &&
          light.origin[2] == 200.0f, "lights read, empty slot skipped");

    int wrong = 0, hits = 0;
    for (int i = 0; i < 20000; ++i) {
        float o[3], d[3];
        for (float& v : o) v = Random(-2200, 2200);
        for (float& v : d) v = Random(-1, 1);
        const float len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        if (len < 0.1f) continue;
        for (float& v : d) v /= len;
        const float expected = BruteForce(o, d, 6000.0f);
        MapHitX64 hit = {};
        const bool got = MapDataRaycastX64(o, d, 6000.0f, hit);
        hits += got;
        if (got != (expected < 6000.0f) || (got && fabsf(hit.distance - expected) > 0.5f)) ++wrong;
    }
    printf("  %d of 20000 rays hit something\n", hits);
    Check(wrong == 0, "raycasts match brute force");
    puts(g_failures ? "map data test FAILED" : "map data test passed");
    return g_failures ? 1 : 0;
}
