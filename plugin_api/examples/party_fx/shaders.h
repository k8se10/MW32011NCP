// The effects: ten on the finished picture, five anchored in the world. Each entry point is one mode; they share the helpers at the top.
#pragma once

struct Effect { const char* name; const char* entry; bool world; }; // world: stuck to the map, uses depth

static const Effect kEffects[] = {
    { "Acid trip", "Acid", false },        { "Kaleidoscope", "Kaleido", false }, { "Synthwave", "Synthwave", false },
    { "VHS tape", "Vhs", false },          { "Disco", "Disco", false },          { "One too many", "Drunk", false },
    { "Hyperspace", "Hyperspace", false }, { "Thermal", "Thermal", false },      { "Digital rain", "Rain", false },
    { "Comic book", "Comic", false },
    { "Disco ball (world)", "DiscoBall", true }, { "Sonar pulse (world)", "Sonar", true },
    { "Dance floor (world)", "DanceFloor", true }, { "Acid world (world)", "AcidWorld", true },
    { "Code walls (world)", "CodeWalls", true },
};
static const int kEffectCount = static_cast<int>(sizeof(kEffects) / sizeof(kEffects[0]));

static const char kShaderSource[] = R"HLSL(
sampler2D Scene : register(s0);
sampler2D Prev  : register(s1);
float4 P  : register(c0); // time, aspect, strength
float4 Px : register(c1); // 1/width, 1/height, width, height

float  Luma(float3 c) { return dot(c, float3(0.299, 0.587, 0.114)); }
float3 Frame(float2 uv) { return tex2D(Scene, uv).rgb; }
float3 HueRotate(float3 c, float a)
{
    const float3 k = float3(0.57735, 0.57735, 0.57735);
    return c * cos(a) + cross(k, c) * sin(a) + k * dot(k, c) * (1.0 - cos(a));
}
float3 Rainbow(float x) { return 0.5 + 0.5 * cos(6.2831853 * (x + float3(0.0, 0.33, 0.67))); }
float  Hash(float2 p) { return frac(sin(dot(p, float2(12.9898, 78.233))) * 43758.5453); }
// 0 in the middle of the screen, 1 toward the edges: keeps the crosshair readable.
float  Edge(float2 uv) { float2 d = (uv - 0.5) * float2(P.y, 1.0); return smoothstep(0.12, 0.55, length(d)); }
float3 Mix(float2 uv, float3 effect) { return lerp(Frame(uv), saturate(effect), P.z); }

float4 Acid(float2 uv : TEXCOORD0) : COLOR
{
    float t = P.x;
    float2 w = uv;
    w.x += sin(uv.y * 14.0 + t * 1.7) * 0.012 + sin(uv.y * 41.0 - t * 2.3) * 0.003;
    w.y += cos(uv.x * 11.0 + t * 1.3) * 0.012;
    float2 split = (uv - 0.5) * (0.012 + 0.008 * sin(t * 2.0));
    float3 c = float3(Frame(w + split).r, Frame(w).g, Frame(w - split).b);
    float l = Luma(c);
    c = HueRotate(c, t * 0.9 + l * 4.0 + length(uv - 0.5) * 5.0);
    c = lerp(Luma(c).xxx, c, 1.9);
    float2 z = (uv - 0.5) * 0.975;
    float a = 0.008 * sin(t * 0.7);
    z = float2(z.x * cos(a) - z.y * sin(a), z.x * sin(a) + z.y * cos(a)) + 0.5;
    float3 trail = HueRotate(tex2D(Prev, z).rgb, 0.35);
    c = lerp(c, max(c, trail), 0.72);
    return float4(Mix(uv, c), 1.0);
}

float4 Kaleido(float2 uv : TEXCOORD0) : COLOR
{
    float2 d = (uv - 0.5) * float2(P.y, 1.0);
    float r = length(d);
    float a = atan2(d.y, d.x) + P.x * 0.25;
    const float slice = 0.7853982; // eight mirrored slices
    a = a - slice * floor(a / slice);
    a = abs(a - slice * 0.5);
    float2 k = float2(cos(a), sin(a)) * r;
    k = k / float2(P.y, 1.0) * (0.9 + 0.1 * sin(P.x * 0.8)) + 0.5;
    float3 c = HueRotate(Frame(k), r * 3.0 - P.x * 0.6);
    c = lerp(Frame(uv), c * 1.15, Edge(uv));
    return float4(Mix(uv, c), 1.0);
}

float4 Synthwave(float2 uv : TEXCOORD0) : COLOR
{
    float2 p = Px.xy * 1.5;
    float l = Luma(Frame(uv + float2(-p.x, 0))), r = Luma(Frame(uv + float2(p.x, 0)));
    float u = Luma(Frame(uv + float2(0, -p.y))), d = Luma(Frame(uv + float2(0, p.y)));
    float edge = saturate(length(float2(r - l, d - u)) * 4.5);
    float3 base = Frame(uv);
    float3 night = lerp(float3(0.05, 0.0, 0.12), float3(0.45, 0.08, 0.45), Luma(base));
    night = lerp(night, base * float3(0.6, 0.4, 0.9), 0.35);
    float3 neon = lerp(float3(0.0, 0.95, 1.0), float3(1.0, 0.1, 0.75), saturate(uv.y + 0.25 * sin(P.x + uv.x * 4.0)));
    float3 c = night + neon * edge * 1.4;
    // a glowing floor grid rushing toward the camera
    float horizon = uv.y - 0.62;
    if (horizon > 0.0) {
        float depth = 0.12 / (horizon + 0.01);
        float gx = abs(frac((uv.x - 0.5) * depth * 6.0) - 0.5);
        float gy = abs(frac(depth * 3.0 + P.x * 0.9) - 0.5);
        float grid = saturate(1.0 - min(gx, gy) * 14.0);
        c += float3(1.0, 0.15, 0.8) * grid * saturate(horizon * 2.2) * 0.55;
    }
    c *= 0.92 + 0.08 * sin(uv.y * Px.w * 3.14159);
    return float4(Mix(uv, c), 1.0);
}

float4 Vhs(float2 uv : TEXCOORD0) : COLOR
{
    float2 d = uv - 0.5;
    float2 w = 0.5 + d * (1.0 + 0.10 * dot(d, d));
    float line_ = floor(w.y * 240.0);
    float t = floor(P.x * 12.0);
    w.x += (Hash(float2(line_, t)) - 0.5) * 0.0035;
    float band = saturate(1.0 - abs(frac(w.y - P.x * 0.11) - 0.5) * 18.0);
    w.x += band * (Hash(float2(line_, t + 7.0)) - 0.5) * 0.04;
    float3 c;
    c.r = Frame(w + float2(0.0042, 0)).r;
    c.g = Frame(w).g;
    c.b = Frame(w - float2(0.0042, 0)).b;
    c = lerp(Luma(c).xxx, c, 1.35) * float3(1.08, 1.0, 0.92);
    c += (Hash(uv * Px.zw * 0.5 + P.x) - 0.5) * 0.10 + band * 0.10;
    c *= 0.86 + 0.14 * sin(uv.y * Px.w * 1.5708);
    c *= 1.0 - dot(d, d) * 0.9;
    if (w.x < 0.0 || w.x > 1.0 || w.y < 0.0 || w.y > 1.0) c = 0.0;
    return float4(Mix(uv, c), 1.0);
}

float4 Disco(float2 uv : TEXCOORD0) : COLOR
{
    float t = P.x;
    float3 c = Frame(uv);
    c = lerp(Luma(c).xxx, c, 1.4) * 0.72;
    float2 a = float2(P.y, 1.0);
    float3 light = 0.0;
    for (int i = 0; i < 4; ++i) {
        float f = float(i);
        float2 pos = 0.5 + 0.42 * float2(sin(t * (0.7 + f * 0.23) + f * 2.1), cos(t * (0.9 + f * 0.17) + f * 1.3));
        float g = saturate(1.0 - length((uv - pos) * a) * 2.2);
        light += Rainbow(f * 0.25 + t * 0.08) * g * g;
    }
    c += light * (0.75 + 0.10 * sin(t * 6.2831853)) * (0.35 + c);
    // mirror-ball spots sweeping across the room
    float2 s = (uv - 0.5) * a;
    float ang = atan2(s.y, s.x) + t * 0.35;
    float rad = length(s);
    float2 cell = float2(ang * 7.0, rad * 11.0 - t * 0.3);
    float2 f2 = frac(cell) - 0.5;
    float spot = saturate(1.0 - length(f2) * 3.4) * step(0.55, Hash(floor(cell)));
    c += Rainbow(Hash(floor(cell) + 3.0) + t * 0.1) * spot * 0.65 * Edge(uv);
    return float4(Mix(uv, c), 1.0);
}

float4 Drunk(float2 uv : TEXCOORD0) : COLOR
{
    float t = P.x;
    float2 sway = float2(sin(t * 1.1) * 0.018, cos(t * 0.8) * 0.012);
    float2 w = uv + float2(sin(uv.y * 5.0 + t * 1.6), cos(uv.x * 4.0 + t * 1.2)) * 0.007;
    float3 c = (Frame(w + sway) + Frame(w - sway)) * 0.5;
    c = lerp(c, tex2D(Prev, uv).rgb, 0.62);
    c *= float3(1.04, 1.0, 0.94);
    float2 d = uv - 0.5;
    c *= 1.0 - dot(d, d) * (1.0 + 0.4 * sin(t * 0.9));
    return float4(Mix(uv, c), 1.0);
}

float4 Hyperspace(float2 uv : TEXCOORD0) : COLOR
{
    float2 d = uv - 0.5;
    float amount = Edge(uv);
    float3 c = 0.0;
    for (int i = 0; i < 9; ++i) {
        float k = float(i) / 8.0;
        float s = 1.0 - k * 0.20 * amount;
        float3 tap;
        tap.r = Frame(0.5 + d * s * (1.0 - 0.012 * amount)).r;
        tap.g = Frame(0.5 + d * s).g;
        tap.b = Frame(0.5 + d * s * (1.0 + 0.012 * amount)).b;
        c += tap;
    }
    c /= 9.0;
    float ang = atan2(d.y, d.x * P.y);
    float ray = step(0.965, Hash(float2(floor(ang * 90.0), 1.0)));
    float run = frac(length(d) * 1.6 - P.x * 1.4 + Hash(float2(floor(ang * 90.0), 2.0)));
    c += ray * run * run * amount * float3(0.5, 0.7, 1.0);
    c *= 1.0 + 0.15 * amount;
    return float4(Mix(uv, c), 1.0);
}

float4 Thermal(float2 uv : TEXCOORD0) : COLOR
{
    float2 p = Px.xy * 2.0;
    float l = (Luma(Frame(uv)) * 2.0 + Luma(Frame(uv + p)) + Luma(Frame(uv - p))) * 0.25;
    l = saturate(pow(l * 1.25, 0.85));
    float3 c = lerp(float3(0.0, 0.0, 0.15), float3(0.35, 0.0, 0.6), saturate(l * 4.0));
    c = lerp(c, float3(0.95, 0.15, 0.2), saturate(l * 4.0 - 1.0));
    c = lerp(c, float3(1.0, 0.65, 0.0), saturate(l * 4.0 - 2.0));
    c = lerp(c, float3(1.0, 1.0, 0.85), saturate(l * 4.0 - 3.0));
    c += (Hash(uv * Px.zw + P.x) - 0.5) * 0.05;
    return float4(Mix(uv, c), 1.0);
}

float4 Rain(float2 uv : TEXCOORD0) : COLOR
{
    float2 cellSize = float2(14.0, 20.0);
    float2 pixel = uv * Px.zw;
    float2 cell = floor(pixel / cellSize);
    float2 inside = frac(pixel / cellSize);
    float speed = 5.0 + Hash(float2(cell.x, 3.0)) * 12.0;
    float head = frac((cell.y - P.x * speed) / 34.0 + Hash(float2(cell.x, 9.0)));
    float trail = head * head * head;
    // a 4x5 block glyph, changing now and then
    float2 bit = floor(inside * float2(5.0, 6.0));
    float on = step(0.5, Hash(bit + cell * 7.0 + floor(P.x * 6.0 + Hash(cell) * 6.0)));
    on *= step(bit.x, 3.5) * step(bit.y, 4.5);
    float l = Luma(Frame(uv));
    float3 c = float3(0.02, 0.10, 0.04) + float3(0.15, 0.95, 0.35) * pow(l, 1.1);
    c += float3(0.3, 1.0, 0.45) * on * trail * (0.35 + l);
    c += float3(0.8, 1.0, 0.85) * on * step(0.965, head);
    return float4(Mix(uv, c), 1.0);
}

float4 Comic(float2 uv : TEXCOORD0) : COLOR
{
    float2 p = Px.xy * 1.4;
    float l = Luma(Frame(uv + float2(-p.x, 0))), r = Luma(Frame(uv + float2(p.x, 0)));
    float u = Luma(Frame(uv + float2(0, -p.y))), d = Luma(Frame(uv + float2(0, p.y)));
    float ink = saturate(length(float2(r - l, d - u)) * 5.0 - 0.35);
    float3 c = Frame(uv);
    c = lerp(Luma(c).xxx, c, 1.6);
    float tone = Luma(c);
    c *= (floor(tone * 4.0 + 0.6) / 4.0 + 0.08) / max(tone, 0.04);
    float2 q = uv * Px.zw / 6.0;
    q = float2(q.x + q.y, q.x - q.y) * 0.7071;
    float dot_ = length(frac(q) - 0.5);
    c *= 1.0 - step(dot_, (1.0 - tone) * 0.45) * 0.35;
    c = c * (1.0 - ink) + 0.02;
    return float4(Mix(uv, c), 1.0);
}

// ---- world space ---------------------------------------------------------------------------------------------
sampler2D DepthMap : register(s2);      // linear depth along the camera's forward axis, in game units
float4 CamOrigin : register(c2);
float4 CamRight  : register(c3);        // right * tan(half horizontal FOV)
float4 CamUp     : register(c4);        // up * tan(half vertical FOV)
float4 CamForward: register(c5);
float4 Anchor    : register(c6);        // xyz where the effect was placed, w floor height there

float3 ViewRay(float2 uv)
{
    float2 n = float2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0);
    return CamForward.xyz + CamRight.xyz * n.x + CamUp.xyz * n.y;
}
float  DepthAt(float2 uv) { return tex2D(DepthMap, uv).r; }
float3 WorldAt(float2 uv, float d) { return CamOrigin.xyz + ViewRay(uv) * d; }

struct Surface { float3 p; float3 n; float d; float on; };

// World position and facing of the surface under a pixel. on = 0 for sky and anything right at the camera (the
// weapon), which the world effects leave alone.
Surface Look(float2 uv)
{
    Surface s;
    s.d = DepthAt(uv);
    s.on = (s.d > 28.0 && s.d < 9000.0) ? 1.0 : 0.0;
    if (s.d <= 0.0 || s.d >= 9000.0) s.d = 9000.0;
    s.p = WorldAt(uv, s.d);
    float2 ex = float2(Px.x * 1.5, 0.0), ey = float2(0.0, Px.y * 1.5);
    float l = DepthAt(uv - ex), r = DepthAt(uv + ex), u = DepthAt(uv - ey), b = DepthAt(uv + ey);
    // the neighbour closer in depth on each side, so edges do not bend the normal
    float3 dx = abs(r - s.d) < abs(l - s.d) ? WorldAt(uv + ex, r) - s.p : s.p - WorldAt(uv - ex, l);
    float3 dy = abs(b - s.d) < abs(u - s.d) ? WorldAt(uv + ey, b) - s.p : s.p - WorldAt(uv - ey, u);
    s.n = normalize(cross(dx, dy));
    if (dot(s.n, s.p - CamOrigin.xyz) > 0.0) s.n = -s.n;
    return s;
}

float4 DiscoBall(float2 uv : TEXCOORD0) : COLOR
{
    float t = P.x;
    Surface s = Look(uv);
    float3 base = Frame(uv);
    float3 c = base * 0.42;
    float3 L = s.p - Anchor.xyz;
    float dist = length(L);
    float3 dir = L / dist;
    float a = atan2(dir.y, dir.x) + t * 0.55;
    float e = asin(clamp(dir.z, -1.0, 1.0));
    float2 cell = float2(a * 7.0, e * 7.0);
    float2 f = frac(cell) - 0.5;
    float spot = saturate((0.36 - length(f)) * 9.0);
    float3 tint = Rainbow(Hash(floor(cell)) + t * 0.07);
    float falloff = 1.0 / (1.0 + dist * dist * 0.0000035);
    float facing = saturate(dot(s.n, -dir) * 2.0);
    c += tint * spot * falloff * facing * (0.55 + base) * 1.5 * s.on;
    c += Rainbow(t * 0.11) * 0.10 * falloff * s.on;
    // the ball itself: a sphere in the world, hidden when geometry is in front of it
    float3 ray = ViewRay(uv);
    float3 o = CamOrigin.xyz - Anchor.xyz;
    float A = dot(ray, ray), B = dot(o, ray), C = dot(o, o) - 15.0 * 15.0;
    float disc = B * B - A * C;
    if (disc > 0.0) {
        float hit = (-B - sqrt(disc)) / A;
        if (hit > 0.0 && hit < s.d) {
            float3 n = normalize(o + ray * hit);
            float2 g = float2(atan2(n.y, n.x) * 5.0 + t * 2.7, asin(clamp(n.z, -1.0, 1.0)) * 8.0);
            float edge = step(0.08, frac(g.x)) * step(0.08, frac(g.y));
            float shine = pow(Hash(floor(g) + floor(t * 3.0)), 3.0);
            c = (0.35 + 0.35 * n.z + Rainbow(Hash(floor(g)) + t * 0.2) * 0.35 + shine) * edge;
        }
    }
    return float4(Mix(uv, c), 1.0);
}

float4 Sonar(float2 uv : TEXCOORD0) : COLOR
{
    float t = P.x;
    Surface s = Look(uv);
    float3 base = Frame(uv);
    float dist = length(s.p - Anchor.xyz);
    float3 c = lerp(base, Luma(base).xxx, 0.75) * float3(0.14, 0.20, 0.34);
    // grid lines in world units, on the two axes that run along the surface
    float3 g = abs(frac(s.p / 48.0) - 0.5);
    float3 lines = saturate((g - 0.465) * 30.0) * (1.0 - smoothstep(0.5, 0.9, abs(s.n)));
    float grid = max(lines.x, max(lines.y, lines.z));
    c += float3(0.0, 0.35, 0.55) * grid * 0.9 * s.on;
    for (int i = 0; i < 2; ++i) {
        float radius = frac(t / 1.8 + float(i) * 0.5) * 900.0;
        float behind = radius - dist;
        float wave = behind > 0.0 ? exp(-behind / 120.0) : exp(behind / 8.0);
        float fade = 1.0 - radius / 900.0;
        c += float3(0.1, 0.95, 1.0) * wave * fade * (0.35 + grid * 1.4 + base * 0.6) * s.on;
    }
    return float4(Mix(uv, c), 1.0);
}

float4 DanceFloor(float2 uv : TEXCOORD0) : COLOR
{
    float t = P.x;
    Surface s = Look(uv);
    float3 base = Frame(uv);
    float3 c = base * 0.5;
    float beat = t * 2.0;
    if (s.n.z > 0.75 && s.p.z < Anchor.w + 40.0) {
        float2 tile = floor(s.p.xy / 40.0);
        float2 f = frac(s.p.xy / 40.0) - 0.5;
        float step_ = floor(beat), mixAt = smoothstep(0.7, 1.0, frac(beat));
        float3 now = Rainbow(Hash(tile + step_ * 13.0)), next = Rainbow(Hash(tile + (step_ + 1.0) * 13.0));
        float ring = 0.65 + 0.35 * sin(length(s.p.xy - Anchor.xy) * 0.04 - t * 4.0);
        float inside = saturate((0.46 - max(abs(f.x), abs(f.y))) * 25.0);
        c = lerp(c, lerp(now, next, mixAt) * ring * (0.75 + 0.6 * base), inside * 0.9 * s.on);
    } else if (abs(s.n.z) < 0.5) {
        float along = abs(s.n.x) > abs(s.n.y) ? s.p.y : s.p.x;
        float column = floor(along / 26.0);
        float height = 25.0 + (0.5 + 0.5 * sin(t * 3.1 + column * 1.7) * sin(t * 1.3 + column * 0.6)) * 110.0;
        float up = s.p.z - Anchor.w;
        float lit = (up > 0.0 && up < height && frac(along / 26.0) > 0.15 && frac(up / 9.0) > 0.25) ? 1.0 : 0.0;
        float3 bar = lerp(float3(0.1, 1.0, 0.4), float3(1.0, 0.15, 0.5), saturate(up / 110.0));
        c += bar * lit * 0.85 * s.on;
    } else {
        float2 q = s.p.xy / 70.0 + float2(sin(t * 0.7), cos(t * 0.9));
        float g = saturate(1.0 - length(frac(q) - 0.5) * 2.6);
        c += Rainbow(Hash(floor(q)) + t * 0.15) * g * 0.6 * s.on;
    }
    return float4(Mix(uv, c), 1.0);
}

float4 AcidWorld(float2 uv : TEXCOORD0) : COLOR
{
    float t = P.x;
    Surface s = Look(uv);
    float3 base = Frame(uv);
    float3 q = s.p * 0.018;
    float v = sin(q.x + t) + sin(q.y * 1.3 - t * 0.7) + sin(q.z * 1.9 + t * 1.3) +
              sin(length(s.p - Anchor.xyz) * 0.03 - t * 2.6);
    float3 paint = Rainbow(v * 0.28 + t * 0.09) * (0.18 + Luma(base) * 1.7);
    float contour = 1.0 - saturate(abs(frac(v * 1.6) - 0.5) * 9.0);
    paint += contour * 0.35;
    float3 c = lerp(base, paint, 0.85 * s.on);
    return float4(Mix(uv, c), 1.0);
}

float4 CodeWalls(float2 uv : TEXCOORD0) : COLOR
{
    float t = P.x;
    Surface s = Look(uv);
    float3 base = Frame(uv);
    float l = Luma(base);
    // surface coordinates in world units: walls run downward, floors and ceilings run toward the anchor
    float2 st = s.n.z * s.n.z > 0.5 ? float2(s.p.y, length(s.p.x - Anchor.x))
                                    : float2(abs(s.n.x) > abs(s.n.y) ? s.p.y : s.p.x, s.p.z);
    float2 size = float2(7.0, 10.0);
    float2 cell = floor(st / size);
    float2 inside = frac(st / size);
    float speed = 4.0 + Hash(float2(cell.x, 3.0)) * 10.0;
    float head = frac((-cell.y - t * speed) / 26.0 + Hash(float2(cell.x, 9.0)));
    float trail = head * head * head;
    float2 bit = floor(inside * float2(5.0, 6.0));
    float on = step(0.5, Hash(bit + cell * 7.0 + floor(t * 5.0 + Hash(cell) * 5.0)));
    on *= step(bit.x, 3.5) * step(bit.y, 4.5);
    float3 c = float3(0.01, 0.07, 0.03) + float3(0.05, 0.30, 0.12) * l;
    c += float3(0.2, 1.0, 0.4) * on * trail * (0.7 + l) * s.on;
    c += float3(0.85, 1.0, 0.9) * on * step(0.94, head) * s.on;
    return float4(Mix(uv, c), 1.0);
}
)HLSL";
