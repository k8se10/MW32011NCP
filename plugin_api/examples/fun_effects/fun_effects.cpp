// fun_effects -- screen effects, effects anchored in the world, celebrations and a map viewer, in one plugin.
//
// Everything is off until you switch it on: in the plugin menu (plugin_menu.dll, F8) or in fun_effects.ini next to
// this DLL, which is re-read while the game runs. Effects stack: Acid plus One too many is its own thing.
// Nothing here flashes: brightness changes stay gentle and slower than 2 Hz.
#include <math.h>
#include "fx_common.h"
#include "plugin_ini.h"
#include "mw3ncp_ui_protocol.h"
#include "shaders.h"
#include "celebrate.h"
#include "map_view.h"

namespace {

const MW3NCP_PluginAPI* g_api;
const MW3NCP_CoreAPI* g_core;
fx::Ini g_ini;

// One entry per shader, in kEffects order: the INI key, also the menu key.
const char* const kKeys[] = { "Acid", "Kaleidoscope", "Synthwave", "Vhs", "Disco", "Drunk", "Hyperspace",
                              "Thermal", "DigitalRain", "Comic", "DiscoBall", "Sonar", "DanceFloor", "AcidWorld",
                              "CodeWalls" };
static_assert(sizeof(kKeys) / sizeof(kKeys[0]) == kEffectCount, "one key per effect");

bool g_on[kEffectCount];
int g_strength = 100;
fx::Frame g_screenFrame, g_worldFrame;
IDirect3DTexture9* g_history[kEffectCount]; // only for the shaders that trail
IDirect3DPixelShader9* g_shaders[kEffectCount];
IDirect3DDevice9* g_shaderDevice;
bool g_failed[kEffectCount];
bool g_placeAnchor = true;
float g_anchor[4];
float g_lastIniCheck = -10.0f;

const char kDefaults[] =
    "; fun_effects settings. 0 = off, 1 = on. Edits apply while the game runs; the plugin menu writes here too.\n"
    "[Screen]\nAcid=0\nKaleidoscope=0\nSynthwave=0\nVhs=0\nDisco=0\nDrunk=0\nHyperspace=0\nThermal=0\n"
    "DigitalRain=0\nComic=0\n; 0 to 100, used by every effect\nStrength=100\n\n"
    "[World]\nDiscoBall=0\nSonar=0\nDanceFloor=0\nAcidWorld=0\nCodeWalls=0\n\n"
    "[Party]\nConfettiOnKill=0\nFireworksOnWave=0\nRainbowText=0\n\n"
    "[Map]\nShowEntities=0\nShowLights=0\nShowAimPoint=0\n";

const char* SectionOf(int i) { return kEffects[i].world ? "World" : "Screen"; }

void WantMapData()
{
    bool world = false;
    for (int i = 0; i < kEffectCount; ++i) world |= g_on[i] && kEffects[i].world;
    if (world || celebrate::g_confetti || mapview::g_entities || mapview::g_lights || mapview::g_aim)
        g_core->RequestMapData();
}

void Load()
{
    for (int i = 0; i < kEffectCount; ++i) g_on[i] = g_ini.Get(SectionOf(i), kKeys[i], 0) != 0;
    const int strength = g_ini.Get("Screen", "Strength", 100);
    g_strength = strength < 0 ? 0 : strength > 100 ? 100 : strength;
    celebrate::g_confetti = g_ini.Get("Party", "ConfettiOnKill", 0) != 0;
    celebrate::g_fireworks = g_ini.Get("Party", "FireworksOnWave", 0) != 0;
    celebrate::g_rainbow = g_ini.Get("Party", "RainbowText", 0) != 0;
    mapview::g_entities = g_ini.Get("Map", "ShowEntities", 0) != 0;
    mapview::g_lights = g_ini.Get("Map", "ShowLights", 0) != 0;
    mapview::g_aim = g_ini.Get("Map", "ShowAimPoint", 0) != 0;
    WantMapData();
}

void ReleaseShaders()
{
    for (int i = 0; i < kEffectCount; ++i) {
        fx::SafeRelease(g_shaders[i]);
        g_failed[i] = false;
    }
    g_shaderDevice = nullptr;
}

IDirect3DPixelShader9* Shader(IDirect3DDevice9* dev, int i)
{
    if (dev != g_shaderDevice) { ReleaseShaders(); g_shaderDevice = dev; }
    if (!g_shaders[i] && !g_failed[i]) {
        g_shaders[i] = fx::CompilePs(g_api, dev, kShaderSource, kEffects[i].entry);
        g_failed[i] = !g_shaders[i];
    }
    return g_shaders[i];
}

void DrawScreenEffects(IDirect3DDevice9* dev)
{
    const float now = fx::Seconds();
    for (int i = 0; i < kEffectCount; ++i) {
        if (kEffects[i].world) continue;
        if (!g_on[i]) { fx::SafeRelease(g_history[i]); continue; }
        const bool trails = !strcmp(kEffects[i].entry, "Acid") || !strcmp(kEffects[i].entry, "Drunk");
        if (g_strength <= 0) continue;
        if (IDirect3DPixelShader9* shader = Shader(dev, i))
            fx::FullScreenPass(dev, g_screenFrame, shader, now, g_strength / 100.0f, nullptr, nullptr, 0,
                               trails ? &g_history[i] : nullptr);
    }
}

void PlaceAnchor(const MW3NCP_Camera& camera)
{
    float x = camera.forward[0], y = camera.forward[1];
    const float length = sqrtf(x * x + y * y) + 0.0001f;
    g_anchor[0] = camera.origin[0] + x / length * 220.0f;
    g_anchor[1] = camera.origin[1] + y / length * 220.0f;
    g_anchor[2] = camera.origin[2] + 40.0f;
    g_anchor[3] = camera.origin[2] - 60.0f; // eye height of a standing player
    if (g_core->GetMapState() != 2) return;
    // With map data: stop short of a wall, stand on the real floor and hang below a low ceiling.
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

void DrawWorldEffects(IDirect3DDevice9* dev)
{
    bool any = false;
    for (int i = 0; i < kEffectCount; ++i) any |= g_on[i] && kEffects[i].world;
    if (!any || g_strength <= 0) return;
    MW3NCP_Camera camera = {};
    if (!g_core->GetSceneCamera(&camera)) return;
    if (g_placeAnchor) {
        g_placeAnchor = false;
        PlaceAnchor(camera);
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
    for (int i = 0; i < kEffectCount; ++i) {
        if (!g_on[i] || !kEffects[i].world) continue;
        if (IDirect3DPixelShader9* shader = Shader(dev, i))
            fx::FullScreenPass(dev, g_worldFrame, shader, fx::Seconds(), g_strength / 100.0f, depth,
                               &constants[0][0], 5);
    }
    depth->Release();
}

void OnScenePass(void* device)
{
    IDirect3DDevice9* dev = static_cast<IDirect3DDevice9*>(device);
    DrawWorldEffects(dev);
    celebrate::OnScenePass(device);
    mapview::OnScenePass(device);
}

void OnFrame(void* device)
{
    const float now = fx::Seconds();
    if (now - g_lastIniCheck > 0.5f) {
        g_lastIniCheck = now;
        if (g_ini.Changed()) Load();
    }
    DrawScreenEffects(static_cast<IDirect3DDevice9*>(device));
    celebrate::OnFrame(device);
}

void OnDeviceReset(void*)
{
    g_screenFrame.Release();
    g_worldFrame.Release();
    for (IDirect3DTexture9*& t : g_history) fx::SafeRelease(t);
    ReleaseShaders();
    celebrate::Reset();
    mapview::Reset();
}

// ---- the plugin menu -----------------------------------------------------------------------------------------------

void Add(MW3NCP_UiSection& s, const char* key, const char* label, int type, int value, int maximum = 1, int step = 1)
{
    if (s.count >= MW3NCP_UI_MAX_ITEMS) return;
    MW3NCP_UiItem& item = s.items[s.count++];
    strcpy_s(item.key, key);
    strcpy_s(item.label, label);
    item.type = type;
    item.value = value;
    item.maximum = maximum;
    item.step = step;
}

void Publish(const char* title, void (*fill)(MW3NCP_UiSection&))
{
    MW3NCP_UiSection section = {};
    strcpy_s(section.plugin, "fun_effects");
    strcpy_s(section.title, title);
    fill(section);
    g_core->PluginMessagePublish(MW3NCP_UI_SECTION, &section, sizeof(section));
}

void OnQuery(const char*, const void*, unsigned int, const char*)
{
    Publish("Screen effects", [](MW3NCP_UiSection& s) {
        for (int i = 0; i < kEffectCount; ++i)
            if (!kEffects[i].world) Add(s, kKeys[i], kEffects[i].name, MW3NCP_UI_TOGGLE, g_on[i]);
        Add(s, "Strength", "Strength", MW3NCP_UI_SLIDER, g_strength, 100, 5);
    });
    Publish("World effects", [](MW3NCP_UiSection& s) {
        for (int i = 0; i < kEffectCount; ++i)
            if (kEffects[i].world) Add(s, kKeys[i], kEffects[i].name, MW3NCP_UI_TOGGLE, g_on[i]);
        Add(s, "PlaceHere", "Place where I am looking", MW3NCP_UI_BUTTON, 0);
    });
    Publish("Celebrations", [](MW3NCP_UiSection& s) {
        Add(s, "ConfettiOnKill", "Confetti on kills", MW3NCP_UI_TOGGLE, celebrate::g_confetti);
        Add(s, "FireworksOnWave", "Fireworks on new waves", MW3NCP_UI_TOGGLE, celebrate::g_fireworks);
        Add(s, "RainbowText", "Rainbow mod text while celebrating", MW3NCP_UI_TOGGLE, celebrate::g_rainbow);
        Add(s, "TestParty", "Test burst", MW3NCP_UI_BUTTON, 0);
    });
    Publish("Map view", [](MW3NCP_UiSection& s) {
        Add(s, "ShowEntities", "Entities (crosses)", MW3NCP_UI_TOGGLE, mapview::g_entities);
        Add(s, "ShowLights", "Lights (diamonds)", MW3NCP_UI_TOGGLE, mapview::g_lights);
        Add(s, "ShowAimPoint", "Ring where I am aiming", MW3NCP_UI_TOGGLE, mapview::g_aim);
        Add(s, "Report", "Report map and aim coordinates", MW3NCP_UI_BUTTON, 0);
    });
}

void OnSet(const char*, const void* data, unsigned int size, const char*)
{
    if (size != sizeof(MW3NCP_UiSet)) return;
    MW3NCP_UiSet set = *static_cast<const MW3NCP_UiSet*>(data);
    set.plugin[sizeof(set.plugin) - 1] = 0;
    set.key[sizeof(set.key) - 1] = 0;
    if (strcmp(set.plugin, "fun_effects")) return;
    if (!strcmp(set.key, "PlaceHere")) { g_placeAnchor = true; return; }
    if (!strcmp(set.key, "TestParty")) { celebrate::Test(); return; }
    if (!strcmp(set.key, "Report")) { mapview::g_report = true; g_core->RequestMapData(); return; }
    const char* section = !strcmp(set.key, "Strength") ? "Screen"
                          : !strncmp(set.key, "Show", 4) ? "Map" : "Party";
    for (int i = 0; i < kEffectCount; ++i)
        if (!strcmp(set.key, kKeys[i])) {
            section = SectionOf(i);
            if (kEffects[i].world && set.value) g_placeAnchor = true;
        }
    g_ini.Set(section, set.key, set.value);
    Load();
}

} // namespace

extern "C" __declspec(dllexport) int MW3NCP_PluginInit(const MW3NCP_PluginAPI* api)
{
    if (!api || api->apiVersion < 2) return 0;
    g_api = api;
    g_core = api->GetCoreApi();
    if (!g_core || g_core->coreApiVersion < 3) {
        api->Log("[fun_effects] needs NCP's Core API version 3");
        return 0;
    }
    if (g_core->GetGameExecutable() != MW3NCP_GAME_SP) {
        api->Log("[fun_effects] single player only; not starting");
        return 0;
    }
    celebrate::g_api = mapview::g_api = api;
    celebrate::g_core = mapview::g_core = g_core;
    g_ini.Open("fun_effects", kDefaults);
    g_core->RequestSceneAccess();
    Load();
    g_core->AddFrameCallback(&OnFrame);
    g_core->AddScenePassCallback(&OnScenePass);
    g_core->AddDeviceResetCallback(&OnDeviceReset);
    g_core->AddGscNotifyCallback(&celebrate::OnNotify);
    g_core->PluginMessageSubscribe(MW3NCP_UI_QUERY, &OnQuery);
    g_core->PluginMessageSubscribe(MW3NCP_UI_SET, &OnSet);
    return 1;
}

extern "C" __declspec(dllexport) void MW3NCP_PluginShutdown(void)
{
    // Only unregister: at shutdown the device may already be gone, and the process is ending anyway.
    if (!g_core) return;
    g_core->RemoveFrameCallback(&OnFrame);
    g_core->RemoveScenePassCallback(&OnScenePass);
    g_core->RemoveDeviceResetCallback(&OnDeviceReset);
    g_core->RemoveGscNotifyCallback(&celebrate::OnNotify);
    g_core->PluginMessageUnsubscribe(MW3NCP_UI_QUERY, &OnQuery);
    g_core->PluginMessageUnsubscribe(MW3NCP_UI_SET, &OnSet);
}
