// kill_party -- confetti on every death, fireworks when a Survival wave starts, rainbow mod text while it lasts.
//
// Two layers. In the world: paper that bursts in front of you, falls, stays lying on the floor and is hidden behind
// walls, and fireworks that hang where they went off. On screen: two confetti cannons in the bottom corners.
// Runs next to party_fx. End fires a test burst.
#include <math.h>
#include <stdlib.h>
#include "fx_common.h"

namespace {

const MW3NCP_PluginAPI* g_api;
const MW3NCP_CoreAPI* g_core;
fx::Frame g_frame;

struct Particle { float x, y, vx, vy, spin, angle, size, life, maxLife; DWORD color; bool spark; };
struct Vertex { float x, y, z, rhw; DWORD color; };

constexpr int kMaxParticles = 3000;
Particle g_particles[kMaxParticles];
int g_next;
Vertex g_vertices[kMaxParticles * 6];

volatile LONG g_pendingBursts, g_pendingWaves;
float g_lastFrame, g_partyUntil, g_nextFirework;
int g_fireworksLeft;
bool g_endDown;

// World-space particles: positions in game units, tested against the scene depth so geometry hides them.
struct WorldParticle { float p[3], v[3], floor, spin, angle, tilt, size, life, maxLife; DWORD color; bool spark; };
struct WorldVertex { float x, y, z, rhw; DWORD color; float u, v, depth, pad; };
constexpr int kMaxWorld = 2500;
WorldParticle g_world[kMaxWorld];
int g_worldNext;
WorldVertex g_worldVertices[kMaxWorld * 6];
fx::Frame g_sceneFrame;
IDirect3DPixelShader9* g_clipShader;
IDirect3DDevice9* g_clipDevice;
volatile LONG g_worldConfetti, g_worldFireworks;
float g_lastScene;

// Keeps a pixel only where the particle is closer than the surface behind it.
const char kClipSource[] = R"HLSL(
sampler2D DepthMap : register(s0);
float4 main(float4 color : COLOR0, float2 uv : TEXCOORD0, float2 z : TEXCOORD1) : COLOR
{
    float d = tex2D(DepthMap, uv).r;
    clip((d <= 0.0 || d > 60000.0) ? 1.0 : d - z.x);
    return color;
}
)HLSL";

float Random(float low, float high) { return low + (high - low) * (rand() / static_cast<float>(RAND_MAX)); }

DWORD Hue(float h)
{
    const float r = 0.5f + 0.5f * cosf(6.2831853f * h);
    const float g = 0.5f + 0.5f * cosf(6.2831853f * (h + 0.33f));
    const float b = 0.5f + 0.5f * cosf(6.2831853f * (h + 0.67f));
    return 0xFF000000u | (static_cast<DWORD>(r * 255) << 16) | (static_cast<DWORD>(g * 255) << 8) |
           static_cast<DWORD>(b * 255);
}

void Spawn(const Particle& p)
{
    g_particles[g_next] = p;
    g_next = (g_next + 1) % kMaxParticles;
}

// Two confetti cannons in the bottom corners.
void Confetti(float w, float h)
{
    const float unit = h / 1080.0f;
    for (int side = 0; side < 2; ++side) {
        for (int i = 0; i < 90; ++i) {
            Particle p = {};
            p.x = side ? w : 0.0f;
            p.y = h * 0.92f;
            p.vx = (side ? -1.0f : 1.0f) * Random(150, 950) * unit;
            p.vy = -Random(550, 1350) * unit;
            p.spin = Random(-12, 12);
            p.angle = Random(0, 6.28f);
            p.size = Random(6, 13) * unit;
            p.life = p.maxLife = Random(1.8f, 3.2f);
            p.color = Hue(Random(0, 1));
            Spawn(p);
        }
    }
}

void SpawnWorld(const WorldParticle& p)
{
    g_world[g_worldNext] = p;
    g_worldNext = (g_worldNext + 1) % kMaxWorld;
}

// A burst of paper (or a firework) at a point ahead of the player.
void WorldBurst(const MW3NCP_Camera& c, bool firework)
{
    float fx_ = c.forward[0], fy = c.forward[1];
    const float len = sqrtf(fx_ * fx_ + fy * fy) + 0.0001f;
    fx_ /= len;
    fy /= len;
    const float ahead = firework ? Random(230, 420) : Random(110, 190);
    const float side = Random(firework ? -160.0f : -50.0f, firework ? 160.0f : 50.0f);
    const float at[3] = { c.origin[0] + fx_ * ahead + fy * side, c.origin[1] + fy * ahead - fx_ * side,
                          c.origin[2] + (firework ? Random(30, 100) : -20.0f) };
    const float hue = Random(0, 1);
    float floorZ = c.origin[2] - 60.0f; // a standing player's eye height, unless the map says otherwise
    MW3NCP_MapHit ground;
    const float down[3] = { 0.0f, 0.0f, -1.0f };
    if (!firework && g_core->GetMapState() == 2 && g_core->RaycastMap(at, down, 2000.0f, &ground))
        floorZ = ground.position[2];
    for (int i = 0; i < (firework ? 140 : 160); ++i) {
        WorldParticle p = {};
        memcpy(p.p, at, sizeof(at));
        const float a = Random(0, 6.2831853f);
        if (firework) {
            const float z = Random(-1, 1), r = sqrtf(1 - z * z), speed = Random(150, 190);
            p.v[0] = cosf(a) * r * speed;
            p.v[1] = sinf(a) * r * speed;
            p.v[2] = z * speed;
            p.color = Hue(hue + Random(-0.07f, 0.07f));
            p.size = 2.2f;
            p.life = p.maxLife = Random(0.9f, 1.7f);
            p.spark = true;
        } else {
            const float out = Random(20, 130);
            p.v[0] = cosf(a) * out;
            p.v[1] = sinf(a) * out;
            p.v[2] = Random(80, 250);
            p.color = Hue(Random(0, 1));
            p.size = Random(1.8f, 3.2f);
            p.life = p.maxLife = Random(4.0f, 7.0f);
        }
        p.floor = floorZ;
        p.spin = Random(-9, 9);
        p.angle = Random(0, 6.28f);
        p.tilt = Random(0, 6.28f);
        SpawnWorld(p);
    }
}

void OnScenePass(void* devicePointer)
{
    IDirect3DDevice9* dev = static_cast<IDirect3DDevice9*>(devicePointer);
    MW3NCP_Camera cam = {};
    if (!g_core->GetSceneCamera(&cam)) return;
    for (LONG n = InterlockedExchange(&g_worldConfetti, 0); n > 0; --n) WorldBurst(cam, false);
    for (LONG n = InterlockedExchange(&g_worldFireworks, 0); n > 0; --n) WorldBurst(cam, true);

    IDirect3DSurface9* target = nullptr;
    if (FAILED(dev->GetRenderTarget(0, &target))) return;
    const bool ready = g_sceneFrame.Ensure(dev, target, false);
    target->Release();
    if (!ready) return;
    const float w = static_cast<float>(g_sceneFrame.width), h = static_cast<float>(g_sceneFrame.height);

    const float now = fx::Seconds();
    float dt = now - g_lastScene;
    g_lastScene = now;
    if (dt < 0.0f || dt > 0.05f) dt = 0.05f;

    int count = 0;
    for (WorldParticle& p : g_world) {
        if (p.life <= 0.0f) continue;
        p.life -= dt;
        const bool resting = !p.spark && p.p[2] <= p.floor + 0.3f && p.v[2] <= 0.0f;
        if (!resting) {
            const float drag = 1.0f - (p.spark ? 1.6f : 1.4f) * dt;
            p.v[2] -= (p.spark ? 60.0f : 260.0f) * dt;
            for (int k = 0; k < 3; ++k) {
                p.v[k] *= drag;
                p.p[k] += p.v[k] * dt;
            }
            p.angle += p.spin * dt;
            p.tilt += p.spin * 0.6f * dt;
            if (!p.spark && p.p[2] < p.floor + 0.3f) p.p[2] = p.floor + 0.3f;
        }
        // the piece's two half axes in world units
        float a[3], b[3];
        if (p.spark) {
            for (int k = 0; k < 3; ++k) a[k] = p.v[k] * 0.06f;
            const float view[3] = { p.p[0] - cam.origin[0], p.p[1] - cam.origin[1], p.p[2] - cam.origin[2] };
            b[0] = a[1] * view[2] - a[2] * view[1];
            b[1] = a[2] * view[0] - a[0] * view[2];
            b[2] = a[0] * view[1] - a[1] * view[0];
            const float len = sqrtf(b[0] * b[0] + b[1] * b[1] + b[2] * b[2]) + 0.001f;
            for (float& v : b) v *= p.size * 0.5f / len;
        } else {
            const float tilt = resting ? 0.0f : p.tilt; // lies flat once it lands
            const float ca = cosf(p.angle), sa = sinf(p.angle);
            a[0] = ca * p.size; a[1] = sa * p.size; a[2] = 0.0f;
            b[0] = -sa * p.size * 0.6f * cosf(tilt); b[1] = ca * p.size * 0.6f * cosf(tilt);
            b[2] = sinf(tilt) * p.size * 0.6f;
        }
        const float fade = p.life / p.maxLife;
        const DWORD alpha = static_cast<DWORD>(255.0f * (fade > 0.2f ? 1.0f : fade < 0.0f ? 0.0f : fade / 0.2f));
        const DWORD color = (p.color & 0x00FFFFFFu) | (alpha << 24);
        WorldVertex q[4];
        bool visible = true;
        for (int corner = 0; corner < 4 && visible; ++corner) {
            const float sx = (corner & 1) ? 1.0f : -1.0f, sy = (corner & 2) ? 1.0f : -1.0f;
            float rel[3];
            for (int k = 0; k < 3; ++k) rel[k] = p.p[k] + a[k] * sx + b[k] * sy - cam.origin[k];
            float depth = 0, right = 0, up = 0;
            for (int k = 0; k < 3; ++k) {
                depth += rel[k] * cam.forward[k];
                right += rel[k] * cam.right[k];
                up += rel[k] * cam.up[k];
            }
            if (depth < 12.0f) { visible = false; break; }
            const float u = 0.5f + 0.5f * right / (depth * cam.tanHalfFovX);
            const float v = 0.5f - 0.5f * up / (depth * cam.tanHalfFovY);
            q[corner] = { u * w - 0.5f, v * h - 0.5f, 0.0f, 1.0f, color, u, v, depth, 0.0f };
        }
        if (!visible) continue;
        WorldVertex* out = g_worldVertices + count * 6;
        out[0] = q[0]; out[1] = q[1]; out[2] = q[2]; out[3] = q[2]; out[4] = q[1]; out[5] = q[3];
        ++count;
    }
    if (!count) return;

    IDirect3DTexture9* depth = static_cast<IDirect3DTexture9*>(g_core->AcquireSceneDepthTexture());
    if (!depth) return;
    if (dev != g_clipDevice) { fx::SafeRelease(g_clipShader); g_clipDevice = dev; }
    if (!g_clipShader) g_clipShader = fx::CompilePs(g_api, dev, kClipSource, "main");
    if (g_clipShader) {
        g_sceneFrame.state->Capture();
        fx::Set2DStates(dev, g_sceneFrame.width, g_sceneFrame.height, true);
        dev->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_POINT);
        dev->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
        dev->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
        dev->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
        dev->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
        dev->SetSamplerState(0, D3DSAMP_SRGBTEXTURE, FALSE);
        dev->SetTexture(0, depth);
        dev->SetPixelShader(g_clipShader);
        dev->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX2);
        dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, count * 2, g_worldVertices, sizeof(WorldVertex));
        dev->SetTexture(0, nullptr);
        g_sceneFrame.state->Apply();
    }
    depth->Release();
}

unsigned long Rainbow(unsigned long original)
{
    const DWORD c = Hue(fx::Seconds() * 0.6f);
    return (original & 0xFF000000u) | (c & 0x00FFFFFFu);
}

void OnNotify(const char* name, unsigned int)
{
    // Called thousands of times a minute: reject on the first letter before comparing.
    if (name[0] == 'd' && !strcmp(name, "death")) InterlockedIncrement(&g_pendingBursts);
    else if (name[0] == 'w' && !strcmp(name, "wave_started")) InterlockedIncrement(&g_pendingWaves);
}

void OnFrame(void* devicePointer)
{
    IDirect3DDevice9* dev = static_cast<IDirect3DDevice9*>(devicePointer);
    IDirect3DSurface9* target = nullptr;
    if (FAILED(dev->GetRenderTarget(0, &target))) return;
    const bool ready = g_frame.Ensure(dev, target, false);
    target->Release();
    if (!ready) return;

    const float w = static_cast<float>(g_frame.width), h = static_cast<float>(g_frame.height);
    const float unit = h / 1080.0f;
    const float now = fx::Seconds();
    float dt = now - g_lastFrame;
    g_lastFrame = now;
    if (dt < 0.0f || dt > 0.05f) dt = 0.05f;

    static float s_lastBurst = -10.0f;
    const bool test = fx::KeyPressed(g_api, VK_END, g_endDown);
    if ((InterlockedExchange(&g_pendingBursts, 0) > 0 && now - s_lastBurst > 0.6f) || test) {
        s_lastBurst = now;
        Confetti(w, h);
        InterlockedIncrement(&g_worldConfetti);
        g_partyUntil = now + 2.5f;
    }
    if (InterlockedExchange(&g_pendingWaves, 0) > 0 || test) {
        g_fireworksLeft = 7;
        g_nextFirework = now;
        g_partyUntil = now + 5.0f;
    }
    if (g_fireworksLeft > 0 && now >= g_nextFirework) {
        InterlockedIncrement(&g_worldFireworks);
        --g_fireworksLeft;
        g_nextFirework = now + 0.35f;
    }
    // Only on a change, so another plugin's color override is left alone outside a celebration.
    static bool s_rainbow = false;
    if ((now < g_partyUntil) != s_rainbow) {
        s_rainbow = !s_rainbow;
        g_api->SetTextGlyphColorOverride(s_rainbow ? &Rainbow : nullptr);
    }

    int count = 0;
    for (Particle& p : g_particles) {
        if (p.life <= 0.0f) continue;
        p.life -= dt;
        p.vy += (p.spark ? 260.0f : 900.0f) * unit * dt;
        const float drag = 1.0f - (p.spark ? 1.8f : 1.1f) * dt;
        p.vx *= drag;
        p.vy *= drag;
        p.x += p.vx * dt;
        p.y += p.vy * dt;
        p.angle += p.spin * dt;
        const float fade = p.life / p.maxLife;
        const DWORD alpha = static_cast<DWORD>(255.0f * (fade > 0.35f ? 1.0f : fade < 0.0f ? 0.0f : fade / 0.35f));
        const DWORD color = (p.color & 0x00FFFFFFu) | (alpha << 24);
        float ax, ay, bx, by;
        if (p.spark) { // a streak along the direction of travel
            ax = p.vx * 0.045f;
            ay = p.vy * 0.045f;
            const float len = sqrtf(ax * ax + ay * ay) + 0.001f;
            bx = -ay / len * p.size * 0.5f;
            by = ax / len * p.size * 0.5f;
        } else { // a tumbling paper rectangle
            const float c = cosf(p.angle), s = sinf(p.angle);
            const float flip = fabsf(cosf(p.angle * 1.7f)) * 0.8f + 0.2f;
            ax = c * p.size;
            ay = s * p.size;
            bx = -s * p.size * 0.55f * flip;
            by = c * p.size * 0.55f * flip;
        }
        const Vertex q[4] = { { p.x - ax - bx, p.y - ay - by, 0, 1, color }, { p.x + ax - bx, p.y + ay - by, 0, 1, color },
                              { p.x - ax + bx, p.y - ay + by, 0, 1, color }, { p.x + ax + bx, p.y + ay + by, 0, 1, color } };
        Vertex* out = g_vertices + count * 6;
        out[0] = q[0]; out[1] = q[1]; out[2] = q[2]; out[3] = q[2]; out[4] = q[1]; out[5] = q[3];
        ++count;
    }
    if (!count) return;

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
    dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, count * 2, g_vertices, sizeof(Vertex));
    g_frame.state->Apply();
}

void OnDeviceReset(void*)
{
    g_frame.Release();
    g_sceneFrame.Release();
    fx::SafeRelease(g_clipShader);
}

} // namespace

extern "C" __declspec(dllexport) int MW3NCP_PluginInit(const MW3NCP_PluginAPI* api)
{
    if (!api || api->apiVersion < 2) return 0;
    g_api = api;
    g_core = api->GetCoreApi();
    if (!g_core || g_core->coreApiVersion < 3) {
        api->Log("[kill_party] needs NCP's Core API version 3 (device-reset callback)");
        return 0;
    }
    if (g_core->GetGameExecutable() != MW3NCP_GAME_SP) {
        api->Log("[kill_party] single player only; not starting");
        return 0;
    }
    g_core->AddFrameCallback(&OnFrame);
    g_core->AddDeviceResetCallback(&OnDeviceReset);
    g_core->AddGscNotifyCallback(&OnNotify);
    if (g_core->RequestSceneAccess()) g_core->AddScenePassCallback(&OnScenePass);
    g_core->RequestMapData();
    g_core->ShowToast("kill_party loaded: End for a test burst", 5000);
    return 1;
}

extern "C" __declspec(dllexport) void MW3NCP_PluginShutdown(void)
{
    if (!g_core) return;
    g_core->RemoveFrameCallback(&OnFrame);
    g_core->RemoveDeviceResetCallback(&OnDeviceReset);
    g_core->RemoveGscNotifyCallback(&OnNotify);
    g_core->RemoveScenePassCallback(&OnScenePass);
}
