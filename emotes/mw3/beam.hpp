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
#ifndef VI_EMOTES_OTHER_SETTINGS // (a plugin that draws beams for others brings its own, see the live events)
#include "settings.hpp"
#endif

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
// The countdown before it: "1", "2", "3" pop in on the beat, each lives a second (seconds into the clip).
constexpr float kCount[3] = { 0.20f, 1.30f, 2.60f };
constexpr float kCountLife = 1.0f;
constexpr float kCountHalf = 32.0f; // half the size of the square each number is drawn in, game units
constexpr float kStageStart = 3.85f, kStageEnd = 9.85f; // the show around her, from the frames of the original

inline bool IsBeam(const std::string& emote) { return emote == "mikumikubeam"; }

struct Shot {
    V3 from, way;           // between the palms; where to, level
    float length = 0;
    float charge = 0, power = 0; // 0 to 1 each
    float time = 0;         // seconds since the beam started
    bool wall = false;      // it ends at something
    int digit = 0;          // the countdown number showing, 0 for none
    float age = 0;          // seconds since it popped in
    V3 mark;                // where it hangs (it stays where it appeared)
    bool stage = false;     // the show around her: equalizer, burst, stars, spotlights, rings on the floor
    float clock = 0;        // seconds into the clip
    float facing = 0;       // her yaw, degrees
    V3 feet, chest;
    ULONGLONG at = 0;       // when this was written; old ones are not used
};
inline std::mutex g_lock;
constexpr int kMost = 18;
inline Shot g_shots[kMost]; // ours, the co-op partner's, and those of everybody else who is there (emote.hpp, "Friends")
inline std::atomic<bool> g_any{false};

inline Shot Look(int who)
{
    std::lock_guard<std::mutex> l(g_lock);
    Shot s = g_shots[who];
    if (GetTickCount64() - s.at > 200) { s.charge = s.power = 0; s.digit = 0; s.stage = false; }
    return s;
}
inline float Ramp(float t, float a, float b) { const float x = std::max(0.0f, std::min(1.0f, (t - a) / (b - a))); return x * x * (3 - 2 * x); }
inline float Bump(float a, float t0, float t1, float t2) { return Ramp(a, t0, t1) * (1 - Ramp(a, t1, t2)); }

// ---- Where it is (client frame) ----------------------------------------------------------------------------------------

inline void Follow(int who, const vip::Clip& clip, const vip::Rig& rig, const vip::Pose& pose, V3 origin, float yaw, double seconds)
{
    if (std::fabs(clip.duration() - kClipLength) > 0.2f || clip.loop_start >= clip.frames) return; // not the clip the times are for
    const double start = clip.intro_duration(), whole = clip.duration();
    const float t = static_cast<float>(seconds < whole ? seconds : start + std::fmod(seconds - start, whole - start));
    Shot s;
    const vip::Q turn = game::YawQ(yaw);
    static int lastDigit[kMost];
    static V3 mark[kMost];
    int digit = 0;
    float age = 0;
    for (int i = 0; i < 3; ++i)
        if (t >= kCount[i] && t < kCount[i] + kCountLife) { digit = i + 1; age = t - kCount[i]; }
    if (digit) {
        if (digit != lastDigit[who]) { // just popped in: hang it over the raised hand ("1") or the head
            const auto valid = [&](int b) { return b >= 0 && b < static_cast<int>(pose.pos.size()); };
            const int hl = rig.Find("j_mid_le_1"), hr = rig.Find("j_mid_ri_1"), head = rig.Find("j_head");
            V3 local{ 0, 0, 70 };
            if (digit == 1 && valid(hl) && valid(hr)) local = (pose.pos[hl].z > pose.pos[hr].z ? pose.pos[hl] : pose.pos[hr]) + V3{ 0, 0, 7 };
            else if (valid(head)) local = pose.pos[head] + V3{ 0, 0, 20 };
            mark[who] = origin + vip::rotate(turn, local);
        }
        s.digit = digit;
        s.age = age;
        s.mark = mark[who];
        s.at = GetTickCount64();
        g_any = true;
    }
    lastDigit[who] = digit;
    if (t >= kStageStart && t < kStageEnd) {
        const int spine = rig.Find("j_spine4");
        s.stage = true;
        s.clock = t;
        s.facing = yaw;
        s.feet = origin;
        s.chest = origin + vip::rotate(turn, spine >= 0 && spine < static_cast<int>(pose.pos.size()) ? pose.pos[spine] : V3{ 0, 0, 50 });
        s.at = GetTickCount64();
        g_any = true;
    }
    if (t > kGather && t < kOver) {
        const int bones[4] = { rig.Find("j_mid_le_1"), rig.Find("j_mid_ri_1"), rig.Find("j_elbow_le"), rig.Find("j_elbow_ri") };
        for (int b : bones) if (b < 0 || b >= static_cast<int>(pose.pos.size())) return;
        const V3 left = pose.pos[bones[0]], right = pose.pos[bones[1]];
        V3 way = vip::norm(left - pose.pos[bones[2]]) + vip::norm(right - pose.pos[bones[3]]);
        way.z = 0;
        if (vip::len(way) < 0.2f) return; // the arms point straight up or down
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

inline void Hurt(const Shot& s, game::u8* attacker, int damage, int hits)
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
        for (int hit = 0; hit < hits; ++hit) { // each one a separate hit, like rounds from a gun
            if (!MayHurt(e)) break; // dead, or an explosion just now got there first
            Damage(e, attacker, attacker, dir, point, damage, 0, kExplosive, 0, 0, 0, 0, 0);
        }
    }
}

// Called before every entity the server updates; the first one of a frame runs the damage.
inline void OnServerEntity(int mySlot)
{
    // It fires like a gun: BeamFireRate hits a minute (a PPSh is about 1000), BeamHitDamage each. The server only runs
    // 20 frames a second, so each frame lands however many hits are owed since the last one.
    static int last = 0;
    static float owed[2];
    static bool busy = false;
    if (!g_any || !Damage || !game::g_entities || busy) return;
    const int now = *g_levelTime;
    if (now == last) return;
    const int elapsed = now > last ? std::min(now - last, 200) : 0; // a new level starts the clock again
    last = now;
    const int damage = Get(BeamHitDamage);
    if (damage <= 0) return;
    busy = true;
    for (int who = 0; who < 2; ++who) {
        const Shot s = Look(who);
        if (s.power < 0.5f) { owed[who] = 0; continue; }
        owed[who] += elapsed * Get(BeamFireRate) / 60000.0f;
        const int hits = static_cast<int>(owed[who]);
        owed[who] -= hits;
        game::u8* attacker = game::g_entities + (who ? 1 - mySlot : mySlot) * static_cast<size_t>(game::kEntStride);
        if (hits > 0 && At<void*>(attacker, game::kEntClient)) Hurt(s, attacker, damage, hits);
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
// NCP's gun mask (bound in DepthMap's place) to stencil 1 where the gun and hands are.
float4 GunStencil(float2 uv : TEXCOORD0) : COLOR { clip(tex2D(DepthMap, uv).r - 0.5); return 0.0; }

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
    float tri = saturate((0.5 - max(q.x * 0.866 + c.y * 0.5, -c.y)) * 6.0);
    float shape = z.y < 0.5 ? dotted * dotted : (z.y < 1.5 ? star : (z.y < 2.5 ? note : tri));
    return float4(color.rgb, color.a * shape * soft);
}

// The countdown. c = place in the square (-1 to 1, y up), or along the light pillar (x across, y 0 to 1 up). Everything
// that changes with time is worked out on the CPU (CountLook) and passed in, to stay inside ps_2_b's constants.
float4 Cnt0 : register(c6); // the number, pop-in scale, vertical stretch, glitch
float4 Cnt1 : register(c7); // pink flash, white flash, halo, still alive
float4 Cnt2 : register(c8); // disc radius, disc, rim, bar ring
float4 Cnt3 : register(c9); // bars still there, collapse point, glitch seed, bar motion

float Seg(float2 p, float2 a, float2 b) { float2 pa = p - a, ba = b - a; return length(pa - ba * saturate(dot(pa, ba) / dot(ba, ba))); }
float Digit(float2 p, float n) // our own slanted digital numbers, distance to the stroke
{
    p.x -= p.y * 0.22;
    float2 tl = float2(-0.2, 0.36), tr = float2(0.2, 0.36), ml = float2(-0.2, 0.0), mr = float2(0.2, 0.0), bl = float2(-0.2, -0.36), br = float2(0.2, -0.36);
    float one = min(Seg(p, float2(0.0, 0.36), float2(0.0, -0.36)), Seg(p, float2(0.0, 0.36), float2(-0.2, 0.2)));
    float top = min(Seg(p, tl, tr), Seg(p, bl, br));
    float two = min(top, min(min(Seg(p, tr, mr), Seg(p, mr, ml)), Seg(p, ml, bl)));
    float three = min(top, min(Seg(p, tr, br), Seg(p, ml, mr)));
    return (n < 1.5 ? one : (n < 2.5 ? two : three)) - 0.055;
}
float Hash(float x) { return frac(sin(x * 91.7) * 43758.55); }

// ---- The show around her (all sprites: c = -1 to 1 across and up, or 0 to 1 up for the spotlights) ----
float Soft(float2 uv, float d) { return saturate((Depth(uv) - d + 24.0) * 0.05); }

// Rings of light on the floor around her feet. Eye = camera from her feet; Size = burst ring radius, burst, rings.
float4 Floor(float2 uv : TEXCOORD0) : COLOR
{
    float d = Depth(uv);
    float3 p = Eye.xyz + Ray(uv) * d;
    float flat = exp(-abs(p.z) * 0.25) * step(d, 59999.0);
    float r = length(p.xy);
    float burst = exp(-(r - Size.x) * (r - Size.x) * 0.02) * Size.y;
    float rings = (exp(-(r - 42.0) * (r - 42.0) * 0.12) + exp(-(r - 50.0) * (r - 50.0) * 0.25) * 0.7 + exp(-(r - 30.0) * (r - 30.0) * 0.36) * 0.4) * Size.z;
    float inner = exp(-r * r / 900.0) * Size.z * 0.3;
    float3 c = (Teal * (rings + burst + inner) + Pink * burst * 0.4) * flat * (1.0 + 0.1 * sin(Eye.w * 20.0));
    return float4(c, 1.0);
}

float Star5(float2 p, float r, float rf) // a five-point star, top point up: about the distance to its edge
{
    float a = atan2(p.x, p.y) / 1.2566371;       // a whole number at each point
    float f = abs(frac(a + 0.5) - 0.5) * 2.0;    // 0 at a point, 1 halfway between two
    float th = f * 0.6283185, inner = r * rf;     // straight edges from each point to the inner corner beside it
    float edge = r * inner * 0.5877853 / (inner * 0.5877853 * cos(th) - sin(th) * (inner * 0.8090170 - r));
    return (length(p) - edge) * 0.7;
}

// A star: outline, halftone dots, a glowing middle. Cnt0 = strength, dots, middle.
float4 StarS(float4 color : COLOR0, float2 uv : TEXCOORD0, float2 c : TEXCOORD1, float2 z : TEXCOORD2) : COLOR
{
    float soft = Soft(uv, z.x);
    float d = Star5(c * 1.15, 0.8, 0.45);
    float outline = exp(-abs(d) * 40.0);
    float inside = 1.0 - smoothstep(-0.01, 0.01, d);
    float2 g = frac(c * 14.0) - 0.5;
    float dots = inside * (1.0 - smoothstep(0.1, 0.2 + 0.15 * (1.0 - length(c)), length(g))) * Cnt0.y;
    float middle = exp(-dot(c, c) * 6.0) * inside * Cnt0.z;
    float3 col = Teal * outline * 1.2 + Teal * dots * 0.6 + float3(0.85, 1.0, 0.35) * middle;
    float a = saturate(max(outline, max(dots * 0.6, middle))) * Cnt0.x * soft;
    return float4(col * Cnt0.x * soft, a);
}

// A block of equalizer bars standing on the floor. Cnt0 = strength, _, time, which block.
float4 Bars(float4 color : COLOR0, float2 uv : TEXCOORD0, float2 c : TEXCOORD1, float2 z : TEXCOORD2) : COLOR
{
    float soft = Soft(uv, z.x);
    float across = (c.x * 0.5 + 0.5) * 16.0;
    float i = floor(across) + Cnt0.w * 16.0;
    float h = 0.3 + 0.65 * abs(sin(Cnt0.z * (2.0 + Hash(i) * 5.0) + Hash(i + 3.0) * 6.28));
    float y = c.y * 0.5 + 0.5;
    float on = step(frac(across), 0.78) * step(y, h) * step(frac(y * 14.0), 0.82);
    float top = exp(-abs(y - h) * 30.0) * step(frac(across), 0.78) * 0.5;
    float3 col = lerp(Teal * 1.2, float3(0.6, 1.0, 0.95), y) * (on + top);
    float a = saturate(on * (0.55 + 0.45 * (1.0 - y)) + top) * Cnt0.x * soft;
    return float4(col * Cnt0.x * soft, a);
}

// A spotlight's beam, from its source on the floor (c.y = 0) upwards. Cnt0 = strength, tint.
float4 Spot(float4 color : COLOR0, float2 uv : TEXCOORD0, float2 c : TEXCOORD1, float2 z : TEXCOORD2) : COLOR
{
    float soft = Soft(uv, z.x);
    float x = c.x / (0.15 + 0.85 * c.y);
    float beam = exp(-x * x * 3.0) * (1.0 - c.y) * (0.35 + 0.65 * exp(-c.y * 2.0));
    float source = exp(-(c.x * c.x * 40.0 + c.y * c.y * 400.0));
    float3 col = lerp(Teal, float3(0.9, 1.0, 0.7), Cnt0.y) * beam * 0.6 + source;
    return float4(col * Cnt0.x * soft, saturate(beam * 0.5 + source) * Cnt0.x * soft);
}

// The burst: a flash, rays, and later a ring of bars round her chest. Cnt0 = flash, rays, ring, time.
float4 Burst(float4 color : COLOR0, float2 uv : TEXCOORD0, float2 c : TEXCOORD1, float2 z : TEXCOORD2) : COLOR
{
    float soft = Soft(uv, z.x);
    float r = length(c), ang = atan2(c.y, c.x);
    float edge = 1.0 - smoothstep(0.8, 1.0, r);
    float rays = (pow(abs(sin(ang * 12.0 + Cnt0.w)), 12.0) * exp(-r * 2.2) + pow(abs(sin(ang * 7.0 - Cnt0.w * 0.7)), 20.0) * exp(-r * 1.5) * 0.7) * Cnt0.y * edge;
    float flash = (exp(-r * r * 10.0) * 2.0 + exp(-r * r * 40.0) * 3.0) * Cnt0.x;
    float turn = (ang / 6.2831853 + 0.5) * 64.0;
    float idx = floor(turn);
    float len = 0.05 + 0.15 * frac(Hash(idx) * 7.1 + Cnt0.w * 0.5);
    float ring = (step(frac(turn), 0.5) * step(0.45, r) * step(r, 0.45 + len) + exp(-(r - 0.43) * (r - 0.43) * 900.0) * 0.6) * Cnt0.z;
    float3 col = Teal * rays + (Teal + 0.6) * flash + Teal * ring * 1.2;
    return float4(col * soft, saturate(max(rays * 0.6, max(flash, ring))) * soft);
}

float4 Pillar(float4 color : COLOR0, float2 uv : TEXCOORD0, float2 c : TEXCOORD1, float2 z : TEXCOORD2) : COLOR
{
    float soft = saturate((Depth(uv) - z.x + 24.0) * 0.05);
    float k = Cnt3.y * (1.0 - c.y);
    float beam = exp(-c.x * c.x * 12.0), core = exp(-c.x * c.x * 140.0);
    return float4((Teal * beam + core) * k * 1.4 * soft, saturate((beam * 0.5 + core) * k) * soft);
}

float4 Count(float4 color : COLOR0, float2 uv : TEXCOORD0, float2 c : TEXCOORD1, float2 z : TEXCOORD2) : COLOR
{
    float soft = saturate((Depth(uv) - z.x + 24.0) * 0.05);
    float2 q = c * 2.2;
    float2 qd = q;
    qd.x += (Hash(floor(q.y * 14.0) + Cnt3.z) - 0.5) * 0.35 * Cnt0.w;  // glitch: rows slide sideways
    qd /= float2(Cnt0.y, Cnt0.y * Cnt0.z);
    float d = Digit(qd, Cnt0.x) * Cnt0.y;
    float tube = 1.0 - smoothstep(0.0, 0.035, abs(d + 0.025));
    float fill = 1.0 - smoothstep(-0.01, 0.01, d);
    float num = max(tube, fill * (0.25 + 0.2 * sin(q.y * 140.0))) * Cnt1.w;
    float3 numCol = lerp(lerp(Teal + 0.15, Pink * 1.2, Cnt1.x), 1.0, Cnt1.y);
    float halo = exp(-max(d, 0.0) * 18.0) * Cnt1.z;

    float r = length(q);                                                 // the disc, its rim, and the ring of bars
    float disc = (1.0 - smoothstep(Cnt2.x - 0.03, Cnt2.x, r)) * Cnt2.y;
    float rim = exp(-(r - Cnt2.x) * (r - Cnt2.x) * 400.0) * Cnt2.z;
    float turn = (atan2(q.y, q.x) / 6.2831853 + 0.5) * 56.0;
    float idx = floor(turn);
    float len = 0.06 + 0.22 * frac(Hash(idx) * 7.1 + Cnt3.w);
    float ring = step(frac(turn), 0.5) * step(0.86, r) * step(r, 0.86 + len) * step(Hash(idx + 17.0), Cnt3.x) * Cnt2.w;
    float streak = (exp(-(q.x * q.x * 6.0 + q.y * q.y * 600.0)) + exp(-dot(q, q) * 80.0)) * Cnt3.y * (1.0 - Cnt1.w);

    float3 col = numCol * num + Teal * halo + lerp(Teal * 1.1, 1.0, Cnt1.y) * disc + rim + Teal * ring * 1.2 + (Teal + 0.5) * streak * 1.5;
    float cover = saturate(max(max(num, disc * 0.85), max(rim, max(ring, streak))));
    return float4(col * soft, cover * soft);
}
)HLSL";

struct Bit { V3 p, v; float life, whole, size, turn; int kind; DWORD color; };
struct BitVertex { float x, y, z, rhw; DWORD color; float u, v, cx, cy, depth, kind; };

inline fx::Frame g_frame;
inline IDirect3DDevice9* g_device;
inline IDirect3DPixelShader9 *g_light, *g_beam, *g_bit, *g_count, *g_pillar, *g_floor, *g_star, *g_bars, *g_spot, *g_burst;
inline bool g_tried = false;
inline IDirect3DPixelShader9* g_gunPs;      // GunStencil
inline IDirect3DSurface9* g_ownStencil;     // built from NCP's gun mask when the host gives none
inline std::vector<Bit> g_bits;
inline std::vector<BitVertex> g_vertices;

inline void Release()
{
    fx::SafeRelease(g_light);
    fx::SafeRelease(g_beam);
    fx::SafeRelease(g_bit);
    fx::SafeRelease(g_count);
    fx::SafeRelease(g_pillar);
    for (auto* p : { &g_floor, &g_star, &g_bars, &g_spot, &g_burst }) fx::SafeRelease(*p);
    fx::SafeRelease(g_gunPs);
    fx::SafeRelease(g_ownStencil);
    g_frame.Release();
    g_device = nullptr;
    g_tried = false;
}

inline float Random(float a, float b) { return a + (b - a) * (rand() / static_cast<float>(RAND_MAX)); }
inline V3 Scatter() { return { Random(-1, 1), Random(-1, 1), Random(-1, 1) }; }

inline void Emit(const Shot& s, int who, float dt)
{
    const DWORD colors[4] = { 0x19F2D9, 0xFF4D9E, 0xFFFFFF, 0x7DFFF0 };
    const auto some = [dt](float perSecond) { return static_cast<int>(perSecond * dt + Random(0, 1)); };
    const auto add = [&](V3 p, V3 v, float life, float size, int kind) {
        if (g_bits.size() < 900) g_bits.push_back({ p, v, life, life, size, kind == 2 ? Random(-0.35f, 0.35f) : Random(0, 1.57f), kind, colors[rand() & 3] });
    };
    static float lastAge[kMost];
    static const bool fresh = [] { for (float& a : lastAge) a = 9; return true; }();
    (void)fresh;
    if (s.digit) { // the countdown's sparkle as it pops in, and the shards when its disc bursts
        if (lastAge[who] > s.age || lastAge[who] < 0.03f && s.age >= 0.03f)
            for (int i = 0; i < 8; ++i) add(s.mark + Scatter() * 4.0f, Scatter() * 30.0f, Random(0.2f, 0.4f), Random(0.6f, 1.2f), rand() % 2);
        if (lastAge[who] < 0.15f && s.age >= 0.15f)
            for (int i = 0; i < 16; ++i) {
                const V3 out = vip::norm(Scatter());
                if (g_bits.size() < 900) g_bits.push_back({ s.mark + out * 8.0f, out * Random(15, 45), Random(0.5f, 0.9f), 0.9f, Random(1.2f, 2.2f), Random(0, 6.28f), 3, rand() % 3 ? 0xFF4D9Eu : 0x19F2D9u });
            }
    }
    lastAge[who] = s.digit ? s.age : 9.0f;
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

// A square (or an upright strip, when upward) facing wherever x and y say, drawn with whatever shader is set.
inline void Sprite(IDirect3DDevice9* dev, const MW3NCP_Camera& cam, V3 x, V3 y, V3 middle, bool upward)
{
    const V3 eye{ cam.origin[0], cam.origin[1], cam.origin[2] }, ahead{ cam.forward[0], cam.forward[1], cam.forward[2] },
        right{ cam.right[0], cam.right[1], cam.right[2] }, up{ cam.up[0], cam.up[1], cam.up[2] };
    const float w = static_cast<float>(g_frame.width), h = static_cast<float>(g_frame.height);
    BitVertex v[4];
    for (int i = 0; i < 4; ++i) {
        const float cx = i & 1 ? 1.0f : -1.0f, cy = i & 2 ? (upward ? 0.0f : -1.0f) : 1.0f;
        const V3 to = middle + x * cx + y * cy - eye;
        const float d = vip::dot(to, ahead);
        if (d < 8) return; // too close, or behind the camera
        const float sx = (0.5f + 0.5f * vip::dot(to, right) / (d * cam.tanHalfFovX)) * w, sy = (0.5f - 0.5f * vip::dot(to, up) / (d * cam.tanHalfFovY)) * h;
        v[i] = { sx - 0.5f, sy - 0.5f, 0, 1, 0xFFFFFFFF, sx / w, sy / h, cx, cy, d, 0 };
    }
    const BitVertex list[6] = { v[0], v[1], v[2], v[2], v[1], v[3] };
    dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, list, sizeof(BitVertex));
}

// The show around her, timed from the frames of the original: an equalizer sweeps round her, a burst (flash, rays,
// spotlights, a ring of light on the floor) when the beam fires, then a big star behind her, small stars, blocks of
// equalizer bars and swivelling spotlights until it ends, with a ring of bars round her chest at the close.
template <class Pass, class FullScreen> inline void DrawStage(IDirect3DDevice9* dev, const MW3NCP_Camera& cam, const Shot* shots, const Pass& pass, const FullScreen& screen)
{
    const V3 eye{ cam.origin[0], cam.origin[1], cam.origin[2] }, ahead{ cam.forward[0], cam.forward[1], cam.forward[2] },
        right{ cam.right[0], cam.right[1], cam.right[2] }, up{ cam.up[0], cam.up[1], cam.up[2] }, sky{ 0, 0, 1 };
    V3 flat{ right.x, right.y, 0 };
    flat = vip::len(flat) > 0.1f ? vip::norm(flat) : V3{ 1, 0, 0 };
    const auto set = [&](float a, float b, float c, float d) { const float k[4] = { a, b, c, d }; dev->SetPixelShaderConstantF(6, k, 1); };
    for (int k = 0; k < kMost; ++k) {
        const Shot& s = shots[k];
        if (!s.stage) continue;
        const float t = s.clock;
        const auto around = [&](float degrees, float radius) {
            const float a = (s.facing + degrees) / 57.2957795f;
            return s.feet + V3{ std::cos(a), std::sin(a), 0 } * radius;
        };
        const float show = Ramp(t, 5.3f, 5.6f) * (1 - Ramp(t, 9.5f, 9.8f));

        // Rings of light on the floor (full screen, painted on whatever is there).
        const float floor[6][4] = {
            { cam.origin[0] - s.feet.x, cam.origin[1] - s.feet.y, cam.origin[2] - s.feet.z, t },
            { cam.right[0] * cam.tanHalfFovX, cam.right[1] * cam.tanHalfFovX, cam.right[2] * cam.tanHalfFovX, 0 },
            { cam.up[0] * cam.tanHalfFovY, cam.up[1] * cam.tanHalfFovY, cam.up[2] * cam.tanHalfFovY, 0 },
            { cam.forward[0], cam.forward[1], cam.forward[2], 0 },
            { 0, 0, 0, 0 },
            { 10 + std::max(0.0f, t - 5.25f) * 180, Bump(t, 5.2f, 5.3f, 5.65f), show, 0 },
        };
        if (floor[5][1] > 0 || show > 0) {
            dev->SetPixelShaderConstantF(0, &floor[0][0], 6);
            pass(g_floor, D3DBLEND_ONE, D3DBLEND_ONE);
            screen();
        }
        dev->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX3);

        // The big star behind her, the small ones round her.
        const float big = Ramp(t, 5.55f, 5.8f) * (1 - Ramp(t, 8.2f, 8.45f));
        if (big > 0) {
            pass(g_star, D3DBLEND_ONE, D3DBLEND_INVSRCALPHA);
            set(big, 0.9f, 1.0f, 0);
            Sprite(dev, cam, right * 48, up * 48, s.chest + sky * 12 + ahead * 25, false);
        }
        const float little = Ramp(t, 5.6f, 5.9f) * (1 - Ramp(t, 9.4f, 9.7f));
        if (little > 0) {
            pass(g_star, D3DBLEND_ONE, D3DBLEND_INVSRCALPHA);
            static const float place[10][3] = { { -40, 55, 70 }, { -75, 62, 40 }, { -120, 50, 85 }, { -160, 58, 55 }, { 160, 60, 75 },
                                                { 120, 52, 45 }, { 75, 66, 88 }, { 35, 58, 60 }, { -15, 70, 95 }, { 15, 64, 30 } };
            for (int i = 0; i < 10; ++i) {
                const float pop = Ramp(t, 5.6f + i * 0.04f, 5.8f + i * 0.04f) * little, size = 8.5f + (i % 3) * 2.0f;
                set(pop, 0.25f, 0, 0);
                Sprite(dev, cam, right * size, up * size, around(place[i][0], place[i][1]) + sky * (place[i][2] + std::sin(t * 3 + i) * 3), false);
            }
        }

        // Equalizer: one block sweeping round her before the beam, then blocks standing round her.
        pass(g_bars, D3DBLEND_ONE, D3DBLEND_INVSRCALPHA);
        const float sweep = Bump(t, 3.9f, 4.1f, 5.2f);
        if (sweep > 0) {
            set(sweep, 0, t, 0);
            Sprite(dev, cam, flat * 26, sky * 20, around(70 - 270 * Ramp(t, 3.9f, 5.2f), 35) + sky * 20, false);
        }
        if (show > 0) {
            static const float blocks[6] = { -150, -110, -60, 60, 110, 150 };
            for (int i = 0; i < 6; ++i) {
                set(show, 0, t, static_cast<float>(i + 1));
                Sprite(dev, cam, flat * 14, sky * 12, around(blocks[i], 55) + sky * 12, false);
            }
        }

        // Spotlights on the floor round her, swivelling.
        const float spots = Ramp(t, 5.25f, 5.45f) * (1 - Ramp(t, 9.5f, 9.8f));
        if (spots > 0) {
            pass(g_spot, D3DBLEND_ONE, D3DBLEND_ONE);
            static const float angles[6] = { -130, -70, -20, 20, 70, 130 };
            for (int i = 0; i < 6; ++i) {
                const V3 base = around(angles[i], 80), in = vip::norm(s.feet - base);
                const V3 side{ -in.y, in.x, 0 };
                const V3 dir = vip::norm(sky + in * (0.35f + 0.2f * std::sin(t * 0.9f + i)) + side * 0.35f * std::sin(t * 1.3f + i * 1.7f));
                V3 across = vip::cross(dir, eye - base);
                across = vip::len(across) > 0.01f ? vip::norm(across) : flat;
                set(spots, 0.5f + 0.5f * std::sin(t * 2 + i), 0, 0);
                Sprite(dev, cam, across * 22, dir * 260, base, true);
            }
        }

        // The burst when it fires, and the ring of bars round her chest at the close.
        const float flash = Bump(t, 5.2f, 5.3f, 5.6f), rays = Bump(t, 5.25f, 5.4f, 6.0f) + 0.6f * Bump(t, 8.2f, 8.5f, 9.7f), ring = Bump(t, 8.2f, 8.4f, 9.6f);
        if (flash > 0 || rays > 0 || ring > 0) {
            pass(g_burst, D3DBLEND_ONE, D3DBLEND_INVSRCALPHA);
            set(0, rays, ring, t * 2);
            Sprite(dev, cam, right * 70, up * 70, s.chest + ahead * 20, false);
            if (flash > 0) {
                set(flash, 0, 0, 0);
                Sprite(dev, cam, right * 40, up * 40, s.chest - ahead * 15, false);
            }
        }
    }
}

// The countdown's timeline for one number, from the frames of the original: pop in with a pink flash, a white disc that
// turns teal and empties into a ring of bars, the number glowing alone, a pillar of light, a glitch, a collapse to a point.
inline void CountLook(int digit, float a, float* o)
{
    const float alive = 1 - Ramp(a, 0.88f, 0.95f);
    const float stretch = (1 + 0.35f * Bump(a, 0.79f, 0.83f, 0.88f)) * (1 - Ramp(a, 0.86f, 0.93f));
    const float pop = 0.55f + 0.45f * Ramp(a, 0.0f, 0.06f);
    const float v[16] = {
        static_cast<float>(digit), pop, std::max(stretch, 0.02f), Bump(a, 0.82f, 0.86f, 0.90f),
        Bump(a, 0.02f, 0.05f, 0.10f), Bump(a, 0.07f, 0.12f, 0.24f), (0.3f + 0.45f * Bump(a, 0.5f, 0.62f, 0.86f)) * alive, stretch > 0.02f ? alive : 0,
        0.8f * Ramp(a, 0.06f, 0.18f), Bump(a, 0.07f, 0.13f, 0.34f) * (1 - 0.85f * Ramp(a, 0.2f, 0.34f)), Bump(a, 0.08f, 0.15f, 0.40f), Bump(a, 0.26f, 0.34f, 0.58f),
        1 - Ramp(a, 0.38f, 0.56f), Bump(a, 0.86f, 0.91f, 1.0f), std::floor(a * 60), a * 3,
    };
    std::copy(v, v + 16, o);
}

// The countdown numbers: a square facing the camera, and the pillar of light (upright) that goes through it at the end.
template <class Pass> inline void DrawCount(IDirect3DDevice9* dev, const MW3NCP_Camera& cam, const Shot* shots, const Pass& pass)
{
    const V3 eye{ cam.origin[0], cam.origin[1], cam.origin[2] }, ahead{ cam.forward[0], cam.forward[1], cam.forward[2] },
        right{ cam.right[0], cam.right[1], cam.right[2] }, up{ cam.up[0], cam.up[1], cam.up[2] };
    const float w = static_cast<float>(g_frame.width), h = static_cast<float>(g_frame.height);
    for (int k = 0; k < kMost; ++k) {
        const Shot& s = shots[k];
        if (!s.digit) continue;
        const float depth = vip::dot(s.mark - eye, ahead);
        if (depth < 16) continue;
        const auto quad = [&](V3 x, V3 y, V3 middle, float y0, float y1, float mode) {
            BitVertex v[4];
            for (int i = 0; i < 4; ++i) {
                const float cx = i & 1 ? 1.0f : -1.0f, cy = i & 2 ? y0 : y1;
                const V3 p = middle + x * cx + y * cy;
                const V3 to = p - eye;
                const float d = std::max(8.0f, vip::dot(to, ahead));
                const float sx = (0.5f + 0.5f * vip::dot(to, right) / (d * cam.tanHalfFovX)) * w, sy = (0.5f - 0.5f * vip::dot(to, up) / (d * cam.tanHalfFovY)) * h;
                v[i] = { sx - 0.5f, sy - 0.5f, 0, 1, 0xFFFFFFFF, sx / w, sy / h, cx, mode > 0.5f ? (i & 2 ? 0.0f : 1.0f) : cy, depth, mode };
            }
            const BitVertex list[6] = { v[0], v[1], v[2], v[2], v[1], v[3] };
            dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, list, sizeof(BitVertex));
        };
        float look[16];
        CountLook(s.digit, s.age, look);
        dev->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX3);
        if (s.age > 0.77f && s.age < 0.88f) { // the pillar, upright, its width facing the camera
            V3 flat{ right.x, right.y, 0 };
            flat = vip::len(flat) > 0.1f ? vip::norm(flat) : V3{ 1, 0, 0 };
            const float pillar[4] = { 0, Bump(s.age, 0.78f, 0.81f, 0.87f), 0, 0 };
            dev->SetPixelShaderConstantF(9, pillar, 1);
            pass(g_pillar, D3DBLEND_ONE, D3DBLEND_INVSRCALPHA);
            quad(flat * 5.0f, V3{ 0, 0, 1 }, s.mark, -30.0f, 600.0f, 1);
        }
        dev->SetPixelShaderConstantF(6, look, 4);
        pass(g_count, D3DBLEND_ONE, D3DBLEND_INVSRCALPHA);
        quad(right * kCountHalf, up * kCountHalf, s.mark, -1.0f, 1.0f, 0);
    }
}

// Optional: a stencil surface the size of the render target, stencil 1 where the first-person gun and hands are.
// When set, nothing here draws over them (the host builds it; null = no mask).
inline IDirect3DSurface9* g_gunStencil = nullptr;

inline void OnScene(void* devicePointer)
{
    if (!g_any || !Get(BeamEffect)) return;
    static ULONGLONG before = 0;
    const ULONGLONG tick = GetTickCount64();
    const float dt = std::min(0.05f, static_cast<float>(tick - before) * 0.001f);
    before = tick;
    Shot shots[kMost];
    for (int i = 0; i < kMost; ++i) shots[i] = Look(i);
    const auto on = [](const Shot& s) { return s.power > 0.01f || s.charge > 0.01f || s.digit > 0 || s.stage; };
    if (std::none_of(std::begin(shots), std::end(shots), on) && g_bits.empty()) return;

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
        g_count = fx::CompilePs(g_api, dev, kShaders, "Count");
        g_pillar = fx::CompilePs(g_api, dev, kShaders, "Pillar");
        g_floor = fx::CompilePs(g_api, dev, kShaders, "Floor");
        g_star = fx::CompilePs(g_api, dev, kShaders, "StarS");
        g_bars = fx::CompilePs(g_api, dev, kShaders, "Bars");
        g_spot = fx::CompilePs(g_api, dev, kShaders, "Spot");
        g_burst = fx::CompilePs(g_api, dev, kShaders, "Burst");
        g_gunPs = fx::CompilePs(g_api, dev, kShaders, "GunStencil");
    }
    if (!g_light || !g_beam || !g_bit || !g_count || !g_pillar || !g_floor || !g_star || !g_bars || !g_spot || !g_burst) return;
    for (int i = 0; i < kMost; ++i) if (on(shots[i])) Emit(shots[i], i, dt);
    Layout(cam, dt);
    auto* depth = static_cast<IDirect3DTexture9*>(g_core->AcquireSceneDepthTexture());
    if (!depth) return;

    g_frame.state->Capture();
    // NCP 7 and later: the gun's shape, made into stencil here unless the host already gave one.
    IDirect3DSurface9* gunStencil = g_gunStencil;
    if (!gunStencil && g_gunPs && g_core->coreApiVersion >= 7) {
        if (auto* mask = static_cast<IDirect3DTexture9*>(g_core->AcquireViewmodelMask())) {
            IDirect3DSurface9* rt = nullptr;
            D3DSURFACE_DESC t = {};
            if (SUCCEEDED(dev->GetRenderTarget(0, &rt)) && rt) { rt->GetDesc(&t); rt->Release(); }
            if (g_ownStencil) {
                D3DSURFACE_DESC o;
                g_ownStencil->GetDesc(&o);
                if (o.Width != t.Width || o.Height != t.Height || o.MultiSampleType != t.MultiSampleType) fx::SafeRelease(g_ownStencil);
            }
            if (!g_ownStencil && t.Width)
                dev->CreateDepthStencilSurface(t.Width, t.Height, D3DFMT_D24S8, t.MultiSampleType, t.MultiSampleQuality, FALSE, &g_ownStencil, nullptr);
            if (g_ownStencil) {
                IDirect3DSurface9* old = nullptr;
                dev->GetDepthStencilSurface(&old);
                dev->SetDepthStencilSurface(g_ownStencil);
                fx::Set2DStates(dev, g_frame.width, g_frame.height, true);
                dev->Clear(0, nullptr, D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL, 0, 1.0f, 0);
                dev->SetRenderState(D3DRS_ZENABLE, FALSE);
                dev->SetRenderState(D3DRS_COLORWRITEENABLE, 0);
                dev->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
                dev->SetRenderState(D3DRS_STENCILENABLE, TRUE);
                dev->SetRenderState(D3DRS_TWOSIDEDSTENCILMODE, FALSE);
                dev->SetRenderState(D3DRS_STENCILFUNC, D3DCMP_ALWAYS);
                dev->SetRenderState(D3DRS_STENCILPASS, D3DSTENCILOP_REPLACE);
                dev->SetRenderState(D3DRS_STENCILREF, 1);
                dev->SetRenderState(D3DRS_STENCILWRITEMASK, 0xFF);
                dev->SetTexture(0, mask);
                dev->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
                dev->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
                dev->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
                dev->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
                dev->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
                dev->SetSamplerState(0, D3DSAMP_SRGBTEXTURE, FALSE);
                dev->SetPixelShader(g_gunPs);
                const float w = static_cast<float>(t.Width) - 0.5f, h = static_cast<float>(t.Height) - 0.5f;
                const float q[4][6] = { { -0.5f, -0.5f, 0, 1, 0, 0 }, { w, -0.5f, 0, 1, 1, 0 }, { -0.5f, h, 0, 1, 0, 1 }, { w, h, 0, 1, 1, 1 } };
                dev->SetFVF(D3DFVF_XYZRHW | D3DFVF_TEX1);
                dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, q, sizeof(q[0]));
                dev->SetTexture(0, nullptr);
                dev->SetDepthStencilSurface(old);
                if (old) old->Release();
                gunStencil = g_ownStencil;
            }
            mask->Release();
        }
    }
    fx::Set2DStates(dev, g_frame.width, g_frame.height, true);
    IDirect3DSurface9* savedDepth = nullptr;
    if (gunStencil) {
        dev->GetDepthStencilSurface(&savedDepth);
        dev->SetDepthStencilSurface(gunStencil);
        dev->SetRenderState(D3DRS_ZENABLE, FALSE);
        dev->SetRenderState(D3DRS_STENCILENABLE, TRUE);
        dev->SetRenderState(D3DRS_STENCILFUNC, D3DCMP_NOTEQUAL);
        dev->SetRenderState(D3DRS_STENCILREF, 1);
        dev->SetRenderState(D3DRS_STENCILMASK, 0xFF);
        dev->SetRenderState(D3DRS_STENCILWRITEMASK, 0);
        dev->SetRenderState(D3DRS_STENCILPASS, D3DSTENCILOP_KEEP);
        dev->SetRenderState(D3DRS_STENCILFAIL, D3DSTENCILOP_KEEP);
        dev->SetRenderState(D3DRS_STENCILZFAIL, D3DSTENCILOP_KEEP);
        dev->SetRenderState(D3DRS_TWOSIDEDSTENCILMODE, FALSE);
    }
    for (const auto& s : { std::pair<D3DSAMPLERSTATETYPE, DWORD>{ D3DSAMP_MINFILTER, D3DTEXF_POINT }, { D3DSAMP_MAGFILTER, D3DTEXF_POINT }, { D3DSAMP_MIPFILTER, D3DTEXF_NONE },
                           { D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP }, { D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP }, { D3DSAMP_SRGBTEXTURE, FALSE } })
        dev->SetSamplerState(0, s.first, s.second);
    dev->SetTexture(0, depth);
    const float w = static_cast<float>(g_frame.width) - 0.5f, h = static_cast<float>(g_frame.height) - 0.5f;
    const float quadVerts[4][6] = { { -0.5f, -0.5f, 0, 1, 0, 0 }, { w, -0.5f, 0, 1, 1, 0 }, { -0.5f, h, 0, 1, 0, 1 }, { w, h, 0, 1, 1, 1 } };
    const auto quad = [&] { dev->SetFVF(D3DFVF_XYZRHW | D3DFVF_TEX1); dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, quadVerts, sizeof(quadVerts[0])); };
    const auto pass = [&](IDirect3DPixelShader9* shader, D3DBLEND from, D3DBLEND to) {
        dev->SetPixelShader(shader);
        dev->SetRenderState(D3DRS_SRCBLEND, from);
        dev->SetRenderState(D3DRS_DESTBLEND, to);
    };
    DrawStage(dev, cam, shots, pass, quad);
    for (const Shot& s : shots) {
        if (s.power <= 0.01f && s.charge <= 0.01f) continue;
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
        dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, quadVerts, sizeof(quadVerts[0]));
        pass(g_beam, D3DBLEND_ONE, D3DBLEND_INVSRCALPHA);
        dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, quadVerts, sizeof(quadVerts[0]));
    }
    DrawCount(dev, cam, shots, pass);
    if (!g_vertices.empty()) {
        pass(g_bit, D3DBLEND_SRCALPHA, D3DBLEND_ONE);
        dev->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX3);
        dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, static_cast<UINT>(g_vertices.size() / 3), g_vertices.data(), sizeof(BitVertex));
    }
    dev->SetTexture(0, nullptr);
    if (gunStencil) { dev->SetDepthStencilSurface(savedDepth); if (savedDepth) savedDepth->Release(); }
    g_frame.state->Apply();
    depth->Release();
}

} // namespace beam
