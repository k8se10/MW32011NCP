// map_scope -- shows what the loaded map file contains, in place in the world.
//
// Diamonds are the map's lights (in their own colour), crosses are its entities (one colour per class), and the ring
// is where a ray from the middle of the screen first hits the map. Things behind walls are drawn faintly. Delete
// switches it off and on, and reports the map, counts and the coordinates you are aiming at.
#include <windows.h>
#include <d3d9.h>
#include <math.h>
#include <stdio.h>

#include "mw3ncp_plugin_api.h"
#include "../../include/mw3ncp_core_api.h"
#include "../common/fx_common.h"

namespace {

const MW3NCP_PluginAPI* g_api;
const MW3NCP_CoreAPI* g_core;
struct Vertex { float x, y, z, rhw; DWORD color; };
constexpr int kMaxVertices = 24000;
Vertex g_vertices[kMaxVertices];
int g_count;
fx::Frame g_frame;
bool g_on = true, g_keyDown, g_report = true;

struct View { MW3NCP_Camera cam; float w, h; };

bool Project(const View& v, const float p[3], float& x, float& y, float& depth)
{
    float rel[3], right = 0, up = 0;
    depth = 0;
    for (int k = 0; k < 3; ++k) rel[k] = p[k] - v.cam.origin[k];
    for (int k = 0; k < 3; ++k) {
        depth += rel[k] * v.cam.forward[k];
        right += rel[k] * v.cam.right[k];
        up += rel[k] * v.cam.up[k];
    }
    if (depth < 8.0f) return false;
    x = (0.5f + 0.5f * right / (depth * v.cam.tanHalfFovX)) * v.w - 0.5f;
    y = (0.5f - 0.5f * up / (depth * v.cam.tanHalfFovY)) * v.h - 0.5f;
    return true;
}

void Line(const View& v, const float a[3], const float b[3], DWORD color)
{
    float ax, ay, ad, bx, by, bd;
    if (g_count + 2 > kMaxVertices || !Project(v, a, ax, ay, ad) || !Project(v, b, bx, by, bd)) return;
    g_vertices[g_count++] = { ax, ay, 0.0f, 1.0f, color };
    g_vertices[g_count++] = { bx, by, 0.0f, 1.0f, color };
}

// Faded when the map is in the way.
DWORD Occlusion(const View& v, const float p[3], DWORD color)
{
    float dir[3], length = 0;
    for (int k = 0; k < 3; ++k) { dir[k] = p[k] - v.cam.origin[k]; length += dir[k] * dir[k]; }
    length = sqrtf(length);
    MW3NCP_MapHit hit;
    const bool blocked = length > 24.0f && g_core->RaycastMap(v.cam.origin, dir, length - 16.0f, &hit);
    return (color & 0x00FFFFFFu) | (blocked ? 0x40000000u : 0xFF000000u);
}

void Cross3(const View& v, const float p[3], float r, DWORD color)
{
    for (int k = 0; k < 3; ++k) {
        float a[3] = { p[0], p[1], p[2] }, b[3] = { p[0], p[1], p[2] };
        a[k] -= r;
        b[k] += r;
        Line(v, a, b, color);
    }
}

void Diamond(const View& v, const float p[3], float r, DWORD color)
{
    float c[6][3];
    for (int i = 0; i < 6; ++i)
        for (int k = 0; k < 3; ++k) c[i][k] = p[k] + (k == i / 2 ? (i & 1 ? -r : r) : 0.0f);
    for (int i = 0; i < 6; ++i)
        for (int j = i + 1; j < 6; ++j)
            if (i / 2 != j / 2) Line(v, c[i], c[j], color);
}

DWORD ClassColor(const char* name)
{
    unsigned h = 2166136261u;
    for (; *name; ++name) h = (h ^ static_cast<unsigned char>(*name)) * 16777619u;
    return D3DCOLOR_XRGB(80 + (h & 0xAF), 80 + ((h >> 8) & 0xAF), 80 + ((h >> 16) & 0xAF));
}

void Report(const View& v)
{
    char map[64] = "", text[256];
    g_core->GetMapName(map, sizeof(map));
    MW3NCP_MapHit hit;
    if (g_core->RaycastMap(v.cam.origin, v.cam.forward, 20000.0f, &hit))
        sprintf_s(text, "%s: %d entities, %d lights. Aiming at %.0f %.0f %.0f (%.0f units, %s)", map,
                  g_core->GetMapEntityCount(), g_core->GetMapLightCount(), hit.position[0], hit.position[1],
                  hit.position[2], hit.distance, hit.isStaticModel ? "model" : "world");
    else
        sprintf_s(text, "%s: %d entities, %d lights", map, g_core->GetMapEntityCount(), g_core->GetMapLightCount());
    g_core->ShowToast(text, 6000);
    g_api->Log(text);
}

void OnScenePass(void* devicePointer)
{
    if (fx::KeyPressed(g_api, VK_DELETE, g_keyDown)) {
        g_on = !g_on;
        g_report = g_on;
    }
    if (!g_on || g_core->GetMapState() != 2) return;
    View v = {};
    if (!g_core->GetSceneCamera(&v.cam)) return;
    IDirect3DDevice9* dev = static_cast<IDirect3DDevice9*>(devicePointer);
    IDirect3DSurface9* target = nullptr;
    if (FAILED(dev->GetRenderTarget(0, &target))) return;
    const bool ready = g_frame.Ensure(dev, target, false);
    target->Release();
    if (!ready) return;
    v.w = static_cast<float>(g_frame.width);
    v.h = static_cast<float>(g_frame.height);
    if (g_report) { g_report = false; Report(v); }

    g_count = 0;
    const int lights = g_core->GetMapLightCount();
    for (int i = 0; i < lights; ++i) {
        MW3NCP_MapLight l;
        if (!g_core->GetMapLight(i, &l) || l.type == 1) continue; // the sun has no place
        float c[3];
        float peak = 0.001f;
        for (int k = 0; k < 3; ++k) peak = l.color[k] > peak ? l.color[k] : peak;
        for (int k = 0; k < 3; ++k) c[k] = l.color[k] / peak * 255.0f;
        const DWORD color = D3DCOLOR_XRGB(static_cast<int>(c[0]), static_cast<int>(c[1]), static_cast<int>(c[2]));
        Diamond(v, l.origin, 10.0f, Occlusion(v, l.origin, color));
    }
    const int entities = g_core->GetMapEntityCount();
    for (int i = 0; i < entities; ++i) {
        MW3NCP_MapEntity e;
        if (!g_core->GetMapEntity(i, &e) || !e.hasOrigin) continue;
        float distance = 0;
        for (int k = 0; k < 3; ++k) distance += (e.origin[k] - v.cam.origin[k]) * (e.origin[k] - v.cam.origin[k]);
        if (distance > 2500.0f * 2500.0f) continue;
        Cross3(v, e.origin, 9.0f, Occlusion(v, e.origin, ClassColor(e.classname)));
    }
    MW3NCP_MapHit hit;
    if (g_core->RaycastMap(v.cam.origin, v.cam.forward, 20000.0f, &hit)) {
        float u[3] = { -hit.normal[1], hit.normal[0], 0.0f };
        float len = sqrtf(u[0] * u[0] + u[1] * u[1]);
        if (len < 0.01f) { u[0] = 1.0f; u[1] = 0.0f; len = 1.0f; }
        for (int k = 0; k < 3; ++k) u[k] /= len;
        const float w[3] = { hit.normal[1] * u[2] - hit.normal[2] * u[1], hit.normal[2] * u[0] - hit.normal[0] * u[2],
                             hit.normal[0] * u[1] - hit.normal[1] * u[0] };
        float previous[3] = {}, tip[3];
        for (int i = 0; i <= 20; ++i) {
            const float a = i * 0.314159265f;
            float p[3];
            for (int k = 0; k < 3; ++k)
                p[k] = hit.position[k] + hit.normal[k] * 0.5f + (u[k] * cosf(a) + w[k] * sinf(a)) * 8.0f;
            if (i) Line(v, previous, p, 0xFFFFFFFF);
            for (int k = 0; k < 3; ++k) previous[k] = p[k];
        }
        for (int k = 0; k < 3; ++k) tip[k] = hit.position[k] + hit.normal[k] * 24.0f;
        Line(v, hit.position, tip, 0xFFFFFF00);
    }
    if (!g_count) return;
    g_frame.state->Capture();
    fx::Set2DStates(dev, g_frame.width, g_frame.height, true);
    dev->SetPixelShader(nullptr);
    dev->SetTexture(0, nullptr);
    dev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
    dev->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
    dev->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
    dev->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
    dev->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    dev->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE);
    dev->DrawPrimitiveUP(D3DPT_LINELIST, g_count / 2, g_vertices, sizeof(Vertex));
    g_frame.state->Apply();
}

void OnDeviceReset(void*) { g_frame.Release(); }

} // namespace

extern "C" __declspec(dllexport) int __cdecl MW3NCP_PluginInit(const MW3NCP_PluginAPI* api)
{
    g_api = api;
    if (api->apiVersion < 2) return 0;
    g_core = api->GetCoreApi();
    if (!g_core || g_core->coreApiVersion < 3 || !g_core->RequestSceneAccess() || !g_core->RequestMapData()) return 0;
    g_core->AddScenePassCallback(&OnScenePass);
    g_core->AddDeviceResetCallback(&OnDeviceReset);
    return 1;
}

extern "C" __declspec(dllexport) void __cdecl MW3NCP_PluginShutdown()
{
    if (!g_core) return;
    g_core->RemoveScenePassCallback(&OnScenePass);
    g_core->RemoveDeviceResetCallback(&OnDeviceReset);
    g_frame.Release();
}
