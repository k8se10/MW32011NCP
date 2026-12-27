// One moment of the Miku Miku Beam as a list of flat shapes in the world, the same as in the MW3 version (mw3/beam.hpp):
// the stage show, the beam, the countdown and the particles. Positions are in inches from the camera.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <vector>

namespace mikufx {

struct V { float x = 0, y = 0, z = 0; };
inline V operator+(V a, V b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
inline V operator-(V a, V b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
inline V operator*(V a, float s) { return { a.x * s, a.y * s, a.z * s }; }
inline float dot(V a, V b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline V cross(V a, V b) { return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; }
inline float len(V a) { return std::sqrt(dot(a, a)); }
inline V norm(V a) { const float l = len(a); return l > 1e-6f ? a * (1 / l) : V{}; }
inline float ramp(float x, float a, float b) { x = std::clamp((x - a) / (b - a), 0.0f, 1.0f); return x * x * (3 - 2 * x); }
inline float bump(float x, float a, float b, float c) { return ramp(x, a, b) * (1 - ramp(x, b, c)); }

struct State {
    V right{ 1, 0, 0 }, up{ 0, 0, 1 }, ahead{ 0, 1, 0 };
    float fx = 1, fy = 1; // focal length in screen widths and heights
    V camera;             // where the camera is, only used to keep particles in place as it moves
    float t = 0, facing = 0;
    V feet, chest;
    bool beam = false, wall = false;
    float charge = 0, power = 0, time = 0, length = 0;
    V from, way;
    int digit = 0;
    float age = 0;
    V mark;
};

enum Kind { kBeam, kCount, kStar, kBars, kSpot, kBurst, kFloor, kPillar, kSparkle };
struct Shape { V m; float kind; V x; float a; V y; float b; float p[4]; V colour; float unused; }; // as in the shader
static_assert(sizeof(Shape) == 80);

class Scene {
public:
    const std::vector<Shape>& Build(const State& s, float dt)
    {
        const V moved = s.camera - s_.camera;
        for (Bit& b : bits_) b.p = b.p - moved;
        s_ = s;
        shapes_.clear();
        Emit(dt);
        Stage();
        if (s.beam && (s.power > 0.001f || s.charge > 0.001f)) Add(kBeam, {}, {}, {});
        if (s.digit) {
            const float light = bump(s.age, 0.78f, 0.81f, 0.87f);
            if (light > 0) {
                V across = cross(V{ 0, 0, 1 }, s.mark * -1.0f);
                across = len(across) > 0.01f ? norm(across) : s.right;
                Add(kPillar, s.mark - V{ 0, 0, 30 }, across * 7, V{ 0, 0, 630 }, light);
            }
            Facing(kCount, s.mark, 32, static_cast<float>(s.digit), s.age);
        }
        for (const Bit& b : bits_) {
            const float fade = std::min(1.0f, b.life / b.whole * 2) * std::min(1.0f, (b.whole - b.life) * 14), c = std::cos(b.turn), n = std::sin(b.turn), half = b.size * 0.5f;
            Add(kSparkle, b.p, (s.right * c + s.up * n) * half, (s.up * c - s.right * n) * half, static_cast<float>(b.kind), fade);
            shapes_.back().colour = b.colour;
        }
        return shapes_;
    }
    void Reset() { bits_.clear(); age_ = 9; }

private:
    struct Bit { V p, v; float life, whole, size, turn; int kind; V colour; };
    State s_;
    std::vector<Shape> shapes_;
    std::vector<Bit> bits_;
    float age_ = 9;

    void Add(Kind k, V m, V x, V y, float a = 0, float b = 0, float p0 = 0, float p1 = 0, float p2 = 0)
    {
        shapes_.push_back({ m, static_cast<float>(k), x, a, y, b, { p0, p1, p2, 0 }, {}, 0 });
    }
    void Facing(Kind k, V m, float half, float a = 0, float b = 0, float p0 = 0, float p1 = 0) { Add(k, m, s_.right * half, s_.up * half, a, b, p0, p1); }
    V Around(float degrees, float radius) const
    {
        const float h = s_.facing + degrees / 57.2957795f; // GTA VI: 0 is +y, growing to the left
        return s_.feet + V{ -std::sin(h), std::cos(h), 0 } * radius;
    }

    void Stage()
    {
        const float t = s_.t;
        if (t < 3.85f || t > 9.85f) return;
        const V sky{ 0, 0, 1 };
        V flat{ s_.right.x, s_.right.y, 0 };
        flat = len(flat) > 0.1f ? norm(flat) : V{ 1, 0, 0 };
        const float show = ramp(t, 5.3f, 5.6f) * (1 - ramp(t, 9.5f, 9.8f)), shock = bump(t, 5.2f, 5.3f, 5.65f);
        if (show > 0 || shock > 0) { // rings of light on the floor
            const float big = 10 + std::max(0.0f, t - 5.25f) * 180, reach = std::max(shock > 0 ? big + 30 : 0.0f, 85.0f);
            Add(kFloor, s_.feet + sky * 0.8f, V{ reach, 0, 0 }, V{ 0, reach, 0 }, reach, big, shock, show, t);
        }
        const float big = ramp(t, 5.55f, 5.8f) * (1 - ramp(t, 8.2f, 8.45f));
        if (big > 0) Facing(kStar, s_.chest + sky * 12 + s_.ahead * 25, 48, big * 0.6f, 0.9f, 1);
        const float little = ramp(t, 5.6f, 5.9f) * (1 - ramp(t, 9.4f, 9.7f));
        static const float place[10][3] = { { -40, 55, 70 }, { -75, 62, 40 }, { -120, 50, 85 }, { -160, 58, 55 }, { 160, 60, 75 }, { 120, 52, 45 }, { 75, 66, 88 }, { 35, 58, 60 }, { -15, 70, 95 }, { 15, 64, 30 } };
        for (int i = 0; little > 0 && i < 10; ++i)
            Facing(kStar, Around(place[i][0], place[i][1]) + sky * (place[i][2] + std::sin(t * 3 + i) * 3), 8.5f + (i % 3) * 2.0f, ramp(t, 5.6f + i * 0.04f, 5.8f + i * 0.04f) * little, 0.25f);
        const float sweep = bump(t, 3.9f, 4.1f, 5.2f);
        if (sweep > 0) Add(kBars, Around(70 - 270 * ramp(t, 3.9f, 5.2f), 35) + sky * 20, flat * 26, sky * 20, sweep, t);
        static const float blocks[6] = { -150, -110, -60, 60, 110, 150 };
        for (int i = 0; show > 0 && i < 6; ++i) Add(kBars, Around(blocks[i], 55) + sky * 12, flat * 14, sky * 12, show, t, i + 1.0f);
        const float spots = ramp(t, 5.25f, 5.45f) * (1 - ramp(t, 9.5f, 9.8f));
        static const float angles[6] = { -130, -70, -20, 20, 70, 130 };
        for (int i = 0; spots > 0 && i < 6; ++i) {
            const V base = Around(angles[i], 80), in = norm(s_.feet - base), side{ -in.y, in.x, 0 };
            const V dir = norm(sky + in * (0.35f + 0.2f * std::sin(t * 0.9f + i)) + side * (0.35f * std::sin(t * 1.3f + i * 1.7f)));
            V across = cross(dir, base * -1.0f);
            across = len(across) > 0.01f ? norm(across) : flat;
            Add(kSpot, base, across * 22, dir * 260, spots, 0.5f + 0.5f * std::sin(t * 2 + i));
        }
        const float flash = bump(t, 5.2f, 5.3f, 5.6f), rays = bump(t, 5.25f, 5.4f, 6.0f) + 0.6f * bump(t, 8.2f, 8.5f, 9.7f), ring = bump(t, 8.2f, 8.4f, 9.6f);
        if (rays > 0 || ring > 0) Facing(kBurst, s_.chest + s_.ahead * 20, 70, 0, rays, ring, t * 2);
        if (flash > 0) Facing(kBurst, s_.chest - s_.ahead * 15, 55, flash);
    }

    static float Random(float a, float b) { return a + (b - a) * (std::rand() / static_cast<float>(RAND_MAX)); }
    static V Scatter() { return { Random(-1, 1), Random(-1, 1), Random(-1, 1) }; }
    void Emit(float dt) // sparks, stars, notes and shards
    {
        static const V colours[4] = { { 0.10f, 0.95f, 0.85f }, { 1, 0.30f, 0.62f }, { 1, 1, 1 }, { 0.49f, 1, 0.94f } }, pink{ 1.00f, 0.25f, 0.62f };
        const auto some = [dt](float perSecond) { return static_cast<int>(perSecond * dt + Random(0, 1)); };
        const auto add = [&](V p, V v, float life, float size, int kind, V colour) {
            if (bits_.size() < 700) bits_.push_back({ p, v, life, life, size, kind == 2 ? Random(-0.35f, 0.35f) : Random(0, 6.28f), kind, colour });
        };
        const auto any = [&] { return colours[std::rand() & 3]; };
        for (Bit& b : bits_) { b.life -= dt; b.p = b.p + b.v * dt; }
        bits_.erase(std::remove_if(bits_.begin(), bits_.end(), [](const Bit& b) { return b.life <= 0; }), bits_.end());
        if (s_.digit) {
            if (age_ > s_.age) for (int i = 0; i < 10; ++i) add(s_.mark + Scatter() * 4, Scatter() * 30, Random(0.2f, 0.4f), Random(0.8f, 1.5f), std::rand() % 2, any());
            if (age_ < 0.15f && s_.age >= 0.15f)
                for (int i = 0; i < 18; ++i) { const V out = norm(Scatter()); add(s_.mark + out * 8, out * Random(15, 45), Random(0.5f, 0.9f), Random(1.4f, 2.6f), 3, std::rand() % 3 ? pink : colours[0]); }
        }
        age_ = s_.digit ? s_.age : 9.0f;
        if (!s_.beam) return;
        const V side{ -s_.way.y, s_.way.x, 0 }, up{ 0, 0, 1 };
        if (s_.charge > 0.02f && s_.power < 0.05f)
            for (int i = some(90); i > 0; --i) { const V out = norm(Scatter()) * Random(18, 34); add(s_.from + out, out * -2.6f, 0.36f, Random(0.8f, 1.8f), std::rand() % 3 == 0, any()); }
        if (s_.power < 0.05f) return;
        const float seen = std::min(s_.length, 1400.0f);
        for (int i = some(150 * s_.power); i > 0; --i) {
            const float a = Random(0, 6.2831853f), r = 17 * Random(0.9f, 1.5f), z = seen * Random(0, 1) * Random(0.1f, 1);
            const V ring = side * std::cos(a) + up * std::sin(a);
            const int kind = std::rand() % 7 == 0 ? 2 : std::rand() % 2;
            add(s_.from + s_.way * z + ring * r, s_.way * Random(150, 500) + ring * Random(10, 60), Random(0.3f, 0.9f), kind == 2 ? Random(3.5f, 6) : Random(1, 2.8f), kind, any());
        }
        if (s_.wall) for (int i = some(170 * s_.power); i > 0; --i) add(s_.from + s_.way * (s_.length - 4), norm(s_.way * -0.8f + Scatter()) * Random(80, 340), Random(0.2f, 0.6f), Random(1, 2.6f), std::rand() % 4 == 0, any());
    }
};

} // namespace mikufx
