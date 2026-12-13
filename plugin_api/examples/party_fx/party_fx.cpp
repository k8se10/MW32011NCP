// party_fx -- ten effects over the finished picture, five anchored in the world.
//
// Page Up / Page Down cycle through them, Home turns them off. The world effects (disco ball, sonar, dance floor,
// acid, code walls) are placed where you are looking when you pick one; Insert places them again. [PartyFx] Effect=N in mw3ncp_config.ini picks one and
// applies while the game runs; [PartyFx] Strength=0..100 (default 100) and AutoCycleSeconds are read the same way.
// Nothing here flashes: brightness changes stay gentle and slower than 2 Hz.
#include "fx_common.h"
#include "shaders.h"
#include <math.h>

namespace {

const MW3NCP_PluginAPI* g_api;
const MW3NCP_CoreAPI* g_core;
fx::Frame g_frame;
fx::Frame g_worldFrame;
bool g_world;          // the core gave us scene access
bool g_placeAnchor = true;
float g_anchor[4];     // where the world effect sits; w = floor height
bool g_insertDown;
IDirect3DPixelShader9* g_shaders[kEffectCount];
IDirect3DDevice9* g_shaderDevice;
bool g_failed[kEffectCount];
int g_effect = 1; // 0 = off
int g_iniEffect = -1;
int g_strength = 100;
int g_autoCycle = 0;
float g_lastIniRead = -10.0f, g_lastCycle = 0.0f;
bool g_upDown, g_downDown, g_homeDown;

void ReleaseShaders()
{
    for (int i = 0; i < kEffectCount; ++i) {
        fx::SafeRelease(g_shaders[i]);
        g_failed[i] = false;
    }
    g_shaderDevice = nullptr;
}

void Select(int effect)
{
    g_effect = effect < 0 ? kEffectCount : effect > kEffectCount ? 0 : effect;
    g_placeAnchor = true;
    char text[96];
    sprintf_s(text, sizeof(text), "party_fx: %s", g_effect ? kEffects[g_effect - 1].name : "off");
    g_core->ShowToast(text, 2000);
}

float Strength() { return (g_strength > 100 ? 100 : g_strength) / 100.0f; }

IDirect3DPixelShader9* Shader(IDirect3DDevice9* dev, int i)
{
    if (dev != g_shaderDevice) { ReleaseShaders(); g_shaderDevice = dev; }
    if (!g_shaders[i] && !g_failed[i]) {
        g_shaders[i] = fx::CompilePs(g_api, dev, kShaderSource, kEffects[i].entry);
        g_failed[i] = !g_shaders[i];
    }
    return g_shaders[i];
}

void OnFrame(void* devicePointer)
{
    IDirect3DDevice9* dev = static_cast<IDirect3DDevice9*>(devicePointer);
    const float now = fx::Seconds();

    if (now - g_lastIniRead > 1.0f) {
        g_lastIniRead = now;
        const int wanted = g_core->ConfigGetInt("PartyFx", "Effect", 1);
        if (wanted != g_iniEffect) { g_iniEffect = wanted; Select(wanted); g_lastCycle = now; }
        g_strength = g_core->ConfigGetInt("PartyFx", "Strength", 100);
        g_autoCycle = g_core->ConfigGetInt("PartyFx", "AutoCycleSeconds", 0);
    }
    if (fx::KeyPressed(g_api, VK_NEXT, g_downDown)) { Select(g_effect + 1); g_lastCycle = now; }
    if (fx::KeyPressed(g_api, VK_PRIOR, g_upDown)) { Select(g_effect - 1); g_lastCycle = now; }
    if (fx::KeyPressed(g_api, VK_HOME, g_homeDown)) Select(0);
    if (fx::KeyPressed(g_api, VK_INSERT, g_insertDown)) g_placeAnchor = true;
    if (g_autoCycle > 0 && g_effect && now - g_lastCycle > g_autoCycle) {
        g_lastCycle = now;
        Select(g_effect % kEffectCount + 1);
    }
    if (!g_effect || g_strength <= 0 || kEffects[g_effect - 1].world) return;
    if (IDirect3DPixelShader9* shader = Shader(dev, g_effect - 1))
        fx::FullScreenPass(dev, g_frame, shader, now, Strength());
}

// World effects run here: after the 3D scene, under the HUD.
void OnScenePass(void* devicePointer)
{
    if (!g_effect || g_strength <= 0 || !kEffects[g_effect - 1].world) return;
    IDirect3DDevice9* dev = static_cast<IDirect3DDevice9*>(devicePointer);
    MW3NCP_Camera camera = {};
    if (!g_core->GetSceneCamera(&camera)) return;
    if (g_placeAnchor) {
        g_placeAnchor = false;
        float x = camera.forward[0], y = camera.forward[1];
        const float length = sqrtf(x * x + y * y) + 0.0001f;
        g_anchor[0] = camera.origin[0] + x / length * 220.0f;
        g_anchor[1] = camera.origin[1] + y / length * 220.0f;
        g_anchor[2] = camera.origin[2] + 40.0f;
        g_anchor[3] = camera.origin[2] - 60.0f; // eye height of a standing player
        // With map data: stop short of a wall, stand on the real floor and hang below a low ceiling.
        if (g_core->GetMapState() == 2) {
            MW3NCP_MapHit hit;
            const float ahead[3] = { x / length, y / length, 0.0f };
            const float down[3] = { 0.0f, 0.0f, -1.0f }, up[3] = { 0.0f, 0.0f, 1.0f };
            if (g_core->RaycastMap(camera.origin, ahead, 252.0f, &hit)) {
                const float reach = hit.distance > 64.0f ? hit.distance - 32.0f : hit.distance * 0.5f;
                g_anchor[0] = camera.origin[0] + ahead[0] * reach;
                g_anchor[1] = camera.origin[1] + ahead[1] * reach;
            }
            const float at[3] = { g_anchor[0], g_anchor[1], camera.origin[2] };
            if (g_core->RaycastMap(at, down, 1000.0f, &hit)) g_anchor[3] = hit.position[2];
            if (g_core->RaycastMap(at, up, 60.0f, &hit)) g_anchor[2] = hit.position[2] - 20.0f;
        }
    }
    IDirect3DTexture9* depth = static_cast<IDirect3DTexture9*>(g_core->AcquireSceneDepthTexture());
    if (!depth) return;
    float constants[5][4] = {};
    for (int i = 0; i < 3; ++i) {
        constants[0][i] = camera.origin[i];
        constants[1][i] = camera.right[i] * camera.tanHalfFovX;
        constants[2][i] = camera.up[i] * camera.tanHalfFovY;
        constants[3][i] = camera.forward[i];
    }
    memcpy(constants[4], g_anchor, sizeof(g_anchor));
    if (IDirect3DPixelShader9* shader = Shader(dev, g_effect - 1))
        fx::FullScreenPass(dev, g_worldFrame, shader, fx::Seconds(), Strength(), depth, &constants[0][0], 5);
    depth->Release();
}

void OnDeviceReset(void*)
{
    g_frame.Release();
    g_worldFrame.Release();
    ReleaseShaders();
}

} // namespace

extern "C" __declspec(dllexport) int MW3NCP_PluginInit(const MW3NCP_PluginAPI* api)
{
    if (!api || api->apiVersion < 2) return 0;
    g_api = api;
    g_core = api->GetCoreApi();
    if (!g_core || g_core->coreApiVersion < 3) {
        api->Log("[party_fx] needs NCP's Core API version 3 (device-reset callback)");
        return 0;
    }
    if (g_core->GetGameExecutable() != MW3NCP_GAME_SP) {
        api->Log("[party_fx] single player only; not starting");
        return 0;
    }
    g_core->AddFrameCallback(&OnFrame);
    g_core->AddDeviceResetCallback(&OnDeviceReset);
    g_world = g_core->RequestSceneAccess() != 0;
    g_core->RequestMapData(); // optional: places world effects against the real floor and walls
    if (g_world) g_core->AddScenePassCallback(&OnScenePass);
    g_core->ShowToast("party_fx loaded: Page Up / Page Down to change, Home to switch off", 6000);
    return 1;
}

extern "C" __declspec(dllexport) void MW3NCP_PluginShutdown(void)
{
    // Only unregister: at shutdown the device may already be gone, and the process is ending anyway.
    if (!g_core) return;
    g_core->RemoveFrameCallback(&OnFrame);
    g_core->RemoveScenePassCallback(&OnScenePass);
    g_core->RemoveDeviceResetCallback(&OnDeviceReset);
}
