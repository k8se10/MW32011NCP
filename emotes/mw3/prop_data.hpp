// The props of the extra emotes: which models an emote holds, how they move, and their meshes and colours prepared for
// the game. Everything is read from the player's own download (media::Extra()), nothing is bundled. No game dependency:
// the offline test shares this file. Formats: re_notes/vi_emotes_props_format.md.
#pragma once
#include <algorithm>
#include <map>
#include <memory>
#include <mutex>
#include "iw5_rig.hpp"
#include "media.hpp"
#include "prop_clip.hpp"
#include "zdr_model.hpp"

namespace props {

using vip::Q;
using vip::V3;

struct Vertex { // the engine's packed vertex
    float pos[3];
    float binormalSign;
    uint32_t colour, uv, normal, tangent;
};
static_assert(sizeof(Vertex) == 32, "engine layout");

struct Mip { int width, height; std::vector<uint32_t> bgra; };
struct Mesh {
    std::vector<Vertex> verts; // game units, in the prop's own space
    std::vector<uint16_t> indices;
    std::vector<Mip> colour;
    V3 lo, hi;
    // Only for props that move by themselves: what moves the vertices.
    std::vector<Joint> joints;
    std::vector<zdr::Influence> skin;
    std::vector<V3> normals, tangents;
};

// A unit vector in four bytes: each axis = (byte - 127) * (last byte + 192) / 32385, so the last byte picks the scale
// that rounds best.
inline uint32_t PackUnit(V3 v)
{
    uint32_t best = 0;
    float bestError = 1e9f;
    for (int w = 0; w < 256; ++w) {
        const float scale = 32385.0f / (w + 192);
        const float in[3] = { v.x * scale, v.y * scale, v.z * scale };
        int b[3];
        float error = 0;
        bool fits = true;
        for (int i = 0; i < 3 && fits; ++i) {
            b[i] = static_cast<int>(std::floor(in[i] + 127.5f));
            fits = b[i] >= 0 && b[i] <= 255;
            const float d = (b[i] - 127 - in[i]) / scale;
            error += d * d;
        }
        if (!fits || error >= bestError) continue;
        bestError = error;
        best = static_cast<uint32_t>(b[0]) | b[1] << 8 | b[2] << 16 | static_cast<uint32_t>(w) << 24;
    }
    return best;
}
// The same to within half a degree, for vertices that move every frame.
inline uint32_t PackUnitFast(V3 v)
{
    const auto B = [](float f) { return static_cast<uint32_t>(f * 127.0f + 127.5f) & 255; };
    return B(v.x) | B(v.y) << 8 | B(v.z) << 16 | 63u << 24;
}
inline uint16_t ToHalf(float f)
{
    uint32_t v;
    memcpy(&v, &f, 4);
    const uint32_t sign = v >> 16 & 0x8000;
    const int e = static_cast<int>(v >> 23 & 255) - 112;
    const uint32_t m = v & 0x7FFFFF;
    if (e >= 31) return static_cast<uint16_t>(sign | 0x7BFF);
    if (e <= 0) return static_cast<uint16_t>(e < -10 ? sign : sign | ((m | 0x800000) >> (14 - e)));
    return static_cast<uint16_t>(sign | std::min<uint32_t>((static_cast<uint32_t>(e) << 10 | m >> 13) + (m >> 12 & 1), 0x7BFF));
}

inline void MakeMips(const zdr::Texture& t, std::vector<Mip>& out)
{
    Mip top = { t.width, t.height, std::vector<uint32_t>(static_cast<size_t>(t.width) * t.height) };
    for (size_t i = 0; i < top.bgra.size(); ++i) {
        const uint8_t* p = &t.rgba[i * 4];
        top.bgra[i] = 0xFF000000u | p[0] << 16 | p[1] << 8 | p[2]; // the material is opaque
    }
    out.push_back(std::move(top));
    while (out.back().width > 1 || out.back().height > 1) {
        const Mip& a = out.back();
        Mip b = { std::max(1, a.width / 2), std::max(1, a.height / 2), {} };
        b.bgra.resize(static_cast<size_t>(b.width) * b.height);
        for (int y = 0; y < b.height; ++y)
            for (int x = 0; x < b.width; ++x) {
                const int x1 = std::min(x * 2 + 1, a.width - 1), y1 = std::min(y * 2 + 1, a.height - 1);
                const uint32_t p[4] = { a.bgra[static_cast<size_t>(std::min(y * 2, a.height - 1)) * a.width + std::min(x * 2, a.width - 1)],
                                        a.bgra[static_cast<size_t>(std::min(y * 2, a.height - 1)) * a.width + x1],
                                        a.bgra[static_cast<size_t>(y1) * a.width + std::min(x * 2, a.width - 1)],
                                        a.bgra[static_cast<size_t>(y1) * a.width + x1] };
                uint32_t v = 0;
                for (int c = 0; c < 32; c += 8) v |= ((p[0] >> c & 255) + (p[1] >> c & 255) + (p[2] >> c & 255) + (p[3] >> c & 255) + 2) / 4 << c;
                b.bgra[static_cast<size_t>(y) * b.width + x] = v;
            }
        out.push_back(std::move(b));
    }
}

inline bool Convert(const zdr::Model& in, float scale, bool moves, Mesh& out)
{
    if (in.colour.rgba.empty()) return false;
    const float inches = vip::kInches * scale;
    const auto V = [](zdr::Vec3 v) { return V3{ v.x, v.y, v.z }; };
    out.lo = V(in.boundsMin) * inches;
    out.hi = V(in.boundsMax) * inches;
    if (moves) {
        std::vector<Affine> rest;
        for (const zdr::Bone& b : in.bones) {
            Joint j;
            j.hash = b.name;
            j.parent = b.parent;
            j.q = vip::qnorm({ b.q[0], b.q[1], b.q[2], b.q[3] });
            j.t = V(b.t) * inches;
            Affine a = props::Make(j.q, j.t, { 1, 1, 1 });
            if (j.parent >= 0) a = rest[j.parent] * a;
            rest.push_back(a);
            // The way back: turned the other way (the transpose), then moved.
            j.unbind.x = { a.x.x, a.y.x, a.z.x };
            j.unbind.y = { a.x.y, a.y.y, a.z.y };
            j.unbind.z = { a.x.z, a.y.z, a.z.z };
            j.unbind.t = j.unbind.Turn(a.t) * -1.0f;
            out.joints.push_back(j);
        }
        if (out.joints.empty()) return false;
    }
    for (const zdr::Mesh& m : in.meshes) {
        const size_t base = out.verts.size(), n = m.pos.size();
        if (base + n > 65535 || out.indices.size() + m.tris.size() > 65535u * 3 || m.uv.size() != n) return false;
        std::vector<V3> face(n), along(n), across(n);
        double agree = 0;
        for (size_t t = 0; t + 2 < m.tris.size(); t += 3) {
            const uint32_t i[3] = { m.tris[t], m.tris[t + 1], m.tris[t + 2] };
            const V3 e1 = V(m.pos[i[1]]) - V(m.pos[i[0]]), e2 = V(m.pos[i[2]]) - V(m.pos[i[0]]);
            const V3 f = vip::cross(e1, e2);
            const float u1 = m.uv[i[1]].u - m.uv[i[0]].u, v1 = m.uv[i[1]].v - m.uv[i[0]].v;
            const float u2 = m.uv[i[2]].u - m.uv[i[0]].u, v2 = m.uv[i[2]].v - m.uv[i[0]].v;
            const float det = u1 * v2 - u2 * v1, s = std::fabs(det) > 1e-12f ? 1.0f / det : 0.0f;
            const V3 tu = (e1 * v2 - e2 * v1) * s, tv = (e2 * u1 - e1 * u2) * s;
            for (uint32_t k : i) {
                face[k] = face[k] + f;
                along[k] = along[k] + tu;
                across[k] = across[k] + tv;
                if (!m.nrm.empty()) agree += vip::dot(f, V(m.nrm[k]));
            }
        }
        // The game draws clockwise triangles; the source order is whichever its own normals say.
        const bool counter = m.nrm.empty() || agree >= 0;
        for (size_t t = 0; t + 2 < m.tris.size(); t += 3) {
            out.indices.push_back(static_cast<uint16_t>(base + m.tris[t]));
            out.indices.push_back(static_cast<uint16_t>(base + m.tris[t + (counter ? 2 : 1)]));
            out.indices.push_back(static_cast<uint16_t>(base + m.tris[t + (counter ? 1 : 2)]));
        }
        for (size_t k = 0; k < n; ++k) {
            V3 nv = m.nrm.empty() ? face[k] : V(m.nrm[k]);
            nv = vip::len(nv) > 1e-12f ? vip::norm(nv) : V3{ 0, 0, 1 };
            V3 t = along[k] - nv * vip::dot(along[k], nv);
            if (vip::len(t) < 1e-6f) t = vip::cross(nv, std::fabs(nv.z) < 0.9f ? V3{ 0, 0, 1 } : V3{ 1, 0, 0 });
            t = vip::norm(t);
            Vertex v;
            const V3 p = V(m.pos[k]) * inches;
            v.pos[0] = p.x; v.pos[1] = p.y; v.pos[2] = p.z;
            v.binormalSign = vip::dot(vip::cross(nv, t), across[k]) < 0 ? -1.0f : 1.0f;
            v.colour = 0xFFFFFFFF;
            v.uv = static_cast<uint32_t>(ToHalf(m.uv[k].u)) << 16 | ToHalf(m.uv[k].v);
            v.normal = PackUnit(nv);
            v.tangent = PackUnit(t);
            out.verts.push_back(v);
            if (!moves) continue;
            zdr::Influence one;
            one.weight[0] = 255; // a model without weights hangs on its first bone
            out.skin.push_back(m.skin.empty() ? one : m.skin[k]);
            out.normals.push_back(nv);
            out.tangents.push_back(t);
        }
    }
    MakeMips(in.colour, out.colour);
    return !out.indices.empty();
}

// The vertices with their joints moved, in the same order.
inline void Skin(const Mesh& mesh, const std::vector<Affine>& joints, std::vector<Vertex>& out)
{
    out = mesh.verts;
    for (size_t i = 0; i < out.size(); ++i) {
        const zdr::Influence& s = mesh.skin[i];
        const V3 p = { out[i].pos[0], out[i].pos[1], out[i].pos[2] }, n = mesh.normals[i], t = mesh.tangents[i];
        V3 at, normal, tangent;
        for (int k = 0; k < 8; ++k) {
            if (!s.weight[k]) continue;
            const Affine& a = joints[s.bone[k]];
            const float w = s.weight[k] / 255.0f;
            at = at + a.Move(p) * w;
            normal = normal + a.Turn(n) * w;
            tangent = tangent + a.Turn(t) * w;
        }
        normal = vip::len(normal) > 1e-6f ? vip::norm(normal) : n;
        tangent = tangent - normal * vip::dot(tangent, normal);
        tangent = vip::len(tangent) > 1e-6f ? vip::norm(tangent) : vip::norm(vip::cross(normal, std::fabs(normal.z) < 0.9f ? V3{ 0, 0, 1 } : V3{ 1, 0, 0 }));
        out[i].pos[0] = at.x;
        out[i].pos[1] = at.y;
        out[i].pos[2] = at.z;
        out[i].normal = PackUnitFast(normal);
        out[i].tangent = PackUnitFast(tangent);
    }
}

// ---- The prop list and the motion tracks -----------------------------------------------------------------------------

struct Track { // 30 frames per second, 7 floats per frame: position in metres, rotation
    uint32_t tag = 0, frames = 0;
    std::vector<float> data;

    // The same moment of the clip the body plays. A walking clip leaves the start out, so its frames count from the end.
    float Frame(const vip::Clip& clip, float seconds) const
    {
        const uint32_t n = frames, start = clip.loop_start + (frames - clip.frames);
        float f = std::fmax(0.0f, seconds * clip.fps);
        if (f < clip.intro_kept) return f;
        f += static_cast<float>(frames - clip.frames);
        if (clip.loop && f >= n) return start + std::fmod(f - start, static_cast<float>(n - start));
        return clip.loop ? f : std::fmin(f, n - 1.0f);
    }
    bool Sample(const vip::Clip& clip, float seconds, V3& p, Q& q) const
    {
        if (frames < clip.frames || !clip.frames) return false;
        const uint32_t n = frames, start = clip.loop_start + (frames - clip.frames);
        float f = Frame(clip, seconds);
        float blend = 0;
        const float window = std::fmin(clip.loop_blend, static_cast<float>(n - start));
        if (clip.loop && window > 0 && f > n - window) {
            const float u = std::fmin(1.0f, (f - (n - window)) / window);
            blend = u * u * (3 - 2 * u);
            f = std::fmin(f, n - 1.0f);
        }
        const uint32_t a = std::min(n - 1, static_cast<uint32_t>(f));
        const uint32_t b = a + 1 < n ? a + 1 : clip.loop && blend == 0 ? start : a;
        const float w = f - a;
        p = Pos(a) + (Pos(b) - Pos(a)) * w;
        q = vip::slerp(Rot(a), Rot(b), w);
        if (blend > 0) {
            p = p + (Pos(start) - p) * blend;
            q = vip::slerp(q, Rot(start), blend);
        }
        q = vip::qnorm(q);
        return true;
    }
    V3 Pos(uint32_t f) const { const float* d = &data[f * 7]; return { d[0], d[1], d[2] }; }
    Q Rot(uint32_t f) const { const float* d = &data[f * 7 + 3]; return { d[0], d[1], d[2], d[3] }; }
};

enum class On { Root, RightHand, LeftHand };
struct Part { // a stretch of the emote during which the prop plays a clip of its own
    std::string file;
    float from = 0, length = 0; // seconds of the emote
    bool loop = false;
};
struct Def {
    std::string model, motion;
    On on = On::Root;
    float scale = 1;
    std::vector<Part> parts;
    bool timed = false; // the parts say when they run and whether they loop; otherwise the emote does
    bool SameMesh(const Def& o) const
    {
        return model == o.model && scale == o.scale && parts.size() == o.parts.size() &&
               std::equal(parts.begin(), parts.end(), o.parts.begin(), [](const Part& a, const Part& b) { return a.file == b.file; });
    }
};

inline std::wstring Lib(const std::string& name) { return media::Extra() + L"\\scripts\\lib\\" + media::Wide(name) + L".luau"; }
inline std::wstring ModelFile(const std::string& name) { return media::Extra() + L"\\mods\\stream\\vi-emotes-props\\addon\\" + media::Wide(name) + L".zdr"; }

inline std::wstring ClipFile(const std::string& name) { return media::Extra() + L"\\mods\\stream\\vi-emotes-props\\addon\\" + media::Wide(name) + L".zcd"; }

inline std::string Between(const std::string& s, const char* from, char to)
{
    const size_t a = s.find(from);
    if (a == std::string::npos) return {};
    const size_t b = a + strlen(from), e = s.find(to, b);
    return e == std::string::npos ? std::string() : s.substr(b, e - b);
}

// The release's list, one `{models={"..."},bone="...",motion="..."}` line per prop under `["<emote id>"] = {`.
inline std::map<std::string, std::vector<Def>> ReadList()
{
    std::map<std::string, std::vector<Def>> out;
    std::vector<char> raw;
    if (!media::ReadFileTo(Lib("vi_emotes_prop_catalog"), raw)) return out;
    const std::string text(raw.begin(), raw.end());
    std::string id;
    bool hidden = false;
    for (size_t p = 0; p < text.size();) {
        size_t e = text.find('\n', p);
        if (e == std::string::npos) e = text.size();
        const std::string line = text.substr(p, e - p);
        p = e + 1;
        if (line.find("hidden = {") != std::string::npos) hidden = true;
        if (line.compare(0, 2, "[\"") == 0) {
            id = Between(line, "[\"", '"');
            if (hidden) out.erase(id); // the release itself switches these off
        }
        if (hidden || line.compare(0, 9, "{models={")) continue;
        Def d;
        d.model = Between(line, "{models={\"", '"');
        d.motion = Between(line, "motion=\"", '"');
        const std::string bone = Between(line, "bone=\"", '"'), scale = Between(line, ",scale=", '}');
        d.on = bone == "SKEL_R_Hand" ? On::RightHand : bone == "SKEL_L_Hand" ? On::LeftHand : On::Root;
        if (!scale.empty()) d.scale = std::max(0.05f, std::min(10.0f, strtof(scale.c_str(), nullptr)));
        const size_t own = line.find("native_anim={"), several = line.find("sections={", own == std::string::npos ? line.size() : own);
        d.timed = several != std::string::npos;
        for (size_t at = line.find("dict=\"", d.timed ? several : own); own != std::string::npos && at != std::string::npos; at = line.find("dict=\"", at + 1)) {
            const std::string one = line.substr(at, line.find('}', at) - at) + ",";
            Part p;
            p.file = Between(one, "dict=\"", '"');
            p.from = strtof(Between(one, "time=", ',').c_str(), nullptr);
            p.length = strtof(Between(one, "length=", ',').c_str(), nullptr);
            p.loop = one.find("loop=true") != std::string::npos;
            if (media::SafeId(p.file) && d.parts.size() < 16) d.parts.push_back(p);
            if (!d.timed) break;
        }
        // Props that follow the fingers' own grip are placed by the source's finger frame, which is not done yet.
        if (line.find("grip={") != std::string::npos) continue;
        if (media::SafeId(d.model) && media::SafeId(d.motion) && media::SafeId(id)) out[id].push_back(d);
    }
    return out;
}

inline bool ReadTrack(const std::string& name, Track& out)
{
    std::vector<char> raw;
    if (!media::ReadFileTo(Lib(name), raw)) return false;
    const std::string text(raw.begin(), raw.end());
    if (strtol(Between(text, "fps=", ',').c_str(), nullptr, 10) != 30) return false;
    out.frames = strtoul(Between(text, "frames=", ',').c_str(), nullptr, 10);
    out.tag = strtoul(Between(text, "tag=", ',').c_str(), nullptr, 10);
    const std::string data = Between(text, "data=\"", '"');
    const size_t bytes = static_cast<size_t>(out.frames) * 28;
    if (!out.frames || out.frames > 100000 || data.size() != (bytes + 2) / 3 * 4) return false;
    std::vector<uint8_t> b;
    b.reserve(bytes + 3);
    uint32_t word = 0;
    for (size_t i = 0; i < data.size(); ++i) {
        const char c = data[i];
        const int v = c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52 : c == '+' ? 62 : c == '/' ? 63 : c == '=' ? 0 : -1;
        if (v < 0) return false;
        word = word << 6 | v;
        if ((i & 3) == 3) { b.push_back(word >> 16 & 255); b.push_back(word >> 8 & 255); b.push_back(word & 255); }
    }
    out.data.resize(bytes / 4);
    memcpy(out.data.data(), b.data(), bytes);
    for (float f : out.data) if (!(std::fabs(f) < 1e4f)) return false;
    for (uint32_t f = 0; f < out.frames; ++f) {
        const Q q = out.Rot(f);
        if (std::fabs(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w - 1) > 0.01f) return false;
    }
    return true;
}

// A prop's own clips, and which moment of which one belongs to a moment of the emote.
struct Motion {
    std::vector<Part> parts;
    std::vector<BoneClip> clips;
    bool timed = false;
    float unit = 1;

    // `time`: seconds into the emote, already wrapped. False: the prop is at rest.
    bool Pose(const Mesh& mesh, float time, bool emoteLoops, std::vector<Affine>& out) const
    {
        size_t i = 0;
        while (i + 1 < parts.size() && time >= parts[i + 1].from) ++i;
        const Part& p = parts[i];
        if (timed && time < p.from) return false;
        float t = std::max(0.0f, time - p.from);
        if (timed && p.length > 0) t = std::min(t, p.length);
        const float whole = clips[i].duration;
        t = (timed ? p.loop : emoteLoops) ? std::fmod(t, whole) : std::min(t, whole);
        clips[i].Pose(t, unit, mesh.joints, out);
        return true;
    }
};

inline bool ReadMesh(const Def& d, Mesh& out)
{
    std::vector<char> raw;
    zdr::Model m;
    return media::ReadFileTo(ModelFile(d.model), raw) && zdr::Load(reinterpret_cast<const uint8_t*>(raw.data()), raw.size(), m) && Convert(m, d.scale, !d.parts.empty(), out);
}

// The clips of a prop whose mesh has been read; also widens the mesh's bounds to everywhere they take it.
inline std::shared_ptr<const Motion> ReadMotion(const Def& d, Mesh& mesh)
{
    auto out = std::make_shared<Motion>();
    out->parts = d.parts;
    out->timed = d.timed;
    out->unit = vip::kInches * d.scale;
    bool first = true;
    for (const Part& p : d.parts) {
        std::vector<char> raw;
        BoneClip c;
        if (!media::ReadFileTo(ClipFile(p.file), raw) || !c.Load(reinterpret_cast<const uint8_t*>(raw.data()), raw.size(), mesh.joints)) return nullptr;
        std::vector<Affine> joints;
        std::vector<Vertex> verts;
        for (int i = 0; i <= 12; ++i) {
            c.Pose(c.duration * i / 12, out->unit, mesh.joints, joints);
            Skin(mesh, joints, verts);
            for (const Vertex& v : verts) {
                const V3 q = { v.pos[0], v.pos[1], v.pos[2] };
                if (first) { mesh.lo = mesh.hi = q; first = false; }
                mesh.lo = { std::min(mesh.lo.x, q.x), std::min(mesh.lo.y, q.y), std::min(mesh.lo.z, q.z) };
                mesh.hi = { std::max(mesh.hi.x, q.x), std::max(mesh.hi.y, q.y), std::max(mesh.hi.z, q.z) };
            }
        }
        out->clips.push_back(std::move(c));
    }
    const V3 room = (mesh.hi - mesh.lo) * 0.1f; // for what happens between the moments looked at
    mesh.lo = mesh.lo - room;
    mesh.hi = mesh.hi + room;
    return out;
}

} // namespace props
