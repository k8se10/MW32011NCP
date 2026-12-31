#pragma once

// Repairs a map before it is joined with others ("mend" of a part, JoinedWorldIW5.cpp): what is broken is cut out, a stretch that is whole is laid there once more, and what has no
// whole twin gets faces of its own that go on with the picture and the light of the wall they belong to. All of it is numbers: nothing of the map itself is in the file.
//
// "mend": {
//   "cut":   [ { "box": [x0, y0, z0, x1, y1, z1], "only": [parts of names], "skip": [parts of names] } ],
//   "copy":  [ { "box": [...], "only", "skip", "to": [[a, b, c, d], [e, f, g, h], [i, j, k, l]] } ],     (where x, y, z goes: rows of a matrix; a mirror is allowed; "back": true: only to be seen from behind)
//   "faces": [ { "like": part of a name, "near": [x, y, z], "v": [ [[x, y, z], ...], ... ], "both": false, "turn": 0, "tile": how many units its picture is wide } ]
// }     (each a flat polygon without inward corners, counter-clockwise for whoever looks at it; the picture goes on as it lies on the piece of that material nearest to "near",
//        first of all one that faces the same way; with "tile" the picture lies on the axes instead, measured from the middle of the map, and the light is the same all over)
// Copies are made of the map as it was, before anything is cut; the cuts do not touch copies and faces. Every new corner is added to the very surface it comes from, so it is drawn when that is
// drawn, by the same material and the same light.

#include "Game/IW5/IW5.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <map>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace mend
{
    using Corner = IW5::GfxWorldVertex;
    using Poly = std::vector<Corner>;
    using Three = std::array<float, 3>;

    inline Three Read(const IW5::PackedUnitVec& v)
    {
        Three o{};
        for (int a = 0; a < 3; a++)
            o[a] = (static_cast<float>(static_cast<unsigned char>(v.array[a])) / 127.0f - 1) * (static_cast<float>(static_cast<unsigned char>(v.array[3])) / 255.0f + 0.752941191f);
        return o;
    }

    inline IW5::PackedUnitVec Write(const Three& v)
    {
        const float l = std::max(1e-6f, std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]));
        IW5::PackedUnitVec o{};
        for (int a = 0; a < 3; a++)
            o.array[a] = static_cast<char>(static_cast<unsigned char>(std::clamp((v[a] / l + 1) * 127 + 0.5f, 0.0f, 255.0f)));
        o.array[3] = 63;
        return o;
    }

    inline Three Less(const float* a, const float* b)
    {
        return {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
    }

    inline float Dot(const Three& a, const Three& b)
    {
        return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
    }

    inline Three Cross(const Three& a, const Three& b)
    {
        return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
    }

    inline Three Unit(Three a)
    {
        const float l = std::max(1e-9f, std::sqrt(Dot(a, a)));
        for (auto& x : a)
            x /= l;
        return a;
    }

    inline Corner Between(const Corner& a, const Corner& b, const float t)
    {
        Corner o = a;
        const auto mix = [t](const float x, const float y) { return x + (y - x) * t; };
        for (int k = 0; k < 3; k++)
            o.xyz[k] = mix(a.xyz[k], b.xyz[k]);
        for (int k = 0; k < 2; k++)
        {
            o.texCoord[k] = mix(a.texCoord[k], b.texCoord[k]);
            o.lmapCoord[k] = mix(a.lmapCoord[k], b.lmapCoord[k]);
        }
        for (int k = 0; k < 4; k++)
            o.color.array[k] = static_cast<unsigned char>(mix(a.color.array[k], b.color.array[k]) + 0.5f);
        const auto n = Read(a.normal), m = Read(b.normal), s = Read(a.tangent), r = Read(b.tangent);
        o.normal = Write({mix(n[0], m[0]), mix(n[1], m[1]), mix(n[2], m[2])});
        o.tangent = Write({mix(s[0], r[0]), mix(s[1], r[1]), mix(s[2], r[2])});
        return o;
    }

    // what of it lies below that height of one axis, and what above
    inline void Split(const Poly& p, const int axis, const float at, Poly& below, Poly& above)
    {
        below.clear();
        above.clear();
        for (size_t i = 0; i < p.size(); i++)
        {
            const auto &a = p[i], &b = p[(i + 1) % p.size()];
            const float da = a.xyz[axis] - at, db = b.xyz[axis] - at;
            if (da <= 0)
                below.push_back(a);
            if (da >= 0)
                above.push_back(a);
            if ((da < 0 && db > 0) || (da > 0 && db < 0))
            {
                const auto m = Between(a, b, da / (da - db));
                below.push_back(m);
                above.push_back(m);
            }
        }
    }

    // the piece inside a box, and the pieces round it
    inline Poly Inside(Poly p, const std::array<float, 6>& box, std::vector<Poly>* rest = nullptr)
    {
        Poly a, b;
        for (int k = 0; k < 3 && p.size() > 2; k++)
        {
            Split(p, k, box[k], a, b);
            if (rest && a.size() > 2)
                rest->push_back(a);
            p = b;
            Split(p, k, box[k + 3], a, b);
            if (rest && b.size() > 2)
                rest->push_back(b);
            p = a;
        }
        return p;
    }

    class World
    {
    public:
        World(const IW5::GfxWorld& g, const std::unordered_set<int>& gone)
            : m_g(g),
              m_gone(gone)
        {
        }

        // The mended world, or nothing if there is nothing to do. alloc: memory that stays, for so many bytes
        template<typename Alloc> const IW5::GfxWorld* Apply(const nlohmann::json& j, std::unordered_set<int>& drop, const Alloc& alloc, std::string& said)
        {
            const int n = static_cast<int>(m_g.dpvs.staticSurfaceCount);
            unsigned copied = 0, cut = 0, laid = 0;
            for (const auto& c : j.value("copy", nlohmann::json::array()))
            {
                const Filter f(c);
                const bool back = c.value("back", false);
                float m[3][4];
                for (int r = 0; r < 3; r++)
                    for (int k = 0; k < 4; k++)
                        m[r][k] = c.at("to")[r][k].get<float>();
                const float det = m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0]) + m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]);
                for (int i = 0; i < n; i++)
                    if (Wanted(i, f))
                        for (unsigned t = 0; t < m_g.dpvs.surfaces[i].tris.triCount; t++)
                        {
                            auto p = Inside(Triangle(i, t), f.box);
                            if (p.size() < 3)
                                continue;
                            for (auto& v : p)
                            {
                                float x[3];
                                Three nn = Read(v.normal), tt = Read(v.tangent), no{}, to{};
                                for (int r = 0; r < 3; r++)
                                {
                                    x[r] = m[r][3];
                                    for (int k = 0; k < 3; k++)
                                    {
                                        x[r] += m[r][k] * v.xyz[k];
                                        no[r] += m[r][k] * nn[k];
                                        to[r] += m[r][k] * tt[k];
                                    }
                                }
                                std::memcpy(v.xyz, x, sizeof(x));
                                v.normal = Write(no);
                                v.tangent = Write(to);
                                if (det < 0)
                                    v.binormalSign = -v.binormalSign;
                            }
                            if (det < 0)
                                std::reverse(p.begin(), p.end());
                            if (back)
                            {
                                for (auto& v : p)
                                {
                                    auto o = Read(v.normal);
                                    for (int r = 0; r < 3; r++)
                                        o[r] = -o[r];
                                    v.normal = Write(o);
                                }
                                std::reverse(p.begin(), p.end());
                            }
                            if (c.contains("as")) // the same shape in another look
                            {
                                Three x{};
                                for (size_t k = 2; k < p.size(); k++)
                                {
                                    const auto o = Cross(Less(p[k - 1].xyz, p[0].xyz), Less(p[k].xyz, p[0].xyz));
                                    for (int a = 0; a < 3; a++)
                                        x[a] += o[a];
                                }
                                if (Dot(x, Read(p[0].normal)) < 0)
                                    std::reverse(p.begin(), p.end());
                                auto poly = nlohmann::json::array();
                                for (const auto& v : p)
                                    poly.push_back({v.xyz[0], v.xyz[1], v.xyz[2]});
                                auto one = c["as"];
                                one["v"] = nlohmann::json::array({poly});
                                if (Thick(p))
                                    if (const auto why = Lay(one); !why.empty())
                                        said += why + "; ";
                            }
                            else
                                Fan(m_new[i], p);
                            copied++;
                        }
            }
            for (const auto& c : j.value("faces", nlohmann::json::array()))
                if (const auto why = Lay(c); why.empty())
                    laid++;
                else
                    said += why + "; ";
            std::map<int, std::vector<Poly>> left;
            for (const auto& c : j.value("cut", nlohmann::json::array()))
            {
                const Filter f(c);
                for (int i = 0; i < n; i++)
                {
                    if (!Wanted(i, f))
                        continue;
                    auto was = left.find(i);
                    std::vector<Poly> now, before;
                    if (was != left.end())
                        before = std::move(was->second);
                    else
                        for (unsigned t = 0; t < m_g.dpvs.surfaces[i].tris.triCount; t++)
                            before.push_back(Triangle(i, t));
                    bool any = false;
                    for (const auto& p : before)
                    {
                        std::vector<Poly> rest;
                        const auto in = Inside(p, f.box, &rest);
                        if (in.size() < 3 || !Thick(in))
                            now.push_back(p);
                        else
                        {
                            any = true;
                            cut++;
                            for (auto& r : rest)
                                now.push_back(std::move(r));
                        }
                    }
                    if (any || was != left.end())
                        left[i] = std::move(now);
                }
            }
            said += std::to_string(cut) + " pieces cut away, " + std::to_string(copied) + " copied, " + std::to_string(laid) + " walls and floors laid";
            if (left.empty() && m_new.empty())
                return nullptr;

            std::vector<Corner> corners(m_g.draw.vd.vertices, m_g.draw.vd.vertices + m_g.draw.vertexCount);
            std::vector<unsigned short> order(m_g.draw.indices, m_g.draw.indices + m_g.draw.indexCount);
            auto* surfaces = static_cast<IW5::GfxSurface*>(alloc(sizeof(IW5::GfxSurface) * m_g.surfaceCount));
            std::memcpy(static_cast<void*>(surfaces), m_g.dpvs.surfaces, sizeof(IW5::GfxSurface) * m_g.surfaceCount);
            using Bound = std::remove_reference_t<decltype(m_g.dpvs.surfacesBounds[0])>;
            auto* bounds = static_cast<Bound*>(alloc(sizeof(Bound) * m_g.surfaceCount));
            std::memcpy(static_cast<void*>(bounds), m_g.dpvs.surfacesBounds, sizeof(Bound) * m_g.surfaceCount);
            std::unordered_set<int> all;
            for (const auto& x : left)
                all.insert(x.first);
            for (const auto& x : m_new)
                all.insert(x.first);
            for (const int i : all)
            {
                std::vector<Corner> tri;
                if (const auto l = left.find(i); l != left.end())
                    for (const auto& p : l->second)
                        Fan(tri, p);
                else if (!m_gone.contains(i))
                    for (unsigned t = 0; t < m_g.dpvs.surfaces[i].tris.triCount; t++)
                        for (const auto& v : Triangle(i, t))
                            tri.push_back(v);
                if (const auto x = m_new.find(i); x != m_new.end())
                {
                    tri.insert(tri.end(), x->second.begin(), x->second.end());
                    drop.erase(i); // (it was left out, but not what is made of it)
                }
                auto& s = surfaces[i];
                s.tris.firstVertex = static_cast<int>(corners.size());
                s.tris.baseIndex = static_cast<int>(order.size());
                std::map<std::array<unsigned char, sizeof(Corner)>, unsigned short> known;
                float lo[3]{1e9f, 1e9f, 1e9f}, hi[3]{-1e9f, -1e9f, -1e9f};
                size_t made = 0;
                for (size_t k = 0; k + 2 < tri.size() && known.size() < 65000; k += 3)
                    for (int c = 0; c < 3; c++)
                    {
                        std::array<unsigned char, sizeof(Corner)> key;
                        std::memcpy(key.data(), &tri[k + c], sizeof(Corner));
                        const auto [at, fresh] = known.try_emplace(key, static_cast<unsigned short>(known.size()));
                        if (fresh)
                            corners.push_back(tri[k + c]);
                        order.push_back(at->second);
                        made++;
                        for (int a = 0; a < 3; a++)
                        {
                            lo[a] = std::min(lo[a], tri[k + c].xyz[a]);
                            hi[a] = std::max(hi[a], tri[k + c].xyz[a]);
                        }
                    }
                if (made != tri.size())
                    said += "; TOO MUCH of one surface";
                s.tris.vertexCount = static_cast<unsigned short>(known.size());
                s.tris.triCount = static_cast<unsigned short>(made / 3);
                if (!made)
                {
                    drop.insert(i);
                    continue;
                }
                for (int a = 0; a < 3; a++)
                {
                    bounds[i].bounds.midPoint.v[a] = (lo[a] + hi[a]) / 2;
                    bounds[i].bounds.halfSize.v[a] = (hi[a] - lo[a]) / 2;
                }
            }
            auto* w = static_cast<IW5::GfxWorld*>(alloc(sizeof(IW5::GfxWorld)));
            std::memcpy(static_cast<void*>(w), &m_g, sizeof(IW5::GfxWorld));
            w->dpvs.surfaces = surfaces;
            w->dpvs.surfacesBounds = bounds;
            w->draw.vertexCount = static_cast<unsigned>(corners.size());
            w->draw.vd.vertices = static_cast<Corner*>(alloc(corners.size() * sizeof(Corner)));
            std::memcpy(static_cast<void*>(w->draw.vd.vertices), corners.data(), corners.size() * sizeof(Corner));
            w->draw.indexCount = static_cast<int>(order.size());
            w->draw.indices = static_cast<unsigned short*>(alloc(order.size() * sizeof(unsigned short)));
            std::memcpy(w->draw.indices, order.data(), order.size() * sizeof(unsigned short));
            return w;
        }

    private:
        struct Filter
        {
            std::array<float, 6> box{};
            std::vector<std::string> only, skip;

            explicit Filter(const nlohmann::json& j)
                : only(j.value("only", std::vector<std::string>{})),
                  skip(j.value("skip", std::vector<std::string>{}))
            {
                for (int k = 0; k < 6; k++)
                    box[k] = j.at("box")[k].get<float>();
            }

            [[nodiscard]] bool Fits(const std::string_view name) const
            {
                const auto in = [&](const std::vector<std::string>& l) { return std::ranges::any_of(l, [&](const std::string& s) { return name.find(s) != std::string_view::npos; }); };
                return (only.empty() || in(only)) && !in(skip) && name.find("sky") == std::string_view::npos;
            }
        };

        [[nodiscard]] bool Wanted(const int i, const Filter& f) const
        {
            if (m_gone.contains(i) || !f.Fits(m_g.dpvs.surfaces[i].material->info.name))
                return false;
            const auto& b = m_g.dpvs.surfacesBounds[i].bounds;
            for (int a = 0; a < 3; a++)
                if (b.midPoint.v[a] + b.halfSize.v[a] < f.box[a] || b.midPoint.v[a] - b.halfSize.v[a] > f.box[a + 3])
                    return false;
            return true;
        }

        [[nodiscard]] Poly Triangle(const int i, const unsigned t) const
        {
            const auto& f = m_g.dpvs.surfaces[i].tris;
            Poly p(3);
            for (int k = 0; k < 3; k++)
                p[k] = m_g.draw.vd.vertices[f.firstVertex + m_g.draw.indices[f.baseIndex + t * 3 + k]];
            return p;
        }

        static bool Thick(const Poly& p) // more than a line?
        {
            float area = 0;
            for (size_t k = 2; k < p.size(); k++)
            {
                const auto c = Cross(Less(p[k - 1].xyz, p[0].xyz), Less(p[k].xyz, p[0].xyz));
                area += std::sqrt(Dot(c, c));
            }
            return area > 0.05f;
        }

        static void Fan(std::vector<Corner>& to, const Poly& p)
        {
            for (size_t k = 2; k < p.size(); k++)
            {
                const auto c = Cross(Less(p[k - 1].xyz, p[0].xyz), Less(p[k].xyz, p[0].xyz));
                if (Dot(c, c) < 1e-4f)
                    continue;
                to.push_back(p[0]);
                to.push_back(p[k - 1]);
                to.push_back(p[k]);
            }
        }

        // faces of our own
        std::string Lay(const nlohmann::json& c)
        {
            const auto like = c.at("like").get<std::string>();
            float near_[3];
            for (int a = 0; a < 3; a++)
                near_[a] = c.at("near")[a].get<float>();
            for (const auto& poly : c.at("v"))
            {
                std::vector<Three> v;
                for (const auto& q : poly)
                    v.push_back({q[0].get<float>(), q[1].get<float>(), q[2].get<float>()});
                Three n{};
                for (size_t k = 2; k < v.size(); k++)
                {
                    const auto x = Cross(Less(v[k - 1].data(), v[0].data()), Less(v[k].data(), v[0].data()));
                    for (int a = 0; a < 3; a++)
                        n[a] += x[a];
                }
                n = Unit(n);
                int best = -1;
                unsigned which = 0;
                float least = 1e18f;
                for (int i = 0; i < static_cast<int>(m_g.dpvs.staticSurfaceCount); i++)
                {
                    if (std::string_view(m_g.dpvs.surfaces[i].material->info.name).find(like) == std::string_view::npos)
                        continue;
                    const auto& b = m_g.dpvs.surfacesBounds[i].bounds;
                    float away = 0;
                    for (int a = 0; a < 3; a++)
                        away = std::max(away, std::fabs(b.midPoint.v[a] - near_[a]) - b.halfSize.v[a]);
                    if (away > 3000)
                        continue;
                    for (unsigned t = 0; t < m_g.dpvs.surfaces[i].tris.triCount; t++)
                    {
                        const auto p = Triangle(i, t);
                        const auto x = Cross(Less(p[1].xyz, p[0].xyz), Less(p[2].xyz, p[0].xyz));
                        if (Dot(x, x) < 100)
                            continue;
                        float m[3], d = 0;
                        for (int a = 0; a < 3; a++)
                        {
                            m[a] = (p[0].xyz[a] + p[1].xyz[a] + p[2].xyz[a]) / 3;
                            d += (m[a] - near_[a]) * (m[a] - near_[a]);
                        }
                        const float same = Dot(Unit(Read(p[0].normal)), n);
                        d = std::sqrt(d) + (same > .94f ? 0.0f : same > -.94f ? 800.0f : 500.0f);
                        if (d < least)
                        {
                            least = d;
                            best = i;
                            which = t;
                        }
                    }
                }
                if (best < 0)
                    return "nothing looks like " + like;
                const auto p = Triangle(best, which);
                const auto e = Less(p[1].xyz, p[0].xyz), f = Less(p[2].xyz, p[0].xyz);
                const float ee = Dot(e, e), ef = Dot(e, f), ff = Dot(f, f), det = ee * ff - ef * ef;
                Three grad[2];
                for (int k = 0; k < 2; k++)
                {
                    const float de = p[1].texCoord[k] - p[0].texCoord[k], df = p[2].texCoord[k] - p[0].texCoord[k], s = (de * ff - df * ef) / det, r = (df * ee - de * ef) / det;
                    for (int a = 0; a < 3; a++)
                        grad[k][a] = e[a] * s + f[a] * r;
                }
                const auto from = Unit(Read(p[0].normal));
                const float wound = Dot(Cross(e, f), from);
                const float same = Dot(from, n);
                auto along = Unit(Read(p[0].tangent));
                if (std::fabs(same) < .999f) // it faces another way: the picture is turned over the edge between the two
                {
                    const auto axis = Unit(Cross(from, n));
                    const float si = std::sqrt(std::max(0.0f, 1 - same * same));
                    const auto turn = [&](const Three& x)
                    {
                        const auto o = Cross(axis, x);
                        const float l = Dot(axis, x) * (1 - same);
                        return Three{x[0] * same + o[0] * si + axis[0] * l, x[1] * same + o[1] * si + axis[1] * l, x[2] * same + o[2] * si + axis[2] * l};
                    };
                    for (auto& g : grad)
                        g = turn(g);
                    along = turn(along);
                }
                else if (same < 0) // the other side of the same wall
                    along = {-along[0], -along[1], -along[2]};
                Poly made;
                for (const auto& x : v)
                {
                    const auto d = Less(x.data(), p[0].xyz);
                    Corner o = p[0];
                    std::memcpy(o.xyz, x.data(), sizeof(o.xyz));
                    for (int k = 0; k < 2; k++)
                        o.texCoord[k] = p[0].texCoord[k] + Dot(grad[k], d);
                    float s = std::clamp((Dot(d, e) * ff - Dot(d, f) * ef) / det, 0.0f, 1.0f), r = std::clamp((Dot(d, f) * ee - Dot(d, e) * ef) / det, 0.0f, 1.0f); // the light of the nearest corner of it
                    if (s + r > 1)
                    {
                        const float l = s + r;
                        s /= l;
                        r /= l;
                    }
                    for (int k = 0; k < 2; k++)
                        o.lmapCoord[k] = p[0].lmapCoord[k] + (p[1].lmapCoord[k] - p[0].lmapCoord[k]) * s + (p[2].lmapCoord[k] - p[0].lmapCoord[k]) * r;
                    o.normal = Write(n);
                    o.tangent = Write(along);
                    if (const float tile = c.value("tile", 0.0f); tile > 0)
                    {
                        const int main = std::fabs(n[2]) > .5f ? 2 : std::fabs(n[0]) > std::fabs(n[1]) ? 0 : 1; // (which way it faces, more or less: a ramp counts as ground)
                        o.texCoord[0] = (main == 0 ? x[1] : x[0]) / tile;
                        o.texCoord[1] = -(main == 2 ? x[1] : x[2]) / tile;
                        for (int k = 0; k < 2; k++)
                            o.lmapCoord[k] = (p[0].lmapCoord[k] + p[1].lmapCoord[k] + p[2].lmapCoord[k]) / 3;
                        o.tangent = Write(main == 0 ? Three{0, 1, 0} : Three{1, 0, 0});
                    }
                    made.push_back(o);
                }
                if (wound < 0)
                    std::reverse(made.begin(), made.end());
                Fan(m_new[best], made);
                if (c.value("both", false))
                {
                    std::reverse(made.begin(), made.end());
                    for (auto& o : made)
                        o.normal = Write({-n[0], -n[1], -n[2]});
                    Fan(m_new[best], made);
                }
            }
            return {};
        }

        const IW5::GfxWorld& m_g;
        std::unordered_set<int> m_gone; // (what is left out anyway)
        std::map<int, std::vector<Corner>> m_new;
    };
} // namespace mend
