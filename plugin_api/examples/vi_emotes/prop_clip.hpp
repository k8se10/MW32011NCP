// The props' own bone animations (GTA VI ".zcd" clip files) and the skinning that applies them to a prop's vertices.
// The game's bones cannot scale and a model may have 192 of them at most; these props scale bones all the time and have
// up to 307, so the plugin moves the vertices itself. Format: re_notes/vi_emotes_props_format.md. No game dependency:
// the offline test shares this file. Every read is bounds-checked; a file that does not add up is rejected.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>
#include "vian_clip.hpp"
#include "zdr_model.hpp"

namespace props {

using vip::Q;
using vip::V3;

struct Affine { // rows; a point is (m * p) + t
    V3 x{ 1, 0, 0 }, y{ 0, 1, 0 }, z{ 0, 0, 1 }, t;
    V3 Turn(V3 p) const { return { vip::dot(x, p), vip::dot(y, p), vip::dot(z, p) }; }
    V3 Move(V3 p) const { return Turn(p) + t; }
};
inline Affine Make(Q q, V3 t, V3 s)
{
    const V3 a = vip::rotate(q, { s.x, 0, 0 }), b = vip::rotate(q, { 0, s.y, 0 }), c = vip::rotate(q, { 0, 0, s.z });
    return { { a.x, b.x, c.x }, { a.y, b.y, c.y }, { a.z, b.z, c.z }, t };
}
inline Affine operator*(const Affine& a, const Affine& b)
{
    const V3 c0 = a.Turn({ b.x.x, b.y.x, b.z.x }), c1 = a.Turn({ b.x.y, b.y.y, b.z.y }), c2 = a.Turn({ b.x.z, b.y.z, b.z.z });
    return { { c0.x, c1.x, c2.x }, { c0.y, c1.y, c2.y }, { c0.z, c1.z, c2.z }, a.Move(b.t) };
}

struct Joint { uint32_t hash = 0; int parent = -1; Q q; V3 t; Affine unbind; }; // q, t: at rest, from the parent

// One clip, kept for the joints of one prop.
class BoneClip {
public:
    float duration = 0;

    bool Load(const uint8_t* data, size_t size, const std::vector<Joint>& joints)
    {
        zdr::detail::Reader r(data, size);
        // Every released file is the same clip dictionary with one animation swapped, so this record never moves.
        constexpr size_t kAnimation = 0x10 + 0x15bb0;
        if (!r.ok()) return false;
        frames_ = r.u16(kAnimation + 0x24);
        const uint32_t step = r.u16(kAnimation + 0x26), sequences = r.u16(kAnimation + 0x58), tracks = r.u16(kAnimation + 0x68);
        duration = r.f32(kAnimation + 0x28);
        const size_t sequenceList = r.V(r.u64(kAnimation + 0x50)), trackList = r.V(r.u64(kAnimation + 0x60));
        if (!r.fine() || !frames_ || frames_ > 20000 || !step || !sequences || sequences > 1000 || !(duration > 0 && duration < 700) ||
            (frames_ - 1 + step - 1) / step > sequences) return false;

        struct Target { int joint = -1, kind = 0; };
        std::vector<Target> target(tracks);
        for (uint32_t i = 0; i < tracks; ++i) {
            const uint32_t bone = r.u32(trackList + i * 12ull), kind = r.u32(trackList + i * 12ull + 4);
            target[i].kind = kind == 0xf791a95f ? 0 : kind == 0x98e1750c ? 1 : kind == 0x7aaa9f60 ? 2 : 3;
            for (size_t j = 0; j < joints.size() && target[i].kind < 3; ++j) if (joints[j].hash == bone) { target[i].joint = static_cast<int>(j); break; }
        }
        // Ten numbers a frame for each joint: position, rotation, scale. The fourth of a rotation may be left out.
        struct Raw { std::vector<float> c[10]; };
        std::vector<Raw> raw(joints.size());
        const auto Slot = [&](uint16_t channel) -> std::vector<float>* {
            const uint32_t track = channel >> 2, part = channel & 3;
            if (track >= tracks || target[track].joint < 0 || (target[track].kind != 1 && part == 3)) return nullptr;
            static const int first[3] = { 0, 3, 7 };
            auto& v = raw[target[track].joint].c[first[target[track].kind] + part];
            if (v.empty()) v.assign(frames_, 0.0f);
            return &v;
        };
        for (uint32_t s = 0; s < sequences; ++s) {
            const size_t head = r.V(r.u64(sequenceList + s * 8ull));
            const uint32_t length = r.u32(head + 4), frameData = r.u32(head + 12), n = r.u16(head + 22), stride = r.u16(head + 24);
            const size_t d = head + 32, table = d + frameData + static_cast<size_t>(n) * stride;
            const uint32_t from = s * step;
            if (!r.at(d, length) || frameData > length || static_cast<size_t>(n) * stride + 22 > length - frameData || !n) return false;
            uint32_t count[11], inFrame = 0;
            for (int k = 0; k < 11; ++k) count[k] = r.u16(table + k * 2ull);
            if (count[5] || count[6] || count[9] || count[10]) return false; // kinds no released file uses
            size_t at = d, index = table + 22;
            const auto Fill = [&](uint16_t channel, float value) {
                if (auto* v = Slot(channel)) for (uint32_t f = 0; f < n && from + f < frames_; ++f) (*v)[from + f] = value;
            };
            for (int k = 0; k < 9; ++k) {
                for (uint32_t c = 0; c < count[k]; ++c) {
                    const uint16_t channel = r.u16(index + c * 2ull);
                    if (k == 0 || k == 1) {
                        const float v[3] = { r.f32(at), r.f32(at + 4), r.f32(at + 8) };
                        at += 12;
                        for (uint16_t i = 0; i < 3; ++i) Fill(static_cast<uint16_t>((channel & ~3) + i), v[i]);
                        if (k == 0) Fill(channel | 3, std::sqrt(std::max(0.0f, 1 - v[0] * v[0] - v[1] * v[1] - v[2] * v[2])));
                    } else if (k == 2) {
                        Fill(channel, r.f32(at));
                        at += 4;
                    } else if (k == 3 || k == 4) {
                        uint32_t bits = 32;
                        float quantum = 0, offset = 0;
                        if (k == 4) {
                            bits = r.u32(at);
                            quantum = r.f32(at + 4);
                            offset = r.f32(at + 8);
                            at += 12;
                            if (bits > 32) return false;
                        }
                        auto* v = Slot(channel);
                        for (uint32_t f = 0; v && f < n && from + f < frames_; ++f) {
                            const uint32_t x = Bits(r, d + frameData + static_cast<size_t>(f) * stride, inFrame, bits);
                            float value = x * quantum + offset;
                            if (k == 3) memcpy(&value, &x, 4);
                            (*v)[from + f] = value;
                        }
                        inFrame += bits;
                    } else if (k == 7 && (channel & 3) == 3) { // the fourth comes from the other three
                        const uint32_t t = channel >> 2;
                        if (t < tracks && target[t].joint >= 0 && target[t].kind == 1) {
                            Slot(channel);
                            for (uint32_t f = 0; f < n && from + f < frames_; ++f) raw[target[t].joint].c[6][from + f] = 1e9f;
                        }
                    }
                }
                index += (count[k] + 3ull) / 4 * 8;
            }
            if (!r.fine() || inFrame > stride * 8u || at > d + frameData) return false;
        }

        joints_.resize(joints.size());
        for (size_t j = 0; j < joints.size(); ++j) {
            Raw& w = raw[j];
            const bool has[3] = { !w.c[0].empty() && !w.c[1].empty() && !w.c[2].empty(), !w.c[3].empty() && !w.c[4].empty() && !w.c[5].empty() && !w.c[6].empty(),
                                  !w.c[7].empty() && !w.c[8].empty() && !w.c[9].empty() };
            Keys& k = joints_[j];
            for (uint32_t f = 0; f < frames_; ++f) {
                const auto V = [&](int i) { return V3{ w.c[i][f], w.c[i + 1][f], w.c[i + 2][f] }; };
                if (has[0]) k.pos.push_back(V(0));
                if (has[2]) k.scale.push_back(V(7));
                if (has[1]) {
                    Q q = { w.c[3][f], w.c[4][f], w.c[5][f], w.c[6][f] };
                    if (q.w > 2) q.w = std::sqrt(std::max(0.0f, 1 - q.x * q.x - q.y * q.y - q.z * q.z));
                    k.rot.push_back(vip::qnorm(q));
                }
            }
            for (const auto* list : { &k.pos, &k.scale }) // huge ones undo a parent's tiny scale
                for (const V3& v : *list) if (!(std::fabs(v.x) + std::fabs(v.y) + std::fabs(v.z) < 1e15f)) return false;
            for (const Q& q : k.rot) if (!(std::fabs(q.x) + std::fabs(q.y) + std::fabs(q.z) + std::fabs(q.w) < 3)) return false;
        }
        return true;
    }

    // Each joint's matrix from the prop's own space at rest to its space at this moment. `unit` turns metres into game units.
    void Pose(float seconds, float unit, const std::vector<Joint>& joints, std::vector<Affine>& out) const
    {
        const float f = std::max(0.0f, std::min(seconds / duration, 1.0f) * (frames_ - 1));
        const uint32_t a = static_cast<uint32_t>(f), b = std::min(a + 1, frames_ - 1);
        const float w = f - a;
        std::vector<Affine> world(joints.size());
        for (size_t j = 0; j < joints.size(); ++j) {
            const Keys& k = joints_[j];
            const V3 t = k.pos.empty() ? joints[j].t : (k.pos[a] + (k.pos[b] - k.pos[a]) * w) * unit;
            const Q q = k.rot.empty() ? joints[j].q : vip::qnorm(vip::slerp(k.rot[a], k.rot[b], w));
            const V3 s = k.scale.empty() ? V3{ 1, 1, 1 } : k.scale[a] + (k.scale[b] - k.scale[a]) * w;
            world[j] = Make(q, t, s);
            if (joints[j].parent >= 0) world[j] = world[joints[j].parent] * world[j];
        }
        out.resize(joints.size());
        for (size_t j = 0; j < joints.size(); ++j) out[j] = world[j] * joints[j].unbind;
    }

private:
    struct Keys { std::vector<V3> pos, scale; std::vector<Q> rot; };
    std::vector<Keys> joints_;
    uint32_t frames_ = 0;

    static uint32_t Bits(zdr::detail::Reader& r, size_t start, uint32_t bit, uint32_t count)
    {
        uint64_t v = 0;
        for (uint32_t i = 0, first = bit >> 3, last = (bit + count + 7) >> 3; first + i < last; ++i) v |= static_cast<uint64_t>(r.u8(start + first + i)) << (8 * i);
        return static_cast<uint32_t>(v >> (bit & 7) & ((1ull << count) - 1));
    }
};

} // namespace props
