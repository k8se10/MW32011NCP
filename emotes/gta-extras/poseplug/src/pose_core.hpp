// VI Emotes pose engine: retargets a .vian clip onto a skeleton described by its bind pose.
// Version 2 clips: per-bone world rotation deltas from a T-pose (Unity humanoid).
// Version 3 clips: per-bone world rotations of a RAGE skeleton whose bones point along their
// x axis (RDR2), intro + loop in one file, body offset in metres. No game or VISE dependency: the offline test
// and the plugin share this file.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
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

inline Q anatomical_frame(V3 direction, V3 forward, V3 up)
{
    const V3 x = norm(direction);
    V3 y = forward - x * dot(forward, x);
    if (len(y) < 1e-5f)
        y = up - x * dot(up, x);
    y = norm(y);
    return from_columns(x, y, norm(cross(x, y)));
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
// Bits 1 and 2 are as written in the files. CheesyPoofs346's converter for the imported (fn_) emotes numbers them its own
// way: it writes 7 (metres, exact ground, anatomical frame), and bit 4 is set by nothing else. Such clips are read into
// the internal bits below when they load (Clip::load), so both kinds of file mean the same.
enum : uint32_t { kClipMetres = 1, kClipGroundStandingOnly = 2, kClipExactGround = 16, kClipAnatomicalFrame = 32 };
enum : uint32_t { kImportExactGround = 2, kImportAnatomicalFrame = 4, kImportGroundStandingOnly = 8 };

struct Entry {
    uint32_t tag = 0;
    uint32_t alt_tag = 0;    // version 3: a second name to try (0 = none)
    int32_t parent_entry = -1;
    int32_t child_entry = -1;
    uint32_t flags = 0;
    V3 dir; // v2: T-pose direction to the child in S space (x right, y forward, z up); v3: the bone's own axis;
            // v4: the source bone's rest direction to its child_entry's source bone, in clip model space
    V3 palm; // v4: the source hand's rest palm normal (clip model space) for hand / finger bones, else zero
};

struct Clip {
    float fps = 30;
    uint32_t frames = 0;
    uint32_t version = 2;
    bool loop = true;
    uint32_t loop_start = 0; // frames before it play once (the intro)
    uint32_t flags = 0;
    Q body;                  // the clip's T-pose body frame (right, forward, up) in S space
    std::vector<Entry> entries;
    std::vector<float> data; // per frame: 3 offset floats + 4 per entry
    // Optional source prop-contact reference (CheesyPoofs346's props): seat height and pelvis-to-seat height.
    // Kept separate from the original animation bytes; absent for ordinary dances.
    std::vector<V3> prop_contact;
    float loop_blend = 0.0f; // tail frames over which shortest-path slerp closes the loop seam
    V3 loop_start_off{};     // off[loop_start]
    std::vector<Q> loop_start_q; // normalized q[loop_start] per entry

    // Set by loop_fix.hpp: once playback reaches frame `skip_at`, the next `skip` frames are passed over. The data,
    // and so every frame number shared with the prop tracks, stays as it is in the file.
    uint32_t skip_at = 0, skip = 0;

    [[nodiscard]] size_t stride() const { return 3 + 4 * entries.size(); }
    [[nodiscard]] float duration() const { return frames > 0 ? (frames - skip) / fps : 0.0f; }
    [[nodiscard]] float intro_duration() const { return (loop_start - skip) / fps; }

    // frame of the file at time t, before the loop wraps it
    [[nodiscard]] float file_frame(float t) const
    {
        const float f = std::fmax(0.0f, t * fps);
        return skip && f >= static_cast<float>(skip_at) ? f + static_cast<float>(skip) : f;
    }
    [[nodiscard]] uint32_t after(uint32_t f) const { return skip && f + 1 == skip_at ? skip_at + skip : f + 1; }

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
            std::fread(&version, 4, 1, f) == 1 && (version >= 2 && version <= 4) && std::fread(&fps, 4, 1, f) == 1 &&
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
                    float pn[3];
                    if (std::fread(pn, 4, 3, f) != 3) {
                        ok = false;
                        break;
                    }
                    e.palm = {pn[0], pn[1], pn[2]};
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
        if (version == 3 && (flags & kImportAnatomicalFrame)) {
            const uint32_t written = flags;
            flags = (written & kClipMetres) | ((written & kImportGroundStandingOnly) ? kClipGroundStandingOnly : 0u) |
                    ((written & kImportExactGround) ? kClipExactGround : 0u) | kClipAnatomicalFrame;
        }
        prop_contact.clear();
        FILE* contact_file = nullptr;
        const std::wstring contact_path = std::wstring(path) + L".contact";
        if (_wfopen_s(&contact_file, contact_path.c_str(), L"rb") == 0 && contact_file) {
            char cmagic[4]{};uint32_t cv = 0, cf = 0;float cr = 0;
            bool valid = std::fread(cmagic,1,4,contact_file)==4 && std::memcmp(cmagic,"VICP",4)==0 &&
                std::fread(&cv,4,1,contact_file)==1 && cv==1 && std::fread(&cr,4,1,contact_file)==1 && cr==fps &&
                std::fread(&cf,4,1,contact_file)==1 && cf==frames;
            if (valid) {
                prop_contact.resize(frames);
                for (auto& value : prop_contact) {
                    float pair[2]{};
                    if (std::fread(pair,4,2,contact_file)!=2 || !std::isfinite(pair[0]) || !std::isfinite(pair[1]) ||
                        std::fabs(pair[0])>4 || std::fabs(pair[1])>3) {valid=false;break;}
                    value={pair[0],pair[1],0};
                }
                if (std::fgetc(contact_file)!=EOF)valid=false;
            }
            std::fclose(contact_file);
            if (!valid) {prop_contact.clear();err="invalid source prop contact reference";return false;}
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
        float fpos = file_frame(t);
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
            f1 = after(f0);
        else
            f1 = loop ? loop_start : f0;
    }

    V3 sample_prop_contact(float t) const
    {
        if (prop_contact.size()!=frames || frames==0)return {};
        float fpos=std::fmax(0.0f,t*fps), n=static_cast<float>(frames), ls=static_cast<float>(loop_start);
        if (loop && fpos>=n)fpos=ls+std::fmod(fpos-ls,n-ls);
        else if (!loop)fpos=std::fmin(fpos,n-1);
        float bw=0;
        if (loop && loop_blend>0 && fpos>=ls && fpos>n-loop_blend) {
            const float u=std::fmax(0.0f,std::fmin(1.0f,(fpos-(n-loop_blend))/loop_blend));
            bw=u*u*(3-2*u);fpos=std::fmin(fpos,n-1);
        }
        const uint32_t a=std::min(frames-1,static_cast<uint32_t>(fpos));
        const uint32_t b=a+1<frames?a+1:(loop && bw==0?loop_start:a);
        V3 value=prop_contact[a]+(prop_contact[b]-prop_contact[a])*(fpos-std::floor(fpos));
        if (bw>0)value=value+(prop_contact[loop_start]-value)*bw;
        return value;
    }

    // offset and rotations at time t (seconds), interpolated with seamless cyclic loop closure
    void sample(float t, V3& off, std::vector<Q>& out) const
    {
        const size_t nb = entries.size();
        out.resize(nb);
        float fpos = file_frame(t);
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
        uint32_t f1 = (f0 + 1 < frames) ? after(f0) : ((loop && bw <= 0.0f) ? loop_start : f0);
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

// ---------------------------------------------------------------------------------------------
// Retarget onto one skeleton
// ---------------------------------------------------------------------------------------------

struct Skeleton {
    std::vector<int> parent;      // -1 for a root
    std::vector<Q> bind_rot;      // local
    std::vector<V3> bind_pos;     // local
    std::vector<int> entry_bone;  // per clip entry: bone index or -1
};

// Optional per-arm 2-bone analytic IK offset in the ped's canonical body frame:
// delta_body = { right (+X), forward (+Y), up (+Z) } in metres; weight in [0, 1].
// Keeps exact UpperArm/Forearm bone lengths (zero stretching) and preserves Hand world orientation.
struct HandIKTarget {
    V3 delta_body{};
    float weight = 0.0f;
};

struct Retarget {
    int bones = 0;
    std::vector<Q> bind_world_rot;
    std::vector<V3> bind_world_pos;
    std::vector<int> bone_entry;   // per bone: entry or -1
    std::vector<int> write;        // bones written, parents first
    std::vector<char> in_write;
    std::vector<Q> axis_fix;       // per entry: bone-axis convention fix (v3)
    std::vector<Q> target;         // per entry: world rotation of the bone for the clip's identity
    // v1.0.51 fingers: the RDR2-authored clips set the metacarpals (Finger10/20/30/40) closer together
    // than GTA VI's hand, so copying their world rotation fused neighbouring fingers. Mode 1 keeps the
    // game's own metacarpal (bind local, they barely move in the clips), mode 2 applies the clip's
    // local finger rotation on top of the game parent instead of the clip's world rotation.
    std::vector<Q> rest_turn;      // v4: per entry, the turn of the game bone onto the source rest pose
    std::vector<Q> target_bind;    // v4: target as prepared for the bind facing (the live basis turns it)
    int rest_turned = 0, rest_palm = 0;
    std::vector<uint8_t> finger_mode; // per entry: 0 clip world, 1 game metacarpal, 2 clip local on game parent
    bool keep_game_palm = true;
    int finger_fixed = 0;
    Q bind_basis;                  // basis from bind pose (for diagnostics)
    Q basis;                       // S space -> model space (live idle facing when available)
    V3 up_axis{0, 0, 1};           // unit up vector in model space
    float scale = 1.0f;            // clip offset units -> metres (or leg-length scale for v3)
    int pelvis = -1;
    int root_bone = -1;            // common parent of offset_bones (SKEL_ROOT) when present
    int body_bones[3]{-1, -1, -1}; // Head, L_UpperArm, R_UpperArm
    std::vector<int> offset_bones; // bones flagged in clip (pelvis, and spine root in v3)
    std::vector<int> pos_bones;    // bones that actually receive the body position offset
    std::vector<V3> pos_base;      // resting local pos of each bone in pos_bones
    std::vector<int> pos_slot;     // per bone: index in pos_bones or -1
    std::vector<Q> idle_local_rot; // resting local rot (bind or live standing idle)
    std::vector<V3> idle_local_pos;
    std::vector<Q> idle_world_rot;
    std::vector<V3> idle_world_pos;
    int leg_bones[8]{-1, -1, -1, -1, -1, -1, -1, -1}; // L/R Thigh, Calf, Foot, Toe0
    int arm_bones[2][3]{{-1, -1, -1}, {-1, -1, -1}};  // L/R UpperArm, Forearm, Hand (skeleton bone indices)
    int arm_clav[2]{-1, -1};                          // L/R Clavicle
    int arm_clav_write_idx[2]{-1, -1};                // indices into `write` for L/R Clavicle
    int arm_write_idx[2][3]{{-1, -1, -1}, {-1, -1, -1}}; // indices into `write` for L/R UpperArm, Forearm, Hand
    float arm_fa_rest_twist[2]{0.0f, 0.0f};           // L/R Forearm bind rest twist around +X (radians)
    bool arm_hinge_ok[2]{false, false};               // true when anatomical 1-DOF elbow hinge projection applies
    // v1.2.1: the v1.2 runtime arm corrections are opt-in (vi-emotes-pose.ini [arms]). Left off they
    // restore v1.1.1's arm retargeting: forearm twist / upper-arm roll and clavicle shrugs come from the
    // clip exactly as authored (the clips are already hinge-cleaned offline by the converters).
    bool use_elbow_hinge = false;    // force 1-DOF elbow hinge + GTA VI bind forearm twist (v1.2)
    bool use_clavicle_clamp = false; // soft-cap clavicles at ~32 deg from GTA VI bind (v1.2)
    bool use_foot_ik = true;         // 1.0.58: a foot that would sink into the floor is lifted by bending the knee
    float foot_ik_lift[2]{0.0f, 0.0f}; // last lift per foot (diagnostics)
    std::vector<int> leg_chain;    // ancestors + leg_bones in parents-first order
    std::vector<int> leg_parent_idx; // parent index inside leg_chain (-1 if root)
    int leg_idx_lf = -1, leg_idx_lto = -1, leg_idx_rf = -1, leg_idx_rto = -1;
    std::vector<int> body_chain;   // ancestors + write + leg_chain in parents-first order
    float leg_length = 0.0f;
    bool has_ground_ref = false;
    bool used_live_idle = false;
    bool used_live_basis = false;
    float ref_ankle_z = 0.0f;
    float ref_toe_z = 0.0f;
    bool has_toes = false;
    float ground_bias = 0.0f;      // subtracted along up_axis so lowest foot sits on floor
    // 1.0.56: per-frame ground bias. One bias for the whole clip came from its single lowest frame (a squat, a
    // landing), so on every other frame the planted foot hovered by that much (Toony Stride: 6 cm). Now each frame
    // whose lowest foot is near the floor puts it ON the floor; frames with both feet up (jumps, kicks) keep the
    // bias of the grounded frames around them, so jumps stay jumps. Smoothed (1.0.57: gaussian, 0.3 s).
    std::vector<float> bias_curve;
    std::vector<float> bias_fc;    // per-frame lowest-foot clearance (diagnostics)
    float bias_at(const Clip& clip, float t) const
    {
        if (bias_curve.empty() || bias_curve.size() != clip.frames || clip.frames == 0)
            return ground_bias;
        float fpos = std::fmax(0.0f, t * clip.fps);
        const float n = static_cast<float>(clip.frames);
        const float ls = static_cast<float>(clip.loop_start);
        if (clip.loop && fpos >= n && n > ls)
            fpos = ls + std::fmod(fpos - ls, n - ls);
        else if (fpos > n - 1.0f)
            fpos = n - 1.0f;
        uint32_t f0 = static_cast<uint32_t>(fpos);
        if (f0 >= clip.frames)
            f0 = clip.frames - 1;
        const float a = fpos - std::floor(fpos);
        const uint32_t f1 = (f0 + 1 < clip.frames) ? (f0 + 1) : (clip.loop ? clip.loop_start : f0);
        return bias_curve[f0] + (bias_curve[f1] - bias_curve[f0]) * a;
    }
    int mapped = 0;
    int axes_same = 0, axes_flipped = 0, axes_turned = 0; // v3: how the game's bone axes compare
    float axes_median_deg = 0;
    std::string turned_detail;     // bones with >= 20 deg child offset (for diagnostics)
    std::string note;

    // scratch
    std::vector<Q> world;
    std::vector<Q> deltas;
    std::vector<Q> fk_rot;
    std::vector<V3> fk_pos;

    int entry_bone(const Skeleton& s, int e) const { return e >= 0 && e < (int)s.entry_bone.size() ? s.entry_bone[e] : -1; }

    // World rotation of mapped bone b (clip entry e) under parent world pw, for the clip sample smp.
    Q entry_world(const Clip& clip, const Skeleton& s, int e, int b, const Q& pw, const std::vector<Q>& smp) const
    {
        const uint8_t fm = static_cast<size_t>(e) < finger_mode.size() ? finger_mode[e] : 0;
        if (fm == 1)
            return qnorm(mul(pw, s.bind_rot[b]));
        if (fm == 2) {
            const int pe = clip.entries[e].parent_entry;
            if (pe >= 0 && static_cast<size_t>(pe) < smp.size() && static_cast<size_t>(e) < smp.size()) {
                const Q lc = mul(mul(conj(axis_fix[pe]), mul(conj(smp[pe]), smp[e])), axis_fix[e]);
                return qnorm(mul(pw, lc));
            }
        }
        const Q d = mul(mul(basis, smp[e]), conj(basis));
        return qnorm(mul(d, target[e]));
    }

    bool is_ancestor(const Skeleton& s, int a, int b) const
    {
        for (int x = s.parent[b]; x >= 0; x = s.parent[x])
            if (x == a)
                return true;
        return false;
    }

    void rebuild_pos_slot()
    {
        pos_slot.assign(bones, -1);
        for (size_t k = 0; k < pos_bones.size(); ++k)
            if (pos_bones[k] >= 0 && pos_bones[k] < bones)
                pos_slot[pos_bones[k]] = static_cast<int>(k);
    }

    // Recomputes ground_bias for v3 clips so the lowest foot/toe contact across the clip
    // touches the standing ground plane (ref_ankle_z / ref_toe_z) without sinking or hovering.
    void recompute_ground_bias(const Clip& clip, const Skeleton& s)
    {
        ground_bias = 0.0f;
        has_ground_ref = false;
        if (clip.version < 3 || !(clip.flags & kClipMetres))
            return;
        if (leg_idx_lf < 0 || leg_idx_rf < 0 || pos_bones.empty() || leg_chain.empty())
            return;
        rebuild_pos_slot();

        std::vector<Q> r(leg_chain.size());
        std::vector<V3> p(leg_chain.size());
        const Q bc = conj(basis);
        const Q root_fix = used_live_idle ? Q{} : qnorm(mul(basis, conj(bind_basis)));
        const size_t str = clip.stride();
        const size_t n_ent = clip.entries.size();
        const bool has_loop_blend = clip.loop && clip.loop_blend > 0.0f && clip.loop_start_q.size() == n_ent;
        const float loop_len = static_cast<float>(clip.frames - clip.loop_start);
        // Direct discrete-frame lookup for leg_chain bones only (~8 bones vs 66) scans every frame
        // (including exact loop_blend tail slerp) with 0.0000m accuracy in <0.1 ms even on 1000+ frame clips.
        // Imported clips request every frame so brief foot contacts are not skipped.
        const uint32_t step = (clip.flags & kClipExactGround) ? 1u : (clip.frames > 2400u ? 2u : 1u);
        float min_clear = 1e9f;
        std::vector<float> fc(clip.frames, 1e9f);
        bias_curve.clear();
        for (uint32_t f = 0; f < clip.frames; f += step) {
            const float* fr = &clip.data[static_cast<size_t>(f) * str];
            float bw = 0.0f;
            if (has_loop_blend && f >= clip.loop_start) {
                const float u = static_cast<float>(f - clip.loop_start);
                if (u > loop_len - clip.loop_blend) {
                    const float sf = std::fmax(0.0f, std::fmin(1.0f, (u - (loop_len - clip.loop_blend)) / clip.loop_blend));
                    bw = sf * sf * (3.0f - 2.0f * sf);
                }
            }
            V3 off{fr[0], fr[1], fr[2]};
            if (bw > 0.0f)
                off = off * (1.0f - bw) + clip.loop_start_off * bw;
            V3 o = rotate(basis, off) * scale;
            o.x = std::fmax(-0.75f, std::fmin(0.75f, o.x));
            o.y = std::fmax(-0.75f, std::fmin(0.75f, o.y));
            o.z = std::fmax(-0.90f, std::fmin(0.85f, o.z));
            if ((clip.flags & kClipGroundStandingOnly) && dot(o, up_axis) < -0.20f)
                continue;
            for (size_t i = 0; i < leg_chain.size(); ++i) {
                const int b = leg_chain[i];
                const int pi = leg_parent_idx[i];
                const Q pw = pi >= 0 ? r[pi] : Q{};
                const int e = bone_entry[b];
                if (in_write[b]) {
                    if (e >= 0 && static_cast<size_t>(e) < n_ent) {
                        const float* qe = fr + 3 + 4 * static_cast<size_t>(e);
                        Q sq = qnorm(Q{qe[0], qe[1], qe[2], qe[3]});
                        if (bw > 0.0f)
                            sq = slerp(sq, clip.loop_start_q[static_cast<size_t>(e)], bw);
                        const Q d = mul(mul(basis, sq), bc);
                        r[i] = qnorm(mul(d, target[e]));
                    } else {
                        r[i] = qnorm(mul(pw, s.bind_rot[b]));
                    }
                } else {
                    r[i] = pi >= 0 ? qnorm(mul(pw, idle_local_rot[b])) : qnorm(mul(root_fix, idle_local_rot[b]));
                }
                V3 lp = idle_local_pos[b];
                const int pk = (b >= 0 && b < static_cast<int>(pos_slot.size())) ? pos_slot[b] : -1;
                if (pk >= 0 && pk < static_cast<int>(pos_base.size()))
                    lp = pos_base[pk] + rotate(conj(pw), o);
                p[i] = pi >= 0 ? (p[pi] + rotate(pw, lp)) : lp;
            }
            float c = std::fmin(dot(p[leg_idx_lf], up_axis) - ref_ankle_z, dot(p[leg_idx_rf], up_axis) - ref_ankle_z);
            if (has_toes) {
                if (leg_idx_lto >= 0)
                    c = std::fmin(c, dot(p[leg_idx_lto], up_axis) - ref_toe_z);
                if (leg_idx_rto >= 0)
                    c = std::fmin(c, dot(p[leg_idx_rto], up_axis) - ref_toe_z);
            }
            if (c < min_clear)
                min_clear = c;
            fc[f] = c;
            if (step > 1 && f + 1 < clip.frames)
                fc[f + 1] = c;
        }
        if (min_clear < 1e8f) {
            // Keep ground bias within realistic standing-height bounds so elevated/corrupt frames
            // can never lift a ped 30+ cm into the air.
            ground_bias = std::fmax(-0.12f, std::fmin(0.15f, min_clear));
            has_ground_ref = true;
            bias_fc = fc;
            build_bias_curve(fc, clip.fps, clip.loop, clip.loop_start);
        }
    }

    // per-frame bias from the per-frame lowest-foot clearance fc (see bias_curve)
    void build_bias_curve(const std::vector<float>& fc, float fps, bool loop, uint32_t loop_start)
    {
        const size_t n = fc.size();
        bias_curve.clear();
        if (n < 2)
            return;
        constexpr float kGrounded = 0.04f; // lowest foot within 4 cm of the floor: that foot stands on it
        std::vector<float> b(n, 0.0f);
        std::vector<uint8_t> g(n, 0);
        size_t ng = 0;
        for (size_t f = 0; f < n; ++f) {
            if (fc[f] < 1e8f && fc[f] <= kGrounded) {
                b[f] = fc[f];
                g[f] = 1;
                ++ng;
            }
        }
        if (ng == 0)
            return; // never on the floor: the single clip bias
        // feet-up frames: the bias of the grounded frames before / after them, blended across
        size_t prev = n;
        for (size_t f = 0; f < n; ++f) {
            if (g[f]) {
                if (prev == n) {
                    for (size_t k = 0; k < f; ++k)
                        b[k] = b[f];
                } else if (f > prev + 1) {
                    for (size_t k = prev + 1; k < f; ++k) {
                        const float u = static_cast<float>(k - prev) / static_cast<float>(f - prev);
                        b[k] = b[prev] + (b[f] - b[prev]) * u;
                    }
                }
                prev = f;
            }
        }
        for (size_t k = prev + 1; k < n; ++k)
            b[k] = b[prev];
        // 1.0.57: a wide gaussian (sigma 0.3 s), not +-3 frames. Following the planted foot step by step moved the
        // whole body up and down at every step (2-3 cm, Toony Stride): the ped hopped. Now the bias only follows
        // slow changes (a squat held, kneeling), the steps keep the clip's own bob. Looping clips smooth across the
        // loop seam, so there is no jump when the loop wraps.
        const float sig = std::fmax(1.0f, 0.30f * fps);
        const long long rad = static_cast<long long>(std::ceil(3.0f * sig));
        const long long nn = static_cast<long long>(n);
        const long long ls = loop && loop_start < n ? static_cast<long long>(loop_start) : nn;
        const long long ll = nn - ls;
        bias_curve.assign(n, 0.0f);
        for (long long f = 0; f < nn; ++f) {
            float sum = 0.0f, wsum = 0.0f, sq = 0.0f;
            for (long long d = -rad; d <= rad; ++d) {
                long long k = f + d;
                if (ll >= 2 && f >= ls) { // loop frames: circular inside the loop
                    k = ls + ((k - ls) % ll + ll) % ll;
                } else if (ll >= 2 && k >= nn) {
                    k = ls + (k - ls) % ll;
                } else {
                    k = std::max(0LL, std::min(nn - 1, k));
                }
                const float w = std::exp(-0.5f * static_cast<float>(d * d) / (sig * sig));
                sum += b[static_cast<size_t>(k)] * w;
                sq += b[static_cast<size_t>(k)] * b[static_cast<size_t>(k)] * w;
                wsum += w;
            }
            // 1.0.58: half a standard deviation above the mean planted level: the body sits a bit lower, so the
            // stance foot floats less; where it would dip under the floor the foot IK (evaluate) lifts it
            const float mean = sum / wsum;
            const float sd = std::sqrt(std::fmax(0.0f, sq / wsum - mean * mean));
            bias_curve[static_cast<size_t>(f)] = std::fmax(-0.12f, std::fmin(0.15f, mean + 0.5f * sd));
        }
        // intro -> loop: the first loop frame is smoothed across the seam (the loop's end), the intro frames before
        // it across the intro; the intro's last second eases onto the loop's value so that switch has no step either
        if (ll >= 2 && ls > 0 && ls < nn) {
            float sum = 0.0f, wsum = 0.0f, sq = 0.0f;
            for (long long d = -rad; d <= rad; ++d) {
                const long long k = std::max(0LL, std::min(nn - 1, ls + d));
                const float w = std::exp(-0.5f * static_cast<float>(d * d) / (sig * sig));
                sum += b[static_cast<size_t>(k)] * w;
                sq += b[static_cast<size_t>(k)] * b[static_cast<size_t>(k)] * w;
                wsum += w;
            }
            const float mean = sum / wsum;
            const float sd = std::sqrt(std::fmax(0.0f, sq / wsum - mean * mean));
            const float delta = bias_curve[static_cast<size_t>(ls)] - std::fmax(-0.12f, std::fmin(0.15f, mean + 0.5f * sd));
            const long long f0 = std::max(0LL, ls - rad);
            for (long long f = f0; f < ls; ++f) {
                const float u = static_cast<float>(f - f0 + 1) / static_cast<float>(ls - f0 + 1);
                bias_curve[static_cast<size_t>(f)] += delta * u * u * (3.0f - 2.0f * u);
            }
        }
    }

    // Configures the actual offset target bones, live facing direction, and standing-idle
    // ground reference pose read from the unmodified game animation frame.
    void configure_grounding(const Clip& clip, const Skeleton& s, const std::vector<int>& chosen_pos_bones,
                             const std::vector<Q>& live_lrot, const std::vector<V3>& live_lpos,
                             bool live_legs_complete = true, bool allow_flip = true)
    {
        used_live_idle = false;
        used_live_basis = false;
        if (static_cast<int>(live_lrot.size()) == bones && static_cast<int>(live_lpos.size()) == bones) {
            // Compute world pose of body_chain (legs + torso + shoulders + head) from live idle frame
            std::vector<Q> lwr = bind_world_rot;
            std::vector<V3> lwp = bind_world_pos;
            for (int b : body_chain) {
                const int p = s.parent[b];
                if (p < 0) {
                    lwr[b] = qnorm(live_lrot[b]);
                    lwp[b] = live_lpos[b];
                } else {
                    lwr[b] = qnorm(mul(lwr[p], live_lrot[b]));
                    lwp[b] = lwp[p] + rotate(lwr[p], live_lpos[b]);
                }
            }
            const int head = body_bones[0];
            const int lt = leg_bones[0], lf = leg_bones[2], lto = leg_bones[3];
            const int rt = leg_bones[4], rf = leg_bones[6], rto = leg_bones[7];
            bool standing = false;
            if (live_legs_complete && pelvis >= 0 && lf >= 0 && rf >= 0 && leg_length > 0.3f) {
                const float dl = dot(lwp[pelvis] - lwp[lf], up_axis);
                const float dr = dot(lwp[pelvis] - lwp[rf], up_axis);
                const float bind_ankle_z = std::fmin(dot(bind_world_pos[lf], up_axis), dot(bind_world_pos[rf], up_axis));
                const float live_ankle_z = std::fmin(dot(lwp[lf], up_axis), dot(lwp[rf], up_axis));
                bool upright = true;
                if (head >= 0) {
                    const V3 torso = norm(lwp[head] - lwp[pelvis]);
                    if (len(torso) > 0.5f && dot(torso, up_axis) < 0.90f)
                        upright = false;
                }
                if (root_bone >= 0 && root_bone < bones) {
                    if (len(live_lpos[root_bone] - s.bind_pos[root_bone]) > 0.12f)
                        upright = false;
                    const Q root_delta = mul(lwr[root_bone], conj(bind_world_rot[root_bone]));
                    if (dot(rotate(root_delta, up_axis), up_axis) < 0.96f)
                        upright = false;
                }
                standing = upright && (dl > 0.65f * leg_length && dr > 0.65f * leg_length && dl < 1.25f * leg_length &&
                                       dr < 1.25f * leg_length) &&
                           (live_ankle_z <= bind_ankle_z + 0.15f);
            }
            if (standing) {
                used_live_idle = true;
                for (int b : body_chain) {
                    idle_local_rot[b] = qnorm(live_lrot[b]);
                    idle_local_pos[b] = live_lpos[b];
                    idle_world_rot[b] = lwr[b];
                    idle_world_pos[b] = lwp[b];
                }
                ref_ankle_z = std::fmin(dot(lwp[lf], up_axis), dot(lwp[rf], up_axis));
                if (has_toes && lto >= 0 && rto >= 0)
                    ref_toe_z = std::fmin(dot(lwp[lto], up_axis), dot(lwp[rto], up_axis));
            }
            // Align horizontal facing (yaw) to the ped's live pose orientation (even if slightly
            // crouched or mid-transition) so the emote always faces where the ped is looking.
            const int la = body_bones[1], ra = body_bones[2];
            // allow_flip = false (group emote partners): the script turned the entity on purpose, so the
            // facing comes from the skeleton's bind pose (the same for every ped, see the flip below) and not
            // from the live pose, which can be mid-turn or twisted right after the teleport
            const std::vector<V3>& fp = allow_flip ? lwp : bind_world_pos;
            V3 r_sum{};
            if (la >= 0 && ra >= 0) {
                V3 r_sh = fp[ra] - fp[la];
                r_sh = norm(r_sh - up_axis * dot(r_sh, up_axis));
                if (len(r_sh) > 0.5f)
                    r_sum = r_sum + r_sh;
            }
            if (lt >= 0 && rt >= 0) {
                V3 r_hip = fp[rt] - fp[lt];
                r_hip = norm(r_hip - up_axis * dot(r_hip, up_axis));
                if (len(r_hip) > 0.5f)
                    r_sum = r_sum + r_hip;
            }
            if (len(r_sum) > 0.5f) {
                const V3 live_right = norm(r_sum - up_axis * dot(r_sum, up_axis));
                const V3 live_fwd = cross(up_axis, live_right);
                // Snap to exact model-space forward (+Y or -Y relative to bind_basis) so the
                // emote faces where the ped is looking without baking idle shoulder twist or
                // mid-turn yaw into walking emotes (which causes sideways foot-sliding).
                // the clip's own forward (+Y in RDR2 clips, the body frame's forward column in v4: Fortnite faces -Y)
                const V3 bind_fwd = norm(rotate(qnorm(mul(bind_basis, clip.body)), V3{0, 1, 0}));
                // The skeleton's bind pose faces the opposite way of a ped standing in the game (tested in
                // game: 1.0.25 without the flip and 1.0.26 deciding from the bind pose both came out 180 deg
                // wrong), so a partner decided from the bind pose takes the other basis.
                const bool flip = len(bind_fwd) > 0.5f && ((dot(live_fwd, bind_fwd) < 0.0f) != !allow_flip);
                if (flip) {
                    const Q flip180{up_axis.x, up_axis.y, up_axis.z, 0.0f};
                    basis = qnorm(mul(flip180, bind_basis));
                } else {
                    basis = bind_basis;
                }
                used_live_basis = true;
                if (clip.version >= 4) {
                    // v4 targets are whole rest turns in the bind facing: turn all of them with the basis
                    const Q turn = qnorm(mul(basis, conj(bind_basis)));
                    for (size_t e = 0; e < clip.entries.size() && e < target_bind.size(); ++e)
                        target[e] = qnorm(mul(turn, target_bind[e]));
                } else {
                    for (size_t e = 0; e < clip.entries.size(); ++e) {
                        if ((clip.entries[e].flags & kModeMask) == kAlignAxis && e < axis_fix.size())
                            target[e] = qnorm(mul(basis, axis_fix[e]));
                    }
                }
            }
        }
        if (clip.flags & kClipAnatomicalFrame) {
            // A model's mesh bind pose is not necessarily its upright standing posture.
            // Use the validated, unmodified idle snapshot for imported torso deltas. Keep
            // the source bend/twist animation, and never calibrate from a crouch or an
            // incomplete snapshot. Cached clip switches reuse the same idle snapshot.
            const Q heading = qnorm(mul(basis, conj(bind_basis)));
            for (size_t e = 0; e < clip.entries.size(); ++e) {
                const Entry& en = clip.entries[e];
                const int b = entry_bone(s, static_cast<int>(e));
                if ((en.flags & kModeMask) != kAlignAxis || !(en.flags & kBindDelta) || b < 0)
                    continue;
                target[e] = used_live_idle ? idle_world_rot[b] : qnorm(mul(heading, bind_world_rot[b]));
                axis_fix[e] = qnorm(mul(conj(basis), target[e]));
            }
        }
        if (!chosen_pos_bones.empty()) {
            pos_bones = chosen_pos_bones;
            pos_base.resize(pos_bones.size());
            for (size_t k = 0; k < pos_bones.size(); ++k) {
                const int b = pos_bones[k];
                pos_base[k] = (b >= 0 && b < bones) ? idle_local_pos[b] : V3{};
            }
        }
        recompute_ground_bias(clip, s);
    }

    bool prepare(const Clip& clip, const Skeleton& s)
    {
        bones = static_cast<int>(s.parent.size());
        bind_world_rot.assign(bones, Q{});
        bind_world_pos.assign(bones, V3{});
        for (int b = 0; b < bones; ++b) {
            const int p = s.parent[b];
            if (p >= b) {
                note = "bone order is not parents-first";
                return false;
            }
            if (p < 0) {
                bind_world_rot[b] = qnorm(s.bind_rot[b]);
                bind_world_pos[b] = s.bind_pos[b];
            } else {
                bind_world_rot[b] = qnorm(mul(bind_world_rot[p], s.bind_rot[b]));
                bind_world_pos[b] = bind_world_pos[p] + rotate(bind_world_rot[p], s.bind_pos[b]);
            }
        }
        const size_t ne = clip.entries.size();
        bone_entry.assign(bones, -1);
        mapped = 0;
        pelvis = -1;
        std::vector<int> flagged;
        for (size_t e = 0; e < ne; ++e) {
            const int b = entry_bone(s, static_cast<int>(e));
            if (b >= 0 && b < bones && bone_entry[b] < 0) {
                bone_entry[b] = static_cast<int>(e);
                ++mapped;
                if (clip.entries[e].flags & kPelvis) {
                    if (pelvis < 0)
                        pelvis = b;
                    flagged.push_back(b);
                }
            }
        }
        if (pelvis < 0 || mapped < 8) {
            note = "too few bones found (pelvis missing or fewer than 8)";
            return false;
        }
        // the offset moves the flagged bones that have no flagged ancestor (siblings move together)
        offset_bones.clear();
        for (int b : flagged) {
            bool under = false;
            for (int o : flagged)
                if (o != b && is_ancestor(s, o, b))
                    under = true;
            if (!under)
                offset_bones.push_back(b);
        }

        // model-space basis from the body: up = pelvis -> head, right = left arm -> right arm
        auto bone_of = [&](const char* name) {
            const uint32_t tag = joaat(name);
            for (size_t e = 0; e < ne; ++e)
                if (clip.entries[e].tag == tag)
                    return entry_bone(s, static_cast<int>(e));
            return -1;
        };
        const int head = bone_of("SKEL_Head"), la = bone_of("SKEL_L_UpperArm"), ra = bone_of("SKEL_R_UpperArm");
        const int lc_cl = bone_of("SKEL_L_Clavicle"), lfa = bone_of("SKEL_L_Forearm"), lhd = bone_of("SKEL_L_Hand");
        const int rc_cl = bone_of("SKEL_R_Clavicle"), rfa = bone_of("SKEL_R_Forearm"), rhd = bone_of("SKEL_R_Hand");
        const int lt = bone_of("SKEL_L_Thigh"), lc = bone_of("SKEL_L_Calf"), lf = bone_of("SKEL_L_Foot"), lto = bone_of("SKEL_L_Toe0");
        const int rt = bone_of("SKEL_R_Thigh"), rc = bone_of("SKEL_R_Calf"), rf = bone_of("SKEL_R_Foot"), rto = bone_of("SKEL_R_Toe0");
        body_bones[0] = head;
        body_bones[1] = la;
        body_bones[2] = ra;
        arm_clav[0] = lc_cl;
        arm_clav[1] = rc_cl;
        arm_bones[0][0] = la;
        arm_bones[0][1] = lfa;
        arm_bones[0][2] = lhd;
        arm_bones[1][0] = ra;
        arm_bones[1][1] = rfa;
        arm_bones[1][2] = rhd;
        leg_bones[0] = lt;
        leg_bones[1] = lc;
        leg_bones[2] = lf;
        leg_bones[3] = lto;
        leg_bones[4] = rt;
        leg_bones[5] = rc;
        leg_bones[6] = rf;
        leg_bones[7] = rto;

        basis = Q{};
        if (head >= 0 && la >= 0 && ra >= 0) {
            const V3 up = norm(bind_world_pos[head] - bind_world_pos[pelvis]);
            V3 right = bind_world_pos[ra] - bind_world_pos[la];
            right = norm(right - up * dot(right, up));
            const V3 fwd = cross(up, right);
            if (len(up) > 0.5f && len(right) > 0.5f)
                basis = qnorm(mul(from_columns(right, fwd, up), conj(clip.body)));
        }
        bind_basis = basis;
        up_axis = norm(rotate(qnorm(mul(basis, clip.body)), V3{0, 0, 1}));
        if (len(up_axis) < 0.5f)
            up_axis = {0, 0, 1};

        leg_length = 0.0f;
        {
            float sum = 0.0f;
            int cnt = 0;
            if (lt >= 0 && lc >= 0 && lf >= 0) {
                sum += len(bind_world_pos[lt] - bind_world_pos[lc]) + len(bind_world_pos[lc] - bind_world_pos[lf]);
                ++cnt;
            }
            if (rt >= 0 && rc >= 0 && rf >= 0) {
                sum += len(bind_world_pos[rt] - bind_world_pos[rc]) + len(bind_world_pos[rc] - bind_world_pos[rf]);
                ++cnt;
            }
            if (cnt > 0)
                leg_length = sum / static_cast<float>(cnt);
        }

        scale = 1.0f;
        if (!(clip.flags & kClipMetres) && lf >= 0) {
            const float h = len(bind_world_pos[pelvis] - bind_world_pos[lf]);
            if (h > 0.3f && h < 3.0f)
                scale = h * 1.08f;
        } else if (clip.version >= 3 && (clip.flags & kClipMetres) && leg_length > 0.35f && leg_length < 1.5f) {
            // Scale RDR2 root translation (~0.86m leg length) to the target ped's actual leg length
            scale = std::fmax(0.70f, std::fmin(1.30f, leg_length / 0.86f));
        }

        root_bone = -1;
        if (pelvis >= 0 && s.parent[pelvis] >= 0) {
            const int cand = s.parent[pelvis];
            bool common = true;
            for (int b : offset_bones)
                if (b != cand && !is_ancestor(s, cand, b))
                    common = false;
            if (common)
                root_bone = cand;
        }

        // world rotation per entry for the clip's reference
        std::vector<Q> fix(ne, Q{});
        std::vector<char> fix_set(ne, 0);
        std::vector<float> angles;
        axes_same = axes_flipped = axes_turned = 0;
        turned_detail.clear();
        target.assign(ne, Q{});
        rest_turn.assign(ne, Q{});
        rest_turned = rest_palm = 0;
        // v4 (rest-delta clips, retarget after dreddsy/GTA-6-Emotes): the game bone is first turned so it
        // points where the source bone points at rest (and, for hands / fingers, so the palm planes match),
        // then the clip's per-frame delta from the source rest pose is applied on top of it.
        V3 game_palm_n[2]{};
        int game_hand[2] = {-1, -1};
        if (clip.version >= 4) {
            const char* nm[2][4] = {{"SKEL_L_Finger11", "SKEL_L_Finger41", "SKEL_L_Finger21", "SKEL_L_Hand"},
                                    {"SKEL_R_Finger11", "SKEL_R_Finger41", "SKEL_R_Finger21", "SKEL_R_Hand"}};
            for (int side = 0; side < 2; ++side) {
                const int i1 = bone_of(nm[side][0]), p1 = bone_of(nm[side][1]), m1 = bone_of(nm[side][2]), h = bone_of(nm[side][3]);
                game_hand[side] = h;
                if (i1 >= 0 && p1 >= 0 && m1 >= 0 && h >= 0) {
                    const V3 n = cross(bind_world_pos[i1] - bind_world_pos[p1], bind_world_pos[m1] - bind_world_pos[h]);
                    if (len(n) > 1e-6f)
                        game_palm_n[side] = norm(n);
                }
            }
        }
        for (size_t e = 0; e < ne; ++e) {
            const Entry& en = clip.entries[e];
            const int b = entry_bone(s, static_cast<int>(e));
            if (b < 0)
                continue;
            const uint32_t mode = en.flags & kModeMask;
            if (clip.version >= 4) {
                Q al{};
                if (mode == kAlignAxis && en.child_entry >= 0) {
                    const int c = entry_bone(s, en.child_entry);
                    const V3 t = rotate(basis, en.dir);
                    if (c >= 0 && len(t) > 0.5f) {
                        const V3 a = bind_world_pos[c] - bind_world_pos[b];
                        if (len(a) > 1e-4f) {
                            const V3 an = norm(a), tn = norm(t);
                            al = from_to(an, tn);
                            ++rest_turned;
                            int side = -1;
                            for (int sd = 0; sd < 2; ++sd)
                                if (game_hand[sd] >= 0 && (b == game_hand[sd] || is_ancestor(s, game_hand[sd], b)))
                                    side = sd;
                            if (side >= 0 && len(en.palm) > 0.5f && len(game_palm_n[side]) > 0.5f) {
                                // twist about the bone so the game palm normal lands in the source palm's plane
                                const V3 n = rotate(al, game_palm_n[side]);
                                const V3 bn = norm(rotate(basis, en.palm));
                                const V3 p = n - tn * dot(n, tn), r = bn - tn * dot(bn, tn);
                                if (len(p) > 1e-4f && len(r) > 1e-4f) {
                                    const V3 pu = norm(p), ru = norm(r);
                                    const float tw = std::atan2(dot(cross(pu, ru), tn), dot(pu, ru));
                                    const float sh = std::sin(0.5f * tw);
                                    al = qnorm(mul(Q{tn.x * sh, tn.y * sh, tn.z * sh, std::cos(0.5f * tw)}, al));
                                    ++rest_palm;
                                }
                            }
                        }
                    }
                } else if (mode == kAlignParent && en.parent_entry >= 0) {
                    al = rest_turn[en.parent_entry];
                }
                rest_turn[e] = al;
                fix[e] = Q{};
                fix_set[e] = 1;
                target[e] = qnorm(mul(al, bind_world_rot[b]));
                continue;
            }
            if (mode == kAlignAxis) {
                if (clip.flags & kClipAnatomicalFrame) {
                    if (en.flags & kBindDelta) {
                        // Torso motion is relative to the source rest pose. Preserve the taller
                        // target's own neutral spine curve rather than transplanting source posture.
                        fix[e] = qnorm(mul(conj(basis), bind_world_rot[b]));
                        fix_set[e] = 1;
                        target[e] = bind_world_rot[b];
                        continue;
                    }
                    // Imported frames remove the source bind twist. Calibrate both target axes,
                    // including pelvis/spine landmarks on separate branches of the game rig.
                    int c = -1, p = -1;
                    for (int ce = en.child_entry, guard = 0; ce >= 0 && guard < 64; ce = clip.entries[ce].child_entry, ++guard)
                        if ((c = entry_bone(s, ce)) >= 0) break;
                    for (int pe = en.parent_entry, guard = 0; pe >= 0 && guard < 64; pe = clip.entries[pe].parent_entry, ++guard)
                        if ((p = entry_bone(s, pe)) >= 0) break;
                    V3 direction = rotate(bind_world_rot[b], V3{1, 0, 0});
                    if (c >= 0 && len(bind_world_pos[c] - bind_world_pos[b]) > 1e-5f)
                        direction = bind_world_pos[c] - bind_world_pos[b];
                    else if (p >= 0 && len(bind_world_pos[b] - bind_world_pos[p]) > 1e-5f)
                        direction = bind_world_pos[b] - bind_world_pos[p];
                    const Q body_frame = qnorm(mul(bind_basis, clip.body));
                    const Q reference = anatomical_frame(direction, rotate(body_frame, V3{0, 1, 0}),
                                                        rotate(body_frame, V3{0, 0, 1}));
                    fix[e] = qnorm(mul(conj(reference), bind_world_rot[b]));
                    fix_set[e] = 1;
                    target[e] = qnorm(mul(basis, fix[e]));
                    continue;
                }
                // The clip bone points along en.dir in its own frame. Find the game bone's own
                // direction to the nearest mapped bone down the clip's chain, and turn it onto dir.
                int c = -1;
                for (int ce = en.child_entry, guard = 0; ce >= 0 && guard < 64; ce = clip.entries[ce].child_entry, ++guard) {
                    const int cb = entry_bone(s, ce);
                    if (cb >= 0 && is_ancestor(s, b, cb)) {
                        c = cb;
                        break;
                    }
                }
                Q g{};
                bool have = false;
                if (c >= 0) {
                    const V3 dw = bind_world_pos[c] - bind_world_pos[b];
                    if (len(dw) > 1e-3f) {
                        const V3 l = norm(rotate(conj(bind_world_rot[b]), dw));
                        const V3 d = norm(en.dir);
                        const float cs = std::fmax(-1.0f, std::fmin(1.0f, dot(l, d)));
                        const float deg = std::acos(cs) * 57.29578f;
                        angles.push_back(deg);
                        if (deg >= 20.0f && turned_detail.size() < 96) {
                            char tmp[32];
                            std::snprintf(tmp, sizeof(tmp), "%se%zu(%.0fd)", turned_detail.empty() ? "" : ",", e, deg);
                            turned_detail += tmp;
                        }
                        if (deg < 45.0f) {
                            ++axes_same;          // same convention (child offset < 45 deg): keep RAGE twist exactly
                        } else if (deg > 135.0f) {
                            ++axes_flipped;
                            g = Q{0, 0, 1, 0};    // pointing the other way: half turn about z
                        } else {
                            ++axes_turned;
                            g = from_to(l, d);
                        }
                        have = true;
                    }
                }
                if (!have && en.parent_entry >= 0 && fix_set[en.parent_entry])
                    g = fix[en.parent_entry];     // a leaf: like its parent
                fix[e] = g;
                fix_set[e] = 1;
                target[e] = qnorm(mul(basis, g));
                continue;
            }
            if (mode == kAlignChild) {
                const int c = entry_bone(s, en.child_entry);
                if (c >= 0) {
                    const V3 dg = norm(bind_world_pos[c] - bind_world_pos[b]);
                    const V3 du = norm(rotate(basis, en.dir));
                    if (len(dg) > 0.5f && len(du) > 0.5f)
                        fix[e] = from_to(dg, du);
                }
            } else if (mode == kAlignParent && en.parent_entry >= 0) {
                fix[e] = fix[en.parent_entry];
            }
            fix_set[e] = 1;
            target[e] = qnorm(mul(fix[e], bind_world_rot[b]));
        }
        axis_fix = fix;
        target_bind = target;
        finger_mode.assign(ne, 0);
        finger_fixed = 0;
        // The imports (anatomical frame) bring their own finger fix (CheesyPoofs346's, tested in game on this hand): not this one
        if (keep_game_palm && clip.version == 3 && !(clip.flags & kClipAnatomicalFrame)) {
            for (const char* side : {"L", "R"}) {
                for (int f = 0; f < 5; ++f) {
                    for (int k = 0; k < 4; ++k) {
                        char nm[32];
                        std::snprintf(nm, sizeof(nm), "SKEL_%s_Finger%d%d", side, f, k);
                        const uint32_t tag = joaat(nm);
                        for (size_t e = 0; e < ne; ++e) {
                            const Entry& en = clip.entries[e];
                            if (en.tag != tag || (en.flags & kModeMask) != kAlignAxis)
                                continue;
                            const int b = entry_bone(s, static_cast<int>(e));
                            const int pe = en.parent_entry;
                            if (b < 0 || pe < 0 || static_cast<size_t>(pe) >= ne || entry_bone(s, pe) != s.parent[b])
                                break;
                            if (k == 0 && f >= 1)
                                finger_mode[e] = 1;
                            else if (k >= 1)
                                finger_mode[e] = 2;
                            if (finger_mode[e])
                                ++finger_fixed;
                            break;
                        }
                    }
                }
            }
        }
        axes_median_deg = 0;
        if (!angles.empty()) {
            std::vector<float> sorted = angles;
            std::sort(sorted.begin(), sorted.end());
            axes_median_deg = sorted[sorted.size() / 2];
        }

        // bones to write: every mapped bone and every non-root ancestor of one
        in_write.assign(bones, 0);
        for (int b = 0; b < bones; ++b) {
            if (bone_entry[b] < 0)
                continue;
            for (int x = b; x >= 0 && s.parent[x] >= 0 && !in_write[x]; x = s.parent[x])
                in_write[x] = 1;
        }
        write.clear();
        for (int b = 0; b < bones; ++b)
            if (in_write[b])
                write.push_back(b);
        world.assign(bones, Q{});

        // Precompute arm write-indices and GTA VI's own forearm rest twist around +X from s.bind_rot
        // so evaluate() can enforce an exact anatomical 1-DOF +Z elbow hinge on all v3 clips.
        for (int side = 0; side < 2; ++side) {
            arm_hinge_ok[side] = false;
            arm_fa_rest_twist[side] = 0.0f;
            arm_clav_write_idx[side] = -1;
            if (arm_clav[side] >= 0) {
                for (size_t wi = 0; wi < write.size(); ++wi) {
                    if (write[wi] == arm_clav[side]) {
                        arm_clav_write_idx[side] = static_cast<int>(wi);
                        break;
                    }
                }
            }
            for (int k = 0; k < 3; ++k) {
                arm_write_idx[side][k] = -1;
                const int ab = arm_bones[side][k];
                if (ab >= 0) {
                    for (size_t wi = 0; wi < write.size(); ++wi) {
                        if (write[wi] == ab) {
                            arm_write_idx[side][k] = static_cast<int>(wi);
                            break;
                        }
                    }
                }
            }
            const int ua = arm_bones[side][0];
            const int fa = arm_bones[side][1];
            if (clip.version >= 3 && ua >= 0 && fa >= 0 && s.parent[fa] == ua && arm_write_idx[side][0] >= 0 &&
                arm_write_idx[side][1] >= 0) {
                const int eu = bone_entry[ua];
                const int ef = bone_entry[fa];
                // Only apply when UpperArm and Forearm share RAGE's native +X axis convention (axis_fix ~ identity)
                if (eu >= 0 && ef >= 0 && std::fabs(axis_fix[eu].w) > 0.99f && std::fabs(axis_fix[ef].w) > 0.99f) {
                    const Q bq = qnorm(s.bind_rot[fa]);
                    const V3 fx = rotate(bq, V3{1, 0, 0});
                    const float b_bend = std::atan2(fx.y, fx.x);
                    const Q rz_inv{0, 0, std::sin(-0.5f * b_bend), std::cos(-0.5f * b_bend)};
                    Q rem = qnorm(mul(rz_inv, bq));
                    if (rem.w < 0.0f)
                        rem = {-rem.x, -rem.y, -rem.z, -rem.w};
                    float tw = 2.0f * std::atan2(rem.x, rem.w);
                    tw = std::fmax(-0.35f, std::fmin(0.35f, tw));
                    arm_fa_rest_twist[side] = tw;
                    arm_hinge_ok[side] = true;
                }
            }
        }

        // Build leg chain (parents-first) for fast foot-height grounding
        std::vector<char> in_leg(bones, 0);
        auto mark_anc = [&](int b) {
            for (int x = b; x >= 0 && !in_leg[x]; x = s.parent[x])
                in_leg[x] = 1;
        };
        mark_anc(pelvis);
        mark_anc(root_bone);
        for (int b : offset_bones)
            mark_anc(b);
        for (int b : leg_bones)
            mark_anc(b);
        leg_chain.clear();
        for (int b = 0; b < bones; ++b)
            if (in_leg[b])
                leg_chain.push_back(b);
        leg_parent_idx.assign(leg_chain.size(), -1);
        leg_idx_lf = leg_idx_lto = leg_idx_rf = leg_idx_rto = -1;
        for (size_t i = 0; i < leg_chain.size(); ++i) {
            const int b = leg_chain[i];
            const int p = s.parent[b];
            if (p >= 0) {
                for (size_t j = 0; j < i; ++j) {
                    if (leg_chain[j] == p) {
                        leg_parent_idx[i] = static_cast<int>(j);
                        break;
                    }
                }
            }
            if (b == lf) leg_idx_lf = static_cast<int>(i);
            if (b == lto) leg_idx_lto = static_cast<int>(i);
            if (b == rf) leg_idx_rf = static_cast<int>(i);
            if (b == rto) leg_idx_rto = static_cast<int>(i);
        }

        // Build body chain (legs + torso + shoulders + head + written bones) for live idle facing & grounding
        std::vector<char> in_body = in_leg;
        auto mark_body = [&](int b) {
            for (int x = b; x >= 0 && !in_body[x]; x = s.parent[x])
                in_body[x] = 1;
        };
        for (int b : body_bones)
            mark_body(b);
        for (int b : write)
            mark_body(b);
        body_chain.clear();
        for (int b = 0; b < bones; ++b)
            if (in_body[b])
                body_chain.push_back(b);

        idle_local_rot = s.bind_rot;
        idle_local_pos = s.bind_pos;
        idle_world_rot = bind_world_rot;
        idle_world_pos = bind_world_pos;
        used_live_idle = false;
        used_live_basis = false;
        pos_bones = offset_bones;
        pos_base.resize(pos_bones.size());
        for (size_t k = 0; k < pos_bones.size(); ++k)
            pos_base[k] = s.bind_pos[pos_bones[k]];
        rebuild_pos_slot();
        has_toes = (lto >= 0 && rto >= 0);
        if (lf >= 0 && rf >= 0) {
            ref_ankle_z = std::fmin(dot(bind_world_pos[lf], up_axis), dot(bind_world_pos[rf], up_axis));
            if (has_toes)
                ref_toe_z = std::fmin(dot(bind_world_pos[lto], up_axis), dot(bind_world_pos[rto], up_axis));
        }
        recompute_ground_bias(clip, s);
        return true;
    }

    // Local rotations for every bone in `write` (parents first) at time t, and the local
    // positions of pos_bones (defaults to offset_bones). out_rot is indexed like `write`,
    // out_pos like pos_bones.
    // Optional live_root_rot cancels any real-time tilt/rotation on SKEL_ROOT (parent < 0).
    // Optional writable + fallback_lrot keep children upright when an LOD parent has no track.
    void evaluate(const Clip& clip, const Skeleton& s, float t, std::vector<Q>& out_rot, std::vector<V3>& out_pos,
                  const Q* live_root_rot = nullptr, const uint8_t* writable = nullptr,
                  const Q* fallback_lrot = nullptr, const HandIKTarget* hand_ik = nullptr,
                  float prop_ground = std::numeric_limits<float>::quiet_NaN())
    {
        V3 off;
        clip.sample(t, off, deltas);
        out_rot.resize(write.size());
        const Q bc = conj(basis);
        auto parent_world = [&](int p) -> Q {
            if (p < 0)
                return Q{};
            if (in_write[p])
                return world[p];
            if (live_root_rot && s.parent[p] < 0)
                return *live_root_rot;
            return idle_world_rot[p];
        };
        for (size_t i = 0; i < write.size(); ++i) {
            const int b = write[i];
            const int p = s.parent[b];
            const Q pw = parent_world(p);
            if (writable && !writable[i]) {
                const Q actual = fallback_lrot ? fallback_lrot[i] : s.bind_rot[b];
                world[b] = qnorm(mul(pw, actual));
                out_rot[i] = actual;
                continue;
            }
            const int e = bone_entry[b];
            if (e >= 0) {
                world[b] = entry_world(clip, s, e, b, pw, deltas);
            } else {
                world[b] = qnorm(mul(pw, s.bind_rot[b]));
            }
            Q lq = qnorm(mul(conj(pw), world[b]));
            // Keep local rotation in the positive hemisphere relative to bind_rot so RAGE
            // crExpressions (RB_* shoulder/forearm roll bones & MH_* helpers) never see a
            // double-cover sign flip (-q) that twists deltoids or forearms 180 deg.
            if (qdot(lq, s.bind_rot[b]) < 0.0f)
                lq = {-lq.x, -lq.y, -lq.z, -lq.w};
            out_rot[i] = lq;
        }
        // Anatomical 1-DOF +Z elbow hinge projection for v3 clips:
        // Strips any off-plane elbow bend or forearm axial twist out of SKEL_L/R_Forearm
        // (matching RAGE's native forearm hinge so elbows and forearms never candy-wrapper
        // or bend sideways), while preserving exact 3D elbow/wrist positions and Hand orientation.
        if (clip.version >= 3 && (use_elbow_hinge || use_clavicle_clamp)) {
            auto axis_angle = [](V3 ax, float rad) -> Q {
                const float h = 0.5f * rad;
                const float sh = std::sin(h);
                return qnorm({ax.x * sh, ax.y * sh, ax.z * sh, std::cos(h)});
            };
            for (int side = 0; side < 2; ++side) {
                if (!arm_hinge_ok[side])
                    continue;
                const int wi_u = arm_write_idx[side][0];
                const int wi_f = arm_write_idx[side][1];
                const int wi_h = arm_write_idx[side][2];
                if (writable && (!writable[wi_u] || !writable[wi_f]))
                    continue;
                const int bu = arm_bones[side][0];
                const int bf = arm_bones[side][1];
                const Q w_ua = world[bu];
                const Q w_fa = world[bf];
                // Measure raw local forearm deviation from anatomical 1-DOF +Z hinge:
                // Only engage projection when the clip actually has off-plane elbow bend,
                // hyperextension, or forearm axial twist (so clean clips pass untouched).
                const Q raw_lq = qnorm(mul(conj(w_ua), w_fa));
                const V3 raw_fx = rotate(raw_lq, V3{1, 0, 0});
                const float raw_bend = std::atan2(raw_fx.y, raw_fx.x);
                const float raw_offz = std::fabs(std::asin(std::fmax(-1.0f, std::fmin(1.0f, raw_fx.z))));
                const Q raw_rz_inv{0, 0, std::sin(-0.5f * raw_bend), std::cos(-0.5f * raw_bend)};
                Q raw_rem = qnorm(mul(raw_rz_inv, raw_lq));
                if (raw_rem.w < 0.0f)
                    raw_rem = {-raw_rem.x, -raw_rem.y, -raw_rem.z, -raw_rem.w};
                const float raw_tw = 2.0f * std::atan2(raw_rem.x, raw_rem.w);
                const bool has_real_fa_bind = std::fabs(arm_fa_rest_twist[side]) > 0.01f;
                const float rest_tw = has_real_fa_bind
                                          ? arm_fa_rest_twist[side]
                                          : (side == 0 ? 0.1361357f : -0.1361357f); // RAGE +/-7.8 deg forearm rest roll
                // On real GTA VI skeletons (fa_tw ~ -1.9/+1.9 deg vs RDR2's +7.8/-7.8 deg), always
                // align to GTA VI's native forearm hinge twist; on synthetic test skeletons (fa_tw == 0),
                // only engage when off-plane / twist / hyperextension exceeds anatomical tolerance.
                float fix_w = 1.0f;
                if (!has_real_fa_bind) {
                    const float tw_err = std::fabs(raw_tw - rest_tw);
                    const float w_off = std::fmax(0.0f, std::fmin(1.0f, (raw_offz - 0.14f) / 0.14f));
                    const float w_tw = std::fmax(0.0f, std::fmin(1.0f, (tw_err - 0.21f) / 0.18f));
                    const float w_hyp = std::fmax(0.0f, std::fmin(1.0f, (-raw_bend - 0.07f) / 0.10f));
                    fix_w = std::fmax(w_off, std::fmax(w_tw, w_hyp));
                }
                // Soft-clamp exaggerated cartoon clavicle shrugs (> 15 deg from GTA VI bind_rot,
                // smoothly capped ~32 deg) while keeping world[UpperArm] unchanged so arms stay exact
                // and shoulders never rip out of the socket on GTA VI's realistic human rig.
                if (use_clavicle_clamp && has_real_fa_bind) {
                    const int wi_c = arm_clav_write_idx[side];
                    const int bc_b = arm_clav[side];
                    if (wi_c >= 0 && bc_b >= 0 && (!writable || writable[wi_c])) {
                        const Q bq_c = qnorm(s.bind_rot[bc_b]);
                        Q dq = qnorm(mul(conj(bq_c), out_rot[wi_c]));
                        if (dq.w < 0.0f)
                            dq = {-dq.x, -dq.y, -dq.z, -dq.w};
                        const float th = 2.0f * std::acos(std::fmin(1.0f, dq.w));
                        constexpr float kKnee = 0.2618f; // 15 deg
                        if (th > kKnee) {
                            const float th_out = kKnee + 0.30f * std::tanh((th - kKnee) / 0.42f); // smooth cap ~32 deg
                            const float sl = std::sqrt(std::fmax(0.0f, 1.0f - dq.w * dq.w));
                            if (sl > 1e-5f) {
                                const float sh = std::sin(0.5f * th_out) / sl;
                                const Q dq_c{dq.x * sh, dq.y * sh, dq.z * sh, std::cos(0.5f * th_out)};
                                Q lq_c = qnorm(mul(bq_c, dq_c));
                                if (qdot(lq_c, s.bind_rot[bc_b]) < 0.0f)
                                    lq_c = {-lq_c.x, -lq_c.y, -lq_c.z, -lq_c.w};
                                out_rot[wi_c] = lq_c;
                                const Q pw_c = parent_world(s.parent[bc_b]);
                                world[bc_b] = qnorm(mul(pw_c, lq_c));
                                // Keep world[UpperArm] exact by updating UpperArm's local rotation
                                const Q pw_u = parent_world(s.parent[bu]);
                                Q lq_u = qnorm(mul(conj(pw_u), world[bu]));
                                if (qdot(lq_u, s.bind_rot[bu]) < 0.0f)
                                    lq_u = {-lq_u.x, -lq_u.y, -lq_u.z, -lq_u.w};
                                out_rot[wi_u] = lq_u;
                            }
                        }
                    }
                }
                if (!use_elbow_hinge || fix_w <= 1e-4f)
                    continue;
                const V3 u = norm(rotate(w_ua, V3{1, 0, 0}));
                const V3 f = norm(rotate(w_fa, V3{1, 0, 0}));
                if (len(u) < 0.5f || len(f) < 0.5f)
                    continue;
                const float cos_b = std::fmax(-1.0f, std::fmin(1.0f, dot(u, f)));
                const float bend_3d = std::acos(cos_b);
                const float b_deg = bend_3d * 57.29578f;
                V3 z_orig = rotate(w_ua, V3{0, 0, 1});
                z_orig = norm(z_orig - u * dot(z_orig, u));
                if (len(z_orig) < 0.5f)
                    z_orig = norm(cross(u, V3{0, 1, 0}));
                V3 z_hinge = z_orig;
                float bend = 0.0f;
                const V3 c = cross(u, f);
                const float cl = len(c);
                if (cl > 1e-4f) {
                    const V3 z_plane = c * (1.0f / cl);
                    const float dp = dot(z_orig, z_plane);
                    if (b_deg < 15.0f && dp < 0.0f) {
                        z_hinge = z_orig;
                        bend = 0.0f;
                    } else {
                        const float t_b = (dp >= 0.0f) ? std::fmax(0.0f, std::fmin(1.0f, (b_deg - 3.0f) / 12.0f))
                                                       : std::fmax(0.0f, std::fmin(1.0f, (b_deg - 12.0f) / 20.0f));
                        const float alpha = t_b * t_b * (3.0f - 2.0f * t_b);
                        const float ang = std::atan2(dot(cross(z_orig, z_plane), u), std::fmax(-1.0f, std::fmin(1.0f, dp)));
                        z_hinge = norm(rotate(axis_angle(u, ang * alpha), z_orig));
                        const V3 y_h = norm(cross(z_hinge, u));
                        bend = std::fmax(0.0f, std::fmin(2.70526f, std::atan2(dot(f, y_h), dot(f, u)))); // max 155 deg
                    }
                }
                const V3 y_hinge = norm(cross(z_hinge, u));
                if (len(y_hinge) < 0.5f)
                    continue;
                Q w_ua_clean = from_columns(u, y_hinge, z_hinge);
                if (qdot(w_ua_clean, w_ua) < 0.0f)
                    w_ua_clean = {-w_ua_clean.x, -w_ua_clean.y, -w_ua_clean.z, -w_ua_clean.w};
                Q w_fa_clean = qnorm(mul(w_ua_clean, mul(axis_angle(V3{0, 0, 1}, bend), axis_angle(V3{1, 0, 0}, rest_tw))));
                if (qdot(w_fa_clean, w_fa) < 0.0f)
                    w_fa_clean = {-w_fa_clean.x, -w_fa_clean.y, -w_fa_clean.z, -w_fa_clean.w};
                const Q w_ua2 = (fix_w >= 0.999f) ? w_ua_clean : slerp(w_ua, w_ua_clean, fix_w);
                const Q w_fa2 = (fix_w >= 0.999f) ? w_fa_clean : slerp(w_fa, w_fa_clean, fix_w);
                world[bu] = w_ua2;
                world[bf] = w_fa2;
                // Recompute local rotations for UpperArm, Forearm, and Hand (Hand keeps exact world orientation)
                auto write_local = [&](int wi, int b) {
                    const Q pw = parent_world(s.parent[b]);
                    Q lq = qnorm(mul(conj(pw), world[b]));
                    if (qdot(lq, s.bind_rot[b]) < 0.0f)
                        lq = {-lq.x, -lq.y, -lq.z, -lq.w};
                    out_rot[wi] = lq;
                };
                write_local(wi_u, bu);
                write_local(wi_f, bf);
                if (wi_h >= 0 && (!writable || writable[wi_h])) {
                    const int bh = arm_bones[side][2];
                    if (bh >= 0 && s.parent[bh] == bf)
                        write_local(wi_h, bh);
                }
            }
        }
        // Height-aware 2-bone analytic arm IK (group emote hand/finger contact synchronization):
        // Displaces the wrist by delta_body (in ped's live right/fwd/up frame) while strictly preserving
        // UpperArm and Forearm segment lengths (zero bone stretching), natural elbow bend plane,
        // forearm twist, and exact Hand/Finger world orientation.
        if (hand_ik) {
            const Q body_to_model = qnorm(mul(basis, clip.body));
            for (int side = 0; side < 2; ++side) {
                const float ik_w = std::fmax(0.0f, std::fmin(1.0f, hand_ik[side].weight));
                if (ik_w <= 1e-4f)
                    continue;
                const int bu = arm_bones[side][0];
                const int bf = arm_bones[side][1];
                const int bh = arm_bones[side][2];
                const int wi_u = arm_write_idx[side][0];
                const int wi_f = arm_write_idx[side][1];
                const int wi_h = arm_write_idx[side][2];
                if (bu < 0 || bf < 0 || bh < 0 || s.parent[bf] != bu || s.parent[bh] != bf || wi_u < 0 || wi_f < 0)
                    continue;
                if (writable && (!writable[wi_u] || !writable[wi_f]))
                    continue;
                const V3 v_f = s.bind_pos[bf];
                const V3 v_h = s.bind_pos[bh];
                const float l1 = len(v_f);
                const float l2 = len(v_h);
                if (l1 < 0.05f || l2 < 0.05f)
                    continue;

                V3 db = hand_ik[side].delta_body;
                const float db_len = len(db);
                if (db_len > 0.36f)
                    db = db * (0.36f / db_len);
                const V3 d_model = rotate(body_to_model, db) * ik_w;
                if (len(d_model) < 1e-5f)
                    continue;

                const Q w_u = world[bu];
                const Q w_f = world[bf];
                const V3 p_e = rotate(w_u, v_f);
                const V3 p_w = p_e + rotate(w_f, v_h);
                const float w_len = len(p_w);
                if (w_len < 1e-3f)
                    continue;

                V3 target_w = p_w + d_model;
                float d_t = len(target_w);
                if (d_t < 1e-4f)
                    continue;
                const float d_min = std::fabs(l1 - l2) + 0.025f;
                const float d_max = (l1 + l2) * 0.992f;
                if (d_t > d_max) {
                    target_w = target_w * (d_max / d_t);
                    d_t = d_max;
                } else if (d_t < d_min) {
                    target_w = target_w * (d_min / d_t);
                    d_t = d_min;
                }

                const V3 t_dir = target_w * (1.0f / d_t);
                const Q q_aim = from_to(p_w * (1.0f / w_len), t_dir);
                const V3 e_hint = rotate(q_aim, p_e);
                V3 p_vec = e_hint - t_dir * dot(e_hint, t_dir);
                if (len(p_vec) < 1e-3f) {
                    const V3 fb = rotate(q_aim, rotate(w_u, V3{0, -1, 0}));
                    p_vec = fb - t_dir * dot(fb, t_dir);
                    if (len(p_vec) < 1e-3f)
                        p_vec = (up_axis * -1.0f) - t_dir * dot(up_axis * -1.0f, t_dir);
                }
                const V3 p_dir = norm(p_vec);
                if (len(p_dir) < 0.5f)
                    continue;

                const float cos_a = std::fmax(-1.0f, std::fmin(1.0f, (l1 * l1 + d_t * d_t - l2 * l2) / (2.0f * l1 * d_t)));
                const float sin_a = std::sqrt(std::fmax(0.0f, 1.0f - cos_a * cos_a));
                const V3 u_old = p_e * (1.0f / l1);
                const V3 f_old = (p_w - p_e) * (1.0f / l2);
                const V3 u_new = norm(t_dir * cos_a + p_dir * sin_a);
                const V3 p_e_new = u_new * l1;
                const V3 f_new = norm(target_w - p_e_new);
                if (len(u_new) < 0.5f || len(f_new) < 0.5f)
                    continue;

                const Q du = from_to(u_old, u_new);
                const Q w_u_new = qnorm(mul(du, w_u));
                const Q w_f_mid = qnorm(mul(du, w_f));
                const V3 f_mid = norm(rotate(du, f_old));
                const Q df = from_to(f_mid, f_new);
                const Q w_f_new = qnorm(mul(df, w_f_mid));

                world[bu] = w_u_new;
                world[bf] = w_f_new;
                // Keep world[bh] unchanged so palm and all child fingers preserve exact world orientation
                auto write_ik_local = [&](int wi, int b) {
                    const Q pw = parent_world(s.parent[b]);
                    Q lq = qnorm(mul(conj(pw), world[b]));
                    if (qdot(lq, s.bind_rot[b]) < 0.0f)
                        lq = {-lq.x, -lq.y, -lq.z, -lq.w};
                    out_rot[wi] = lq;
                };
                write_ik_local(wi_u, bu);
                write_ik_local(wi_f, bf);
                if (wi_h >= 0 && (!writable || writable[wi_h]))
                    write_ik_local(wi_h, bh);
            }
        }
        V3 o = rotate(basis, off) * scale;
        if (clip.flags & kClipMetres) {
            // a real body offset: allow step-in group hugs (e.g. Bear Hug joiner steps +0.59m), crouches and leans
            o.x = std::fmax(-0.75f, std::fmin(0.75f, o.x));
            o.y = std::fmax(-0.75f, std::fmin(0.75f, o.y));
            o.z = std::fmax(-0.90f, std::fmin(0.85f, o.z));
            if (has_ground_ref)
                o = o - up_axis * bias_at(clip, t);
            o.z = std::fmax(-1.00f, std::fmin(0.95f, o.z));
        } else {
            // keep the body over its feet: no more than 25 cm sideways, 40 cm down, 15 cm up
            o.x = std::fmax(-0.25f, std::fmin(0.25f, o.x));
            o.y = std::fmax(-0.25f, std::fmin(0.25f, o.y));
            o.z = std::fmax(-0.40f, std::fmin(0.15f, o.z));
        }
        // 1.0.58: planted feet stay on the floor. On a GTA leg the Fortnite stance foot dips 3-5 cm under the floor
        // and bobs 1-4 cm over it within one step; moving the whole body to follow it made the peds hop (1.0.56),
        // leaving it made the feet sink and bounce. Now the body keeps the clip's own motion and a 2-bone leg IK
        // (thigh + calf, the foot keeps its world rotation, toes follow) puts a planted foot on the floor.
        // On a prop (a seat, a kart) the body follows the prop's height: the feet are not pinned to the floor then.
        bool on_prop = false;
        if (std::isfinite(prop_ground) && clip.prop_contact.size()==clip.frames && pelvis>=0) {
            int anchors=0;
            for (int b : pos_bones)if (b==pelvis || is_ancestor(s,b,pelvis))++anchors;
            if (anchors==1) {
                fk_pos.resize(bones);
                // Predict the same posed pelvis that the position channels below
                // will produce. Correct the common body translation, retaining all
                // authored joint rotations and the prop's unchanged ground plane.
                for (int b : body_chain) {
                    const int parent=s.parent[b];V3 local=idle_local_pos[b];
                    for (size_t k=0;k<pos_bones.size();++k)if (pos_bones[k]==b)
                        local=pos_base[k]+rotate(conj(parent_world(parent)),o);
                    fk_pos[b]=parent>=0?fk_pos[parent]+rotate(parent_world(parent),local):local;
                }
                const V3 source=clip.sample_prop_contact(t);
                const float desired=prop_ground+source.x+source.y*scale;
                const float correction=desired-dot(fk_pos[pelvis],up_axis);
                if (std::isfinite(correction) && std::fabs(correction)<=0.5f) {o=o+up_axis*correction;on_prop=true;}
            }
        }
        foot_ik_lift[0] = foot_ik_lift[1] = 0.0f;
        if (!on_prop && use_foot_ik && has_ground_ref && (clip.flags & kClipMetres) && !leg_chain.empty() && leg_idx_lf >= 0 &&
            leg_idx_rf >= 0) {
            const size_t nl = leg_chain.size();
            std::vector<Q>& lr = fk_rot;
            std::vector<V3>& lpv = fk_pos;
            lr.resize(nl);
            lpv.resize(nl);
            const Q root_fix = used_live_idle ? Q{} : qnorm(mul(basis, conj(bind_basis)));
            for (size_t i = 0; i < nl; ++i) {
                const int b = leg_chain[i];
                const int pi = leg_parent_idx[i];
                const Q pw = pi >= 0 ? lr[static_cast<size_t>(pi)] : Q{};
                if (in_write[b])
                    lr[i] = world[b];
                else
                    lr[i] = pi >= 0 ? qnorm(mul(pw, idle_local_rot[b])) : qnorm(mul(root_fix, idle_local_rot[b]));
                V3 lp = idle_local_pos[b];
                const int pk = (b >= 0 && b < static_cast<int>(pos_slot.size())) ? pos_slot[b] : -1;
                if (pk >= 0 && pk < static_cast<int>(pos_base.size()))
                    lp = pos_base[static_cast<size_t>(pk)] + rotate(conj(pw), o);
                lpv[i] = pi >= 0 ? (lpv[static_cast<size_t>(pi)] + rotate(pw, lp)) : lp;
            }
            auto chain_idx = [&](int b) -> int {
                for (size_t i = 0; i < nl; ++i)
                    if (leg_chain[i] == b)
                        return static_cast<int>(i);
                return -1;
            };
            auto write_idx = [&](int b) -> int {
                for (size_t i = 0; i < write.size(); ++i)
                    if (write[i] == b)
                        return static_cast<int>(i);
                return -1;
            };
            constexpr float kPin = 0.03f, kFree = 0.07f, kMaxLift = 0.10f, kMaxDrop = 0.06f;
            for (int side = 0; side < 2; ++side) {
                const int bt = leg_bones[side * 4 + 0], bcf = leg_bones[side * 4 + 1], bf = leg_bones[side * 4 + 2];
                if (bt < 0 || bcf < 0 || bf < 0 || s.parent[bcf] != bt || s.parent[bf] != bcf)
                    continue;
                const int it = chain_idx(bt), ic = chain_idx(bcf), iff = chain_idx(bf);
                const int ito = side == 0 ? leg_idx_lto : leg_idx_rto;
                if (it < 0 || ic < 0 || iff < 0)
                    continue;
                float c = dot(lpv[static_cast<size_t>(iff)], up_axis) - ref_ankle_z;
                if (has_toes && ito >= 0)
                    c = std::fmin(c, dot(lpv[static_cast<size_t>(ito)], up_axis) - ref_toe_z);
                // planted (lowest point within 3 cm of the floor, or under it): pinned onto the floor; 3-7 cm: let
                // go smoothly (the height mapping stays smooth, no kink); higher: a swinging foot, untouched
                float lift = 0.0f;
                if (c <= kPin)
                    lift = -c;
                else if (c < kFree) {
                    const float u = (c - kPin) / (kFree - kPin);
                    lift = -c * (1.0f - u * u * (3.0f - 2.0f * u));
                }
                lift = std::fmax(-kMaxDrop, std::fmin(kMaxLift, lift));
                if (std::fabs(lift) < 1e-4f)
                    continue;
                const int wt = write_idx(bt), wc = write_idx(bcf), wf = write_idx(bf);
                if (wt < 0 || wc < 0 || (writable && (!writable[wt] || !writable[wc])))
                    continue;
                const V3 hip = lpv[static_cast<size_t>(it)];
                const V3 p_e = lpv[static_cast<size_t>(ic)] - hip;
                const V3 p_w = lpv[static_cast<size_t>(iff)] - hip;
                const float l1 = len(p_e), l2 = len(p_w - p_e), w_len = len(p_w);
                if (l1 < 0.05f || l2 < 0.05f || w_len < 1e-3f)
                    continue;
                V3 ik_t = p_w + up_axis * lift;
                float d_t = len(ik_t);
                const float d_min = std::fabs(l1 - l2) + 0.03f, d_max = (l1 + l2) * 0.995f;
                if (d_t > d_max) {
                    ik_t = ik_t * (d_max / d_t);
                    d_t = d_max;
                } else if (d_t < d_min) {
                    ik_t = ik_t * (d_min / d_t);
                    d_t = d_min;
                }
                const V3 t_dir = ik_t * (1.0f / d_t);
                const Q q_aim = from_to(p_w * (1.0f / w_len), t_dir);
                const V3 e_hint = rotate(q_aim, p_e);
                V3 p_vec = e_hint - t_dir * dot(e_hint, t_dir);
                if (len(p_vec) < 1e-3f)
                    continue;
                const V3 p_dir = norm(p_vec);
                const float cos_a = std::fmax(-1.0f, std::fmin(1.0f, (l1 * l1 + d_t * d_t - l2 * l2) / (2.0f * l1 * d_t)));
                const float sin_a = std::sqrt(std::fmax(0.0f, 1.0f - cos_a * cos_a));
                const V3 u_old = p_e * (1.0f / l1);
                const V3 f_old = (p_w - p_e) * (1.0f / l2);
                const V3 u_new = norm(t_dir * cos_a + p_dir * sin_a);
                const V3 f_new = norm(ik_t - u_new * l1);
                if (len(u_new) < 0.5f || len(f_new) < 0.5f)
                    continue;
                const Q du = from_to(u_old, u_new);
                const Q df = from_to(norm(rotate(du, f_old)), f_new);
                const Q w_foot = world[bf];
                world[bt] = qnorm(mul(du, world[bt]));
                world[bcf] = qnorm(mul(df, mul(du, world[bcf])));
                world[bf] = w_foot;
                auto set_local = [&](int wi, int b) {
                    const Q pw = parent_world(s.parent[b]);
                    Q lq = qnorm(mul(conj(pw), world[b]));
                    if (qdot(lq, s.bind_rot[b]) < 0.0f)
                        lq = {-lq.x, -lq.y, -lq.z, -lq.w};
                    out_rot[static_cast<size_t>(wi)] = lq;
                };
                set_local(wt, bt);
                set_local(wc, bcf);
                if (wf >= 0 && (!writable || writable[wf]))
                    set_local(wf, bf);
                foot_ik_lift[side] = lift;
            }
        }
        out_pos.resize(pos_bones.size());
        for (size_t k = 0; k < pos_bones.size(); ++k) {
            const int b = pos_bones[k];
            const int pp = s.parent[b];
            const Q pw = parent_world(pp);
            const V3 base = k < pos_base.size() ? pos_base[k] : s.bind_pos[b];
            out_pos[k] = base + rotate(conj(pw), o);
        }
    }

    // Exact arm spherical reach shell for `side` (0 = L, 1 = R) matching hand_ik()'s clamps.
    bool probe_arm_reach(const Skeleton& s, int side, float& out_rmin, float& out_rmax) const
    {
        if (side < 0 || side > 1)
            return false;
        const int bu = arm_bones[side][0];
        const int bf = arm_bones[side][1];
        const int bh = arm_bones[side][2];
        if (bu < 0 || bf < 0 || bh < 0 || s.parent[bf] != bu || s.parent[bh] != bf)
            return false;
        const float l1 = len(s.bind_pos[bf]);
        const float l2 = len(s.bind_pos[bh]);
        if (l1 < 0.05f || l2 < 0.05f)
            return false;
        out_rmin = std::fabs(l1 - l2) + 0.025f;
        out_rmax = (l1 + l2) * 0.992f;
        return true;
    }

    // Exact predictive FK position of `bone_idx` at any future clip time `t`, expressed in the
    // ped's canonical live facing frame: (+X right, +Y forward, +Z up) in metres relative to the
    // entity origin. Optionally also returns the corresponding UpperArm shoulder socket position
    // AND Hand wrist position in the same frame so callers clamp IK reach against the real
    // shoulder->wrist distance even when probing a fingertip (e.g. Fusion! Hah!! Finger13).
    bool probe_bone_pos(const Clip& clip, const Skeleton& s, int bone_idx, float t, V3& out_body,
                        int arm_side = -1, V3* out_shoulder_body = nullptr, V3* out_wrist_body = nullptr) const
    {
        if (bone_idx < 0 || bone_idx >= bones)
            return false;
        V3 off;
        std::vector<Q> q_samp;
        clip.sample(t, off, q_samp);

        std::vector<int> chain;
        chain.reserve(24);
        for (int x = bone_idx, guard = 0; x >= 0 && guard < 128; x = s.parent[x], ++guard)
            chain.push_back(x);
        std::reverse(chain.begin(), chain.end());

        const Q bc = conj(basis);
        V3 o = rotate(basis, off) * scale;
        if (clip.flags & kClipMetres) {
            o.x = std::fmax(-0.75f, std::fmin(0.75f, o.x));
            o.y = std::fmax(-0.75f, std::fmin(0.75f, o.y));
            o.z = std::fmax(-0.90f, std::fmin(0.85f, o.z));
            if (has_ground_ref)
                o = o - up_axis * bias_at(clip, t);
            o.z = std::fmax(-1.00f, std::fmin(0.95f, o.z));
        } else {
            o.x = std::fmax(-0.25f, std::fmin(0.25f, o.x));
            o.y = std::fmax(-0.25f, std::fmin(0.25f, o.y));
            o.z = std::fmax(-0.40f, std::fmin(0.15f, o.z));
        }

        const int sh_bone = (arm_side == 0 || arm_side == 1) ? arm_bones[arm_side][0] : -1;
        const int wr_bone = (arm_side == 0 || arm_side == 1) ? arm_bones[arm_side][2] : -1;
        bool sh_hit = false, wr_hit = false;
        V3 sh_model{}, wr_model{};

        const Q root_fix = used_live_idle ? Q{} : qnorm(mul(basis, conj(bind_basis)));
        Q cur_r{};
        V3 cur_p{};
        for (int b : chain) {
            const int p = s.parent[b];
            const Q pw = (p < 0) ? Q{} : cur_r;
            const int e = bone_entry[b];
            Q br;
            if (in_write[b]) {
                if (e >= 0) {
                    br = entry_world(clip, s, e, b, pw, q_samp);
                } else {
                    br = qnorm(mul(pw, s.bind_rot[b]));
                }
            } else {
                br = (p < 0) ? qnorm(mul(root_fix, idle_local_rot[b])) : qnorm(mul(pw, idle_local_rot[b]));
            }

            V3 lp = idle_local_pos[b];
            for (size_t k = 0; k < pos_bones.size(); ++k) {
                if (pos_bones[k] == b) {
                    const V3 base = k < pos_base.size() ? pos_base[k] : s.bind_pos[b];
                    lp = base + rotate(conj(pw), o);
                    break;
                }
            }
            cur_p = (p < 0) ? lp : (cur_p + rotate(pw, lp));
            cur_r = br;
            if (sh_bone >= 0 && b == sh_bone) {
                sh_model = cur_p;
                sh_hit = true;
            }
            if (wr_bone >= 0 && b == wr_bone) {
                wr_model = cur_p;
                wr_hit = true;
            }
        }

        const Q body_to_model = qnorm(mul(basis, clip.body));
        const Q inv_bm = conj(body_to_model);
        out_body = rotate(inv_bm, cur_p);
        if (out_shoulder_body)
            *out_shoulder_body = sh_hit ? rotate(inv_bm, sh_model) : out_body;
        if (out_wrist_body)
            *out_wrist_body = wr_hit ? rotate(inv_bm, wr_model) : out_body;
        return true;
    }
};

} // namespace vip
