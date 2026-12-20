// Reads the VI Emotes prop models (GTA VI ".zdr" drawables) into plain meshes and textures. The format is documented
// in re_notes/vi_emotes_props_format.md; every offset used here is listed there. No game dependency: the offline test
// shares this file. The files come from the player's own download, so every read is bounds-checked and a bad file is
// rejected, never trusted.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace zdr {

struct Vec3 { float x = 0, y = 0, z = 0; };
struct Vec2 { float u = 0, v = 0; };

struct Bone { uint32_t name = 0; int parent = -1; float q[4] = {0, 0, 0, 1}; Vec3 t; }; // at rest, from the parent
struct Influence { uint16_t bone[8] = {}; uint8_t weight[8] = {}; };         // weights add up to 255

struct Mesh {
    std::vector<Vec3> pos;   // metres, x right, y forward, z up (GTA model space)
    std::vector<Vec3> nrm;   // unit, same space; empty when the file has none
    std::vector<Vec2> uv;    // empty when the file has none
    std::vector<Influence> skin; // empty when the file has none
    std::vector<uint32_t> tris; // three indices per triangle
    bool usesColour = true;     // drawn with the colour texture's shader
};

struct Texture {
    int width = 0, height = 0;
    int format = 0;           // DXGI: 71/72 BC1, 77/78 BC3, 83 BC5
    std::vector<uint8_t> rgba; // level 0, RGBA8, decoded and untiled
};

struct Model {
    std::vector<Mesh> meshes; // the geometries that use the colour texture (placeholders dropped)
    Texture colour;           // empty rgba when the file has none
    Vec3 boundsMin, boundsMax;
    std::vector<Bone> bones; // parents first
};

namespace detail {

class Reader {
public:
    Reader(const uint8_t* d, size_t n) : d_(d), n_(n)
    {
        if (n_ >= 0x20) physical_ = 0x10 + (u32(8) & ~0xFu);
    }
    bool ok() const { return physical_ != 0 && physical_ <= n_; }
    bool fine() const { return !bad_; }

    uint8_t u8(size_t o) { return in(o, 1) ? d_[o] : 0; }
    uint16_t u16(size_t o) { uint16_t v = 0; if (in(o, 2)) memcpy(&v, d_ + o, 2); return v; }
    uint32_t u32(size_t o) { uint32_t v = 0; if (in(o, 4)) memcpy(&v, d_ + o, 4); return v; }
    uint64_t u64(size_t o) { uint64_t v = 0; if (in(o, 8)) memcpy(&v, d_ + o, 8); return v; }
    float f32(size_t o) { float v = 0; if (in(o, 4)) memcpy(&v, d_ + o, 4); return v; }
    const uint8_t* at(size_t o, size_t len) { return in(o, len) ? d_ + o : nullptr; }

    // Virtual (system block) pointer to a file offset.
    size_t V(uint64_t p)
    {
        if (p < 0x50000000ull || p >= 0x58000000ull) { bad_ = true; return 0; }
        const size_t o = static_cast<size_t>(p - 0x50000000ull) + 0x10;
        if (o >= physical_) { bad_ = true; return 0; }
        return o;
    }
    static bool IsV(uint64_t p) { return p >= 0x50000000ull && p < 0x58000000ull; }
    // Physical (graphics block) pointer to a file offset.
    size_t P(uint64_t p)
    {
        if (p < 0x60000000ull || p >= 0x68000000ull) { bad_ = true; return 0; }
        const size_t o = physical_ + static_cast<size_t>(p - 0x60000000ull);
        if (o > n_) { bad_ = true; return 0; }
        return o;
    }
    size_t size() const { return n_; }

private:
    bool in(size_t o, size_t len)
    {
        if (o > n_ || len > n_ - o) { bad_ = true; return false; }
        return true;
    }
    const uint8_t* d_;
    size_t n_;
    size_t physical_ = 0;
    bool bad_ = false;
};

inline float Half(uint16_t h)
{
    const uint32_t s = (h >> 15) & 1, e = (h >> 10) & 31, m = h & 1023;
    float v;
    if (e == 0) v = std::ldexp(static_cast<float>(m), -24);
    else if (e == 31) v = m ? NAN : INFINITY;
    else v = std::ldexp(static_cast<float>(m | 1024), static_cast<int>(e) - 25);
    return s ? -v : v;
}

inline Vec3 Octahedral(uint32_t v)
{
    float x = (v & 0x3FF) / 511.5f - 1.0f, y = ((v >> 10) & 0x3FF) / 511.5f - 1.0f;
    const float z = 1.0f - std::fabs(x) - std::fabs(y);
    if (z < 0) {
        const float ox = x;
        x = (1.0f - std::fabs(y)) * (x >= 0 ? 1.0f : -1.0f);
        y = (1.0f - std::fabs(ox)) * (y >= 0 ? 1.0f : -1.0f);
    }
    const float len = std::sqrt(x * x + y * y + z * z);
    return len > 1e-6f ? Vec3{x / len, y / len, z / len} : Vec3{0, 0, 1};
}

// ---- Texture untiling (4 KB tiles, smallest mip first; see the notes) ----------------------------------------------

inline size_t AlignUp(size_t v, size_t a) { return (v + a - 1) / a * a; }

// Offset of level 0 from the texture's data start, and the whole allocation size.
inline bool LevelZero(int w, int h, int mips, int blockBytes, size_t& offset, size_t& total)
{
    const size_t bw = blockBytes == 8 ? 32 : 16, bh = 16;
    const size_t ew = (w + 3) / 4, eh = (h + 3) / 4;
    if (mips < 1 || mips > 16) return false;
    int tail = mips;
    std::vector<size_t> sizes;
    for (int m = 0; m < mips; ++m) {
        const size_t wc = std::max<size_t>(1, (ew + (size_t(1) << m) - 1) >> m);
        const size_t hc = std::max<size_t>(1, (eh + (size_t(1) << m) - 1) >> m);
        if (mips > 1 && wc <= bw / 2 && hc <= bh && mips - m <= 8) { tail = m; break; }
        sizes.push_back(AlignUp(wc, bw) * AlignUp(hc, bh) * blockBytes);
    }
    size_t off = tail < mips ? 4096 : 0;
    std::vector<size_t> offs(tail, 0);
    for (int m = tail - 1; m >= 0; --m) { offs[m] = off; off += sizes[m]; }
    // A small texture keeps every level in the tail tile; level 0 is read from the tile's origin (the exact tail
    // placement is not known yet, and such textures are a few texels of nearly one colour).
    offset = tail == 0 ? 0 : offs[0];
    total = off;
    return true;
}

// Byte address of block (x, y) inside its 4 KB tile.
inline size_t InTile(size_t x, size_t y, int blockBytes)
{
    static const int k8[] = {0, 0, 0, 1, -1, -2, 2, 3, -3, 4, -4, 5};
    static const int k16[] = {0, 0, 0, 0, -1, -2, 1, 2, -3, 3, -4, 4};
    const int* pat = blockBytes == 8 ? k8 : k16;
    size_t a = 0;
    for (int bit = 0; bit < 12; ++bit) {
        const int s = pat[bit];
        if (s > 0) a |= ((x >> (s - 1)) & 1) << bit;
        else if (s < 0) a |= ((y >> (-s - 1)) & 1) << bit;
    }
    return a;
}

inline void Rgb565(uint16_t c, uint8_t out[3])
{
    out[0] = static_cast<uint8_t>(((c >> 11) & 31) * 255 / 31);
    out[1] = static_cast<uint8_t>(((c >> 5) & 63) * 255 / 63);
    out[2] = static_cast<uint8_t>((c & 31) * 255 / 31);
}

// Colour part of a BC1/BC3 block into 16 RGBA texels (alpha from BC1's punch-through when allowed).
inline void ColourBlock(const uint8_t* b, uint8_t px[16][4], bool bc1)
{
    uint16_t c0, c1;
    memcpy(&c0, b, 2);
    memcpy(&c1, b + 2, 2);
    uint8_t pal[4][4];
    Rgb565(c0, pal[0]);
    Rgb565(c1, pal[1]);
    pal[0][3] = pal[1][3] = 255;
    if (!bc1 || c0 > c1) {
        for (int i = 0; i < 3; ++i) {
            pal[2][i] = static_cast<uint8_t>((2 * pal[0][i] + pal[1][i]) / 3);
            pal[3][i] = static_cast<uint8_t>((pal[0][i] + 2 * pal[1][i]) / 3);
        }
        pal[2][3] = pal[3][3] = 255;
    } else {
        for (int i = 0; i < 3; ++i) { pal[2][i] = static_cast<uint8_t>((pal[0][i] + pal[1][i]) / 2); pal[3][i] = 0; }
        pal[2][3] = 255;
        pal[3][3] = 0;
    }
    uint32_t idx;
    memcpy(&idx, b + 4, 4);
    for (int i = 0; i < 16; ++i) memcpy(px[i], pal[(idx >> (2 * i)) & 3], 4);
}

inline void AlphaBlock(const uint8_t* b, uint8_t px[16][4])
{
    uint8_t a[8] = {b[0], b[1]};
    if (a[0] > a[1]) for (int i = 1; i < 7; ++i) a[i + 1] = static_cast<uint8_t>(((7 - i) * a[0] + i * a[1]) / 7);
    else {
        for (int i = 1; i < 5; ++i) a[i + 1] = static_cast<uint8_t>(((5 - i) * a[0] + i * a[1]) / 5);
        a[6] = 0;
        a[7] = 255;
    }
    uint64_t bits = 0;
    for (int i = 0; i < 6; ++i) bits |= static_cast<uint64_t>(b[2 + i]) << (8 * i);
    for (int i = 0; i < 16; ++i) px[i][3] = a[(bits >> (3 * i)) & 7];
}

inline bool DecodeTexture(Reader& r, size_t data, int w, int h, int mips, int fmt, Texture& out)
{
    const bool bc1 = fmt == 71 || fmt == 72;
    const bool bc3 = fmt == 77 || fmt == 78;
    if ((!bc1 && !bc3) || w <= 0 || h <= 0 || w > 4096 || h > 4096) return false;
    const int eb = bc1 ? 8 : 16;
    size_t level = 0, total = 0;
    if (!LevelZero(w, h, mips, eb, level, total) || !r.at(data, total)) return false;
    const size_t ew = (w + 3) / 4, eh = (h + 3) / 4;
    const size_t bw = eb == 8 ? 32 : 16, bh = 16;
    const size_t tilesAcross = AlignUp(ew, bw) / bw;
    out.width = w;
    out.height = h;
    out.format = fmt;
    out.rgba.assign(static_cast<size_t>(w) * h * 4, 0);
    uint8_t px[16][4];
    for (size_t y = 0; y < eh; ++y)
        for (size_t x = 0; x < ew; ++x) {
            const size_t o = data + level + ((y / bh) * tilesAcross + x / bw) * 4096 + InTile(x, y, eb);
            const uint8_t* blk = r.at(o, eb);
            if (!blk) return false;
            if (bc1) ColourBlock(blk, px, true);
            else { ColourBlock(blk + 8, px, false); AlphaBlock(blk, px); }
            for (int i = 0; i < 16; ++i) {
                const size_t tx = x * 4 + (i & 3), ty = y * 4 + (i >> 2);
                if (tx < static_cast<size_t>(w) && ty < static_cast<size_t>(h)) memcpy(&out.rgba[(ty * w + tx) * 4], px[i], 4);
            }
        }
    return true;
}

} // namespace detail

// Parses one .zdr file. Returns false (and leaves out empty) for anything it cannot read safely.
inline bool Load(const uint8_t* data, size_t size, Model& out, std::string* why = nullptr)
{
    using namespace detail;
    out = Model{};
    auto fail = [&](const char* w) { if (why) *why = w; out = Model{}; return false; };
    Reader r(data, size);
    if (!r.ok()) return fail("not a resource file");

    // Material link: the shader whose texture slot 0 names an embedded texture is the colour shader.
    const size_t group = r.V(r.u64(0x10 + 0x10));
    const uint64_t dictPtr = r.u64(group + 0x08);
    std::vector<uint64_t> texHash;
    std::vector<size_t> texRec;
    if (Reader::IsV(dictPtr)) {
        const size_t dict = r.V(dictPtr);
        const unsigned n = r.u16(dict + 0x38);
        const size_t arr = n ? r.V(r.u64(dict + 0x30)) : 0;
        for (unsigned i = 0; i < n && i < 64; ++i) {
            const size_t t = r.V(r.u64(arr + 8ull * i));
            const uint64_t name = r.u64(t + 0x30);
            texHash.push_back(Reader::IsV(name) ? r.u64(r.V(name) + 8) : 0);
            texRec.push_back(t);
        }
    }
    int colourShader = -1, colourTexture = -1;
    {
        const size_t shaders = r.V(r.u64(group + 0x10));
        const unsigned n = r.u16(group + 0x18);
        for (unsigned i = 0; i < n && i < 64 && colourShader < 0; ++i) {
            const size_t s = r.V(r.u64(shaders + 8ull * i));
            const uint64_t slots = r.u64(s + 0x10);
            if (!Reader::IsV(slots)) continue;
            const uint64_t slot0 = r.u64(r.V(slots));
            if (!Reader::IsV(slot0)) continue;
            const uint64_t name = r.u64(r.V(slot0) + 0x30);
            if (!Reader::IsV(name)) continue;
            const uint64_t h = r.u64(r.V(name) + 8);
            for (size_t t = 0; t < texHash.size(); ++t)
                if (texHash[t] && texHash[t] == h) { colourShader = static_cast<int>(i); colourTexture = static_cast<int>(t); break; }
        }
    }
    if (!r.fine()) return fail("bad material data");

    const uint64_t skeletonPtr = r.u64(0x10 + 0x18);
    if (Reader::IsV(skeletonPtr)) {
        const size_t s = r.V(skeletonPtr);
        const unsigned n = r.u16(s + 0x6C);
        const size_t bones = n ? r.V(r.u64(s + 0x28)) : 0;
        for (unsigned i = 0; i < n && i < 1024; ++i) {
            const size_t b = bones + i * 0x50ull;
            Bone o;
            for (int k = 0; k < 4; ++k) o.q[k] = r.f32(b + 4ull * k);
            o.t = {r.f32(b + 0x10), r.f32(b + 0x14), r.f32(b + 0x18)};
            o.name = r.u32(b + 0x1C);
            o.parent = static_cast<int16_t>(r.u16(b + 0x46));
            if (o.parent >= static_cast<int>(i)) return fail("bad skeleton");
            out.bones.push_back(o);
        }
        if (!r.fine() || out.bones.size() != n) return fail("bad skeleton");
    }

    // Geometry: the high detail list's models.
    const size_t list = r.V(r.u64(0x10 + 0x50));
    const size_t models = r.V(r.u64(list));
    const unsigned modelCount = r.u16(list + 8);
    bool haveBounds = false;
    for (unsigned mi = 0; mi < modelCount && mi < 64; ++mi) {
        const size_t m = r.V(r.u64(models + 8ull * mi));
        const size_t geoms = r.V(r.u64(m + 0x08));
        const unsigned geomCount = r.u16(m + 0x10);
        const uint64_t mapPtr = r.u64(m + 0x20);
        for (unsigned gi = 0; gi < geomCount && gi < 256; ++gi) {
            const size_t g = r.V(r.u64(geoms + 8ull * gi));
            const size_t vb = r.V(r.u64(g + 0x08));
            const size_t ib = r.V(r.u64(g + 0x40));
            const size_t fb = r.V(r.u64(vb + 0x40));
            if (!r.fine()) return fail("bad geometry pointers");
            uint32_t offs[52];
            uint8_t types[52];
            for (int i = 0; i < 52; ++i) { offs[i] = r.u32(fb + 4ull * i); types[i] = r.u8(fb + 260 + i); }
            const uint32_t nv = static_cast<uint32_t>((r.u64(fb + 312) >> 10) & 0x3FFFFF);
            if (nv < 4) continue; // placeholder
            const bool usesColour = !(Reader::IsV(mapPtr) && colourShader >= 0 && r.u16(r.V(mapPtr) + 2ull * gi) != colourShader);
            if (types[0] != 16) return fail("unknown position type");
            const size_t va = r.P(r.u64(vb + 0x18));
            const float mn[3] = {r.f32(va + 0x60), r.f32(va + 0x64), r.f32(va + 0x68)};
            const float sc[3] = {r.f32(va + 0x70), r.f32(va + 0x74), r.f32(va + 0x78)};
            // The shortest side of the model gets the 16-bit field, so the order of the axes differs between files.
            static const int kOrders[3][3] = {{2, 1, 0}, {2, 0, 1}, {0, 1, 2}};
            const uint32_t order = r.u32(va + 0x6C);
            if (order > 2) return fail("unknown axis order");
            const int* axis = kOrders[order];
            if (!r.at(va + offs[0], 8ull * nv)) return fail("vertex data past the end");
            Mesh mesh;
            mesh.usesColour = usesColour;
            mesh.pos.resize(nv);
            for (uint32_t k = 0; k < nv; ++k) {
                const uint64_t v = r.u64(va + offs[0] + 8ull * k);
                const uint64_t field[3] = {(v >> 8) & 0xFFFFFF, (((v >> 32) & 0xFFFF) << 8) | (v & 0xFF), v >> 48};
                float p[3];
                for (int i = 0; i < 3; ++i) p[axis[i]] = mn[i] + field[i] * sc[i];
                mesh.pos[k] = {p[0], p[1], p[2]};
            }
            if (types[4] == 41 && r.at(va + offs[4], 4ull * nv)) {
                mesh.nrm.resize(nv);
                for (uint32_t k = 0; k < nv; ++k) mesh.nrm[k] = Octahedral(r.u32(va + offs[4] + 4ull * k));
            }
            if (types[28] == 16 && r.at(va + offs[28], 8ull * nv)) {
                mesh.uv.resize(nv);
                for (uint32_t k = 0; k < nv; ++k) mesh.uv[k] = {r.f32(va + offs[28] + 8ull * k), r.f32(va + offs[28] + 8ull * k + 4)};
            } else if (types[28] == 38 && r.at(va + offs[28], 4ull * nv)) {
                mesh.uv.resize(nv);
                for (uint32_t k = 0; k < nv; ++k) mesh.uv[k] = {Half(r.u16(va + offs[28] + 4ull * k)), Half(r.u16(va + offs[28] + 4ull * k + 2))};
            }
            // Up to four bones a vertex as bytes, or up to eight as words; a model with one bone stores neither.
            if ((types[20] == 30 || types[20] == 12) && !out.bones.empty()) {
                mesh.skin.resize(nv);
                const int sets = types[20] == 12 && types[21] == 12 && types[17] ? 2 : 1;
                for (uint32_t k = 0; k < nv; ++k)
                    for (int s = 0; s < sets; ++s)
                        for (int c = 0; c < 4; ++c) {
                            const uint8_t w = r.u8(va + offs[16 + s] + 4ull * k + c);
                            const unsigned b = types[20] == 30 ? r.u8(va + offs[20] + 4ull * k + c) : r.u16(va + offs[20 + s] + 8ull * k + 2ull * c);
                            if (!w) continue;
                            if (b >= out.bones.size()) return fail("bone out of range");
                            mesh.skin[k].bone[s * 4 + c] = static_cast<uint16_t>(b);
                            mesh.skin[k].weight[s * 4 + c] = w;
                        }
            }
            // Indices: meshlets of up to 128 vertices, three 7-bit local indices per triangle.
            const size_t ia = r.P(r.u64(r.V(r.u64(ib)) + 0x18));
            const unsigned nm = r.u16(ia);
            const uint32_t ntri = r.u32(ia + 4), nref = r.u32(ia + 8);
            if (!r.fine() || ntri > 1000000 || nref > 1000000) return fail("bad index header");
            const size_t T = ia + 12 + 16ull * nm;
            const size_t R = T + 4ull * ntri;
            if (!r.at(T, 4ull * ntri) || !r.at(R, 2ull * nref)) return fail("index data past the end");
            mesh.tris.reserve(3ull * ntri);
            for (unsigned mm = 0; mm < nm; ++mm) {
                const uint32_t desc = r.u32(ia + 16ull * (mm + 1));
                const uint32_t roff = desc & 0xFFFF, first = desc >> 16;
                const uint32_t last = mm + 1 < nm ? (r.u32(ia + 16ull * (mm + 2)) >> 16) : ntri;
                for (uint32_t k = first; k < last && k < ntri; ++k) {
                    const uint32_t t = r.u32(T + 4ull * k);
                    for (int s = 0; s < 3; ++s) {
                        const uint32_t ref = roff + ((t >> (7 * s)) & 127);
                        const uint32_t vtx = ref < nref ? r.u16(R + 2ull * ref) : nv;
                        if (vtx >= nv) return fail("index out of range");
                        mesh.tris.push_back(vtx);
                    }
                }
            }
            for (const Vec3& p : mesh.pos) {
                if (!haveBounds) { out.boundsMin = out.boundsMax = p; haveBounds = true; }
                out.boundsMin = {std::fmin(out.boundsMin.x, p.x), std::fmin(out.boundsMin.y, p.y), std::fmin(out.boundsMin.z, p.z)};
                out.boundsMax = {std::fmax(out.boundsMax.x, p.x), std::fmax(out.boundsMax.y, p.y), std::fmax(out.boundsMax.z, p.z)};
            }
            if (!mesh.tris.empty()) out.meshes.push_back(std::move(mesh));
        }
    }
    if (!r.fine()) return fail("bad geometry data");
    // Geometry drawn with other shaders is left out, unless that would leave nothing.
    bool anyColour = false;
    for (const Mesh& m : out.meshes) anyColour |= m.usesColour;
    if (anyColour) {
        std::vector<Mesh> kept;
        for (Mesh& m : out.meshes) if (m.usesColour) kept.push_back(std::move(m));
        out.meshes = std::move(kept);
    }
    if (out.meshes.empty()) return fail("no geometry");

    if (colourTexture >= 0) {
        const size_t t = texRec[colourTexture];
        const int w = r.u16(t + 0x38), h = r.u16(t + 0x3A), fmt = r.u8(t + 0x3F), mips = r.u8(t + 0x42);
        const size_t texData = r.P(r.u64(t + 0x18));
        if (!r.fine() || !DecodeTexture(r, texData, w, h, mips, fmt, out.colour)) out.colour = Texture{};
    }
    return true;
}

} // namespace zdr
