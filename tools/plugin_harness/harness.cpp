// plugin_harness -- run a visual plugin without the game.
//
// Loads a plugin DLL, hands it a stand-in NCP API, runs its frame callback on a real D3D9 device over a test image,
// saves the last frame as a BMP, then checks that the device can be reset once the plugin's reset callback ran.
//
//   harness <plugin.dll> <out.bmp> [--image in.bmp] [--frames N] [--set Section.Key=value] [--notify name@frame]
//           [--turn degrees] [--d3d9 path\to\d3d9.dll]
//
// Without --image the test scene is a 3D room with a real camera and linear depth, so world-space effects work.
// --turn renders again after turning the camera and saves <out>.turned.bmp: anything anchored in the world must
// stay where it was.
//
// It covers only the API functions visual plugins use; everything else in the tables is NULL.
#include <windows.h>
#include <d3d9.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <map>
#include <string>
#include <vector>
#include "mw3ncp_plugin_api.h"
#include "mw3ncp_core_api.h"
#include "mw3ncp_ui_protocol.h"

namespace {

std::map<std::string, int> g_config;
std::vector<MW3NCP_FrameCallback> g_frames;
std::vector<MW3NCP_DeviceResetCallback> g_resets;
std::vector<MW3NCP_GscNotifyCallback> g_notifies;
std::vector<MW3NCP_FrameCallback> g_scenes;
IDirect3DTexture9* g_depthTexture;
HWND g_window;
int g_failures;

void Log(const char* text) { printf("  log: %s\n", text); }
void* GetWindow_() { return g_window; }
void SetColor(MW3NCP_ColorOverrideFn) {}
int GetExecutable() { return MW3NCP_GAME_SP; }
int ConfigGetInt(const char* section, const char* key, int fallback)
{
    auto it = g_config.find(std::string(section) + "." + key);
    return it == g_config.end() ? fallback : it->second;
}
void ShowToast(const char* text, unsigned long) { printf("  toast: %s\n", text); }
template <typename T> int Add(std::vector<T>& v, T f) { v.push_back(f); return 1; }
template <typename T> int Remove(std::vector<T>& v, T f)
{
    for (size_t i = 0; i < v.size(); ++i)
        if (v[i] == f) { v.erase(v.begin() + i); return 1; }
    return 0;
}
int AddFrame(MW3NCP_FrameCallback f) { return Add(g_frames, f); }
int RemoveFrame(MW3NCP_FrameCallback f) { return Remove(g_frames, f); }
int AddReset(MW3NCP_DeviceResetCallback f) { return Add(g_resets, f); }
int RemoveReset(MW3NCP_DeviceResetCallback f) { return Remove(g_resets, f); }
int AddNotify(MW3NCP_GscNotifyCallback f) { return Add(g_notifies, f); }
int RemoveNotify(MW3NCP_GscNotifyCallback f) { return Remove(g_notifies, f); }
int RequestSceneAccess() { return 1; }
int AddScene(MW3NCP_FrameCallback f) { return Add(g_scenes, f); }
int RemoveScene(MW3NCP_FrameCallback f) { return Remove(g_scenes, f); }

// ---- message bus, menu input ----
std::vector<std::pair<std::string, MW3NCP_PluginMessageCallback>> g_subscribers;
int Subscribe(const char* topic, MW3NCP_PluginMessageCallback f) { g_subscribers.push_back({ topic, f }); return 1; }
int Unsubscribe(const char* topic, MW3NCP_PluginMessageCallback f)
{
    for (size_t i = 0; i < g_subscribers.size(); ++i)
        if (g_subscribers[i].first == topic && g_subscribers[i].second == f) {
            g_subscribers.erase(g_subscribers.begin() + i);
            return 1;
        }
    return 0;
}
int Publish(const char* topic, const void* data, unsigned int size)
{
    const auto copy = g_subscribers;
    for (const auto& s : copy)
        if (s.first == topic || s.first == "*") s.second(topic, data, size, "harness");
    return 1;
}
MW3NCP_UiMouse g_mouse = {};
bool g_captured;
void SetUiCapture(int on) { g_captured = on != 0; }
int GetUiMouse(MW3NCP_UiMouse* out) { *out = g_mouse; return 1; }

MW3NCP_CoreAPI g_core = {};
const MW3NCP_CoreAPI* GetCore() { return &g_core; }

struct Image { int w = 1280, h = 720; std::vector<DWORD> pixels; };

bool LoadBmp(const char* path, Image& out)
{
    FILE* f = nullptr;
    if (fopen_s(&f, path, "rb") || !f) return false;
    BITMAPFILEHEADER file = {};
    BITMAPINFOHEADER info = {};
    bool ok = fread(&file, sizeof(file), 1, f) == 1 && fread(&info, sizeof(info), 1, f) == 1 && file.bfType == 0x4D42 &&
              (info.biBitCount == 24 || info.biBitCount == 32) && info.biWidth > 0 && info.biWidth <= 8192 &&
              info.biHeight != 0 && abs(info.biHeight) <= 8192;
    if (ok) {
        out.w = info.biWidth;
        out.h = abs(info.biHeight);
        out.pixels.assign(static_cast<size_t>(out.w) * out.h, 0);
        const int bytes = info.biBitCount / 8;
        std::vector<unsigned char> row((out.w * bytes + 3) & ~3);
        fseek(f, file.bfOffBits, SEEK_SET);
        for (int y = 0; ok && y < out.h; ++y) {
            ok = fread(row.data(), row.size(), 1, f) == 1;
            const int dy = info.biHeight > 0 ? out.h - 1 - y : y;
            for (int x = 0; ok && x < out.w; ++x)
                out.pixels[dy * out.w + x] = 0xFF000000u | (row[x * bytes + 2] << 16) | (row[x * bytes + 1] << 8) |
                                             row[x * bytes];
        }
    }
    fclose(f);
    return ok;
}

// ---- the test room -------------------------------------------------------------------------------------------
// Game units, Z up, player eye at 60. Ray-cast on the CPU so color and linear depth agree exactly.
MW3NCP_Camera g_camera;
std::vector<float> g_depth;
bool g_haveWorld;

void SetCamera(float yawDegrees, int w, int h)
{
    const float yaw = yawDegrees * 0.0174532925f;
    g_camera = {};
    g_camera.origin[2] = 60.0f;
    g_camera.forward[0] = cosf(yaw);
    g_camera.forward[1] = sinf(yaw);
    g_camera.right[0] = sinf(yaw);
    g_camera.right[1] = -cosf(yaw);
    g_camera.up[2] = 1.0f;
    g_camera.tanHalfFovX = 0.90f;
    g_camera.tanHalfFovY = 0.90f * h / w;
}

struct Box { float min[3], max[3]; float color[3]; };
const Box kBoxes[] = {
    { { 260, -190, 0 }, { 330, -120, 70 }, { 0.55f, 0.36f, 0.18f } },  // crate
    { { 330, 90, 0 }, { 370, 130, 220 }, { 0.50f, 0.50f, 0.55f } },    // pillar
    { { 470, -60, 0 }, { 520, 20, 45 }, { 0.30f, 0.42f, 0.25f } },     // low crate
    { { 150, 210, 0 }, { 260, 300, 100 }, { 0.45f, 0.22f, 0.20f } },   // cabinet
};

bool HitBox(const float o[3], const float d[3], const float lo[3], const float hi[3], bool inside, float& t, int& axis)
{
    float tmin = -1e9f, tmax = 1e9f;
    int minAxis = 0, maxAxis = 0;
    for (int k = 0; k < 3; ++k) {
        const float inv = fabsf(d[k]) > 1e-6f ? 1.0f / d[k] : 1e9f;
        float a = (lo[k] - o[k]) * inv, b = (hi[k] - o[k]) * inv;
        if (a > b) { const float x = a; a = b; b = x; }
        if (a > tmin) { tmin = a; minAxis = k; }
        if (b < tmax) { tmax = b; maxAxis = k; }
    }
    if (tmin > tmax || tmax <= 0.0f) return false;
    t = inside ? tmax : tmin;
    axis = inside ? maxAxis : minAxis;
    return t > 0.0f;
}

void RenderRoom(Image& img)
{
    img.pixels.assign(static_cast<size_t>(img.w) * img.h, 0);
    g_depth.assign(img.pixels.size(), 0.0f);
    const float roomLo[3] = { -400, -350, 0 }, roomHi[3] = { 700, 350, 220 };
    for (int y = 0; y < img.h; ++y)
        for (int x = 0; x < img.w; ++x) {
            const float nx = (x + 0.5f) / img.w * 2.0f - 1.0f, ny = 1.0f - (y + 0.5f) / img.h * 2.0f;
            float d[3];
            for (int k = 0; k < 3; ++k)
                d[k] = g_camera.forward[k] + g_camera.right[k] * nx * g_camera.tanHalfFovX +
                       g_camera.up[k] * ny * g_camera.tanHalfFovY;
            float t = 1e9f;
            int axis = 0, box = -1;
            HitBox(g_camera.origin, d, roomLo, roomHi, true, t, axis);
            for (int b = 0; b < static_cast<int>(sizeof(kBoxes) / sizeof(kBoxes[0])); ++b) {
                float bt; int ba;
                if (HitBox(g_camera.origin, d, kBoxes[b].min, kBoxes[b].max, false, bt, ba) && bt < t) {
                    t = bt; axis = ba; box = b;
                }
            }
            float p[3];
            for (int k = 0; k < 3; ++k) p[k] = g_camera.origin[k] + d[k] * t;
            float c[3];
            if (box >= 0) {
                memcpy(c, kBoxes[box].color, sizeof(c));
                if (static_cast<int>(floorf(p[2] / 14.0f)) & 1) for (float& v : c) v *= 0.88f;
            } else if (axis == 2 && d[2] < 0) { // floor tiles
                const bool odd = (static_cast<int>(floorf(p[0] / 50.0f)) + static_cast<int>(floorf(p[1] / 50.0f))) & 1;
                c[0] = c[1] = c[2] = odd ? 0.34f : 0.27f;
            } else if (axis == 2) { // ceiling with lamps
                const bool lamp = fabsf(fmodf(fabsf(p[0]), 200.0f) - 100.0f) < 30.0f && fabsf(p[1]) < 40.0f;
                c[0] = c[1] = c[2] = lamp ? 1.0f : 0.22f;
            } else { // walls: brickwork
                const float along = axis == 0 ? p[1] : p[0];
                const int row = static_cast<int>(floorf(p[2] / 20.0f));
                const bool mortar = fmodf(p[2], 20.0f) < 2.0f ||
                                    fmodf(fabsf(along + (row & 1) * 22.0f), 44.0f) < 2.0f;
                c[0] = mortar ? 0.25f : 0.46f; c[1] = mortar ? 0.24f : 0.35f; c[2] = mortar ? 0.23f : 0.28f;
            }
            const float light = (axis == 2 ? 1.0f : axis == 0 ? 0.85f : 0.68f) * (1.0f / (1.0f + t * t * 0.0000012f));
            int rgb[3];
            for (int k = 0; k < 3; ++k) {
                const float v = c[k] * light * 1.15f;
                rgb[k] = static_cast<int>((v > 1.0f ? 1.0f : v) * 255.0f);
            }
            g_depth[y * img.w + x] = t; // the ray has unit length along forward, so t is the linear depth
            img.pixels[y * img.w + x] = 0xFF000000u | (rgb[0] << 16) | (rgb[1] << 8) | rgb[2];
        }
}

int GetSceneCamera(MW3NCP_Camera* out)
{
    if (!g_haveWorld) return 0;
    *out = g_camera;
    return 1;
}
// The room as the "loaded map": its boxes and walls answer raycasts, with a few entities and lights.
const MW3NCP_MapEntity kEntities[] = {
    { "info_player_start_so", "", "", "", { 120, 40, 4 }, {}, 1 },
    { "script_struct", "so_claymore_loc", "", "", { 300, -40, 2 }, {}, 1 },
    { "script_struct", "so_claymore_loc", "", "", { 400, 60, 2 }, {}, 1 },
    { "info_grenade_hint", "", "", "", { 290, -150, 90 }, {}, 1 },
    { "trigger_multiple_flag_set", "", "", "", { 600, 0, 40 }, {}, 1 },
};
const MW3NCP_MapLight kLights[] = {
    { 3, { 1.0f, 0.8f, 0.4f }, { 100, 0, 200 }, {}, 250, 0, 0 },
    { 3, { 0.3f, 0.6f, 1.0f }, { 300, 0, 200 }, {}, 250, 0, 0 },
    { 2, { 1.0f, 0.3f, 0.3f }, { 500, 0, 200 }, {}, 300, 0.5f, 0.8f },
};
int RequestMap() { return 1; }
int MapState() { return g_haveWorld ? 2 : 0; }
int MapName(char* out, int size) { strncpy_s(out, size, "harness room", _TRUNCATE); return static_cast<int>(strlen(out)); }
int EntityCount() { return static_cast<int>(sizeof(kEntities) / sizeof(kEntities[0])); }
int Entity(int i, MW3NCP_MapEntity* out) { if (i < 0 || i >= EntityCount()) return 0; *out = kEntities[i]; return 1; }
int LightCount() { return static_cast<int>(sizeof(kLights) / sizeof(kLights[0])); }
int Light(int i, MW3NCP_MapLight* out) { if (i < 0 || i >= LightCount()) return 0; *out = kLights[i]; return 1; }
int Raycast(const float* origin, const float* direction, float maxDistance, MW3NCP_MapHit* out)
{
    float d[3];
    const float length = sqrtf(direction[0] * direction[0] + direction[1] * direction[1] + direction[2] * direction[2]);
    if (!g_haveWorld || !(length > 0.0f)) return 0;
    for (int k = 0; k < 3; ++k) d[k] = direction[k] / length;
    const float roomLo[3] = { -400, -350, 0 }, roomHi[3] = { 700, 350, 220 };
    float best = maxDistance, t;
    int axis = -1, a;
    bool model = false;
    if (HitBox(origin, d, roomLo, roomHi, true, t, a) && t < best) { best = t; axis = a; }
    for (const Box& box : kBoxes)
        if (HitBox(origin, d, box.min, box.max, false, t, a) && t < best) { best = t; axis = a; model = true; }
    if (axis < 0) return 0;
    *out = {};
    for (int k = 0; k < 3; ++k) out->position[k] = origin[k] + d[k] * best;
    out->normal[axis] = d[axis] > 0.0f ? -1.0f : 1.0f;
    out->distance = best;
    out->isStaticModel = model;
    return 1;
}

void* AcquireDepth()
{
    if (!g_depthTexture) return nullptr;
    g_depthTexture->AddRef();
    return g_depthTexture;
}

bool SaveBmp(const char* path, const D3DLOCKED_RECT& lr, int w, int h)
{
    FILE* f = nullptr;
    if (fopen_s(&f, path, "wb") || !f) return false;
    BITMAPFILEHEADER file = { 0x4D42, static_cast<DWORD>(54 + w * h * 4), 0, 0, 54 };
    BITMAPINFOHEADER info = { 40, w, -h, 1, 32 };
    fwrite(&file, sizeof(file), 1, f);
    fwrite(&info, sizeof(info), 1, f);
    for (int y = 0; y < h; ++y) fwrite(static_cast<const char*>(lr.pBits) + y * lr.Pitch, 4, w, f);
    fclose(f);
    return true;
}

void Check(bool ok, const char* what)
{
    printf("  %s: %s\n", ok ? "ok" : "FAIL", what);
    if (!ok) ++g_failures;
}

} // namespace

int main(int argc, char** argv)
{
    if (argc < 3) {
        printf("usage: harness <plugin.dll> <out.bmp> [--image in.bmp] [--frames N] [--set S.K=v] [--notify name@frame] [--d3d9 dll]\n");
        return 2;
    }
    const char* imagePath = nullptr;
    const char* d3d9Path = nullptr;
    int frames = 90;
    std::vector<std::pair<std::string, int>> notifies;
    std::vector<std::string> others;
    struct Ui { std::string plugin, key; int value, frame; };
    std::vector<Ui> uiSets;
    struct Click { int x, y, frame; };
    std::vector<Click> clicks;
    int openFrame = -1;
    float turn = 0.0f;
    for (int i = 3; i + 1 < argc; i += 2) {
        const std::string option = argv[i], value = argv[i + 1];
        if (option == "--image") imagePath = argv[i + 1];
        else if (option == "--d3d9") d3d9Path = argv[i + 1];
        else if (option == "--frames") frames = atoi(value.c_str());
        else if (option == "--with") others.push_back(value);
        else if (option == "--menu") openFrame = atoi(value.c_str());
        else if (option == "--ui") { // plugin.key=value@frame
            char plugin[32], key[32];
            Ui u = {};
            if (sscanf_s(value.c_str(), "%31[^.].%31[^=]=%d@%d", plugin, 32, key, 32, &u.value, &u.frame) != 4) return 2;
            u.plugin = plugin;
            u.key = key;
            uiSets.push_back(u);
        } else if (option == "--click") { // x,y@frame in back buffer pixels
            Click c = {};
            if (sscanf_s(value.c_str(), "%d,%d@%d", &c.x, &c.y, &c.frame) != 3) return 2;
            clicks.push_back(c);
        }
        else if (option == "--turn") turn = static_cast<float>(atof(value.c_str()));
        else if (option == "--set" && value.find('=') != std::string::npos)
            g_config[value.substr(0, value.find('='))] = atoi(value.c_str() + value.find('=') + 1);
        else if (option == "--notify" && value.find('@') != std::string::npos)
            notifies.push_back({ value.substr(0, value.find('@')), atoi(value.c_str() + value.find('@') + 1) });
        else { printf("unknown option %s\n", option.c_str()); return 2; }
    }

    Image image;
    if (imagePath) { if (!LoadBmp(imagePath, image)) { printf("cannot read %s\n", imagePath); return 2; } }
    else {
        g_haveWorld = true;
        SetCamera(0.0f, image.w, image.h);
        RenderRoom(image);
    }

    WNDCLASSA wc = {};
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(nullptr);
    wc.lpszClassName = "ncp_plugin_harness";
    RegisterClassA(&wc);
    g_window = CreateWindowA(wc.lpszClassName, "harness", WS_OVERLAPPEDWINDOW, 0, 0, image.w, image.h, 0, 0, wc.hInstance, 0);

    char system[MAX_PATH];
    GetSystemDirectoryA(system, MAX_PATH);
    const std::string d3d9 = d3d9Path ? d3d9Path : std::string(system) + "\\d3d9.dll";
    HMODULE lib = LoadLibraryA(d3d9.c_str());
    typedef IDirect3D9*(WINAPI * Create_t)(UINT);
    Create_t create = lib ? reinterpret_cast<Create_t>(GetProcAddress(lib, "Direct3DCreate9")) : nullptr;
    IDirect3D9* factory = create ? create(D3D_SDK_VERSION) : nullptr;
    if (!factory) { printf("no Direct3D9 from %s\n", d3d9.c_str()); return 2; }

    D3DPRESENT_PARAMETERS pp = {};
    pp.Windowed = TRUE;
    pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    pp.BackBufferWidth = image.w;
    pp.BackBufferHeight = image.h;
    pp.BackBufferFormat = D3DFMT_X8R8G8B8;
    pp.hDeviceWindow = g_window;
    IDirect3DDevice9* device = nullptr;
    HRESULT hr = factory->CreateDevice(0, D3DDEVTYPE_HAL, g_window, D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp, &device);
    if (FAILED(hr)) { printf("CreateDevice failed 0x%08lX\n", static_cast<unsigned long>(hr)); return 2; }

    g_core.coreApiVersion = MW3NCP_CORE_API_VERSION;
    g_core.structSize = sizeof(g_core);
    g_core.GetGameExecutable = &GetExecutable;
    g_core.ConfigGetInt = &ConfigGetInt;
    g_core.ShowToast = &ShowToast;
    g_core.AddFrameCallback = &AddFrame;
    g_core.RemoveFrameCallback = &RemoveFrame;
    g_core.AddGscNotifyCallback = &AddNotify;
    g_core.RemoveGscNotifyCallback = &RemoveNotify;
    g_core.AddDeviceResetCallback = &AddReset;
    g_core.RemoveDeviceResetCallback = &RemoveReset;
    g_core.RequestSceneAccess = &RequestSceneAccess;
    g_core.AddScenePassCallback = &AddScene;
    g_core.RemoveScenePassCallback = &RemoveScene;
    g_core.GetSceneCamera = &GetSceneCamera;
    g_core.AcquireSceneDepthTexture = &AcquireDepth;
    g_core.RequestMapData = &RequestMap;
    g_core.GetMapState = &MapState;
    g_core.GetMapName = &MapName;
    g_core.GetMapEntityCount = &EntityCount;
    g_core.GetMapEntity = &Entity;
    g_core.GetMapLightCount = &LightCount;
    g_core.GetMapLight = &Light;
    g_core.RaycastMap = &Raycast;
    g_core.PluginMessageSubscribe = &Subscribe;
    g_core.PluginMessageUnsubscribe = &Unsubscribe;
    g_core.PluginMessagePublish = &Publish;
    g_core.SetUiCapture = &SetUiCapture;
    g_core.GetUiMouse = &GetUiMouse;
    g_mouse = { -1, -1, image.w, image.h, 0, 0, 0 };
    MW3NCP_PluginAPI api = {};
    api.apiVersion = MW3NCP_PLUGIN_API_VERSION;
    api.Log = &Log;
    api.GetGameWindow = &GetWindow_;
    api.SetTextGlyphColorOverride = &SetColor;
    api.GetCoreApi = &GetCore;

    HMODULE plugin = LoadLibraryA(argv[1]);
    if (!plugin) { printf("cannot load %s (%lu)\n", argv[1], GetLastError()); return 2; }
    auto init = reinterpret_cast<MW3NCP_PluginInitFn>(GetProcAddress(plugin, "MW3NCP_PluginInit"));
    Check(init && init(&api) == 1, "the plugin accepted the API");
    std::vector<HMODULE> loaded = { plugin };
    for (const std::string& path : others) {
        HMODULE other = LoadLibraryA(path.c_str());
        auto otherInit = other ? reinterpret_cast<MW3NCP_PluginInitFn>(GetProcAddress(other, "MW3NCP_PluginInit"))
                               : nullptr;
        Check(otherInit && otherInit(&api) == 1, "a second plugin accepted the API");
        if (other) loaded.push_back(other);
    }

    IDirect3DSurface9* source = nullptr;
    device->CreateOffscreenPlainSurface(image.w, image.h, D3DFMT_X8R8G8B8, D3DPOOL_SYSTEMMEM, &source, nullptr);
    D3DLOCKED_RECT lr = {};
    auto upload = [&]() {
        source->LockRect(&lr, nullptr, 0);
        for (int y = 0; y < image.h; ++y)
            memcpy(static_cast<char*>(lr.pBits) + y * lr.Pitch, &image.pixels[y * image.w], image.w * 4);
        source->UnlockRect();
        if (!g_haveWorld) return;
        // managed pool, so it survives the reset test like the game's depth would be rebuilt by the game
        if (!g_depthTexture)
            device->CreateTexture(image.w, image.h, 1, 0, D3DFMT_R32F, D3DPOOL_MANAGED, &g_depthTexture, nullptr);
        D3DLOCKED_RECT d = {};
        if (g_depthTexture && SUCCEEDED(g_depthTexture->LockRect(0, &d, nullptr, 0))) {
            for (int y = 0; y < image.h; ++y)
                memcpy(static_cast<char*>(d.pBits) + y * d.Pitch, &g_depth[y * image.w], image.w * 4);
            g_depthTexture->UnlockRect(0);
        }
    };
    upload();

    auto render = [&](int count) {
        for (int n = 0; n < count; ++n) {
            for (const auto& notify : notifies)
                if (notify.second == n)
                    for (auto f : g_notifies) f(notify.first.c_str(), 0);
            if (openFrame == n) { const int on = 1; Publish(MW3NCP_UI_OPEN, &on, sizeof(on)); }
            for (const Ui& u : uiSets)
                if (u.frame == n) {
                    MW3NCP_UiSet set = {};
                    strncpy_s(set.plugin, u.plugin.c_str(), _TRUNCATE);
                    strncpy_s(set.key, u.key.c_str(), _TRUNCATE);
                    set.value = u.value;
                    Publish(MW3NCP_UI_SET, &set, sizeof(set));
                }
            for (const Click& c : clicks) { // held for two frames
                if (c.frame == n) { g_mouse.x = c.x; g_mouse.y = c.y; g_mouse.leftDown = 1; }
                if (c.frame + 2 == n) g_mouse.leftDown = 0;
            }
            IDirect3DSurface9* back = nullptr;
            device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &back);
            device->UpdateSurface(source, nullptr, back, nullptr);
            back->Release();
            device->BeginScene();
            for (auto f : g_scenes) f(device); // after the "3D scene", before the "HUD"
            for (auto f : g_frames) f(device);
            device->EndScene();
            Sleep(16);
        }
    };
    render(frames);

    auto save = [&](const std::string& path) {
        IDirect3DSurface9 *back = nullptr, *readback = nullptr;
        device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &back);
        device->CreateOffscreenPlainSurface(image.w, image.h, D3DFMT_X8R8G8B8, D3DPOOL_SYSTEMMEM, &readback, nullptr);
        D3DLOCKED_RECT out = {};
        const bool ok = SUCCEEDED(device->GetRenderTargetData(back, readback)) &&
                        SUCCEEDED(readback->LockRect(&out, nullptr, D3DLOCK_READONLY)) &&
                        SaveBmp(path.c_str(), out, image.w, image.h);
        if (ok) readback->UnlockRect();
        readback->Release();
        back->Release();
        return ok;
    };
    Check(save(argv[2]), "saved the last frame");
    if (turn != 0.0f && g_haveWorld) {
        SetCamera(turn, image.w, image.h);
        RenderRoom(image);
        upload();
        render(20);
        Check(save(std::string(argv[2]) + ".turned.bmp"), "saved the frame after turning the camera");
    }

    // A video-mode change: with the plugin's resources released, Reset must succeed and drawing must carry on.
    for (auto f : g_resets) f(device);
    pp.BackBufferWidth = image.w;
    pp.BackBufferHeight = image.h;
    hr = device->Reset(&pp);
    printf("  Reset -> 0x%08lX\n", static_cast<unsigned long>(hr));
    Check(SUCCEEDED(hr), "the device reset after the plugin released its resources");
    if (SUCCEEDED(hr)) render(5);

    for (HMODULE m : loaded) {
        auto shutdown = reinterpret_cast<MW3NCP_PluginShutdownFn>(GetProcAddress(m, "MW3NCP_PluginShutdown"));
        if (shutdown) shutdown();
    }
    Check(!g_captured && g_subscribers.empty(), "input capture released and subscriptions removed");
    Check(g_frames.empty() && g_resets.empty() && g_notifies.empty() && g_scenes.empty(),
          "shutdown removed every callback");
    printf("%s\n", g_failures ? "HARNESS FAILED" : "harness passed");
    return g_failures ? 1 : 0;
}
