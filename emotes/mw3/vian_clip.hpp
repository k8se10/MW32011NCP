// Ported from VI Emotes v1.2.1, format 4 from v2.0.1 (poseplug/src/pose_core.hpp), MIT licence, Copyright (c) 2026 VI Emotes
// Contributors -- see LICENSE-VI-Emotes.txt. Clip format, sampling and maths, unchanged; the retarget half is
// replaced by iw5_rig.hpp, which targets the MW3 skeleton.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace vip {

struct V3 {
    float x = 0, y = 0, z = 0;
};
struct Q {
    float x = 0, y = 0, z = 0, w = 1;
};

inline V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline V3 operator*(V3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline float len(V3 a) { return std::sqrt(dot(a, a)); }
inline V3 norm(V3 a)
{
    const float l = len(a);
    return l > 1e-8f ? a * (1.0f / l) : V3{};
}

inline Q mul(Q a, Q b)
{
    return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
            a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}
inline Q conj(Q a) { return {-a.x, -a.y, -a.z, a.w}; }
inline Q qnorm(Q a)
{
    const float l = std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z + a.w * a.w);
    if (!(l > 1e-8f))
        return {};
    const float s = 1.0f / l;
    return {a.x * s, a.y * s, a.z * s, a.w * s};
}
inline V3 rotate(Q q, V3 v)
{
    const Q r = mul(mul(q, Q{v.x, v.y, v.z, 0}), conj(q));
    return {r.x, r.y, r.z};
}
inline float qdot(Q a, Q b) { return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w; }
// shortest-path normalized lerp/slerp
inline Q slerp(Q a, Q b, float t)
{
    float d = qdot(a, b);
    if (d < 0) {
        b = {-b.x, -b.y, -b.z, -b.w};
        d = -d;
    }
    if (d > 0.9995f)
        return qnorm({a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t});
    const float th = std::acos(d), s = std::sin(th);
    const float wa = std::sin((1 - t) * th) / s, wb = std::sin(t * th) / s;
    return {a.x * wa + b.x * wb, a.y * wa + b.y * wb, a.z * wa + b.z * wb, a.w * wa + b.w * wb};
}
// rotation that turns direction a into direction b (both unit)
inline Q from_to(V3 a, V3 b)
{
    const float d = dot(a, b);
    if (d < -0.9999f) {
        V3 axis = cross(a, V3{1, 0, 0});
        if (len(axis) < 1e-3f)
            axis = cross(a, V3{0, 1, 0});
        axis = norm(axis);
        return {axis.x, axis.y, axis.z, 0};
    }
    const V3 c = cross(a, b);
    return qnorm({c.x, c.y, c.z, 1 + d});
}
// quaternion of a rotation matrix given by its columns
inline Q from_columns(V3 c0, V3 c1, V3 c2)
{
    const float m00 = c0.x, m10 = c0.y, m20 = c0.z, m01 = c1.x, m11 = c1.y, m21 = c1.z, m02 = c2.x, m12 = c2.y,
                m22 = c2.z;
    const float tr = m00 + m11 + m22;
    Q q;
    if (tr > 0) {
        const float s = std::sqrt(tr + 1) * 2;
        q = {(m21 - m12) / s, (m02 - m20) / s, (m10 - m01) / s, 0.25f * s};
    } else if (m00 > m11 && m00 > m22) {
        const float s = std::sqrt(1 + m00 - m11 - m22) * 2;
        q = {0.25f * s, (m01 + m10) / s, (m02 + m20) / s, (m21 - m12) / s};
    } else if (m11 > m22) {
        const float s = std::sqrt(1 + m11 - m00 - m22) * 2;
        q = {(m01 + m10) / s, 0.25f * s, (m12 + m21) / s, (m02 - m20) / s};
    } else {
        const float s = std::sqrt(1 + m22 - m00 - m11) * 2;
        q = {(m02 + m20) / s, (m12 + m21) / s, 0.25f * s, (m10 - m01) / s};
    }
    return qnorm(q);
}

inline uint32_t joaat(const char* s)
{
    uint32_t h = 0;
    for (; *s; ++s) {
        char c = *s;
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a');
        h += static_cast<uint8_t>(c);
        h += h << 10;
        h ^= h >> 6;
    }
    h += h << 3;
    h ^= h >> 11;
    h += h << 15;
    return h;
}

// ---------------------------------------------------------------------------------------------
// .vian clip
// ---------------------------------------------------------------------------------------------

enum : uint32_t { kAlignNone = 0, kAlignChild = 1, kAlignParent = 2, kAlignAxis = 3, kModeMask = 3, kPelvis = 4, kBindDelta = 8 };
// Bit 2 changed meaning: clips whose rotations are anatomical frames (4) use it for "ground every frame" and moved the
// older meaning to 8.
enum : uint32_t { kClipMetres = 1, kClipGround = 2, kClipAnatomical = 4, kClipStandingOnly = 8 };

struct Entry {
    uint32_t tag = 0;
    uint32_t alt_tag = 0;    // version 3: a second name to try (0 = none)
    int32_t parent_entry = -1;
    int32_t child_entry = -1;
    uint32_t flags = 0;
    V3 dir; // v2: T-pose direction to the child in S space (x right, y forward, z up); v3: the bone's own axis;
            // v4: where the bone points at rest (to child_entry), in the clip's own space
    V3 palm; // v4: hands and fingers: which way the palm faces at rest, else zero
};

struct Clip {
    float fps = 30;
    uint32_t frames = 0;
    uint32_t version = 2;
    bool loop = true;
    uint32_t loop_start = 0; // frames before it play once (the intro)
    uint32_t intro_kept = 0; // loop_fix.hpp took frames out after this many; 0 = none, or from the very start
    uint32_t flags = 0;
    Q body;                  // the clip's T-pose body frame (right, forward, up) in S space
    std::vector<Entry> entries;
    std::vector<float> data; // per frame: 3 offset floats + 4 per entry
    float loop_blend = 0.0f; // tail frames over which shortest-path slerp closes the loop seam
    V3 loop_start_off{};     // off[loop_start]
    std::vector<Q> loop_start_q; // normalized q[loop_start] per entry

    [[nodiscard]] size_t stride() const { return 3 + 4 * entries.size(); }
    [[nodiscard]] float duration() const { return frames > 0 ? frames / fps : 0.0f; }
    [[nodiscard]] float intro_duration() const { return loop_start / fps; }
    [[nodiscard]] bool anatomical() const { return (flags & kClipAnatomical) != 0; }
    [[nodiscard]] bool standing_only() const { return (flags & (anatomical() ? kClipStandingOnly : kClipGround)) != 0; }

    bool load(const wchar_t* path, std::string& err)
    {
        FILE* f = nullptr;
        if (_wfopen_s(&f, path, L"rb") != 0 || !f) {
            err = "file not found";
            return false;
        }
        bool ok = false;
        char magic[4]{};
        uint32_t nb = 0, loopv = 0;
        if (std::fread(magic, 1, 4, f) == 4 && std::memcmp(magic, "VIAN", 4) == 0 &&
            std::fread(&version, 4, 1, f) == 1 && version >= 2 && version <= 4 && std::fread(&fps, 4, 1, f) == 1 &&
            std::fread(&frames, 4, 1, f) == 1 && std::fread(&nb, 4, 1, f) == 1 &&
            std::fread(&loopv, 4, 1, f) == 1 && nb > 0 && nb < 256 && frames > 0 && frames < 100000 &&
            fps > 1 && fps < 240) {
            loop = loopv != 0;
            ok = true;
            if (version >= 3)
                ok = std::fread(&loop_start, 4, 1, f) == 1 && std::fread(&flags, 4, 1, f) == 1 && loop_start < frames;
            entries.resize(nb);
            float fr[9];
            ok = ok && std::fread(fr, 4, 9, f) == 9;
            body = from_columns({fr[0], fr[1], fr[2]}, {fr[3], fr[4], fr[5]}, {fr[6], fr[7], fr[8]});
            for (auto& e : entries) {
                if (!ok)
                    break;
                float d[3];
                if (std::fread(&e.tag, 4, 1, f) != 1 || (version >= 3 && std::fread(&e.alt_tag, 4, 1, f) != 1) ||
                    std::fread(&e.parent_entry, 4, 1, f) != 1 || std::fread(&e.child_entry, 4, 1, f) != 1 ||
                    std::fread(&e.flags, 4, 1, f) != 1 || std::fread(d, 4, 3, f) != 3) {
                    ok = false;
                    break;
                }
                e.dir = {d[0], d[1], d[2]};
                if (version >= 4) {
                    if (std::fread(d, 4, 3, f) != 3) {
                        ok = false;
                        break;
                    }
                    e.palm = {d[0], d[1], d[2]};
                }
                if (e.parent_entry >= static_cast<int32_t>(nb) || e.child_entry >= static_cast<int32_t>(nb))
                    ok = false;
            }
            if (ok) {
                data.resize(stride() * frames);
                ok = std::fread(data.data(), sizeof(float), data.size(), f) == data.size();
            }
        }
        std::fclose(f);
        if (!ok) {
            err = "not a VI Emotes pose file (version 2, 3 or 4)";
            return false;
        }
        close_loop();
        return true;
    }

    void close_loop()
    {
        // Precompute C1-smooth shortest-path loop-seam closure toward loop_start so non-cyclic
        // source loops wrap cleanly without 1-frame snaps or shoulder/arm wind-up overshoot.
        loop_blend = 0.0f;
        loop_start_off = {};
        loop_start_q.clear();
        if (loop && frames > loop_start + 8u) {
            const size_t n_ent = entries.size();
            const size_t str = stride();
            const float* p_end = &data[(frames - 1u) * str];
            const float* p_ls = &data[loop_start * str];
            loop_start_off = {p_ls[0], p_ls[1], p_ls[2]};
            const float wrap_off = len(V3{p_ls[0] - p_end[0], p_ls[1] - p_end[1], p_ls[2] - p_end[2]});
            float max_step_off = 0.0f;
            for (uint32_t f_i = loop_start; f_i + 1u < frames; ++f_i) {
                const float* pa = &data[f_i * str];
                const float* pb = &data[(f_i + 1u) * str];
                const float d = len(V3{pb[0] - pa[0], pb[1] - pa[1], pb[2] - pa[2]});
                if (d > max_step_off)
                    max_step_off = d;
            }
            const float seam_off = std::fmax(0.0f, wrap_off - max_step_off * 1.35f - 0.012f);
            loop_start_q.resize(n_ent);
            auto abs_qdot = [](const float* a, const float* b) {
                const float la = std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2] + a[3] * a[3]);
                const float lb = std::sqrt(b[0] * b[0] + b[1] * b[1] + b[2] * b[2] + b[3] * b[3]);
                if (la < 1e-6f || lb < 1e-6f)
                    return 1.0f;
                const float d = std::fabs((a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3]) / (la * lb));
                return std::fmin(1.0f, d);
            };
            std::vector<float> min_step_dot(n_ent, 1.0f);
            for (uint32_t f_i = loop_start; f_i + 1u < frames; ++f_i) {
                const float* pa = &data[f_i * str];
                const float* pb = &data[(f_i + 1u) * str];
                for (size_t i = 0; i < n_ent; ++i) {
                    const float d = abs_qdot(pa + 3 + 4 * i, pb + 3 + 4 * i);
                    if (d < min_step_dot[i])
                        min_step_dot[i] = d;
                }
            }
            float seam_deg = 0.0f;
            for (size_t i = 0; i < n_ent; ++i) {
                const float* e0 = p_end + 3 + 4 * i;
                const float* l0 = p_ls + 3 + 4 * i;
                loop_start_q[i] = qnorm(Q{l0[0], l0[1], l0[2], l0[3]});
                const float wrap_deg = 2.0f * std::acos(abs_qdot(e0, l0)) * 57.29578f;
                const float max_step_deg = 2.0f * std::acos(min_step_dot[i]) * 57.29578f;
                // Only count excess discontinuity above the bone's own peak in-loop velocity so
                // fast cyclic loops (e.g. Take the L at 0.8s) are never clipped or softened.
                const float excess = std::fmax(0.0f, wrap_deg - max_step_deg * 1.35f - 6.0f);
                if (excess > seam_deg)
                    seam_deg = excess;
            }
            const float L = static_cast<float>(frames - loop_start);
            if (seam_deg > 90.0f || seam_off > 0.08f)
                loop_blend = std::fmin(10.0f, L * 0.25f);
            else if (seam_deg > 25.0f || seam_off > 0.03f)
                loop_blend = std::fmin(6.0f, L * 0.18f);
            else if (seam_deg > 6.0f || seam_off > 0.012f)
                loop_blend = std::fmin(3.0f, L * 0.12f);
        }
    }

    // frame position at time t: the intro once, then the loop part over and over
    void frame_at(float t, uint32_t& f0, uint32_t& f1, float& a) const
    {
        float fpos = std::fmax(0.0f, t * fps);
        const float n = static_cast<float>(frames);
        const float ls = static_cast<float>(loop_start);
        if (loop && fpos >= n) {
            fpos = ls + std::fmod(fpos - ls, n - ls);
        } else if (!loop && fpos > n - 1) {
            fpos = n - 1;
        }
        f0 = static_cast<uint32_t>(fpos);
        if (f0 >= frames)
            f0 = frames - 1;
        a = fpos - std::floor(fpos);
        if (f0 + 1 < frames)
            f1 = f0 + 1;
        else
            f1 = loop ? loop_start : f0;
    }

    // offset and rotations at time t (seconds), interpolated with seamless cyclic loop closure
    void sample(float t, V3& off, std::vector<Q>& out) const
    {
        const size_t nb = entries.size();
        out.resize(nb);
        float fpos = std::fmax(0.0f, t * fps);
        const float n = static_cast<float>(frames);
        const float ls = static_cast<float>(loop_start);
        if (loop && fpos >= n) {
            fpos = ls + std::fmod(fpos - ls, n - ls);
        } else if (!loop && fpos > n - 1.0f) {
            fpos = n - 1.0f;
        }
        float bw = 0.0f;
        float fpos_c = fpos;
        if (loop && loop_blend > 0.0f && loop_start_q.size() == nb && fpos >= ls) {
            const float L = n - ls;
            const float u = fpos - ls;
            if (u > L - loop_blend) {
                const float s = std::fmax(0.0f, std::fmin(1.0f, (u - (L - loop_blend)) / loop_blend));
                bw = s * s * (3.0f - 2.0f * s);
                fpos_c = std::fmin(fpos, n - 1.0f);
            }
        }
        uint32_t f0 = static_cast<uint32_t>(fpos_c);
        if (f0 >= frames)
            f0 = frames - 1;
        const float a = fpos_c - std::floor(fpos_c);
        uint32_t f1 = (f0 + 1 < frames) ? (f0 + 1) : ((loop && bw <= 0.0f) ? loop_start : f0);
        const float* p0 = &data[f0 * stride()];
        const float* p1 = &data[f1 * stride()];
        off = {p0[0] + (p1[0] - p0[0]) * a, p0[1] + (p1[1] - p0[1]) * a, p0[2] + (p1[2] - p0[2]) * a};
        for (size_t i = 0; i < nb; ++i) {
            const float* q0 = p0 + 3 + 4 * i;
            const float* q1 = p1 + 3 + 4 * i;
            out[i] = slerp(Q{q0[0], q0[1], q0[2], q0[3]}, Q{q1[0], q1[1], q1[2], q1[3]}, a);
        }
        if (bw > 0.0f) {
            off = off * (1.0f - bw) + loop_start_off * bw;
            for (size_t i = 0; i < nb; ++i)
                out[i] = slerp(out[i], loop_start_q[i], bw);
        }
    }
};

} // namespace vip
