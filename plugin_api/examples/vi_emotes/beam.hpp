// Miku Miku Beam, fired for real: while the dancer thrusts both hands out, a beam leaves them, follows the way the arms
// point (kept level) up to the next wall, and hurts enemies and whatever else can break along it.
//
// Three threads: the game's client frame says where the beam is (Follow), the server's frame does the damage
// (OnServerEntity, host only) and the render thread draws it over the finished 3D scene (OnScene).
#pragma once
#include <algorithm>
#include <cmath>
#include "fx_common.h"
#include "game.hpp"
#include "settings.hpp"

namespace beam {

using game::At;
using game::g_api;
using game::g_core;
using vip::V3;

// Seconds into the clip: the hands gather at the hip, are thrust out, sweep from side to side, and drop.
constexpr float kGather = 4.75f, kFire = 5.40f, kFading = 9.70f, kOver = 9.90f;
constexpr float kClipLength = 10.37f;
constexpr float kRange = 4000.0f;  // game units, about 100 m
constexpr float kRadius = 17.0f;
constexpr float kReach = 24.0f;    // how far from its middle it hurts
constexpr int kStepMs = 100;       // damage in ten steps a second

inline bool IsBeam(const std::string& emote) { return emote == "mikumikubeam"; }

struct Shot {
    V3 from, way;           // between the palms; where to, level
    float length = 0;
    float charge = 0, power = 0; // 0 to 1 each
    float time = 0;         // seconds since the beam started
    bool wall = false;      // it ends at something
    ULONGLONG at = 0;       // when this was written; old ones are not used
};
inline std::mutex g_lock;
inline Shot g_shots[2];     // ours and the co-op partner's
inline std::atomic<bool> g_any{false};

inline Shot Look(int who)
{
    std::lock_guard<std::mutex> l(g_lock);
    Shot s = g_shots[who];
    if (GetTickCount64() - s.at > 200) s.charge = s.power = 0;
    return s;
}
inline float Ramp(float t, float a, float b) { const float x = std::max(0.0f, std::min(1.0f, (t - a) / (b - a))); return x * x * (3 - 2 * x); }

// ---- Where it is (client frame) ----------------------------------------------------------------------------------------

inline void Follow(int who, const vip::Clip& clip, const vip::Rig& rig, const vip::Pose& pose, V3 origin, float yaw, double seconds)
{
    if (std::fabs(clip.duration() - kClipLength) > 0.2f || clip.loop_start >= clip.frames) return; // not the clip the times are for
    const double start = clip.intro_duration(), whole = clip.duration();
    const float t = static_cast<float>(seconds < whole ? seconds : start + std::fmod(seconds - start, whole - start));
    Shot s;
    if (t > kGather && t < kOver) {
        const int bones[4] = { rig.Find("j_mid_le_1"), rig.Find("j_mid_ri_1"), rig.Find("j_elbow_le"), rig.Find("j_elbow_ri") };
        for (int b : bones) if (b < 0 || b >= static_cast<int>(pose.pos.size())) return;
        const V3 left = pose.pos[bones[0]], right = pose.pos[bones[1]];
        V3 way = vip::norm(left - pose.pos[bones[2]]) + vip::norm(right - pose.pos[bones[3]]);
        way.z = 0;
        if (vip::len(way) < 0.2f) return; // the arms point straight up or down
        const vip::Q turn = game::YawQ(yaw);
        s.way = vip::norm(vip::rotate(turn, way));
        s.charge = Ramp(t, kGather, kFire) * (1 - Ramp(t, kFire, kFire + 0.25f));
        s.power = Ramp(t, kFire, kFire + 0.12f) * (1 - Ramp(t, kFading, kOver));
        s.time = t - kFire;
        s.from = origin + vip::rotate(turn, (left + right) * 0.5f) + s.way * (s.power > 0 ? 5.0f : 0.0f);
        s.length = kRange;
        if (s.power > 0 && g_core->GetMapState() == 2) {
            const V3 chest = s.from - s.way * 25.0f; // so that a wall the hands are in still stops it
            const float o[3] = { chest.x, chest.y, chest.z }, w[3] = { s.way.x, s.way.y, s.way.z };
            MW3NCP_MapHit hit;
            if (g_core->RaycastMap(o, w, kRange + 25.0f, &hit)) { s.length = std::max(1.0f, hit.distance - 25.0f); s.wall = true; }
        }
        s.at = GetTickCount64();
        g_any = true;
    }
    std::lock_guard<std::mutex> l(g_lock);
    g_shots[who] = s;
}

// A small shake of the view while our own beam is on.
inline void Shake(float* view)
{
    const Shot s = Look(0);
    if (s.power <= 0) return;
    const float t = s.time * 6.2831853f, kick = 1.0f + 2.5f * std::exp(-s.time * 6);
    const float side = (std::sin(t * 11.3f) + std::sin(t * 17.9f)) * 0.22f * s.power * kick;
    const float lift = (std::sin(t * 13.7f) + std::sin(t * 19.1f)) * 0.22f * s.power * kick;
    for (int i = 0; i < 3; ++i) view[i] += view[6 + i] * side + view[9 + i] * lift; // left and up
}

// ---- Damage (server frame) ---------------------------------------------------------------------------------------------

typedef game::u8 (*Damage_t)(game::u8* target, game::u8* inflictor, game::u8* attacker, const float* dir, const float* point, int damage,
                             int flags, int means, int weapon, char altWeapon, int hitLocation, int model, int part);
inline Damage_t Damage;
inline const int* g_levelTime; // the server's clock, in milliseconds

constexpr int kEntInUse = 0xb4, kEntMiddle = 0xd4, kEntHalf = 0xe0, kEntOwnSentient = 0x120, kEntVehicle = 0x128, kEntTurret = 0x130, kEntTakesDamage = 0x141;
constexpr int kSentientTeam = 8, kVehicleTeam = 0x228, kAxis = 1;
constexpr int kExplosive = 14; // the means of death every kind of target accepts, vehicles included

// Optional: without it the beam is only a light show.
inline void Resolve(game::u8* think)
{
    Damage = reinterpret_cast<Damage_t>(game::Scan("damage", "48 8B C4 48 89 58 08 48 89 68 10 48 89 70 18 4C 89 48 20 57 41 54 41 55 41 56 41 57 48 81 EC 90 04 00 00 80 B9 41 01 00 00 00 4D 8B E9"));
    g_levelTime = reinterpret_cast<const int*>(game::Rip(think, 19, "\x3B\x05", 2, 6));
    if (!g_levelTime) Damage = nullptr;
}

// Whether the beam passes through the box this big around this point; gives the spot along it.
inline bool Touches(const Shot& s, V3 middle, V3 half, float& along)
{
    along = std::max(0.0f, std::min(s.length, vip::dot(middle - s.from, s.way)));
    half = half + V3{ kReach, kReach, kReach };
    float in = 0, out = s.length;
    const float o[3] = { s.from.x - middle.x, s.from.y - middle.y, s.from.z - middle.z }, d[3] = { s.way.x, s.way.y, s.way.z }, h[3] = { half.x, half.y, half.z };
    for (int i = 0; i < 3; ++i) {
        if (std::fabs(d[i]) < 1e-5f) { if (std::fabs(o[i]) > h[i]) return false; continue; }
        const float a = (-h[i] - o[i]) / d[i], b = (h[i] - o[i]) / d[i];
        in = std::max(in, std::min(a, b));
        out = std::min(out, std::max(a, b));
    }
    return in <= out;
}

inline bool MayHurt(const game::u8* e)
{
    if (!At<game::u8>(e, kEntInUse) || !At<game::u8>(e, kEntTakesDamage) || At<int>(e, game::kEntHealth) <= 0) return false;
    if (At<void*>(e, game::kEntClient) || At<void*>(e, kEntTurret)) return false; // players, and the turrets they place
    if (const game::u8* sentient = At<const game::u8*>(e, kEntOwnSentient)) return At<int>(sentient, kSentientTeam) == kAxis;
    if (At<void*>(e, game::kEntActor)) return false;
    if (const game::u8* vehicle = At<const game::u8*>(e, kEntVehicle)) return At<int>(vehicle, kVehicleTeam) == kAxis;
    return true; // barrels, glass, cars: what any bullet could break
}

inline void Hurt(const Shot& s, game::u8* attacker, int damage)
{
    struct Target { float along; int number; };
    std::vector<Target> targets;
    game::u8* all = game::g_entities;
    for (int i = 0; i < 0x7fe; ++i) { // the last two are the world and nothing
        const game::u8* e = all + i * static_cast<size_t>(game::kEntStride);
        float along;
        if (MayHurt(e) && Touches(s, At<V3>(e, kEntMiddle), At<V3>(e, kEntHalf), along)) targets.push_back({ along, i });
    }
    std::sort(targets.begin(), targets.end(), [](const Target& a, const Target& b) { return a.along < b.along; });
    const float dir[3] = { s.way.x, s.way.y, s.way.z };
    for (const Target& t : targets) {
        game::u8* e = all + t.number * static_cast<size_t>(game::kEntStride);
        const V3 at = s.from + s.way * t.along;
        const float point[3] = { at.x, at.y, at.z };
        for (int hit = 0; hit < Get(BeamHits); ++hit) { // several separate hits per step
            if (!MayHurt(e)) break; // dead, or an explosion just now got there first
            Damage(e, attacker, attacker, dir, point, damage, 0, kExplosive, 0, 0, 0, 0, 0);
        }
    }
}

// Called before every entity the server updates; the first one of a frame runs the damage.
inline void OnServerEntity(int mySlot)
{
    static int last = 0;
    static bool busy = false;
    if (!g_any || !Damage || !game::g_entities || busy) return;
    const int now = *g_levelTime;
    if (now >= last && now - last < kStepMs) return;
    last = now;
    const int damage = Get(BeamDamage) * kStepMs / 1000;
    if (damage <= 0) return;
    busy = true;
    for (int who = 0; who < 2; ++who) {
        const Shot s = Look(who);
        if (s.power < 0.5f) continue;
        game::u8* attacker = game::g_entities + (who ? 1 - mySlot : mySlot) * static_cast<size_t>(game::kEntStride);
        if (At<void*>(attacker, game::kEntClient)) Hurt(s, attacker, damage);
    }
    busy = false;
}

// ---- Drawing (render thread) -------------------------------------------------------------------------------------------

inline const char kShaders[] = R"HLSL(
sampler2D DepthMap : register(s0);
float4 Eye   : register(c0); // the camera, from the hands; w = seconds
float4 Right : register(c1);
float4 Up    : register(c2);
float4 Ahead : register(c3);
float4 Way   : register(c4); // w = length
float4 Size  : register(c5); // radius, power, charge, 1 if it ends at a wall

static const float3 Teal = float3(0.10, 0.95, 0.85);
static const float3 Pink = float3(1.00, 0.25, 0.62);

float3 Ray(float2 uv) { return Ahead.xyz + Right.xyz * (uv.x * 2.0 - 1.0) + Up.xyz * (1.0 - uv.y * 2.0); }
float Depth(float2 uv) { float d = tex2D(DepthMap, uv).r; return (d <= 0.0 || d > 60000.0) ? 60000.0 : d; }

// The beam's light on what is around it: added in proportion to the colour already there.
float4 Light(float2 uv : TEXCOORD0) : COLOR
{
    float d = Depth(uv);
    float3 p = Eye.xyz + Ray(uv) * d;
    float s = clamp(dot(p, Way.xyz), 0.0, Way.w * step(0.001, Size.y));
    float3 q = p - Way.xyz * s;
    float far = dot(q, q);
    float3 e = p - Way.xyz * Way.w;
    float3 c = Teal * (Size.y * 1.5 / (1.0 + far / 3600.0) + Size.z * 1.2 / (1.0 + dot(p, p) / 2500.0));
    c += (Teal + 0.3) * Size.y * Size.w * 2.5 / (1.0 + dot(e, e) / 6400.0);
    c *= 1.0 + 0.12 * sin(Eye.w * 61.0);
    return float4(c * step(d, 59999.0) * saturate(2.0 - far / 160000.0), 1.0);
}

float4 Beam(float2 uv : TEXCOORD0) : COLOR
{
    float d = Depth(uv);
    float3 ray = Ray(uv);
    float a = dot(ray, ray), b = dot(ray, Way.xyz), r = dot(ray, Eye.xyz), w = dot(Way.xyz, Eye.xyz);

    // Where the line of sight passes closest to the beam, no further than what is in front of it.
    float s = clamp((a * w - b * r) / max(a - b * b, 1e-4 * a), 0.0, Way.w);
    float t = clamp((s * b - r) / a, 0.0, d);
    s = clamp(dot(Eye.xyz + ray * t, Way.xyz), 0.0, Way.w);
    float off = length(Eye.xyz + ray * t - Way.xyz * s);

    float run = s * 0.045 - Eye.w * 26.0;
    float wave = sin(run) * 0.06 + sin(run * 2.7 + 1.3) * 0.05 + sin(Eye.w * 71.0) * 0.03;
    float wide = Size.x * Size.y * (0.45 + 0.55 * saturate(s / 45.0)) * (1.0 + wave) + 0.001;
    float x = off / wide;

    float core = 1.0 - smoothstep(0.42, 0.62, x);
    float body = 1.0 - smoothstep(0.80, 0.92, x);
    float edge = smoothstep(0.70, 0.84, x) * (1.0 - smoothstep(1.00, 1.16, x));
    float streak = 0.92 + 0.12 * sin(run * 1.7 + x * 9.0);
    float3 c = lerp((Teal + 0.12) * streak, 1.0, core) * body;
    float cover = body * 0.92;
    c = lerp(c, Pink * 1.1, edge * 0.85);
    cover = max(cover, edge * 0.8);
    float halo = exp(-max(x - 0.9, 0.0) * 1.5) * Size.y;
    c += lerp(Teal, Pink, saturate(x - 1.2)) * halo * 0.45 * (1.0 - body);

    // The ball in the hands, and the burst where the beam ends.
    float t0 = clamp(-r / a, 0.0, d);
    float ball = length(Eye.xyz + ray * t0) / (3.0 + 8.0 * Size.z + 10.0 * Size.y);
    float glow = Size.z * 1.3 + Size.y;
    c += (Teal * exp(-ball * ball) * 1.4 + exp(-ball * ball * 5.0)) * glow;
    cover = max(cover, exp(-ball * ball * 5.0) * saturate(glow));
    float3 end = Eye.xyz - Way.xyz * Way.w;
    float t1 = clamp(-dot(ray, end) / a, 0.0, d);
    float burst = length(end + ray * t1) / (34.0 + 6.0 * sin(Eye.w * 47.0));
    c += (Teal * exp(-burst * burst) + exp(-burst * burst * 4.0)) * Size.y * Size.w * 1.2;
    return float4(c, saturate(cover * max(Size.y, Size.z)));
}

// Stars, sparks and notes. c = corner (-1 to 1), z = distance and kind: 0 dot, 1 star, 2 note.
float4 Bit(float4 color : COLOR0, float2 uv : TEXCOORD0, float2 c : TEXCOORD1, float2 z : TEXCOORD2) : COLOR
{
    float soft = saturate((Depth(uv) - z.x) * 0.25);
    float2 q = abs(c);
    float dotted = saturate(1.0 - dot(c, c));
    float star = saturate(1.0 - (q.x * q.y * 40.0 + dot(q, q)));
    float2 h = (c - float2(-0.28, 0.58)) / float2(0.36, 0.26);
    float head = 1.0 - smoothstep(0.75, 1.0, dot(h, h));
    float stem = (1.0 - smoothstep(0.06, 0.10, abs(c.x - 0.02))) * step(-0.9, c.y) * step(c.y, 0.58);
    float flag = (1.0 - smoothstep(0.10, 0.16, abs(c.y + 0.78 - (c.x - 0.02) * 0.9))) * step(0.0, c.x) * step(c.x, 0.55);
    float note = max(head, max(stem, flag));
    float shape = z.y < 0.5 ? dotted * dotted : (z.y < 1.5 ? star : note);
    return float4(color.rgb, color.a * shape * soft);
}
)HLSL";

struct Bit { V3 p, v; float life, whole, size, turn; int kind; DWORD color; };
struct BitVertex { float x, y, z, rhw; DWORD color; float u, v, cx, cy, depth, kind; };

inline fx::Frame g_frame;
inline IDirect3DDevice9* g_device;
inline IDirect3DPixelShader9 *g_light, *g_beam, *g_bit;
inline bool g_tried = false;
inline std::vector<Bit> g_bits;
inline std::vector<BitVertex> g_vertices;

inline void Release()
{
    fx::SafeRelease(g_light);
    fx::SafeRelease(g_beam);
    fx::SafeRelease(g_bit);
    g_frame.Release();
    g_device = nullptr;
    g_tried = false;
}

inline float Random(float a, float b) { return a + (b - a) * (rand() / static_cast<float>(RAND_MAX)); }
inline V3 Scatter() { return { Random(-1, 1), Random(-1, 1), Random(-1, 1) }; }

inline void Emit(const Shot& s, float dt)
{
    const DWORD colors[4] = { 0x19F2D9, 0xFF4D9E, 0xFFFFFF, 0x7DFFF0 };
    const auto some = [dt](float perSecond) { return static_cast<int>(perSecond * dt + Random(0, 1)); };
    const auto add = [&](V3 p, V3 v, float life, float size, int kind) {
        if (g_bits.size() < 900) g_bits.push_back({ p, v, life, life, size, kind == 2 ? Random(-0.35f, 0.35f) : Random(0, 1.57f), kind, colors[rand() & 3] });
    };
    const V3 side{ -s.way.y, s.way.x, 0 }, up{ 0, 0, 1 };
    if (s.charge > 0.02f && s.power < 0.05f)
        for (int i = some(90); i > 0; --i) { // drawn in from all around
            const V3 out = vip::norm(Scatter()) * Random(18, 34);
            add(s.from + out, out * -2.6f, 0.36f, Random(0.8f, 1.8f), rand() % 3 == 0);
        }
    if (s.power < 0.05f) return;
    const float seen = std::min(s.length, 1400.0f);
    for (int i = some(150 * s.power); i > 0; --i) { // along the beam, carried with it
        const float a = Random(0, 6.2831853f), r = kRadius * Random(0.9f, 1.5f), z = seen * Random(0, 1) * Random(0.1f, 1);
        const V3 ring = side * std::cos(a) + up * std::sin(a);
        const int kind = rand() % 7 == 0 ? 2 : rand() % 2;
        add(s.from + s.way * z + ring * r, s.way * Random(150, 500) + ring * Random(10, 60), Random(0.3f, 0.9f), kind == 2 ? Random(3.5f, 6) : Random(1, 2.8f), kind);
    }
    if (s.wall)
        for (int i = some(170 * s.power); i > 0; --i) // off the wall
            add(s.from + s.way * (s.length - 4), vip::norm(s.way * -0.8f + Scatter()) * Random(80, 340), Random(0.2f, 0.6f), Random(1, 2.6f), rand() % 4 == 0);
}

// Moves them on and lays them out on the screen.
inline void Layout(const MW3NCP_Camera& cam, float dt)
{
    const V3 eye{ cam.origin[0], cam.origin[1], cam.origin[2] }, ahead{ cam.forward[0], cam.forward[1], cam.forward[2] },
        right{ cam.right[0], cam.right[1], cam.right[2] }, up{ cam.up[0], cam.up[1], cam.up[2] };
    const float w = static_cast<float>(g_frame.width), h = static_cast<float>(g_frame.height);
    g_vertices.clear();
    for (Bit& b : g_bits) {
        b.life -= dt;
        b.p = b.p + b.v * dt;
        const V3 to = b.p - eye;
        const float depth = vip::dot(to, ahead);
        if (b.life <= 0 || depth < 8) continue;
        const float u = 0.5f + 0.5f * vip::dot(to, right) / (depth * cam.tanHalfFovX), v = 0.5f - 0.5f * vip::dot(to, up) / (depth * cam.tanHalfFovY);
        const float half = b.size * 0.5f / (depth * cam.tanHalfFovY) * h, c = std::cos(b.turn), s = std::sin(b.turn);
        if (u < -0.2f || u > 1.2f || v < -0.2f || v > 1.2f) continue;
        const float fade = std::min(1.0f, b.life / b.whole * 2.0f) * std::min(1.0f, (b.whole - b.life) * 14.0f);
        const DWORD color = (static_cast<DWORD>(255 * fade) << 24) | b.color;
        BitVertex q[4];
        for (int i = 0; i < 4; ++i) {
            const float x = i & 1 ? 1.0f : -1.0f, y = i & 2 ? 1.0f : -1.0f;
            const float sx = u * w + (x * c - y * s) * half, sy = v * h + (x * s + y * c) * half;
            q[i] = { sx - 0.5f, sy - 0.5f, 0, 1, color, sx / w, sy / h, x, y, depth, static_cast<float>(b.kind) };
        }
        for (int i : { 0, 1, 2, 2, 1, 3 }) g_vertices.push_back(q[i]);
    }
    g_bits.erase(std::remove_if(g_bits.begin(), g_bits.end(), [](const Bit& b) { return b.life <= 0; }), g_bits.end());
}

inline void OnScene(void* devicePointer)
{
    if (!g_any || !Get(BeamEffect)) return;
    static ULONGLONG before = 0;
    const ULONGLONG tick = GetTickCount64();
    const float dt = std::min(0.05f, static_cast<float>(tick - before) * 0.001f);
    before = tick;
    const Shot shots[2] = { Look(0), Look(1) };
    const auto on = [](const Shot& s) { return s.power > 0.01f || s.charge > 0.01f; };
    if (!on(shots[0]) && !on(shots[1]) && g_bits.empty()) return;

    auto* dev = static_cast<IDirect3DDevice9*>(devicePointer);
    MW3NCP_Camera cam = {};
    IDirect3DSurface9* target = nullptr;
    if (!g_core->GetSceneCamera(&cam) || FAILED(dev->GetRenderTarget(0, &target))) return;
    if (dev != g_device) { Release(); g_device = dev; }
    const bool ready = g_frame.Ensure(dev, target, false);
    target->Release();
    if (!ready) return;
    if (!g_tried) {
        g_tried = true;
        g_light = fx::CompilePs(g_api, dev, kShaders, "Light");
        g_beam = fx::CompilePs(g_api, dev, kShaders, "Beam");
        g_bit = fx::CompilePs(g_api, dev, kShaders, "Bit");
    }
    if (!g_light || !g_beam || !g_bit) return;
    for (const Shot& s : shots) if (on(s)) Emit(s, dt);
    Layout(cam, dt);
    auto* depth = static_cast<IDirect3DTexture9*>(g_core->AcquireSceneDepthTexture());
    if (!depth) return;

    g_frame.state->Capture();
    fx::Set2DStates(dev, g_frame.width, g_frame.height, true);
    for (const auto& s : { std::pair<D3DSAMPLERSTATETYPE, DWORD>{ D3DSAMP_MINFILTER, D3DTEXF_POINT }, { D3DSAMP_MAGFILTER, D3DTEXF_POINT }, { D3DSAMP_MIPFILTER, D3DTEXF_NONE },
                           { D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP }, { D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP }, { D3DSAMP_SRGBTEXTURE, FALSE } })
        dev->SetSamplerState(0, s.first, s.second);
    dev->SetTexture(0, depth);
    const float w = static_cast<float>(g_frame.width) - 0.5f, h = static_cast<float>(g_frame.height) - 0.5f;
    const float quad[4][6] = { { -0.5f, -0.5f, 0, 1, 0, 0 }, { w, -0.5f, 0, 1, 1, 0 }, { -0.5f, h, 0, 1, 0, 1 }, { w, h, 0, 1, 1, 1 } };
    const auto pass = [&](IDirect3DPixelShader9* shader, D3DBLEND from, D3DBLEND to) {
        dev->SetPixelShader(shader);
        dev->SetRenderState(D3DRS_SRCBLEND, from);
        dev->SetRenderState(D3DRS_DESTBLEND, to);
    };
    for (const Shot& s : shots) {
        if (!on(s)) continue;
        const float c[6][4] = {
            { cam.origin[0] - s.from.x, cam.origin[1] - s.from.y, cam.origin[2] - s.from.z, s.time },
            { cam.right[0] * cam.tanHalfFovX, cam.right[1] * cam.tanHalfFovX, cam.right[2] * cam.tanHalfFovX, 0 },
            { cam.up[0] * cam.tanHalfFovY, cam.up[1] * cam.tanHalfFovY, cam.up[2] * cam.tanHalfFovY, 0 },
            { cam.forward[0], cam.forward[1], cam.forward[2], 0 },
            { s.way.x, s.way.y, s.way.z, s.length },
            { kRadius, s.power, s.charge, s.wall ? 1.0f : 0.0f },
        };
        dev->SetPixelShaderConstantF(0, &c[0][0], 6);
        dev->SetFVF(D3DFVF_XYZRHW | D3DFVF_TEX1);
        pass(g_light, D3DBLEND_DESTCOLOR, D3DBLEND_ONE);
        dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, quad, sizeof(quad[0]));
        pass(g_beam, D3DBLEND_ONE, D3DBLEND_INVSRCALPHA);
        dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, quad, sizeof(quad[0]));
    }
    if (!g_vertices.empty()) {
        pass(g_bit, D3DBLEND_SRCALPHA, D3DBLEND_ONE);
        dev->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX3);
        dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, static_cast<UINT>(g_vertices.size() / 3), g_vertices.data(), sizeof(BitVertex));
    }
    dev->SetTexture(0, nullptr);
    g_frame.state->Apply();
    depth->Release();
}

} // namespace beam
