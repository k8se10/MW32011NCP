#include "JoinedWorldIW5.h"
#include "MendedWorldIW5.h"

#include "Asset/AssetRegistration.h"
#include "StagedLookIW5.h"
#include "Asset/GlobalAssetPoolsLoader.h"
#include "Game/IW5/AssetMarkerIW5.h"
#include "Game/IW5/IW5.h"
#include "Pool/GlobalAssetPool.h"
#include "Utils/Logging/Log.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <format>
#include <fstream>
#include <bitset>
#include <functional>
#include <set>
#include <map>
#include <memory>
#include <random>
#include <sstream>
#include <string>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <vector>

// {
//   "parts": [ { "world": "maps/mp/mp_a.d3dbsp", "move": [x, y, z] (multiples of 64), "seen": [x0, y0, x1, y1], "solid": [x0, y0, x1, y1],
//                "night": { "light": 0.15, "tint": [r, g, b], "lamps": 1, "sky": part } (its baked daylight turned down; the sky of another part),
//                "drop": { "materials": [parts of names], "models": [parts of names], "placed": [numbers of static models], "surfaces": [numbers],
//                          "collision": [numbers of the collision's static models], "brushes": [numbers] }, "sun": n, "sky_scale": 1,
//                "bring": [ [model, x, y, z, yaw, scale, solid] ] (things that stand about in any of the parts, put here as well; solid: how much of their height
//                          holds a player, from the bottom, 0 to 1; best turned by whole quarters then),
//                "mend": { ... } (what is broken is repaired: MendedWorldIW5.h),
//                "looks": { material of the map: material to take instead } (one that is lit the same way),
//                "solids": [ { "box": [x0, y0, z0, x1, y1, z1], "cut": [[a, b, c, d], ...] } ] (solid, seen or not: of the box what lies where a x + b y + c z <= d),
//                "bare_ground": true (nothing solid is made for ground one sees: "solids" say it all),
//                "even_light": [x, y, z, x0, y0, x1, y1, high] (everything that moves is lit as at that place of the map, all over that area up to that height) } ],
//   "entities": file, "staged": folder of shaders (StagedLookIW5.h); every part then has "act": [x, y, z] (in the joined map), "way": 1 or -1 (which way round
//   it lies), and "fold": how round it can roll itself up, in metres
// }
// Boxes are in the part's own coordinates; moved, the "seen" boxes must not overlap. The first part gives what a map has only one of, its brush models
// among it, and is best not moved. Every part keeps a sun of its own: a stage of the map, which is how the game itself has several suns.
// Things a map can do without are left out: breakable glass and loose props.

using namespace IW5;
using json = nlohmann::json;

namespace
{
    std::string Clean(const char* name)
    {
        std::string n(name ? name : "");
        if (!n.empty() && n[0] == ',')
            n.erase(0, 1);
        return n;
    }

    struct Box
    {
        float x0 = -1e9f, y0 = -1e9f, x1 = 1e9f, y1 = 1e9f;

        [[nodiscard]] bool Touches(const Bounds& b) const
        {
            return b.midPoint.x + b.halfSize.x >= x0 && b.midPoint.x - b.halfSize.x <= x1 && b.midPoint.y + b.halfSize.y >= y0 && b.midPoint.y - b.halfSize.y <= y1;
        }

        [[nodiscard]] bool Has(const float x, const float y) const
        {
            return x >= x0 && x <= x1 && y >= y0 && y <= y1;
        }
    };

    struct Part
    {
        const GfxWorld* g = nullptr;
        const clipMap_t* c = nullptr;
        const ComWorld* l = nullptr;
        Zone* zone = nullptr;
        float move[3]{};
        Box seen, solid;
        std::vector<std::string> dropMaterials, dropModels;
        std::unordered_set<int> dropPlaced, dropSurfaces, dropCollision, dropBrushes;
        float act[3]{0, 0, 0}, way = 1, fold = 0;
        bool stays = false; // it never leaves, so it is not there once more
        std::vector<Bounds> gaps, rest; // "gaps": boxes in which nothing is solid (a way made through a wall); what is left of the walls beside them
        std::vector<Bounds> entered; // "entered": boxes in which no side is put up for a house: it is open there on purpose
        struct Lane
        {
            float at[3], f[2]; // the middle of it, on its floor; which way it goes
        };

        std::vector<Lane> lanes; // "lanes": where a vehicle that carries people goes: nothing solid is left inside it
        float lane[3]{}; // half as long, half as wide, how high
        bool fine = false; // "fine": the ground far out is followed closely, because somebody gets there (trains)
        struct Brought // a thing out of any of the parts' maps that is put somewhere else ("bring")
        {
            std::string model;
            float at[3]{}, yaw = 0, scale = 1, solid = 0; // solid: how much of its height holds a player, from the bottom; 0 nothing of it
        };
        std::vector<Brought> bring;
        struct Solid // something solid of our own ("solids")
        {
            float box[6]{};
            std::vector<std::array<float, 4>> cut;
        };
        std::vector<Solid> solids;
        bool bareGround = false;
        std::map<std::string, std::string> looks;
        std::vector<float> evenLight;
        int next = -1; // the part the show goes to from here ("next"): its props stand there once more while it leaves
        static constexpr float DRY = 1e9f;
        float sea = DRY;     // "sea": how high the water stands wherever there is no ground (its game keeps it apart from the map: a script brings it)
        std::string seaLook; // "sea_look": the material whose water it is

        // metres from the act, the show's way round
        void Show(const float (&w)[3], float (&p)[3]) const
        {
            constexpr float METRE = 39.3700787f;
            p[0] = (w[0] - act[0]) * way / METRE;
            p[1] = (w[1] - act[1]) * way / METRE;
            p[2] = (w[2] - act[2]) / METRE;
        }

        int sun = 0;
        bool open = false; // one cell from end to end: nothing is hidden because of where somebody stands

        [[nodiscard]] int Cells() const
        {
            return open ? 1 : g->dpvsPlanes.cellCount;
        }

        [[nodiscard]] unsigned Cell(const int c) const
        {
            return open ? 0u : static_cast<unsigned>(c);
        }

        bool night = false;
        float light[3]{1, 1, 1}, lamps = 1; // what is left of the baked light, blue, green, red as the engine keeps it
        int sky = -1;

        void Dim(unsigned char* bgr) const
        {
            for (int k = 0; k < 3; k++)
                bgr[k] = static_cast<unsigned char>(std::min(255.0f, static_cast<float>(bgr[k]) * light[k] + 0.5f));
        }

        float skyScale = 1, top = 3000, props = 1e9f; // props: small things farther from the middle than this are left out
        std::unordered_set<std::string> gone;
        float omit[3]{0, 0, 0}; // x, y, how far round it nothing is kept
        std::vector<std::array<float, 3>> bare; // x, y, how far round it no trees stand

        [[nodiscard]] bool Bare(const std::string& model, const float* at) const
        {
            if (model.find("tree") == std::string::npos && model.find("foliage") == std::string::npos)
                return false;
            return std::ranges::any_of(bare,
                                       [&](const std::array<float, 3>& b)
                                       {
                                           return (at[0] - b[0]) * (at[0] - b[0]) + (at[1] - b[1]) * (at[1] - b[1]) < b[2] * b[2];
                                       });
        }


        [[nodiscard]] bool Omits(const Bounds& b) const
        {
            const float x = b.midPoint.x - omit[0], y = b.midPoint.y - omit[1];
            return omit[2] > 0 && x * x + y * y < omit[2] * omit[2];
        }

        std::array<uint8_t, 256> lightOf{};
        std::vector<int> newSurface, newPlaced;
        std::vector<int> brushHolds, partitionHolds;  // what each is solid for; 0: the map's own tree does not lead there (things a script would have moved about)
        std::unordered_set<int> dropPartitions;       // triangles that hold a player where nothing is to be seen
        std::unordered_map<int, std::vector<char>> bareTriangles; // of a piece that stays: those of its triangles where nothing is to be seen (1), which go
        std::unordered_set<int> firmPartitions;       // triangles made for bullets alone that are what one sees: they hold a player, too
        std::unordered_map<int, int> rootFirm;        // trees a leaf asks for: 1 they hold a player now, -1 they hold nobody any more
        std::vector<std::array<float, 3>> floorSeen; // places of ground one sees, in its own place
        struct Back // a side a building never got
        {
            float a[2], b[2], from, to;
            unsigned surface, triangle; // looks like that one of its other sides
        };
        std::vector<Back> backs;
        std::vector<std::array<std::array<float, 3>, 3>> panes; // the windows, triangle by triangle
        std::vector<float> streetLevel;              // how high the street is, cell by cell (Streets)
        std::vector<std::array<float, 5>> streets;   // more street, where the map has nothing at all to stand on: from x, y to x, y, how high
    };

    void Grow(Bounds& b, const Bounds& o, bool& any)
    {
        for (int k = 0; k < 3; k++)
        {
            const float lo = any ? std::min(b.midPoint.v[k] - b.halfSize.v[k], o.midPoint.v[k] - o.halfSize.v[k]) : o.midPoint.v[k] - o.halfSize.v[k];
            const float hi = any ? std::max(b.midPoint.v[k] + b.halfSize.v[k], o.midPoint.v[k] + o.halfSize.v[k]) : o.midPoint.v[k] + o.halfSize.v[k];
            b.midPoint.v[k] = (lo + hi) / 2;
            b.halfSize.v[k] = (hi - lo) / 2;
        }
        any = true;
    }

    Bounds Moved(Bounds b, const float (&m)[3])
    {
        for (int k = 0; k < 3; k++)
            b.midPoint.v[k] += m[k];
        return b;
    }

    bool Named(const std::string& name, const std::vector<std::string>& words)
    {
        return std::ranges::any_of(words,
                                   [&](const std::string& w)
                                   {
                                       return name.find(w) != std::string::npos;
                                   });
    }

    // Tells which part a place is in by planes between their boxes. Leaves are parts.
    struct Between
    {
        int part = -1, axis = 0;
        float dist = 0;
        std::unique_ptr<Between> above, below;
    };

    std::unique_ptr<Between> Separate(const std::vector<Part>& parts, std::vector<int> which)
    {
        auto n = std::make_unique<Between>();
        if (which.size() == 1)
        {
            n->part = which[0];
            return n;
        }
        const auto lo = [&](const int p, const int axis)
        {
            return axis ? parts[p].seen.y0 + parts[p].move[1] : parts[p].seen.x0 + parts[p].move[0];
        };
        const auto hi = [&](const int p, const int axis)
        {
            return axis ? parts[p].seen.y1 + parts[p].move[1] : parts[p].seen.x1 + parts[p].move[0];
        };
        for (int axis = 0; axis < 2; axis++)
        {
            std::ranges::sort(which,
                              [&](const int a, const int b)
                              {
                                  return lo(a, axis) < lo(b, axis);
                              });
            float top = hi(which[0], axis);
            for (size_t i = 1; i < which.size(); i++)
            {
                if (lo(which[i], axis) >= top)
                {
                    n->axis = axis;
                    n->dist = (lo(which[i], axis) + top) / 2;
                    n->below = Separate(parts, {which.begin(), which.begin() + static_cast<long long>(i)});
                    n->above = Separate(parts, {which.begin() + static_cast<long long>(i), which.end()});
                    return n->below && n->above ? std::move(n) : nullptr;
                }
                top = std::max(top, hi(which[i], axis));
            }
        }
        return nullptr;
    }

    class Joiner
    {
    public:
        Joiner(MemoryManager& memory, ISearchPath& searchPath, Zone& zone)
            : m_memory(memory),
              m_search_path(searchPath),
              m_zone(zone)
        {
        }

        // The recipe of a map, or nothing if it is not one of ours
        bool Open(const std::string& name)
        {
            if (m_name == name)
                return !m_parts.empty();
            const auto file = m_search_path.Open(name + ".join.json");
            if (!file.IsOpen())
                return false;
            m_name = name;
            m_parts.clear();
            const auto j = json::parse(*file.m_stream);
            m_solid_file = j.value("solid_file", std::string());
            for (const auto& e : j.value("pads", nlohmann::json::array()))
            {
                auto& list = m_pads.emplace_back();
                const auto box = [&](const float x0, const float y0, const float z0, const float x1, const float y1, const float z1)
                {
                    Bounds b{};
                    const float lo[3]{x0, y0, z0}, hi[3]{x1, y1, z1};
                    for (int a = 0; a < 3; a++)
                    {
                        b.midPoint.v[a] = (lo[a] + hi[a]) / 2;
                        b.halfSize.v[a] = (hi[a] - lo[a]) / 2;
                    }
                    list.push_back(b);
                };
                if (e.is_number()) // a round slab, its top at nought: three boxes across one another
                {
                    const auto r = e.get<float>();
                    for (const auto& [x, y] : {std::pair{.92f, .38f}, std::pair{.38f, .92f}, std::pair{.71f, .71f}})
                        box(-r * x, -r * y, -16, r * x, r * y, 0);
                }
                else
                    for (const auto& b : e)
                        box(b[0].get<float>(), b[1].get<float>(), b[2].get<float>(), b[3].get<float>(), b[4].get<float>(), b[5].get<float>());
            }
            if (j.contains("staged"))
                m_look = std::make_unique<staged::Look>(m_memory, m_search_path, m_zone, j["staged"].get<std::string>());
            for (const auto& p : j.at("parts"))
            {
                Part part;
                const auto world = p.at("world").get<std::string>();
                const auto* g = GlobalAssetPool<GfxWorld>::GetAssetByName(world);
                const auto* c = GlobalAssetPool<clipMap_t>::GetAssetByName(world);
                const auto* l = GlobalAssetPool<ComWorld>::GetAssetByName(world);
                if (!g || !c || !l)
                {
                    con::error("\"{}\": load the zone that holds {} with -l", name, world);
                    m_parts.clear();
                    return false;
                }
                part.g = g->Asset();
                part.c = c->Asset();
                part.l = l->Asset();
                part.zone = g->m_zone;
                for (int k = 0; k < 3; k++)
                    part.move[k] = p.at("move")[k].get<float>();
                const auto box = [&](const char* key, Box& b)
                {
                    if (p.contains(key))
                        b = Box{p[key][0].get<float>(), p[key][1].get<float>(), p[key][2].get<float>(), p[key][3].get<float>()};
                };
                box("seen", part.seen);
                box("solid", part.solid);
                part.sun = p.value("sun", 0);
                part.open = p.value("open", false);
                part.way = p.value("way", 1.0f);
                part.fold = p.value("fold", 0.0f);
                part.stays = p.value("stays", false);
                part.fine = p.value("fine", false);
                if (p.contains("lanes"))
                {
                    for (int a = 0; a < 3; a++)
                        part.lane[a] = p["lanes"]["size"][a].get<float>();
                    for (const auto& w : p["lanes"]["at"])
                        part.lanes.push_back({{w[0].get<float>(), w[1].get<float>(), w[2].get<float>()}, {w[3].get<float>(), w[4].get<float>()}});
                }
                for (const auto& b : p.value("gaps", json::array()))
                {
                    Bounds x{};
                    for (int a = 0; a < 3; a++)
                    {
                        x.midPoint.v[a] = (b[a].get<float>() + b[a + 3].get<float>()) / 2;
                        x.halfSize.v[a] = (b[a + 3].get<float>() - b[a].get<float>()) / 2;
                    }
                    part.gaps.push_back(x);
                }
                for (const auto& b : p.value("entered", json::array()))
                {
                    Bounds x{};
                    for (int a = 0; a < 3; a++)
                    {
                        x.midPoint.v[a] = (b[a].get<float>() + b[a + 3].get<float>()) / 2;
                        x.halfSize.v[a] = (b[a + 3].get<float>() - b[a].get<float>()) / 2;
                    }
                    part.entered.push_back(x);
                }
                part.next = p.value("next", -1);
                part.sea = p.value("sea", part.sea);
                part.seaLook = p.value("sea_look", std::string());
                if (p.contains("act"))
                    for (int k = 0; k < 3; k++)
                        part.act[k] = p["act"][k].get<float>();
                for (const auto& b : p.value("bring", json::array()))
                {
                    Part::Brought x;
                    x.model = b[0].get<std::string>();
                    for (int k = 0; k < 3; k++)
                        x.at[k] = b[1 + k].get<float>();
                    x.yaw = b[4].get<float>();
                    x.scale = b[5].get<float>();
                    x.solid = b[6].get<float>();
                    part.bring.push_back(x);
                }
                part.looks = p.value("looks", std::map<std::string, std::string>{});
                part.bareGround = p.value("bare_ground", false);
                part.evenLight = p.value("even_light", std::vector<float>{});
                for (const auto& s : p.value("solids", json::array()))
                {
                    auto& to = part.solids.emplace_back();
                    for (int k = 0; k < 6; k++)
                        to.box[k] = s.at("box")[k].get<float>();
                    for (const auto& c : s.value("cut", json::array()))
                        to.cut.push_back({c[0].get<float>(), c[1].get<float>(), c[2].get<float>(), c[3].get<float>()});
                }
                part.skyScale = p.value("sky_scale", 1.0f);
                part.top = p.value("top", 3000.0f);
                part.props = p.value("props", 1e9f);
                if (p.contains("night"))
                {
                    const auto& n = p["night"];
                    part.night = true;
                    const float k = n.value("light", 0.15f);
                    for (int c = 0; c < 3; c++)
                        part.light[c] = k * (n.contains("tint") ? n["tint"][2 - c].get<float>() : 1.0f);
                    part.lamps = n.value("lamps", 1.0f);
                    part.sky = n.value("sky", -1);
                }
                if (p.contains("omit"))
                    for (int k = 0; k < 3; k++)
                        part.omit[k] = p["omit"][k].get<float>();
                for (const auto& b : p.value("bare", json::array()))
                    part.bare.push_back({b[0].get<float>(), b[1].get<float>(), b[2].get<float>()});
                if (p.contains("drop"))
                {
                    const auto& d = p["drop"];
                    part.dropMaterials = d.value("materials", std::vector<std::string>{});
                    part.dropModels = d.value("models", std::vector<std::string>{});
                    const auto numbers = [&](const char* key, std::unordered_set<int>& s)
                    {
                        for (const auto v : d.value(key, std::vector<int>{}))
                            s.insert(v);
                    };
                    numbers("placed", part.dropPlaced);
                    numbers("surfaces", part.dropSurfaces);
                    numbers("collision", part.dropCollision);
                    numbers("brushes", part.dropBrushes);
                }
                if (p.contains("mend"))
                {
                    std::string said;
                    if (const auto* whole = mend::World(*part.g, part.dropSurfaces).Apply(p["mend"], part.dropSurfaces, [this](const size_t n) { return static_cast<void*>(m_memory.Alloc<char>(n)); }, said))
                        part.g = whole;
                    con::info("  {} mended: {}", world, said);
                }
                m_parts.push_back(std::move(part));
            }
            std::vector<int> all(m_parts.size());
            for (size_t i = 0; i < all.size(); i++)
                all[i] = static_cast<int>(i);
            m_between = Separate(m_parts, all);
            if (!m_between)
            {
                con::error("\"{}\": the parts overlap", name);
                m_parts.clear();
                return false;
            }
            Lights();
            return true;
        }

        ComWorld* Com()
        {
            auto* w = m_memory.Alloc<ComWorld>();
            *w = *m_parts[0].l;
            w->name = m_memory.Dup(m_name.c_str());
            w->primaryLightCount = static_cast<unsigned>(m_lights.size());
            w->primaryLights = Keep(m_lights);
            return w;
        }

        GfxWorld* Gfx(AssetCreationContext& context);
        clipMap_t* Clip(AssetCreationContext& context);

        FxWorld* Fx()
        {
            auto* w = m_memory.Alloc<FxWorld>();
            std::memset(w, 0, sizeof(*w));
            w->name = m_memory.Dup(m_name.c_str());
            return w;
        }

        GlassWorld* Glass()
        {
            auto* w = m_memory.Alloc<GlassWorld>();
            w->name = m_memory.Dup(m_name.c_str());
            w->g_glassData = m_memory.Alloc<G_GlassData>();
            std::memset(w->g_glassData, 0, sizeof(G_GlassData));
            if (const auto* o = GlobalAssetPool<GlassWorld>::GetAssetByName(m_parts[0].g->name); o && o->Asset()->g_glassData)
            {
                w->g_glassData->damageToWeaken = o->Asset()->g_glassData->damageToWeaken;
                w->g_glassData->damageToDestroy = o->Asset()->g_glassData->damageToDestroy;
            }
            return w;
        }

        [[nodiscard]] const std::vector<Part>& Parts() const
        {
            return m_parts;
        }

        MemoryManager& m_memory;
        size_t Pads() const
        {
            return m_pads.size();
        }

        size_t Ghosts() const // each part once more, to be seen only: there are none without the staged look
        {
            return m_look ? m_parts.size() : 0;
        }

        ISearchPath& m_search_path;
        Zone& m_zone;

    private:
        template<typename T> T* Keep(const std::vector<T>& v) const
        {
            if (v.empty())
                return nullptr;
            auto* p = m_memory.Alloc<T>(v.size());
            std::memcpy(static_cast<void*>(p), v.data(), sizeof(T) * v.size());
            return p;
        }

        // What only exists while the game runs: the zone just says how much of it there is
        template<typename T> T* Later(const size_t count) const
        {
            if (!count)
                return nullptr;
            auto* p = m_memory.Alloc<T>(count);
            std::memset(static_cast<void*>(p), 0, sizeof(T) * count);
            return p;
        }

        template<typename Asset> typename Asset::Type* Ask(const char* name, AssetCreationContext& context, std::unordered_map<std::string, typename Asset::Type*>& known)
        {
            const auto n = Clean(name);
            if (n.empty())
                return nullptr;
            if (const auto i = known.find(n); i != known.end())
                return i->second;
            auto* info = context.LoadDependency<Asset>(n);
            if (!info)
                con::error("\"{}\": nothing called {}", m_name, n);
            return known[n] = info ? info->Asset() : nullptr;
        }

        void Lights()
        {
            m_lights.assign(1, m_parts[0].l->primaryLights[0]);
            const auto count = static_cast<unsigned>(m_parts.size());
            for (auto k = 0u; k < count; k++) // the suns come first
            {
                auto& p = m_parts[k];
                if (!p.sun)
                {
                    std::array<float, 256> use{};
                    for (auto i = 0u; i < p.g->dpvs.staticSurfaceCount; i++)
                        if (const auto n = p.g->dpvs.surfaces[i].laf.fields.primaryLightIndex; n && n <= p.g->lastSunPrimaryLightIndex)
                            if (const auto& b = p.g->dpvs.surfacesBounds[i].bounds; p.solid.Touches(b))
                                use[n] += std::min(1e5f, b.halfSize.x + b.halfSize.y + b.halfSize.z);
                    p.sun = std::max(1, static_cast<int>(std::ranges::max_element(use) - use.begin()));
                }
                m_lights.push_back(p.l->primaryLights[p.sun]);
                if (p.night)
                    for (int a = 0; a < 3; a++)
                        m_lights.back().color[a] *= p.light[2 - a];
                p.lightOf.fill(0);
                for (auto i = 1u; i <= p.g->lastSunPrimaryLightIndex; i++)
                    p.lightOf[i] = static_cast<uint8_t>(k + 1);
            }
            for (auto& p : m_parts)
                for (auto i = p.g->lastSunPrimaryLightIndex + 1; i < p.g->primaryLightCount; i++)
                {
                    auto l = p.l->primaryLights[i];
                    if (!p.solid.Has(l.origin[0], l.origin[1]) || m_lights.size() > 250)
                        continue;
                    for (int a = 0; a < 3; a++)
                    {
                        l.origin[a] += p.move[a];
                        l.color[a] *= p.lamps;
                    }
                    p.lightOf[i] = static_cast<uint8_t>(m_lights.size());
                    m_lights.push_back(l);
                }
        }

        void Grid(GfxLightGrid& out);

        std::map<std::pair<unsigned, unsigned>, std::vector<unsigned>> m_wide;
        std::string m_name;
        std::vector<Part> m_parts;

        // One of the things of that name as its own map has it, and the part it is from
        const GfxStaticModelDrawInst* Like(const std::string& model, const Part*& from) const
        {
            for (const auto& p : m_parts)
                for (auto i = 0u; i < p.g->dpvs.smodelCount; i++)
                    if (const auto& d = p.g->dpvs.smodelDrawInsts[i]; d.model && Clean(d.model->name) == model)
                    {
                        from = &p;
                        return &d;
                    }
            return nullptr;
        }

        std::string m_solid_file; // where to write what is solid in the end, for a tool that looks at it
        std::vector<ComPrimaryLight> m_lights;
        std::vector<std::vector<unsigned>> m_planeOf;
        std::unique_ptr<Between> m_between;
        std::unordered_map<std::string, Material*> m_materials;
        std::unordered_map<std::string, XModel*> m_models;
        std::unique_ptr<staged::Look> m_look;
        std::vector<Bounds> m_ghosts;
        std::vector<std::vector<Bounds>> m_pads; // "pads": how far from the middle to the rim, for a round slab, or a list of boxes ([x0, y0, z0, x1, y1, z1] each); nothing but solid; a script moves them about ("*pad0")
    };

    // ---------------------------------------------------------------- the light people and things stand in
    void Joiner::Grid(GfxLightGrid& out)
    {
        struct Column
        {
            unsigned z = 0;
            std::vector<GfxLightGridEntry> e;
        };

        std::map<unsigned, std::map<unsigned, Column>> rows; // y, x
        std::vector<GfxLightGridColors> colors;
        std::unordered_map<std::string, unsigned> known;
        unsigned outside = 0;
        for (size_t k = 0; k < m_parts.size(); k++)
        {
            const auto& p = m_parts[k];
            const auto& g = p.g->lightGrid;
            std::vector<int> colorOf(g.colorCount, -1);
            const int dx = static_cast<int>(p.move[0]) / 32, dy = static_cast<int>(p.move[1]) / 32, dz = static_cast<int>(p.move[2]) / 64;
            for (auto r = 0u; r <= static_cast<unsigned>(g.maxs[g.rowAxis] - g.mins[g.rowAxis]); r++)
            {
                if (g.rowDataStart[r] == 0xFFFF)
                    continue;
                const auto* d = g.rawRowData + 4u * g.rowDataStart[r];
                uint16_t h[4];
                uint32_t entry;
                std::memcpy(h, d, 8);
                std::memcpy(&entry, d + 8, 4);
                const auto* q = d + 12;
                const bool wide = h[3] > 255;
                for (unsigned c = 0; c < h[1];)
                {
                    const unsigned columns = q[0], deep = q[1];
                    const unsigned base = !deep ? 0 : wide ? q[2] | q[3] << 8 : q[2];
                    if (base + deep > h[3])
                        outside++;
                    for (unsigned i = 0; i < columns; i++, c++, entry += deep)
                    {
                        const unsigned row = g.mins[g.rowAxis] + r, col = h[0] + c, x = g.rowAxis ? col : row, y = g.rowAxis ? row : col;
                        if (!deep || (p.evenLight.empty() && !p.solid.Has(static_cast<float>(x) * 32 - 131072, static_cast<float>(y) * 32 - 131072)))
                            continue;
                        // nobody stands higher than this
                        const auto top = static_cast<unsigned>((131072 + p.top) / 64);
                        const unsigned high = std::min(deep, top > h[2] + base ? top - h[2] - base : 0u);
                        if (!high)
                            continue;
                        auto& to = rows[y + dy][x + dx];
                        to.z = h[2] + base + dz;
                        to.e.assign(g.entries + entry, g.entries + entry + high);
                        for (auto& e : to.e)
                        {
                            auto& n = colorOf[e.colorsIndex];
                            if (n < 0)
                            {
                                auto color = g.colors[e.colorsIndex];
                                if (p.night)
                                    for (auto& rgb : color.rgb)
                                        for (int c = 0; c < 3; c++)
                                            rgb[c] = static_cast<unsigned char>(std::min(255.0f, static_cast<float>(rgb[c]) * p.light[2 - c] + 0.5f));
                                const auto [i2, fresh] = known.try_emplace(std::string(reinterpret_cast<const char*>(&color), sizeof(GfxLightGridColors)), static_cast<unsigned>(colors.size()));
                                if (fresh)
                                    colors.push_back(color);
                                n = static_cast<int>(i2->second);
                            }
                            e.primaryLightIndex = p.lightOf[e.primaryLightIndex];
                            // the number does not fit yet: kept beside
                        }
                        auto& wideNumbers = m_wide[{y + dy, x + dx}];
                        wideNumbers.clear();
                        for (unsigned z = 0; z < high; z++)
                            wideNumbers.push_back(static_cast<unsigned>(colorOf[to.e[z].colorsIndex]));
                    }
                    q += deep ? (wide ? 4 : 3) : 2;
                }
            }
        }
        if (const auto& e = m_parts[0].evenLight; e.size() == 8) // one light everywhere: every row is the same one, written once
        {
            double least = 1e30;
            GfxLightGridEntry like{};
            unsigned color = 0;
            for (const auto& [y, row] : rows)
                for (const auto& [x, c] : row)
                    for (size_t z = 0; z < c.e.size(); z++)
                    {
                        const double a = x * 32.0 - 131072 - e[0], b = y * 32.0 - 131072 - e[1], h = (c.z + static_cast<double>(z)) * 64 - 131072 - e[2];
                        if (const double d = a * a + b * b + h * h; d < least)
                        {
                            least = d;
                            like = c.e[z];
                            color = m_wide[{y, x}][z];
                        }
                    }
            const auto cell = [](const float v, const int size) { return static_cast<unsigned>((v + 131072) / static_cast<float>(size)); };
            const unsigned x0 = cell(e[3], 32), y0 = cell(e[4], 32), x1 = cell(e[5], 32) + 1, y1 = cell(e[6], 32) + 1, z0 = cell(-512, 64), deep = std::min(255u, cell(e[7], 64) - z0 + 1), nx = x1 - x0 + 1;
            like.colorsIndex = 0;
            out = m_parts[0].g->lightGrid;
            out.hasLightRegions = true;
            out.lastSunPrimaryLightIndex = static_cast<unsigned>(m_parts.size());
            out.rowAxis = 1;
            out.colAxis = 0;
            const unsigned lo[3]{x0, y0, z0}, hi[3]{x1, y1, z0 + deep - 1};
            for (int i = 0; i < 3; i++)
            {
                out.mins[i] = static_cast<unsigned short>(lo[i]);
                out.maxs[i] = static_cast<unsigned short>(hi[i]);
            }
            const std::vector<unsigned short> starts(y1 - y0 + 1, 0);
            std::vector<unsigned char> raw(12);
            const uint16_t h[4]{static_cast<uint16_t>(x0), static_cast<uint16_t>(nx), static_cast<uint16_t>(z0), static_cast<uint16_t>(deep)};
            std::memcpy(raw.data(), h, 8);
            for (unsigned left = nx; left;)
            {
                const unsigned n = std::min(left, 255u);
                raw.insert(raw.end(), {static_cast<unsigned char>(n), static_cast<unsigned char>(deep), 0});
                left -= n;
            }
            while (raw.size() % 4)
                raw.push_back(0);
            const std::vector<GfxLightGridEntry> entries(static_cast<size_t>(nx) * deep, like);
            const std::vector<GfxLightGridColors> one{colors[color]};
            out.rowDataStart = Keep(starts);
            out.rawRowDataSize = static_cast<unsigned>(raw.size());
            out.rawRowData = Keep(raw);
            out.entryCount = static_cast<unsigned>(entries.size());
            out.entries = Keep(entries);
            out.colorCount = 1;
            out.colors = Keep(one);
            con::info("  light grid: the same everywhere, {} rows of {} columns, taken from {:.0f} units away, light {}", starts.size(), nx, std::sqrt(least), like.primaryLightIndex);
            return;
        }
        // 65536 different ones at most: those that look alike become their average. Alike is judged by eight groups of the 56 directions.
        std::vector<unsigned> into(colors.size());
        std::vector<GfxLightGridColors> fewer;
        unsigned step = 1;
        double off = 0;
        for (;; step++)
        {
            std::unordered_map<std::string, unsigned> seen;
            std::vector<std::array<unsigned, 169>> sum;
            for (size_t i = 0; i < colors.size(); i++)
            {
                std::string key;
                if (step == 1)
                    key.assign(reinterpret_cast<const char*>(&colors[i]), sizeof(GfxLightGridColors));
                else
                    for (int group = 0; group < 8; group++)
                        for (int channel = 0; channel < 3; channel++)
                        {
                            unsigned t = 0;
                            for (int d = 0; d < 7; d++)
                                t += colors[i].rgb[group * 7 + d][channel];
                            key.push_back(static_cast<char>(std::sqrt(static_cast<float>(t) / 7) * 16 / static_cast<float>(step))); // the eye tells dark ones apart better
                        }
                const auto [at, fresh] = seen.try_emplace(std::move(key), static_cast<unsigned>(sum.size()));
                if (fresh)
                    sum.emplace_back();
                auto& s = sum[at->second];
                for (int b = 0; b < 168; b++)
                    s[b] += reinterpret_cast<const uint8_t*>(&colors[i])[b];
                s[168]++;
                into[i] = at->second;
            }
            if (sum.size() > 65535)
                continue;
            fewer.resize(sum.size());
            for (size_t i = 0; i < sum.size(); i++)
                for (int b = 0; b < 168; b++)
                    reinterpret_cast<uint8_t*>(&fewer[i])[b] = static_cast<uint8_t>((sum[i][b] + sum[i][168] / 2) / sum[i][168]);
            for (size_t i = 0; i < colors.size(); i++)
                for (int b = 0; b < 168; b++)
                    off += std::abs(static_cast<int>(reinterpret_cast<const uint8_t*>(&fewer[into[i]])[b]) - static_cast<int>(reinterpret_cast<const uint8_t*>(&colors[i])[b]));
            off /= static_cast<double>(std::max<size_t>(1, colors.size())) * 168;
            break;
        }

        out = m_parts[0].g->lightGrid;
        out.hasLightRegions = true;
        out.lastSunPrimaryLightIndex = static_cast<unsigned>(m_parts.size());
        out.rowAxis = 1;
        out.colAxis = 0;
        unsigned lo[3]{~0u, ~0u, ~0u}, hi[3]{};
        for (const auto& [y, row] : rows)
            for (const auto& [x, c] : row)
            {
                const unsigned a[3]{x, y, c.z}, b[3]{x, y, c.z + static_cast<unsigned>(c.e.size()) - 1};
                for (int i = 0; i < 3; i++)
                {
                    lo[i] = std::min(lo[i], a[i]);
                    hi[i] = std::max(hi[i], b[i]);
                }
            }
        for (int i = 0; i < 3; i++)
        {
            out.mins[i] = static_cast<unsigned short>(lo[i]);
            out.maxs[i] = static_cast<unsigned short>(hi[i]);
        }
        std::vector<unsigned short> starts(hi[1] - lo[1] + 1, 0xFFFF);
        std::vector<unsigned char> raw;
        std::vector<GfxLightGridEntry> entries;
        for (const auto& [y, row] : rows)
        {
            unsigned z0 = ~0u, z1 = 0;
            for (const auto& [x, c] : row)
            {
                z0 = std::min(z0, c.z);
                z1 = std::max(z1, c.z + static_cast<unsigned>(c.e.size()));
            }
            starts[y - lo[1]] = static_cast<unsigned short>(raw.size() / 4);
            const unsigned x0 = row.begin()->first, x1 = row.rbegin()->first;
            const uint16_t h[4]{static_cast<uint16_t>(x0), static_cast<uint16_t>(x1 - x0 + 1), static_cast<uint16_t>(z0), static_cast<uint16_t>(z1 - z0)};
            const auto first = static_cast<uint32_t>(entries.size());
            raw.insert(raw.end(), reinterpret_cast<const uint8_t*>(h), reinterpret_cast<const uint8_t*>(h) + 8);
            raw.insert(raw.end(), reinterpret_cast<const uint8_t*>(&first), reinterpret_cast<const uint8_t*>(&first) + 4);
            const auto run = [&](unsigned columns, const unsigned deep, const unsigned base)
            {
                while (columns)
                {
                    const unsigned n = std::min(columns, 255u);
                    raw.push_back(static_cast<uint8_t>(n));
                    raw.push_back(static_cast<uint8_t>(deep));
                    if (deep)
                    {
                        raw.push_back(static_cast<uint8_t>(base));
                        if (h[3] > 255)
                            raw.push_back(static_cast<uint8_t>(base >> 8));
                    }
                    columns -= n;
                }
            };
            unsigned next = x0, columns = 0, deep = 0, base = 0;
            for (const auto& [x, c] : row)
            {
                const auto d = static_cast<unsigned>(c.e.size()), b = c.z - z0;
                if (x != next || (columns && (d != deep || b != base)))
                {
                    run(columns, deep, base);
                    columns = 0;
                }
                if (x != next)
                    run(x - next, 0, 0);
                deep = d;
                base = b;
                columns++;
                next = x + 1;
                const auto& numbers = m_wide[{y, x}];
                for (unsigned z = 0; z < d; z++)
                {
                    auto e = c.e[z];
                    e.colorsIndex = static_cast<unsigned short>(into[numbers[z]]);
                    entries.push_back(e);
                }
            }
            run(columns, deep, base);
            while (raw.size() % 4)
                raw.push_back(0);
        }
        out.rowDataStart = Keep(starts);
        out.rawRowDataSize = static_cast<unsigned>(raw.size());
        out.rawRowData = Keep(raw);
        out.entryCount = static_cast<unsigned>(entries.size());
        out.entries = Keep(entries);
        out.colorCount = static_cast<unsigned>(fewer.size());
        out.colors = Keep(fewer);
        con::info("  light grid: {} rows, {} entries, {} colours of {} (step {}, off by {:.2f} of 255), {} bytes of rows{}", rows.size(), entries.size(), fewer.size(), colors.size(), step, off, raw.size(), outside ? std::format(", {} RUNS OUTSIDE THEIR ROW", outside) : "");
        if (raw.size() > 0xFFFE * 4)
            con::error("  light grid: too many rows");
        m_wide.clear();
    }

    // ---------------------------------------------------------------- walls in pieces
    float Unpacked(const PackedUnitVec& v, const int a)
    {
        return (static_cast<float>(static_cast<unsigned char>(v.array[a])) / 127.0f - 1) * (static_cast<float>(static_cast<unsigned char>(v.array[3])) / 255.0f + 0.752941191f);
    }

    PackedUnitVec Packed(const float (&v)[3])
    {
        const float l = std::max(1e-6f, std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]));
        PackedUnitVec o{};
        for (int a = 0; a < 3; a++)
            o.array[a] = static_cast<char>(static_cast<unsigned char>(std::clamp((v[a] / l + 1) * 127 + 0.5f, 0.0f, 255.0f)));
        o.array[3] = 63; // (makes the length what it is)
        return o;
    }

    float Half(const unsigned short v) // a number of 16 bits
    {
        const float s = v & 0x8000 ? -1.0f : 1.0f, m = static_cast<float>(v & 0x3FF) / 1024;
        const int e = v >> 10 & 31;
        return s * (e ? std::ldexp(1 + m, e - 15) : std::ldexp(m, -14));
    }

    // A surface cut up the way the show does it (NCPLiveEvents show/level.hpp): walls into pieces of 4.5 metres, ground of 6, big faces whole, and long faces get
    // points along their way, for a street that sways and folds. Every corner learns where the middle of its piece is.
    template<typename Use> void Pieces(const Part& p, const GfxWorld& g, const GfxSurface& f, unsigned& midpoints, const Use& use)
    {
        std::vector<GfxWorldVertex> v;
        std::vector<unsigned> id;
        std::vector<std::array<float, 3>> at;
        std::unordered_map<unsigned, int> known;
        std::map<std::pair<int, int>, int> between;
        const auto place = [&](const GfxWorldVertex& x)
        {
            float q[3];
            p.Show(x.xyz, q);
            at.push_back({q[0], q[1], q[2]});
            v.push_back(x);
            return static_cast<int>(v.size()) - 1;
        };
        std::vector<std::pair<unsigned long long, GfxWorldVertex>> out;
        for (unsigned t = 0; t < f.tris.triCount; t++)
        {
            int c[3];
            for (int j = 0; j < 3; j++)
            {
                const unsigned n = f.tris.firstVertex + g.draw.indices[f.tris.baseIndex + t * 3 + j];
                const auto [i, fresh] = known.try_emplace(n, 0);
                if (fresh)
                {
                    auto x = g.draw.vd.vertices[n];
                    for (int a = 0; a < 3; a++)
                        x.xyz[a] += p.move[a];
                    i->second = place(x);
                    id.push_back(n);
                }
                c[j] = i->second;
            }
            const auto dist = [&](const int a, const int b, const float x = 1)
            {
                const float d[3]{(at[a][0] - at[b][0]) * x, at[a][1] - at[b][1], at[a][2] - at[b][2]};
                return std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            };
            float e1[3], e2[3];
            for (int a = 0; a < 3; a++)
            {
                e1[a] = at[c[1]][a] - at[c[0]][a];
                e2[a] = at[c[2]][a] - at[c[0]][a];
            }
            const float n[3]{e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]};
            const bool lies = std::fabs(n[2]) > std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]) * .7f;
            const float big = std::max({dist(c[0], c[1]), dist(c[1], c[2]), dist(c[2], c[0])});
            const int whole = big > 24 ? 3 : big > 9 ? 2 : lies ? 1 : 0;
            const auto middle = [&](const int (&q)[3], float (&m)[3])
            {
                for (int a = 0; a < 3; a++)
                    m[a] = (at[q[0]][a] + at[q[1]][a] + at[q[2]][a]) / 3;
            };
            float all[3];
            middle(c, all);
            const std::function<void(const int (&)[3], int)> cut = [&](const int (&q)[3], const int deep)
            {
                float m[3];
                middle(q, m);
                const float far = std::sqrt(m[0] * m[0] + m[1] * m[1]);
                const bool close = far < 150 && m[2] > -20;
                float most = close ? 5.5f : std::max(10.2f, .064f * far);
                int longest = -1;
                for (int j = 0; j < 3; j++)
                    if (const float d = dist(q[(j + 1) % 3], q[j], close ? 1.0f : 0.0f); d > most)
                    {
                        most = d;
                        longest = j;
                    }
                if (longest < 0 || deep > 11)
                {
                    static constexpr float SIZE[4]{4.5f, 6, 16, 48};
                    const int kind = close ? (lies ? 1 : 0) : whole;
                    const float s = SIZE[kind];
                    float mid[3];
                    unsigned long long key = static_cast<unsigned long long>(kind) << 30;
                    for (int a = 0; a < 3; a++)
                    {
                        const auto cell = static_cast<int>(std::floor((close ? m[a] : all[a]) / s));
                        mid[a] = (static_cast<float>(cell) + .5f) * s;
                        key |= static_cast<unsigned long long>(cell & 0x3FF) << (20 - a * 10);
                    }
                    for (const int i : q)
                    {
                        auto x = v[i];
                        const float here[3]{at[i][0], at[i][1], at[i][2]};
                        x.binormalSign = staged::Look::Corner(x.binormalSign, here, mid, kind);
                        out.emplace_back(key << 32 | id[i], x);
                    }
                    return;
                }
                const int a = q[longest], b = q[(longest + 1) % 3], z = q[(longest + 2) % 3];
                const auto [i, fresh] = between.try_emplace(std::minmax(a, b), 0);
                if (fresh)
                {
                    auto x = v[a];
                    const auto y = v[b];
                    float nn[3], tt[3];
                    for (int k = 0; k < 3; k++)
                    {
                        x.xyz[k] = (x.xyz[k] + y.xyz[k]) / 2;
                        nn[k] = Unpacked(v[a].normal, k) + Unpacked(y.normal, k);
                        tt[k] = Unpacked(v[a].tangent, k) + Unpacked(y.tangent, k);
                    }
                    x.normal = Packed(nn);
                    x.tangent = Packed(tt);
                    for (int k = 0; k < 2; k++)
                    {
                        x.texCoord[k] = (x.texCoord[k] + y.texCoord[k]) / 2;
                        x.lmapCoord[k] = (x.lmapCoord[k] + y.lmapCoord[k]) / 2;
                    }
                    for (int k = 0; k < 4; k++)
                        x.color.array[k] = static_cast<unsigned char>((x.color.array[k] + y.color.array[k] + 1) / 2);
                    i->second = place(x);
                    id.push_back(midpoints++);
                }
                const int one[3]{a, i->second, z}, two[3]{i->second, b, z};
                cut(one, deep + 1);
                cut(two, deep + 1);
            };
            cut(c, 0);
            if (out.size() > 60000)
            {
                use(out);
                out.clear();
            }
        }
        if (!out.empty())
            use(out);
    }

    // The room a thing takes where it is brought to
    static Bounds Room(const Part::Brought& b, const XModel& m)
    {
        const float a = b.yaw * 0.0174532925f, c = std::fabs(std::cos(a)), s = std::fabs(std::sin(a)), co = std::cos(a), si = std::sin(a), *mid = m.bounds.midPoint.v, *half = m.bounds.halfSize.v;
        Bounds r{};
        r.midPoint.v[0] = b.at[0] + (mid[0] * co - mid[1] * si) * b.scale;
        r.midPoint.v[1] = b.at[1] + (mid[0] * si + mid[1] * co) * b.scale;
        r.midPoint.v[2] = b.at[2] + mid[2] * b.scale;
        r.halfSize.v[0] = (half[0] * c + half[1] * s) * b.scale;
        r.halfSize.v[1] = (half[0] * s + half[1] * c) * b.scale;
        r.halfSize.v[2] = half[2] * b.scale;
        return r;
    }

    // How far something may get from its place while the show moves it: what the engine leaves out it must not leave out too early
    Bounds Reach(const Part& p, const Bounds& b)
    {
        constexpr float METRE = 39.3700787f;
        auto o = b;
        for (int a = 0; a < 3; a++)
            o.halfSize.v[a] += 160;
        const float x = b.midPoint.x - p.act[0], y = b.midPoint.y - p.act[1];
        if (p.fold > 0 && std::sqrt(x * x + y * y) < 330 * METRE)
        {
            const float r = p.fold * METRE;
            bool any = true;
            for (int i = 0; i <= 8; i++)
                for (int j = 0; j < 12; j++) // round whoever looks: they may stand anywhere up to 75 metres to either side
                {
                    const float middle = (static_cast<float>(j / 2) - 2.5f) * 30 * METRE;
                    const float yy = y - middle + b.halfSize.y * (static_cast<float>(i) / 4 - 1), zz = (b.midPoint.z - p.act[2] + b.halfSize.z * static_cast<float>(j % 2 * 2 - 1)) * (j % 2 ? .4f : 1.0f), c = std::clamp(yy / r, -3.0f, 3.0f);
                    Bounds q{};
                    q.midPoint.x = b.midPoint.x;
                    q.halfSize.x = b.halfSize.x;
                    q.midPoint.y = p.act[1] + middle + (r - zz) * std::sin(c);
                    q.midPoint.z = p.act[2] + r - (r - zz) * std::cos(c);
                    q.halfSize.y = q.halfSize.z = 10 * METRE;
                    Grow(o, q, any);
                }
        }
        return o;
    }

    // Where its makers never meant anybody to go a city ends in nothing: a street stops, and behind it is a hole. There its street goes on, as high as where it
    // stops, also behind the walls of its houses, which are hollow. Nothing is put where there is any kind of ground, water or stairs already.
    int Streets(Part& p, const std::function<bool(unsigned)>& kept) // returns the surface whose look the new ones have, or -1
    {
        if (p.sea != Part::DRY)
            return -1;
        constexpr float CELL = 32;
        const auto& g = *p.g;
        const float zero = p.act[2] - p.move[2], ax = p.act[0] - p.move[0], ay = p.act[1] - p.move[1];
        const int nx = static_cast<int>((p.solid.x1 - p.solid.x0) / CELL), ny = static_cast<int>((p.solid.y1 - p.solid.y0) / CELL);
        const size_t size = static_cast<size_t>(nx) * ny;
        constexpr float NONE = 1e9f;
        std::vector<float> high(size, NONE);
        std::vector<char> ground(size);
        std::map<std::string, std::pair<double, std::pair<double, unsigned>>> looks; // how much of the street has it, its biggest triangle
        for (auto i = 0u; i < g.dpvs.litOpaqueSurfsEnd; i++)
        {
            if (!kept(i) || !p.solid.Touches(g.dpvs.surfacesBounds[i].bounds))
                continue;
            const auto& f = g.dpvs.surfaces[i];
            const auto name = Clean(f.material->info.name);
            for (unsigned t = 0; t < f.tris.triCount; t++)
            {
                const GfxWorldVertex* v[3];
                for (int j = 0; j < 3; j++)
                    v[j] = &g.draw.vd.vertices[f.tris.firstVertex + g.draw.indices[f.tris.baseIndex + t * 3 + j]];
                const float lies = (Unpacked(v[0]->normal, 2) + Unpacked(v[1]->normal, 2) + Unpacked(v[2]->normal, 2)) / 3;
                const float d = (v[1]->xyz[0] - v[0]->xyz[0]) * (v[2]->xyz[1] - v[0]->xyz[1]) - (v[2]->xyz[0] - v[0]->xyz[0]) * (v[1]->xyz[1] - v[0]->xyz[1]);
                if (lies > .55f && std::fabs(d) > .01f)
                {
                    const auto from = [&](const int a, const float edge, const int n)
                    {
                        return std::clamp(static_cast<int>(std::floor((std::min({v[0]->xyz[a], v[1]->xyz[a], v[2]->xyz[a]}) - edge) / CELL)), 0, n);
                    };
                    const auto to = [&](const int a, const float edge, const int n)
                    {
                        return std::clamp(static_cast<int>(std::floor((std::max({v[0]->xyz[a], v[1]->xyz[a], v[2]->xyz[a]}) - edge) / CELL)), -1, n - 1);
                    };
                    for (int y = from(1, p.solid.y0, ny); y <= to(1, p.solid.y0, ny); y++)
                        for (int x = from(0, p.solid.x0, nx); x <= to(0, p.solid.x0, nx); x++)
                        {
                            const float px = p.solid.x0 + (static_cast<float>(x) + .5f) * CELL - v[0]->xyz[0], py = p.solid.y0 + (static_cast<float>(y) + .5f) * CELL - v[0]->xyz[1];
                            const float a = (px * (v[2]->xyz[1] - v[0]->xyz[1]) - (v[2]->xyz[0] - v[0]->xyz[0]) * py) / d, b = ((v[1]->xyz[0] - v[0]->xyz[0]) * py - px * (v[1]->xyz[1] - v[0]->xyz[1])) / d;
                            if (a < -.02f || b < -.02f || a + b > 1.02f)
                                continue;
                            const float z = v[0]->xyz[2] + a * (v[1]->xyz[2] - v[0]->xyz[2]) + b * (v[2]->xyz[2] - v[0]->xyz[2]);
                            const auto at = static_cast<size_t>(y) * nx + x;
                            if (z > zero - 330 && z < zero + 140)
                                ground[at] = 1;
                            if (std::fabs(z - zero) < 140 && (high[at] == NONE || std::fabs(z - zero) < std::fabs(high[at] - zero)))
                                high[at] = z;
                        }
                    if (std::fabs(v[0]->xyz[2] - zero) < 100 && std::hypot(v[0]->xyz[0] - ax, v[0]->xyz[1] - ay) < 3600 && lies > .95f && f.laf.fields.lightmapIndex != 31 && name.find("water") == std::string::npos && name.find("grass") == std::string::npos && name.find("decal") == std::string::npos)
                    {
                        auto& l = looks[name];
                        l.first += std::fabs(d);
                        if (std::fabs(d) > l.second.first)
                            l.second = {std::fabs(d), i << 12 | std::min(t, 4095u)};
                    }
                }
            }
        }
        std::vector<size_t> todo;
        for (size_t i = 0; i < size; i++)
            if (high[i] != NONE)
                todo.push_back(i);
        std::vector<float> fresh(size, NONE);
        unsigned many = 0;
        for (size_t n = 0; n < todo.size(); n++)
        {
            const auto at = todo[n];
            const int x = static_cast<int>(at % nx), y = static_cast<int>(at / nx);
            const float z = fresh[at] != NONE ? fresh[at] : high[at];
            for (const auto& [dx, dy] : {std::pair{1, 0}, {-1, 0}, {0, 1}, {0, -1}})
            {
                const int a = x + dx, b = y + dy;
                if (a < 0 || b < 0 || a >= nx || b >= ny)
                    continue;
                const auto c = static_cast<size_t>(b) * nx + a;
                if (ground[c] || fresh[c] != NONE)
                    continue;
                fresh[c] = std::round(z / 2) * 2;
                many++;
                todo.push_back(c);
            }
        }
        p.streetLevel = high;
        for (size_t i = 0; i < size; i++)
            if (fresh[i] != NONE)
                p.streetLevel[i] = fresh[i];
        for (int y = 0; y < ny; y++)
            for (int x = 0; x < nx; x++)
            {
                const auto z = fresh[static_cast<size_t>(y) * nx + x];
                if (z == NONE)
                    continue;
                int w = 1, h = 1;
                while (x + w < nx && fresh[static_cast<size_t>(y) * nx + x + w] == z)
                    w++;
                for (bool more = true; more && y + h < ny; h += more)
                    for (int i = 0; more && i < w; i++)
                        more = fresh[static_cast<size_t>(y + h) * nx + x + i] == z;
                for (int j = 0; j < h; j++)
                    for (int i = 0; i < w; i++)
                        fresh[static_cast<size_t>(y + j) * nx + x + i] = NONE;
                p.streets.push_back({p.solid.x0 + static_cast<float>(x) * CELL, p.solid.y0 + static_cast<float>(y) * CELL, p.solid.x0 + static_cast<float>(x + w) * CELL, p.solid.y0 + static_cast<float>(y + h) * CELL, z});
            }
        const auto best = std::ranges::max_element(looks, {}, [](const auto& l) { return l.second.first; });
        if (best == looks.end())
            p.streets.clear();
        con::info("  streets: {} square metres more in {} pieces, like {}", static_cast<int>(static_cast<float>(many) * CELL * CELL / 1550), p.streets.size(), best == looks.end() ? "nothing" : best->first);
        return best == looks.end() ? -1 : static_cast<int>(best->second.second.second);
    }

    // The makers of a map build only the sides of a house that can be seen from where people play. Here one gets everywhere, so a house whose roof ends in the air is
    // closed: a wall from there down to the street, like the biggest piece of its other sides.
    void Backs(Part& p, const std::function<bool(unsigned)>& kept)
    {
        constexpr float CELL = 32, NONE = 1e9f, BAND = 16;
        constexpr int BANDS = 160;
        const auto& g = *p.g;
        const float zero = p.act[2] - p.move[2], low = zero - 160;
        const int nx = static_cast<int>((p.solid.x1 - p.solid.x0) / CELL), ny = static_cast<int>((p.solid.y1 - p.solid.y0) / CELL);
        const size_t size = static_cast<size_t>(nx) * ny;
        std::vector<float> roof(size, NONE);
        std::vector<std::bitset<BANDS>> wall(size);
        struct Best
        {
            float area = 0;
            unsigned surface = 0, triangle = 0;
        };
        std::vector<Best> face(size);
        const auto add = [&](const float (*v)[3], const float lies, const int surface, const unsigned triangle)
        {
            const float lo[2]{std::min({v[0][0], v[1][0], v[2][0]}), std::min({v[0][1], v[1][1], v[2][1]})}, hi[2]{std::max({v[0][0], v[1][0], v[2][0]}), std::max({v[0][1], v[1][1], v[2][1]})};
            if (hi[0] < p.solid.x0 || lo[0] > p.solid.x1 || hi[1] < p.solid.y0 || lo[1] > p.solid.y1)
                return;
            const float d = (v[1][0] - v[0][0]) * (v[2][1] - v[0][1]) - (v[2][0] - v[0][0]) * (v[1][1] - v[0][1]);
            if (std::fabs(lies) > .55f && std::fabs(d) > .01f)
            {
                const int x0 = std::max(0, static_cast<int>((lo[0] - p.solid.x0) / CELL)), x1 = std::min(nx - 1, static_cast<int>((hi[0] - p.solid.x0) / CELL)), y0 = std::max(0, static_cast<int>((lo[1] - p.solid.y0) / CELL)), y1 = std::min(ny - 1, static_cast<int>((hi[1] - p.solid.y0) / CELL));
                for (int y = y0; y <= y1; y++)
                    for (int x = x0; x <= x1; x++)
                    {
                        const float px = p.solid.x0 + (static_cast<float>(x) + .5f) * CELL - v[0][0], py = p.solid.y0 + (static_cast<float>(y) + .5f) * CELL - v[0][1];
                        const float a = (px * (v[2][1] - v[0][1]) - (v[2][0] - v[0][0]) * py) / d, b = ((v[1][0] - v[0][0]) * py - px * (v[1][1] - v[0][1])) / d;
                        if (a < -.02f || b < -.02f || a + b > 1.02f)
                            continue;
                        const float z = v[0][2] + a * (v[1][2] - v[0][2]) + b * (v[2][2] - v[0][2]);
                        const auto at = static_cast<size_t>(y) * nx + x;
                        const float street = p.streetLevel.empty() || p.streetLevel[at] == NONE ? zero : p.streetLevel[at];
                        if (z > street + 120 && z < low + BANDS * BAND && (roof[at] == NONE || z > roof[at]))
                            roof[at] = z;
                    }
                return;
            }
            if (std::fabs(lies) > .45f)
                return;
            const float e1[3]{v[1][0] - v[0][0], v[1][1] - v[0][1], v[1][2] - v[0][2]}, e2[3]{v[2][0] - v[0][0], v[2][1] - v[0][1], v[2][2] - v[0][2]};
            const float n[3]{e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]}, area = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]) / 2;
            const int m = std::min(700, static_cast<int>(std::max(std::sqrt(e1[0] * e1[0] + e1[1] * e1[1] + e1[2] * e1[2]), std::sqrt(e2[0] * e2[0] + e2[1] * e2[1] + e2[2] * e2[2])) / 12) + 1);
            for (int a = 0; a <= m; a++)
                for (int b = 0; a + b <= m; b++)
                {
                    float q[3];
                    for (int k = 0; k < 3; k++)
                        q[k] = v[0][k] + static_cast<float>(a) / static_cast<float>(m) * e1[k] + static_cast<float>(b) / static_cast<float>(m) * e2[k];
                    const int x = static_cast<int>(std::floor((q[0] - p.solid.x0) / CELL)), y = static_cast<int>(std::floor((q[1] - p.solid.y0) / CELL)), z = static_cast<int>(std::floor((q[2] - low) / BAND));
                    if (x < 0 || y < 0 || x >= nx || y >= ny)
                        continue;
                    const auto at = static_cast<size_t>(y) * nx + x;
                    if (z >= 0 && z < BANDS)
                        wall[at].set(z);
                    if (surface >= 0 && area > face[at].area)
                        face[at] = {area, static_cast<unsigned>(surface), triangle};
                }
        };
        for (auto i = 0u; i < g.dpvs.litOpaqueSurfsEnd; i++)
        {
            if (!kept(i) || !p.solid.Touches(g.dpvs.surfacesBounds[i].bounds))
                continue;
            const auto& f = g.dpvs.surfaces[i];
            const auto name = Clean(f.material->info.name);
            bool plain = f.laf.fields.lightmapIndex != 31; // a house's wall, not a pipe or a sign
            for (const auto* no : {"metal", "trim", "decal", "stain", "sign", "poster", "glass", "door", "foliage", "wood_", "grass", "_dec", "cable", "pipe", "awning", "fence", "graffiti"})
                plain = plain && name.find(no) == std::string::npos;
            for (unsigned t = 0; t < f.tris.triCount; t++)
            {
                float v[3][3], lies = 0;
                for (int j = 0; j < 3; j++)
                {
                    const auto& q = g.draw.vd.vertices[f.tris.firstVertex + g.draw.indices[f.tris.baseIndex + t * 3 + j]];
                    lies += Unpacked(q.normal, 2) / 3;
                    for (int a = 0; a < 3; a++)
                        v[j][a] = q.xyz[a];
                }
                add(v, lies, plain ? static_cast<int>(i) : -1, t);
            }
        }
        for (auto i = 0u; i < g.dpvs.smodelCount; i++) // big things standing about can be houses, too
        {
            const auto& d = g.dpvs.smodelDrawInsts[i];
            const auto& b = g.dpvs.smodelInsts[i].bounds;
            if (!d.model || !p.solid.Touches(b) || std::max(b.halfSize.x, b.halfSize.y) < 100 || b.halfSize.z < 60 || p.dropPlaced.contains(static_cast<int>(i)) || p.Omits(b) || Named(Clean(d.model->name), p.dropModels))
                continue;
            const auto name = Clean(d.model->name);
            if (name.find("tree") != std::string::npos || name.find("foliage") != std::string::npos || name.find("palm") != std::string::npos)
                continue;
            const auto* model = GlobalAssetPool<XModel>::GetAssetByName(name);
            if (!model || !model->Asset()->lodInfo[0].modelSurfs)
                continue;
            const auto& lod = model->Asset()->lodInfo[0];
            const auto* surfs = lod.modelSurfs->surfs;
            if (!surfs)
                if (const auto* real = GlobalAssetPool<XModelSurfs>::GetAssetByName(Clean(lod.modelSurfs->name)))
                    surfs = real->Asset()->surfs;
            for (int s = 0; surfs && s < lod.numsurfs; s++)
                for (int t = 0; surfs[s].verts0 && surfs[s].triIndices && t < surfs[s].triCount; t++)
                {
                    float v[3][3];
                    for (int j = 0; j < 3; j++)
                    {
                        const auto& q = surfs[s].verts0[reinterpret_cast<const unsigned short*>(surfs[s].triIndices)[t * 3 + j]];
                        for (int a = 0; a < 3; a++)
                        {
                            v[j][a] = d.placement.origin[a];
                            for (int k = 0; k < 3; k++)
                                v[j][a] += d.placement.axis[k][a] * q.xyz.v[k] * d.placement.scale;
                        }
                    }
                    const float e1[3]{v[1][0] - v[0][0], v[1][1] - v[0][1], v[1][2] - v[0][2]}, e2[3]{v[2][0] - v[0][0], v[2][1] - v[0][1], v[2][2] - v[0][2]};
                    const float n[3]{e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0]}, l = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
                    if (l > .01f)
                        add(v, n[2] / l, -1, 0);
                }
        }

        for (const auto& b : p.gaps) // a way made through a wall: what hangs over it is no roof whose side is missing
            for (size_t i = 0; i < size; i++)
            {
                const float x = p.solid.x0 + (static_cast<float>(i % nx) + .5f) * CELL, y = p.solid.y0 + (static_cast<float>(i / nx) + .5f) * CELL;
                if (std::fabs(x - b.midPoint.v[0]) < b.halfSize.v[0] + CELL && std::fabs(y - b.midPoint.v[1]) < b.halfSize.v[1] + CELL)
                    roof[i] = NONE;
            }

        // houses: roofs that hang together
        std::vector<int> house(size, -1);
        std::vector<Best> look;
        for (size_t i = 0; i < size; i++)
        {
            if (roof[i] == NONE || house[i] >= 0)
                continue;
            const int h = static_cast<int>(look.size());
            look.emplace_back();
            std::vector<size_t> todo{i};
            house[i] = h;
            for (size_t n = 0; n < todo.size(); n++)
            {
                const int x = static_cast<int>(todo[n] % nx), y = static_cast<int>(todo[n] / nx);
                for (int dy = -1; dy <= 1; dy++)
                    for (int dx = -1; dx <= 1; dx++)
                    {
                        const int a = x + dx, b = y + dy;
                        if (a < 0 || b < 0 || a >= nx || b >= ny)
                            continue;
                        const auto c = static_cast<size_t>(b) * nx + a;
                        if (face[c].area > look[h].area)
                            look[h] = face[c];
                        if (!dx == !dy || roof[c] == NONE || house[c] >= 0 || std::fabs(roof[c] - roof[todo[n]]) > 260)
                            continue;
                        house[c] = h;
                        todo.push_back(c);
                    }
            }
            if (todo.size() < 12) // a ledge, not a house
                look[h].area = 0;
        }
        // where such a roof ends and there is no wall under its edge
        struct Edge
        {
            std::pair<int, int> a, b;
            float from, to;
            bool used = false;
        };
        std::map<int, std::vector<Edge>> open;
        unsigned edges = 0;
        // Where the map is played its makers left nothing out: what looks open there is meant to be (a station's hall, an arcade). That is all that lies between the
        // places people come into the game at, and a little round it.
        std::vector<std::pair<float, float>> places, hull;
        const auto* listed = p.c ? p.c->mapEnts : nullptr;
        if (listed && !listed->entityString)
            if (const auto* real = GlobalAssetPool<MapEnts>::GetAssetByName(Clean(listed->name)))
                listed = real->Asset();
        if (listed && listed->entityString)
        {
            const std::string_view all(listed->entityString);
            for (size_t from = all.find('{'); from != std::string_view::npos; from = all.find('{', from + 1))
            {
                const auto one = all.substr(from, all.find('}', from) - from);
                const auto kind = one.find("1668 \"mp_"), at = one.find("1669 \""); // (classname and origin: the game keeps the names of keys as numbers)
                float x, y;
                if (kind != std::string_view::npos && at != std::string_view::npos && std::sscanf(std::string(one.substr(at + 6, 60)).c_str(), "%f %f", &x, &y) == 2)
                    places.emplace_back(x, y);
            }
        }
        std::ranges::sort(places);
        for (int side = 0; side < 2 && places.size() > 8; side++, std::ranges::reverse(places))
        {
            const auto start = hull.size();
            for (const auto& q : places)
            {
                while (hull.size() >= start + 2 && (hull.back().first - hull[hull.size() - 2].first) * (q.second - hull[hull.size() - 2].second) - (hull.back().second - hull[hull.size() - 2].second) * (q.first - hull[hull.size() - 2].first) <= 0)
                    hull.pop_back();
                hull.push_back(q);
            }
            hull.pop_back();
        }
        const auto played = [&](const float px, const float py)
        {
            for (size_t i = 0; i < hull.size(); i++)
            {
                const auto &a = hull[i], &b = hull[(i + 1) % hull.size()];
                const float ex = b.first - a.first, ey = b.second - a.second;
                if (ex * (py - a.second) - ey * (px - a.first) < -350 * std::sqrt(ex * ex + ey * ey))
                    return false;
            }
            return hull.size() > 2;
        };
        con::info("  played: {} places, {} corners round them", places.size(), hull.size());
        for (int y = 1; y + 1 < ny; y++)
            for (int x = 1; x + 1 < nx; x++)
            {
                const auto c = static_cast<size_t>(y) * nx + x;
                if (roof[c] == NONE || look[house[c]].area < 2000 || played(p.solid.x0 + (static_cast<float>(x) + .5f) * CELL, p.solid.y0 + (static_cast<float>(y) + .5f) * CELL))
                    continue;
                for (const auto& [dx, dy] : {std::pair{1, 0}, {-1, 0}, {0, 1}, {0, -1}})
                {
                    const auto n = static_cast<size_t>(y + dy) * nx + x + dx;
                    if (roof[n] != NONE && roof[n] > roof[c] - 110)
                        continue;
                    const float street = p.streetLevel.empty() || p.streetLevel[n] == NONE ? zero - 16 : p.streetLevel[n];
                    float from = roof[n] != NONE ? roof[n] : street;
                    if (from > street + 60) // the lower roof beside it: is there anything under its edge, or does it hang in the air as well?
                    {
                        int all = 0, there = 0;
                        for (int k = std::max(0, static_cast<int>((street + 24 - low) / BAND)); k < std::min(BANDS, static_cast<int>((from - 8 - low) / BAND)); k++)
                        {
                            bool any = false;
                            for (int s = -2; s <= 3 && !any; s++)
                                if (const int a = x + dx * s, b = y + dy * s; a >= 0 && b >= 0 && a < nx && b < ny)
                                    any = wall[static_cast<size_t>(b) * nx + a].test(static_cast<size_t>(k));
                            all++;
                            there += any;
                        }
                        if (there * 100 <= all * 40)
                            from = street;
                    }
                    int all = 0, there = 0;
                    for (int k = std::max(0, static_cast<int>((from + 24 - low) / BAND)); k < std::min(BANDS, static_cast<int>((roof[c] - 8 - low) / BAND)); k++)
                    {
                        bool any = false;
                        for (int s = -2; s <= 2 && !any; s++) // (a cornice stands out, a wall stands back)
                            if (const int a = x + dx * s, b = y + dy * s; a >= 0 && b >= 0 && a < nx && b < ny)
                                any = wall[static_cast<size_t>(b) * nx + a].test(static_cast<size_t>(k));
                        all++;
                        there += any;
                    }
                    if (all < 5 || there * 100 > all * 40)
                        continue;
                    edges++;
                    const int cx = x + (dx > 0), cy = y + (dy > 0);
                    open[house[c]].push_back(dx ? Edge{{cx, y}, {cx, y + 1}, from, roof[c]} : Edge{{x, cy}, {x + 1, cy}, from, roof[c]});
                }
            }
        for (auto& [h, list] : open)
        {
            std::multimap<std::pair<int, int>, size_t> at;
            for (size_t i = 0; i < list.size(); i++)
            {
                at.emplace(list[i].a, i);
                at.emplace(list[i].b, i);
            }
            const auto next = [&](const std::pair<int, int> from) -> int
            {
                const auto [b, e] = at.equal_range(from);
                for (auto i = b; i != e; ++i)
                    if (!list[i->second].used)
                        return static_cast<int>(i->second);
                return -1;
            };
            for (size_t i = 0; i < list.size(); i++)
            {
                if (list[i].used)
                    continue;
                list[i].used = true;
                std::vector<std::pair<int, int>> line{list[i].a, list[i].b};
                std::vector<size_t> of{i};
                for (int k; (k = next(line.back())) >= 0;)
                {
                    list[k].used = true;
                    of.push_back(static_cast<size_t>(k));
                    line.push_back(list[k].a == line.back() ? list[k].b : list[k].a);
                }
                for (int k; (k = next(line.front())) >= 0;)
                {
                    list[k].used = true;
                    of.insert(of.begin(), static_cast<size_t>(k));
                    line.insert(line.begin(), list[k].a == line.front() ? list[k].b : list[k].a);
                }
                // steps of a cell become straight walls
                std::vector<size_t> keep{0, line.size() - 1};
                const std::function<void(size_t, size_t)> bend = [&](const size_t a, const size_t b)
                {
                    float most = 1.45f;
                    size_t where = 0;
                    const float ax = static_cast<float>(line[a].first), ay = static_cast<float>(line[a].second), ex = static_cast<float>(line[b].first) - ax, ey = static_cast<float>(line[b].second) - ay, l = std::sqrt(ex * ex + ey * ey);
                    for (size_t k = a + 1; k < b; k++)
                    {
                        const float qx = static_cast<float>(line[k].first) - ax, qy = static_cast<float>(line[k].second) - ay, d = l > .1f ? std::fabs(qx * ey - qy * ex) / l : std::sqrt(qx * qx + qy * qy);
                        if (d > most)
                        {
                            most = d;
                            where = k;
                        }
                    }
                    if (!where)
                        return;
                    keep.push_back(where);
                    bend(a, where);
                    bend(where, b);
                };
                bend(0, line.size() - 1);
                std::ranges::sort(keep);
                for (size_t k = 0; k + 1 < keep.size(); k++)
                {
                    Part::Back b{};
                    b.a[0] = p.solid.x0 + static_cast<float>(line[keep[k]].first) * CELL;
                    b.a[1] = p.solid.y0 + static_cast<float>(line[keep[k]].second) * CELL;
                    b.b[0] = p.solid.x0 + static_cast<float>(line[keep[k + 1]].first) * CELL;
                    b.b[1] = p.solid.y0 + static_cast<float>(line[keep[k + 1]].second) * CELL;
                    std::vector<float> tops;
                    b.from = 1e9f;
                    for (size_t e = keep[k]; e < keep[k + 1]; e++)
                    {
                        tops.push_back(list[of[e]].to);
                        b.from = std::min(b.from, list[of[e]].from);
                    }
                    if (tops.empty() || std::hypot(b.b[0] - b.a[0], b.b[1] - b.a[1]) < 60)
                        continue;
                    std::ranges::nth_element(tops, tops.begin() + static_cast<long long>(tops.size() / 2));
                    b.to = tops[tops.size() / 2];
                    b.from -= 6;
                    b.surface = look[h].surface;
                    b.triangle = look[h].triangle;
                    if (std::ranges::any_of(p.entered,
                                            [&](const Bounds& x) { return std::fabs((b.a[0] + b.b[0]) / 2 - x.midPoint.v[0]) < x.halfSize.v[0] && std::fabs((b.a[1] + b.b[1]) / 2 - x.midPoint.v[1]) < x.halfSize.v[1]; }))
                        continue;
                    p.backs.push_back(b);
                }
            }
        }
        double area = 0;
        for (const auto& b : p.backs)
            area += std::hypot(b.b[0] - b.a[0], b.b[1] - b.a[1]) * (b.to - b.from) / 1550;
        con::info("  backs: {} houses with a side missing, {} walls of {} square metres ({} open cells)", open.size(), p.backs.size(), static_cast<int>(area), edges);
    }

    // ---------------------------------------------------------------- what is seen
    GfxWorld* Joiner::Gfx(AssetCreationContext& context)
    {
        auto* w = m_memory.Alloc<GfxWorld>();
        const auto& first = *m_parts[0].g;
        *w = first;
        w->name = m_memory.Dup(m_name.c_str());
        w->baseName = first.baseName;
        w->lastSunPrimaryLightIndex = static_cast<unsigned>(m_parts.size());
        w->primaryLightCount = static_cast<unsigned>(m_lights.size());

        // pictures: every map calls its own by the same names
        std::vector<GfxLightmapArray> lightmaps;
        std::vector<GfxImage*> probes;
        std::vector<GfxReflectionProbe> probeAt;
        std::vector<GfxReflectionProbeReferenceOrigin> refAt;
        std::vector<GfxReflectionProbeReference> refs;
        std::vector<unsigned> firstLightmap, firstProbe, firstRef, firstCell;
        unsigned cellCount = 0, dimmed = 0;
        const auto own = [&](const GfxImage* image, const std::string& name, const Part* dim = nullptr) -> GfxImage*
        {
            if (!image)
                return nullptr;
            auto* i = m_memory.Alloc<GfxImage>();
            *i = *image;
            i->name = m_memory.Dup(name.c_str());
            if (dim && dim->night && !m_look && image->texture.loadDef && image->texture.loadDef->format == 21) // A8R8G8B8
            {
                const auto size = offsetof(GfxImageLoadDef, data) + static_cast<size_t>(image->texture.loadDef->resourceSize);
                auto* load = static_cast<GfxImageLoadDef*>(m_memory.AllocRaw(size));
                std::memcpy(static_cast<void*>(load), image->texture.loadDef, size);
                auto* data = reinterpret_cast<unsigned char*>(load->data);
                for (int b = 0; b + 3 < load->resourceSize; b += 4)
                    dim->Dim(data + b);
                i->texture.loadDef = load;
                dimmed++;
            }
            context.AddAsset<AssetImage>(name, i);
            return i;
        };
        for (const auto& p : m_parts)
        {
            const auto& d = p.g->draw;
            firstLightmap.push_back(static_cast<unsigned>(lightmaps.size()));
            firstProbe.push_back(static_cast<unsigned>(probes.size()));
            firstRef.push_back(static_cast<unsigned>(refs.size()));
            firstCell.push_back(cellCount);
            cellCount += static_cast<unsigned>(p.Cells());
            for (int i = 0; i < d.lightmapCount; i++)
            {
                const auto n = lightmaps.size();
                lightmaps.push_back({own(d.lightmaps[i].primary, std::format("*lightmap{}_primary", n)), own(d.lightmaps[i].secondary, std::format("*lightmap{}_secondary", n), &p)});
            }
            for (auto i = 0u; i < d.reflectionProbeCount; i++)
            {
                probes.push_back(own(d.reflectionProbes[i], std::format("*reflection_probe{}", probes.size()), &p));
                auto o = d.reflectionProbeOrigins[i];
                for (int k = 0; k < 3; k++)
                    o.origin[k] += p.move[k];
                probeAt.push_back(o);
            }
            for (auto i = 0u; i < d.reflectionProbeReferenceCount; i++)
            {
                auto o = d.reflectionProbeReferenceOrigins[i];
                for (int k = 0; k < 3; k++)
                    o.origin[k] += p.move[k];
                refAt.push_back(o);
                refs.push_back({static_cast<unsigned char>(d.reflectionProbeReferences[i].index + firstProbe.back())});
            }
        }
        if (probes.size() > 255 || lightmaps.size() > 30 || refs.size() > 255)
            con::error("  {} reflection probes, {} lightmaps, {} probe references: too many", probes.size(), lightmaps.size(), refs.size());
        w->outdoorImage = own(first.outdoorImage, "$outdoor");

        // surfaces that lie together, look the same and are lit the same become one
        struct Group
        {
            Material* material = nullptr;
            GfxSurfaceLightingAndFlags laf{};
            std::vector<GfxWorldVertex> v;
            std::vector<unsigned short> i;
            std::unordered_map<unsigned long long, unsigned short> known;
            Bounds bounds{};
            bool staged = false;
            bool any = false;
            unsigned cell = 0;
            std::vector<std::pair<int, int>> from;
        };

        using Key = std::tuple<int, int, std::string, unsigned, unsigned, int, int, int>; // range, sort key, material, light, cell, square x, y, turn
        std::map<Key, Group> groups;
        unsigned midpoints = 0x80000000u;
        unsigned keptSurfaces = 0, allSurfaces = 0;
        std::vector<std::vector<int>> skyOf(m_parts.size());
        for (size_t k = 0; k < m_parts.size(); k++)
        {
            auto& p = m_parts[k];
            const auto& g = *p.g;
            const auto& s = g.dpvs;
            allSurfaces += s.staticSurfaceCount;
            p.newSurface.assign(g.surfaceCount, -1);
            std::vector<int> cellOf(g.surfaceCount, -1), sky(g.surfaceCount, -1);
            for (int c = 0; c < g.dpvsPlanes.cellCount; c++)
                if (g.aabbTreeCounts[c])
                    for (int i = 0; i < g.aabbTrees[c].aabbTree[0].surfaceCount; i++)
                        cellOf[s.sortedSurfIndex[g.aabbTrees[c].aabbTree[0].startSurfIndex + i]] = c;
            for (int i = 0; i < g.skyCount; i++)
                for (int n = 0; n < g.skies[i].skySurfCount; n++)
                    if (const auto x = s.sortedSurfIndex[g.skies[i].skyStartSurfs[n]]; std::string_view(s.surfaces[x].material->info.name).find("sky") != std::string_view::npos) // (the list says where in the sorted ones)
                        sky[x] = i;
                    else
                        con::error("  {} is in the list of the sky", s.surfaces[x].material->info.name);
            const float mx = (p.solid.x0 + p.solid.x1) / 2, my = (p.solid.y0 + p.solid.y1) / 2;
            for (auto i = 0u; i < s.staticSurfaceCount; i++)
            {
                const auto& f = s.surfaces[i];
                const auto& b = s.surfacesBounds[i].bounds;
                if (cellOf[i] < 0 || p.dropSurfaces.contains(static_cast<int>(i)))
                    continue;
                const auto name = Clean(f.material->info.name);
                if (sky[i] < 0 && (!p.seen.Touches(b) || p.Omits(b) || Named(name, p.dropMaterials)))
                    continue;
                if (m_look && sky[i] < 0 && staged::Look::Nothing(f.material))
                    continue;
                auto* material = m_look && sky[i] < 0 ? m_look->Of(f.material, true, context) : nullptr;
                const bool staged = material != nullptr;
                if (!staged)
                {
                    const auto other = p.looks.find(name);
                    material = Ask<AssetMaterial>(other == p.looks.end() ? f.material->info.name : other->second.c_str(), context, m_materials);
                }
                if (sky[i] >= 0 && p.sky >= 0)
                {
                    const auto& other = *m_parts[p.sky].g;
                    material = Ask<AssetMaterial>(other.dpvs.surfaces[other.dpvs.sortedSurfIndex[other.skies[0].skyStartSurfs[0]]].material->info.name, context, m_materials);
                }
                if (!material)
                    continue;
                const float far = std::max(std::fabs(b.midPoint.x - mx), std::fabs(b.midPoint.y - my)), square = m_look ? (far < 5000 ? 2048.0f : far < 14000 ? 8192.0f : 32768.0f) : far < 3500 ? 1024.0f : far < 7000 ? 2048.0f : far < 14000 ? 8192.0f : 32768.0f;
                const int range = i < s.litOpaqueSurfsEnd ? 0 : i < s.litTransSurfsEnd ? 1 : i < s.shadowCasterSurfsEnd ? 2 : 3;
                auto laf = f.laf;
                if (laf.fields.lightmapIndex != 31)
                    laf.fields.lightmapIndex = static_cast<unsigned char>(laf.fields.lightmapIndex + firstLightmap[k]);
                laf.fields.reflectionProbeIndex = static_cast<unsigned char>(laf.fields.reflectionProbeIndex + firstProbe[k]);
                laf.fields.primaryLightIndex = p.lightOf[laf.fields.primaryLightIndex];
                const int turn = sky[i] >= 0 ? static_cast<int>(i) + 1000 : 0;
                Key key{range, f.material->info.sortKey, name, laf.packed, firstCell[k] + p.Cell(cellOf[i]), static_cast<int>(std::floor((b.midPoint.x + p.move[0]) / square)) * 100 + static_cast<int>(square / 1024), static_cast<int>(std::floor((b.midPoint.y + p.move[1]) / square)), turn};
                if (staged)
                {
                    Pieces(p, g, f, midpoints, [&](const std::vector<std::pair<unsigned long long, GfxWorldVertex>>& corners)
                        {
                            while (groups.contains(key) && (groups[key].v.size() + corners.size() > 65000 || groups[key].i.size() + corners.size() > 190000))
                                std::get<7>(key)++;
                            auto& to = groups[key];
                            to.material = material;
                            to.laf = laf;
                            to.cell = firstCell[k] + p.Cell(cellOf[i]);
                            to.staged = true;
                            for (const auto& [id, x] : corners)
                            {
                                const auto [at, fresh] = to.known.try_emplace(id, static_cast<unsigned short>(to.v.size()));
                                if (fresh)
                                    to.v.push_back(x);
                                to.i.push_back(at->second);
                            }
                            Grow(to.bounds, Moved(b, p.move), to.any);
                            if (to.from.empty() || to.from.back() != std::pair(static_cast<int>(k), static_cast<int>(i)))
                                to.from.emplace_back(static_cast<int>(k), static_cast<int>(i));
                        });
                    keptSurfaces++;
                    continue;
                }
                while (groups.contains(key) && (groups[key].v.size() + f.tris.triCount * 3 > 65000 || groups[key].i.size() / 3 + f.tris.triCount > 65000))
                    std::get<7>(key)++;
                auto& to = groups[key];
                to.material = material;
                to.laf = laf;
                to.cell = firstCell[k] + p.Cell(cellOf[i]);
                for (unsigned n = 0; n < f.tris.triCount * 3u; n++)
                {
                    const unsigned v = f.tris.firstVertex + g.draw.indices[f.tris.baseIndex + n];
                    const auto [at, fresh] = to.known.try_emplace(v, static_cast<unsigned short>(to.v.size()));
                    if (fresh)
                    {
                        auto x = g.draw.vd.vertices[v];
                        if (sky[i] >= 0)
                        {
                            x.xyz[0] = mx + (x.xyz[0] - mx) * p.skyScale;
                            x.xyz[1] = my + (x.xyz[1] - my) * p.skyScale;
                        }
                        for (int a = 0; a < 3; a++)
                            x.xyz[a] += p.move[a];
                        to.v.push_back(x);
                    }
                    to.i.push_back(at->second);
                }
                auto moved = b;
                if (sky[i] >= 0)
                {
                    moved.midPoint.x = mx + (moved.midPoint.x - mx) * p.skyScale;
                    moved.midPoint.y = my + (moved.midPoint.y - my) * p.skyScale;
                    moved.halfSize.x *= p.skyScale;
                    moved.halfSize.y *= p.skyScale;
                }
                Grow(to.bounds, Moved(moved, p.move), to.any);
                to.from.emplace_back(static_cast<int>(k), static_cast<int>(i));
                keptSurfaces++;
            }
        }

        for (size_t k = 0; k < m_parts.size() && m_look; k++)
        {
            auto& p = m_parts[k];
            const auto& g = *p.g;
            const std::function<bool(unsigned)> stays = [&](const unsigned i)
            {
                const auto* m = g.dpvs.surfaces[i].material;
                const std::string_view name(m->info.name);
                return !p.dropSurfaces.contains(static_cast<int>(i)) && p.seen.Touches(g.dpvs.surfacesBounds[i].bounds) && !p.Omits(g.dpvs.surfacesBounds[i].bounds) && !staged::Look::Nothing(m) && name.find("sky") == std::string_view::npos && name.find("cloud") == std::string_view::npos;
            };
            const int like = Streets(p,
                                     [&](const unsigned i)
                                     {
                                         const auto* m = g.dpvs.surfaces[i].material;
                                         const std::string_view name(m->info.name);
                                         return !p.dropSurfaces.contains(static_cast<int>(i)) && p.seen.Touches(g.dpvs.surfacesBounds[i].bounds) && !p.Omits(g.dpvs.surfacesBounds[i].bounds) && !staged::Look::Nothing(m) && name.find("sky") == std::string_view::npos && name.find("cloud") == std::string_view::npos;
                                     });
            Backs(p, stays);
            const auto lay = [&](const Material* from, const int where, std::vector<GfxWorldVertex>& corners, std::vector<unsigned short>& order) // something of our own that belongs to the picture of the map
            {
                auto* material = m_look->Of(from, true, context, true);
                if (material && !order.empty())
                {
                    GfxWorld little{};
                    little.draw.vd.vertices = corners.data();
                    little.draw.indices = order.data();
                    GfxSurface s{};
                    s.material = const_cast<Material*>(from);
                    s.tris.vertexCount = static_cast<unsigned short>(corners.size());
                    s.tris.triCount = static_cast<unsigned short>(order.size() / 3);
                    GfxSurfaceLightingAndFlags laf{};
                    laf.fields.lightmapIndex = 31;
                    laf.fields.reflectionProbeIndex = static_cast<unsigned char>(firstProbe[k]);
                    laf.fields.primaryLightIndex = 0;
                    Bounds box{};
                    bool any = false;
                    for (const auto& v : corners)
                    {
                        Bounds one;
                        for (int a = 0; a < 3; a++)
                        {
                            one.midPoint.v[a] = v.xyz[a];
                            one.halfSize.v[a] = 1;
                        }
                        Grow(box, one, any);
                    }
                    Key key{1, from->info.sortKey, Clean(from->info.name), laf.packed, firstCell[k], where, static_cast<int>(k), 77};
                    Pieces(p, little, s, midpoints, [&](const std::vector<std::pair<unsigned long long, GfxWorldVertex>>& pieces)
                        {
                            while (groups.contains(key) && (groups[key].v.size() + pieces.size() > 65000 || groups[key].i.size() + pieces.size() > 190000))
                                std::get<7>(key)++;
                            auto& to = groups[key];
                            to.material = material;
                            to.laf = laf;
                            to.cell = firstCell[k];
                            to.staged = true;
                            for (const auto& [id, x] : pieces)
                            {
                                const auto [at, fresh] = to.known.try_emplace(id, static_cast<unsigned short>(to.v.size()));
                                if (fresh)
                                    to.v.push_back(x);
                                to.i.push_back(at->second);
                            }
                            Grow(to.bounds, Moved(box, p.move), to.any);
                            if (to.from.empty())
                                to.from.emplace_back(static_cast<int>(k), 0);
                        });
                }
                return material;
            };
            if (p.sea != Part::DRY)
                if (const auto* water = GlobalAssetPool<Material>::GetAssetByName(p.seaLook))
                {
                    // big squares far off, small ones near, and none where the ground covers it
                    const float ax = p.act[0] - p.move[0], ay = p.act[1] - p.move[1];
                    constexpr float FINE = 512, WIDE = 8192;
                    constexpr int NEAR_ = 48;
                    std::vector<char> covered(static_cast<size_t>(NEAR_) * NEAR_ * 9);
                    const float x0 = ax - FINE * NEAR_ / 2, y0 = ay - FINE * NEAR_ / 2;
                    for (auto i = 0u; i < g.dpvs.litOpaqueSurfsEnd; i++)
                    {
                        if (!stays(i))
                            continue;
                        const auto& f = g.dpvs.surfaces[i];
                        for (unsigned t = 0; t < f.tris.triCount; t++)
                        {
                            const float* v[3];
                            for (int j = 0; j < 3; j++)
                                v[j] = g.draw.vd.vertices[f.tris.firstVertex + g.draw.indices[f.tris.baseIndex + t * 3 + j]].xyz;
                            const float a[2]{v[1][0] - v[0][0], v[1][1] - v[0][1]}, b[2]{v[2][0] - v[0][0], v[2][1] - v[0][1]}, d = a[0] * b[1] - a[1] * b[0];
                            if (std::fabs(d) < 1)
                                continue;
                            const auto at = [&](const float q, const float zero) { return std::clamp(static_cast<int>(std::floor((q - zero) / (FINE / 3))), 0, NEAR_ * 3 - 1); };
                            for (int y = at(std::min({v[0][1], v[1][1], v[2][1]}), y0); y <= at(std::max({v[0][1], v[1][1], v[2][1]}), y0); y++)
                                for (int x = at(std::min({v[0][0], v[1][0], v[2][0]}), x0); x <= at(std::max({v[0][0], v[1][0], v[2][0]}), x0); x++)
                                {
                                    const float px = x0 + (static_cast<float>(x) + .5f) * FINE / 3 - v[0][0], py = y0 + (static_cast<float>(y) + .5f) * FINE / 3 - v[0][1], u = (px * b[1] - b[0] * py) / d, w = (a[0] * py - px * a[1]) / d;
                                    if (u >= -.01f && w >= -.01f && u + w <= 1.01f && v[0][2] + u * (v[1][2] - v[0][2]) + w * (v[2][2] - v[0][2]) > p.sea + 6)
                                        covered[static_cast<size_t>(y) * NEAR_ * 3 + x] = 1;
                                }
                        }
                    }
                    std::vector<GfxWorldVertex> corners;
                    std::vector<unsigned short> order;
                    unsigned squares = 0;
                    int where = 900000;
                    const auto square = [&](const float x, const float y, const float size)
                    {
                        const auto first_ = static_cast<unsigned short>(corners.size());
                        for (int j = 0; j < 4; j++)
                        {
                            GfxWorldVertex v{};
                            v.xyz[0] = x + (j & 1 ? size : 0);
                            v.xyz[1] = y + (j & 2 ? size : 0);
                            v.xyz[2] = p.sea;
                            v.binormalSign = 1;
                            v.color.packed = 0xFFFFFFFF;
                            for (int a = 0; a < 2; a++)
                                v.texCoord[a] = v.xyz[a] / 512;
                            v.lmapCoord[0] = .5f;
                            constexpr float up[3]{0, 0, 1}, along[3]{1, 0, 0};
                            v.normal = Packed(up);
                            v.tangent = Packed(along);
                            corners.push_back(v);
                        }
                        for (const int j : {0, 2, 1, 1, 2, 3})
                            order.push_back(static_cast<unsigned short>(first_ + j));
                        squares++;
                    };
                    const auto done = [&]
                    {
                        if (!order.empty())
                            lay(water->Asset(), where++, corners, order);
                        corners.clear();
                        order.clear();
                    };
                    for (int y = 0; y < NEAR_; y++)
                    {
                        for (int x = 0; x < NEAR_; x++)
                        {
                            bool all_ = true;
                            for (int k = 0; k < 9; k++)
                                all_ = all_ && covered[static_cast<size_t>(y * 3 + k / 3) * NEAR_ * 3 + x * 3 + k % 3];
                            if (!all_)
                                square(x0 + static_cast<float>(x) * FINE, y0 + static_cast<float>(y) * FINE, FINE);
                        }
                        if (y % 8 == 7)
                            done();
                    }
                    constexpr int IN = static_cast<int>(NEAR_ * FINE / WIDE); // (whole: 3)
                    for (int y = -7; y < 7 + IN; y++)
                        for (int x = -7; x < 7 + IN; x++)
                            if (x < 0 || y < 0 || x >= IN || y >= IN)
                                square(x0 + static_cast<float>(x) * WIDE, y0 + static_cast<float>(y) * WIDE, WIDE);
                    done();
                    con::info("  sea: {} squares at {}", squares, p.sea);
                }
                else
                    con::error("  there is no water called {}", p.seaLook);
            // The windows are glass that breaks: the engine keeps it apart from the map (FxWorld), and there is one such system to a map. Here they are part of what stands.
            if (const auto* fx = GlobalAssetPool<FxWorld>::GetAssetByName(Clean(g.name)))
            {
                const auto& glass = fx->Asset()->glassSys;
                const auto byName = [](const std::pair<const Material*, int>& a, const std::pair<const Material*, int>& b) // (not by where they lie in memory: the same map every time)
                {
                    const auto names = std::strcmp(a.first->info.name, b.first->info.name);
                    return names ? names < 0 : a.second < b.second;
                };
                std::map<std::pair<const Material*, int>, std::pair<std::vector<GfxWorldVertex>, std::vector<unsigned short>>, decltype(byName)> sheets(byName);
                size_t geo = 0;
                unsigned made = 0, odd = 0;
                float least = 1e9f, most = 0;
                { // (which way a pane lies: tried against the blocks of the same map that know which pane they are)
                    std::map<int, const Bounds*> block;
                    const auto& c = *p.c;
                    for (unsigned i = 0; i < c.info.numBrushes; i++)
                        if (c.info.brushes[i].glassPieceIndex)
                            block[c.info.brushes[i].glassPieceIndex] = &c.info.brushBounds[i];
                    std::string said;
                    for (int shift = 0; shift < 2; shift++)
                        for (int way = 0; way < 12; way++)
                        {
                            double off = 0;
                            int many = 0;
                            size_t at_ = 0;
                            for (unsigned n = 0; n < glass.initPieceCount; n++)
                            {
                                const auto& piece = glass.initPieceStates[n];
                                const auto* corner = &glass.initGeoData[at_];
                                at_ += static_cast<size_t>(piece.vertCount) + piece.fanDataCount;
                                const auto b = block.find(static_cast<int>(n) + shift);
                                if (b == block.end())
                                    continue;
                                float lo[3]{1e9f, 1e9f, 1e9f}, hi[3]{-1e9f, -1e9f, -1e9f};
                                const auto* q0 = piece.frame.quat;
                                const float s = way >= 6 ? -1.0f : 1.0f, q[4]{q0[0] * s, q0[1] * s, q0[2] * s, q0[3]};
                                for (int j = 0; j < piece.vertCount; j++)
                                {
                                    const float x = static_cast<float>(corner[j].vert.x) / 32, y = static_cast<float>(corner[j].vert.y) / 32;
                                    const float l[6][3]{{x, y, 0}, {x, 0, y}, {0, x, y}, {y, x, 0}, {y, 0, x}, {0, y, x}};
                                    const auto* v = l[way % 6];
                                    const float ux = q[1] * v[2] - q[2] * v[1] + q[3] * v[0], uy = q[2] * v[0] - q[0] * v[2] + q[3] * v[1], uz = q[0] * v[1] - q[1] * v[0] + q[3] * v[2];
                                    const float o[3]{v[0] + 2 * (q[1] * uz - q[2] * uy), v[1] + 2 * (q[2] * ux - q[0] * uz), v[2] + 2 * (q[0] * uy - q[1] * ux)};
                                    for (int a = 0; a < 3; a++)
                                    {
                                        lo[a] = std::min(lo[a], o[a] + piece.frame.origin[a]);
                                        hi[a] = std::max(hi[a], o[a] + piece.frame.origin[a]);
                                    }
                                }
                                for (int a = 0; a < 3; a++)
                                    off += std::fabs(lo[a] - b->second->midPoint.v[a] + b->second->halfSize.v[a]) + std::fabs(hi[a] - b->second->midPoint.v[a] - b->second->halfSize.v[a]);
                                many++;
                            }
                            said += std::format(" {}/{}:{:.1f}({})", shift, way, many ? off / many : -1.0, many);
                        }
                    con::info("  panes against their blocks ({} of them), units off:{}", block.size(), said);
                    for (unsigned n = 0; n < std::min(3u, glass.initPieceCount); n++)
                    {
                        const auto& piece = glass.initPieceStates[n];
                        const auto& d = glass.defs[piece.defIndex];
                        con::info("  pane {}: quat {:.3f} {:.3f} {:.3f} {:.3f} at {:.0f} {:.0f} {:.0f} radius {:.0f} corners {} {} | {} {} | {} {} tex {:.4f} {:.4f} {:.4f} {:.4f} from {:.3f} {:.3f} color {:08x} thick {:.2f}", n, piece.frame.quat[0], piece.frame.quat[1], piece.frame.quat[2], piece.frame.quat[3], piece.frame.origin[0], piece.frame.origin[1], piece.frame.origin[2], piece.radius, glass.initGeoData[0].vert.x, glass.initGeoData[0].vert.y, glass.initGeoData[1].vert.x, glass.initGeoData[1].vert.y, glass.initGeoData[2].vert.x, glass.initGeoData[2].vert.y, d.texVecs[0][0], d.texVecs[0][1], d.texVecs[1][0], d.texVecs[1][1], piece.texCoordOrigin[0], piece.texCoordOrigin[1], static_cast<unsigned>(d.color.packed), d.halfThickness);
                    }
                }
                for (unsigned n = 0; n < glass.initPieceCount; n++)
                {
                    const auto& piece = glass.initPieceStates[n];
                    const auto* corner = &glass.initGeoData[geo];
                    geo += static_cast<size_t>(piece.vertCount) + piece.fanDataCount;
                    if (geo > glass.initGeoDataCount || piece.defIndex >= glass.defCount || piece.vertCount < 3)
                    {
                        odd++;
                        continue;
                    }
                    const auto& def = glass.defs[piece.defIndex];
                    double twice = 0; // how big it is in the numbers it is kept in, against how big it says it is
                    for (int j = 0; j < piece.vertCount; j++)
                    {
                        const auto &a = corner[j].vert, &b = corner[(j + 1) % piece.vertCount].vert;
                        twice += static_cast<double>(a.x) * b.y - static_cast<double>(b.x) * a.y;
                    }
                    if (std::fabs(twice) < 1 || !def.material)
                    {
                        odd++;
                        continue;
                    }
                    const float unit = static_cast<float>(std::sqrt(std::fabs(piece.areaX2 / twice)));
                    least = std::min(least, unit);
                    most = std::max(most, unit);
                    const float at[3]{piece.frame.origin[0], piece.frame.origin[1], piece.frame.origin[2]};
                    if (!p.seen.Has(at[0], at[1]) || (std::fabs(at[0] - p.act[0] + p.move[0]) > 9000 || std::fabs(at[1] - p.act[1] + p.move[1]) > 9000))
                        continue;
                    const auto* q = piece.frame.quat;
                    const auto turn = [&](const float x, const float y, const float z, float (&o)[3])
                    {
                        const float ux = q[1] * z - q[2] * y + q[3] * x, uy = q[2] * x - q[0] * z + q[3] * y, uz = q[0] * y - q[1] * x + q[3] * z;
                        o[0] = x + 2 * (q[1] * uz - q[2] * uy);
                        o[1] = y + 2 * (q[2] * ux - q[0] * uz);
                        o[2] = z + 2 * (q[0] * uy - q[1] * ux);
                    };
                    float normal[3], side[3];
                    turn(0, 0, 1, normal);
                    turn(1, 0, 0, side);
                    auto& sheet = sheets[{def.material, static_cast<int>(std::floor(at[0] / 2048)) * 1000 + static_cast<int>(std::floor(at[1] / 2048))}];
                    if (sheet.first.size() > 50000)
                        continue;
                    const auto first_ = static_cast<unsigned short>(sheet.first.size());
                    std::vector<std::array<float, 3>> ring;
                    for (int j = 0; j < piece.vertCount; j++)
                    {
                        const float x = static_cast<float>(corner[j].vert.x) * unit, y = static_cast<float>(corner[j].vert.y) * unit;
                        float o[3];
                        turn(x, y, 0, o);
                        GfxWorldVertex v{};
                        for (int a = 0; a < 3; a++)
                            v.xyz[a] = o[a] + at[a];
                        v.binormalSign = 1;
                        v.color = def.color;
                        v.color.array[3] = 70; // (under the lights of a show glass is seen through all the more)
                        for (int a = 0; a < 2; a++)
                            v.texCoord[a] = piece.texCoordOrigin[a] + def.texVecs[a][0] * x + def.texVecs[a][1] * y;
                        v.lmapCoord[0] = .5f;
                        v.normal = Packed(normal);
                        v.tangent = Packed(side);
                        ring.push_back({v.xyz[0], v.xyz[1], v.xyz[2]});
                        sheet.first.push_back(v);
                    }
                    for (int j = 1; j + 1 < piece.vertCount; j++)
                    {
                        for (const int i : {0, j, j + 1})
                            sheet.second.push_back(static_cast<unsigned short>(first_ + i));
                        p.panes.push_back({ring[0], ring[j], ring[j + 1]});
                    }
                    made++;
                }
                std::map<std::string, unsigned> of;
                for (auto& [what, sheet] : sheets)
                {
                    auto* material = lay(what.first, what.second, sheet.first, sheet.second);
                    of[Clean(what.first->info.name) + (material ? "" : " (left out: " + Clean(what.first->techniqueSet ? what.first->techniqueSet->name : "nothing") + ")")] += static_cast<unsigned>(sheet.second.size() / 3);
                }
                std::string said;
                for (const auto& [name, n] : of)
                    said += std::format(" {}x {}", n, name);
                con::info("  windows: {} of {} panes, {} odd, {} of {} numbers read, unit {:.4f} to {:.4f}:{}", made, glass.initPieceCount, odd, geo, glass.initGeoDataCount, least, most, said);
            }
            for (size_t n = 0; n < p.backs.size(); n++)
            {
                const auto& b = p.backs[n];
                const auto& f = g.dpvs.surfaces[b.surface];
                auto* material = m_look->Of(f.material, true, context);
                if (!material)
                    continue;
                const GfxWorldVertex* v[3];
                for (int j = 0; j < 3; j++)
                    v[j] = &g.draw.vd.vertices[f.tris.firstVertex + g.draw.indices[f.tris.baseIndex + b.triangle * 3 + j]];
                // its picture, as it lies on that other side: along the wall, and up
                const float nx = Unpacked(v[0]->normal, 0), ny = Unpacked(v[0]->normal, 1), nl = std::max(.01f, std::hypot(nx, ny)), ax = -ny / nl, ay = nx / nl;
                float s[3], z[3];
                for (int j = 0; j < 3; j++)
                {
                    s[j] = (v[j]->xyz[0] - v[0]->xyz[0]) * ax + (v[j]->xyz[1] - v[0]->xyz[1]) * ay;
                    z[j] = v[j]->xyz[2] - v[0]->xyz[2];
                }
                const float d = s[1] * z[2] - s[2] * z[1];
                if (std::fabs(d) < 1)
                    continue;
                const float along = std::hypot(b.b[0] - b.a[0], b.b[1] - b.a[1]), wx = (b.b[0] - b.a[0]) / along, wy = (b.b[1] - b.a[1]) / along;
                const float out[3]{wy, -wx, 0}, side[3]{wx, wy, 0};
                std::vector<GfxWorldVertex> corners;
                for (int j = 0; j < 4; j++)
                {
                    auto o = *v[0];
                    const float at = j == 1 || j == 2 ? along : 0, high = j > 1 ? b.to : b.from;
                    o.xyz[0] = b.a[0] + wx * at;
                    o.xyz[1] = b.a[1] + wy * at;
                    o.xyz[2] = high;
                    const float ps = at, pz = high - v[0]->xyz[2], a = (ps * z[2] - s[2] * pz) / d, c = (s[1] * pz - ps * z[1]) / d;
                    for (int i = 0; i < 2; i++)
                    {
                        o.texCoord[i] = v[0]->texCoord[i] + a * (v[1]->texCoord[i] - v[0]->texCoord[i]) + c * (v[2]->texCoord[i] - v[0]->texCoord[i]);
                        o.lmapCoord[i] = (v[0]->lmapCoord[i] + v[1]->lmapCoord[i] + v[2]->lmapCoord[i]) / 3;
                    }
                    o.normal = Packed(out);
                    o.tangent = Packed(side);
                    corners.push_back(o);
                }
                std::vector<unsigned short> list{0, 1, 2, 0, 2, 3};
                GfxWorld little{};
                little.draw.vd.vertices = corners.data();
                little.draw.indices = list.data();
                auto s_ = f;
                s_.tris.firstVertex = 0;
                s_.tris.baseIndex = 0;
                s_.tris.vertexCount = 4;
                s_.tris.triCount = 2;
                auto laf = f.laf;
                laf.fields.lightmapIndex = static_cast<unsigned char>(laf.fields.lightmapIndex + firstLightmap[k]);
                laf.fields.reflectionProbeIndex = static_cast<unsigned char>(laf.fields.reflectionProbeIndex + firstProbe[k]);
                laf.fields.primaryLightIndex = p.lightOf[laf.fields.primaryLightIndex];
                Bounds box;
                for (int a = 0; a < 2; a++)
                {
                    box.midPoint.v[a] = (b.a[a] + b.b[a]) / 2;
                    box.halfSize.v[a] = std::fabs(b.a[a] - b.b[a]) / 2 + 1;
                }
                box.midPoint.v[2] = (b.from + b.to) / 2;
                box.halfSize.v[2] = (b.to - b.from) / 2;
                Key key{0, f.material->info.sortKey, Clean(f.material->info.name), laf.packed, firstCell[k], 9500 + static_cast<int>(n), static_cast<int>(k), 0};
                Pieces(p, little, s_, midpoints, [&](const std::vector<std::pair<unsigned long long, GfxWorldVertex>>& pieces)
                    {
                        auto& to = groups[key];
                        to.material = material;
                        to.laf = laf;
                        to.cell = firstCell[k];
                        to.staged = true;
                        for (const auto& [id, x] : pieces)
                        {
                            const auto [at, fresh] = to.known.try_emplace(id, static_cast<unsigned short>(to.v.size()));
                            if (fresh)
                                to.v.push_back(x);
                            to.i.push_back(at->second);
                        }
                        Grow(to.bounds, Moved(box, p.move), to.any);
                        if (to.from.empty())
                            to.from.emplace_back(static_cast<int>(k), static_cast<int>(b.surface));
                    });
            }
            if (like < 0 || p.streets.empty())
                continue;
            const auto from = static_cast<unsigned>(like) >> 12, triangle = static_cast<unsigned>(like) & 4095;
            const auto& f = g.dpvs.surfaces[from];
            const GfxWorldVertex* v[3];
            for (int j = 0; j < 3; j++)
                v[j] = &g.draw.vd.vertices[f.tris.firstVertex + g.draw.indices[f.tris.baseIndex + triangle * 3 + j]];
            const float ux = v[1]->xyz[0] - v[0]->xyz[0], uy = v[1]->xyz[1] - v[0]->xyz[1], wx = v[2]->xyz[0] - v[0]->xyz[0], wy = v[2]->xyz[1] - v[0]->xyz[1], d = ux * wy - uy * wx;
            const auto corner = [&](const float x, const float y, const float z)
            {
                auto o = *v[0]; // its picture goes on where it is, the light on it is that of its middle
                const float px = x - v[0]->xyz[0], py = y - v[0]->xyz[1], a = (px * wy - wx * py) / d, b = (ux * py - px * uy) / d;
                o.xyz[0] = x;
                o.xyz[1] = y;
                o.xyz[2] = z;
                for (int i = 0; i < 2; i++)
                {
                    o.texCoord[i] = v[0]->texCoord[i] + a * (v[1]->texCoord[i] - v[0]->texCoord[i]) + b * (v[2]->texCoord[i] - v[0]->texCoord[i]);
                    o.lmapCoord[i] = (v[0]->lmapCoord[i] + v[1]->lmapCoord[i] + v[2]->lmapCoord[i]) / 3;
                }
                return o;
            };
            auto* material = m_look->Of(f.material, true, context);
            if (!material)
                continue;
            auto laf = f.laf;
            laf.fields.lightmapIndex = static_cast<unsigned char>(laf.fields.lightmapIndex + firstLightmap[k]);
            laf.fields.reflectionProbeIndex = static_cast<unsigned char>(laf.fields.reflectionProbeIndex + firstProbe[k]);
            laf.fields.primaryLightIndex = p.lightOf[laf.fields.primaryLightIndex];
            for (size_t first_ = 0; first_ < p.streets.size(); first_ += 500)
            {
                std::vector<GfxWorldVertex> corners;
                std::vector<unsigned short> list;
                Bounds box{};
                bool any = false;
                for (auto n = first_; n < std::min(p.streets.size(), first_ + 500); n++)
                {
                    const auto& r = p.streets[n];
                    const auto c = static_cast<unsigned short>(corners.size());
                    corners.push_back(corner(r[0], r[1], r[4]));
                    corners.push_back(corner(r[2], r[1], r[4]));
                    corners.push_back(corner(r[2], r[3], r[4]));
                    corners.push_back(corner(r[0], r[3], r[4]));
                    for (const int i : {0, 1, 2, 0, 2, 3})
                        list.push_back(static_cast<unsigned short>(c + i));
                    Bounds one;
                    one.midPoint.x = (r[0] + r[2]) / 2;
                    one.midPoint.y = (r[1] + r[3]) / 2;
                    one.midPoint.z = r[4];
                    one.halfSize.x = (r[2] - r[0]) / 2;
                    one.halfSize.y = (r[3] - r[1]) / 2;
                    one.halfSize.z = 1;
                    Grow(box, one, any);
                }
                GfxWorld little{};
                little.draw.vd.vertices = corners.data();
                little.draw.indices = list.data();
                auto s = f;
                s.tris.firstVertex = 0;
                s.tris.baseIndex = 0;
                s.tris.vertexCount = static_cast<unsigned short>(corners.size());
                s.tris.triCount = static_cast<unsigned short>(list.size() / 3);
                Key key{0, f.material->info.sortKey, Clean(f.material->info.name), laf.packed, firstCell[k], 9000 + static_cast<int>(first_ / 500), static_cast<int>(k), 0};
                Pieces(p, little, s, midpoints, [&](const std::vector<std::pair<unsigned long long, GfxWorldVertex>>& pieces)
                    {
                        while (groups.contains(key) && (groups[key].v.size() + pieces.size() > 65000 || groups[key].i.size() + pieces.size() > 190000))
                            std::get<7>(key)++;
                        auto& to = groups[key];
                        to.material = material;
                        to.laf = laf;
                        to.cell = firstCell[k];
                        to.staged = true;
                        for (const auto& [id, x] : pieces)
                        {
                            const auto [at, fresh] = to.known.try_emplace(id, static_cast<unsigned short>(to.v.size()));
                            if (fresh)
                                to.v.push_back(x);
                            to.i.push_back(at->second);
                        }
                        Grow(to.bounds, Moved(box, p.move), to.any);
                        if (to.from.empty())
                            to.from.emplace_back(static_cast<int>(k), static_cast<int>(from));
                    });
            }
        }

        {
            std::vector<unsigned> each(m_parts.size());
            for (const auto& [key, a] : groups)
                each[a.from[0].first]++;
            std::string said;
            for (size_t k = 0; k < each.size(); k++)
                said += std::format(" {}", each[k]);
            con::info("  surfaces from each part:{}", said);
        }
        std::vector<GfxSurface> surfaces;
        std::vector<GfxSurfaceBounds> surfaceBounds;
        std::vector<int> stagedPart;
        std::vector<GfxWorldVertex> vertices;
        std::vector<unsigned short> indices;
        std::vector<std::vector<int>> cellSurfaces(cellCount), cellModels(cellCount);
        // Neighbours in the list share a window of up to 65535 vertices, as they do in the game's own maps: that is what lets it draw them in one go
        size_t window = ~size_t{0}, windowSurface = 0;
        const auto put = [&](GfxSurface f, const std::vector<GfxWorldVertex>& v, const std::vector<unsigned short>& i)
        {
            if (window == ~size_t{0} || vertices.size() - window + v.size() > 65535)
            {
                window = vertices.size();
                windowSurface = surfaces.size();
            }
            const auto shift = static_cast<unsigned>(vertices.size() - window);
            f.tris.firstVertex = static_cast<unsigned>(window);
            f.tris.triCount = static_cast<unsigned short>(i.size() / 3);
            f.tris.baseIndex = static_cast<unsigned>(indices.size());
            vertices.insert(vertices.end(), v.begin(), v.end());
            for (const auto x : i)
                indices.push_back(static_cast<unsigned short>(x + shift));
            surfaces.push_back(f);
            for (auto s = windowSurface; s < surfaces.size(); s++)
                surfaces[s].tris.vertexCount = static_cast<unsigned short>(vertices.size() - window);
        };
        unsigned ends[4]{};
        for (auto& [key, a] : groups)
        {
            const auto n = static_cast<int>(surfaces.size());
            GfxSurface f{};
            f.material = a.material;
            f.laf = a.laf;
            put(f, a.v, a.i);
            if (a.staged)
                a.bounds = Reach(m_parts[a.from[0].first], a.bounds);
            surfaceBounds.push_back({a.bounds});
            stagedPart.push_back(a.staged ? a.from[0].first : -1);
            cellSurfaces[a.cell].push_back(n);
            for (const auto& [part, old] : a.from)
                m_parts[part].newSurface[old] = n;
            for (int r = std::get<0>(key); r < 4; r++)
                ends[r] = static_cast<unsigned>(surfaces.size());
        }
        const auto stationary = static_cast<unsigned>(surfaces.size());
        window = ~size_t{0};

        // the first part's brush models keep their numbers
        std::vector<GfxBrushModel> models(first.models, first.models + first.modelCount);
        for (int m = 1; m < first.modelCount; m++)
        {
            auto& model = models[m];
            if (!model.surfaceCount)
                continue;
            const auto start = model.startSurfIndex;
            model.startSurfIndex = static_cast<unsigned short>(surfaces.size());
            for (int i = 0; i < model.surfaceCount; i++)
            {
                auto f = first.dpvs.surfaces[start + i];
                f.material = Ask<AssetMaterial>(f.material->info.name, context, m_materials);
                f.laf.fields.primaryLightIndex = m_parts[0].lightOf[f.laf.fields.primaryLightIndex];
                std::unordered_map<unsigned, unsigned short> known;
                std::vector<GfxWorldVertex> v;
                std::vector<unsigned short> list;
                for (int n = 0; n < f.tris.triCount * 3; n++)
                {
                    const unsigned x = first.draw.indices[f.tris.baseIndex + n];
                    const auto [found, fresh] = known.try_emplace(x, static_cast<unsigned short>(v.size()));
                    if (fresh)
                        v.push_back(first.draw.vd.vertices[f.tris.firstVertex + x]);
                    list.push_back(found->second);
                }
                put(f, v, list);
                surfaceBounds.push_back(first.dpvs.surfacesBounds[start + i]);
            }
        }

        // things standing about
        std::vector<GfxStaticModelInst> insts;
        std::vector<GfxStaticModelDrawInst> placed;
        std::vector<std::string> plainName;
        std::vector<int> placedPart;
        unsigned allPlaced = 0;
        for (size_t k = 0; k < m_parts.size(); k++)
        {
            auto& p = m_parts[k];
            const auto& s = p.g->dpvs;
            allPlaced += s.smodelCount;
            p.newPlaced.assign(s.smodelCount, -1);
            const float mx = (p.solid.x0 + p.solid.x1) / 2, my = (p.solid.y0 + p.solid.y1) / 2;
            for (auto i = 0u; i < s.smodelCount; i++)
            {
                auto d = s.smodelDrawInsts[i];
                if (!d.model || !p.seen.Touches(s.smodelInsts[i].bounds))
                    continue;
                const auto& box = s.smodelInsts[i].bounds;
                const float dx = std::max(0.0f, std::fabs(box.midPoint.x - mx) - box.halfSize.x), dy = std::max(0.0f, std::fabs(box.midPoint.y - my) - box.halfSize.y), far = std::sqrt(dx * dx + dy * dy);
                const float wide = 2 * std::sqrt(box.halfSize.x * box.halfSize.x + box.halfSize.y * box.halfSize.y + box.halfSize.z * box.halfSize.z);
                if (p.dropPlaced.contains(static_cast<int>(i)) || p.Omits(box) || Named(Clean(d.model->name), p.dropModels) || p.Bare(Clean(d.model->name), d.placement.origin) || (p.props < 1e8f && ((far > p.props && wide < 236) || wide < far * 0.012f))) // six metres; and nothing too small to be made out from the middle
                {
                    p.gone.insert(Clean(d.model->name) + std::format("@{:.0f},{:.0f},{:.0f}", d.placement.origin[0], d.placement.origin[1], d.placement.origin[2]));
                    continue;
                }
                const auto plain = Clean(d.model->name);
                d.model = m_look ? m_look->Of(d.model, *p.zone, context) : Ask<AssetXModel>(d.model->name, context, m_models);
                if (!d.model)
                    continue;
                for (int a = 0; a < 3; a++)
                    d.placement.origin[a] += p.move[a];
                d.reflectionProbeIndex = static_cast<unsigned char>(d.reflectionProbeIndex + firstProbe[k]);
                d.primaryLightIndex = p.lightOf[d.primaryLightIndex];
                if (p.night)
                    p.Dim(reinterpret_cast<unsigned char*>(&d.groundLighting));
                auto inst = s.smodelInsts[i];
                inst.bounds = Moved(inst.bounds, p.move);
                for (int a = 0; a < 3; a++)
                    inst.lightingOrigin[a] += p.move[a];
                p.newPlaced[i] = static_cast<int>(placed.size());
                placed.push_back(d);
                insts.push_back(inst);
                plainName.push_back(plain);
                placedPart.push_back(static_cast<int>(k));
            }
            for (int c = 0; c < p.g->dpvsPlanes.cellCount; c++)
                if (p.g->aabbTreeCounts[c])
                {
                    const auto& root = p.g->aabbTrees[c].aabbTree[0];
                    for (int i = 0; i < root.smodelIndexCount; i++)
                        if (const auto n = p.newPlaced[root.smodelIndexes[i]]; n >= 0)
                            cellModels[firstCell[k] + p.Cell(c)].push_back(n);
                }
            unsigned brought = 0;
            for (const auto& b : p.bring)
            {
                const Part* from = nullptr;
                const auto* like = Like(b.model, from);
                if (!like)
                {
                    con::warn("  nothing is called {} in these maps", b.model);
                    continue;
                }
                auto d = *like;
                const auto room = Room(b, *like->model);
                d.model = m_look ? m_look->Of(like->model, *from->zone, context) : Ask<AssetXModel>(like->model->name, context, m_models);
                if (!d.model)
                    continue;
                int beside = -1; // it is lit like what stands nearest to it
                float least = 1e30f;
                for (size_t n = 0; n < placed.size(); n++)
                    if (placedPart[n] == static_cast<int>(k))
                        if (const float x = placed[n].placement.origin[0] - b.at[0], y = placed[n].placement.origin[1] - b.at[1], z = placed[n].placement.origin[2] - b.at[2]; x * x + y * y + z * z < least)
                        {
                            least = x * x + y * y + z * z;
                            beside = static_cast<int>(n);
                        }
                if (beside >= 0)
                {
                    d.reflectionProbeIndex = placed[beside].reflectionProbeIndex;
                    d.primaryLightIndex = placed[beside].primaryLightIndex;
                    d.groundLighting = placed[beside].groundLighting;
                }
                const float a = b.yaw * 0.0174532925f, co = std::cos(a), si = std::sin(a);
                const float axis[3][3]{{co, si, 0}, {-si, co, 0}, {0, 0, 1}};
                std::memcpy(d.placement.axis, axis, sizeof(axis));
                std::memcpy(d.placement.origin, b.at, sizeof(b.at));
                d.placement.scale = b.scale;
                d.cullDist = std::max<unsigned short>(d.cullDist, 4000);
                GfxStaticModelInst inst{};
                inst.bounds = room;
                inst.lightingOrigin[0] = room.midPoint.v[0];
                inst.lightingOrigin[1] = room.midPoint.v[1];
                inst.lightingOrigin[2] = room.midPoint.v[2] + room.halfSize.v[2] * .5f;
                cellModels[firstCell[k] + p.Cell(0)].push_back(static_cast<int>(placed.size()));
                placed.push_back(d);
                insts.push_back(inst);
                plainName.push_back(b.model);
                placedPart.push_back(static_cast<int>(k));
                brought++;
            }
            if (!p.bring.empty())
                con::info("  brought: {} of {} things", brought, p.bring.size());
            if (p.open) // (a model reaches into several cells, and is one here)
            {
                auto& all = cellModels[firstCell[k]];
                std::ranges::sort(all);
                all.erase(std::unique(all.begin(), all.end()), all.end());
            }
        }
        // The props of a part that leaves stand in the next one once more, exactly where they are seen from there: a place each, and no corner of their own. They are out of sight
        // (seen from one unit away) until the event's plugin says otherwise. The shader knows them by their size: everybody's is a whole number of 256ths, theirs lies half a step beside it.
        if (m_look)
        {
            const auto whole = [](const float s) { return std::max(1.0f, std::round(s * 256)) / 256; };
            const size_t own = placed.size();
            for (size_t n = 0; n < own; n++)
                placed[n].placement.scale = whole(placed[n].placement.scale);
            unsigned again = 0;
            for (size_t n = 0; n < own; n++)
            {
                const auto& from = m_parts[placedPart[n]];
                if (from.next < 0 || from.next >= static_cast<int>(m_parts.size()) || from.stays)
                    continue;
                const auto& to = m_parts[from.next];
                auto d = placed[n];
                auto i = insts[n];
                const float size = std::max({i.bounds.halfSize.x, i.bounds.halfSize.y, i.bounds.halfSize.z}), x = i.bounds.midPoint.x - from.act[0], y = i.bounds.midPoint.y - from.act[1];
                if (size < std::max(16.0f, std::sqrt(x * x + y * y) * .008f)) // (a pebble far away)
                    continue;
                const float turn = from.way * to.way;
                const auto over = [&](float& a, float& b, float& c)
                {
                    a = to.act[0] + turn * (a - from.act[0]);
                    b = to.act[1] + turn * (b - from.act[1]);
                    c = to.act[2] + (c - from.act[2]);
                };
                over(d.placement.origin[0], d.placement.origin[1], d.placement.origin[2]);
                over(i.bounds.midPoint.x, i.bounds.midPoint.y, i.bounds.midPoint.z);
                over(i.lightingOrigin[0], i.lightingOrigin[1], i.lightingOrigin[2]);
                for (int c = 0; c < 3; c++)
                    for (int a = 0; a < 2; a++)
                        d.placement.axis[c][a] *= turn;
                d.placement.scale += .5f / 256;
                d.cullDist = 1;
                cellModels[firstCell[from.next]].push_back(static_cast<int>(placed.size()));
                placed.push_back(d);
                insts.push_back(i);
                plainName.push_back(plainName[n]);
                placedPart.push_back(-1);
                again++;
            }
            con::info("  props that stand in the next part once more: {}", again);
        }
        // every part once more, as something that can be put down anywhere: the city that is leaving stands where the next one is while it comes apart
        std::vector<GfxBrushModel> ghosts;
        const auto p_stays = [&](const int k) { return m_parts[k].stays; };
        for (int k = 0; m_look && k < static_cast<int>(m_parts.size()); k++)
        {
            GfxBrushModel ghost;
            std::memset(static_cast<void*>(&ghost), 0, sizeof(ghost));
            ghost.startSurfIndex = static_cast<unsigned short>(surfaces.size());
            bool any = false;
            std::vector<unsigned> mine;
            for (unsigned n = 0; n < stationary; n++)
            {
                const auto& b = surfaceBounds[n].bounds;
                const float x = std::max(0.0f, std::fabs(b.midPoint.x - m_parts[k].act[0]) - b.halfSize.x), y = std::max(0.0f, std::fabs(b.midPoint.y - m_parts[k].act[1]) - b.halfSize.y);
                if (stagedPart[n] != k || p_stays(k) || x * x + y * y > (m_parts[k].next < 0 ? 14000.0f * 14000.0f : 30000.0f * 30000.0f)) // (the hills behind it are the same corners once more)
                    continue;
                mine.push_back(n);
                Grow(ghost.bounds, b, any);
            }
            // The engine keeps a list of all the surfaces of a thing that moves, and has room for some eight thousand in a whole picture, whatever moves in it: a city as it is cut up for
            // standing about does not fit beside a full stage, and then is not drawn at all. So what is of one material and lit alike becomes one surface, as far as its numbers reach.
            // (What our shaders draw with is the picture and the baked light. Which lamp and which reflection of the game's a surface had does not matter to them.)
            const auto lit = [&](const unsigned n)
            {
                auto laf = surfaces[n].laf;
                laf.fields.reflectionProbeIndex = 0;
                laf.fields.primaryLightIndex = 0;
                return laf;
            };
            std::ranges::sort(mine, [&](const unsigned a, const unsigned b)
            {
                const auto name = std::string_view(surfaces[a].material->info.name).compare(surfaces[b].material->info.name); // (by its name: the files must come out the same on every PC)
                return name ? name < 0 : std::make_tuple(lit(a).packed, surfaces[a].tris.firstVertex, a) < std::make_tuple(lit(b).packed, surfaces[b].tris.firstVertex, b);
            });
            for (size_t at = 0; at < mine.size();)
            {
                auto f = surfaces[mine[at]];
                f.laf = lit(mine[at]);
                Bounds all = surfaceBounds[mine[at]].bounds;
                bool some = true;
                size_t triangles = f.tris.triCount, end = f.tris.firstVertex + f.tris.vertexCount;
                auto to = at + 1;
                for (; to < mine.size(); to++)
                {
                    const auto& o = surfaces[mine[to]];
                    const auto until = std::max<size_t>(end, o.tris.firstVertex + o.tris.vertexCount);
                    if (o.material != f.material || lit(mine[to]).packed != f.laf.packed || until - f.tris.firstVertex > 65535 || triangles + o.tris.triCount > 65535)
                        break;
                    end = until;
                    triangles += o.tris.triCount;
                    Grow(all, surfaceBounds[mine[to]].bounds, some);
                }
                if (to > at + 1)
                {
                    const auto base = static_cast<unsigned>(indices.size());
                    for (auto x = at; x < to; x++)
                    {
                        const auto t = surfaces[mine[x]].tris;
                        for (unsigned i = 0; i < t.triCount * 3u; i++)
                        {
                            const auto corner = static_cast<unsigned short>(indices[t.baseIndex + i] + (t.firstVertex - f.tris.firstVertex));
                            indices.push_back(corner);
                        }
                    }
                    f.tris.baseIndex = base;
                    f.tris.triCount = static_cast<unsigned short>(triangles);
                    f.tris.vertexCount = static_cast<unsigned short>(end - f.tris.firstVertex);
                }
                surfaces.push_back(f);
                surfaceBounds.push_back({all});
                at = to;
            }
            con::info("  part {} leaves: {} surfaces in {}", k, mine.size(), surfaces.size() - ghost.startSurfIndex);
            // and its larger props, which are the map's own while the city leaves: each turns over as one piece
            std::map<std::string, Group> props;
            for (size_t n = 0; n < placed.size() && !m_parts[k].stays && m_parts[k].next < 0; n++)
            {
                const auto& d = placed[n];
                const auto& b = insts[n].bounds;
                const float x = b.midPoint.x - m_parts[k].act[0], y = b.midPoint.y - m_parts[k].act[1], size = std::max({b.halfSize.x, b.halfSize.y, b.halfSize.z}), far = std::sqrt(x * x + y * y);
                if (far > 14000 || size < std::max(90.0f, far * .03f))
                    continue;
                const auto* model = GlobalAssetPool<XModel>::GetAssetByName(plainName[n]);
                const auto simple = model ? std::min<int>(2, std::max<int>(0, model->Asset()->numLods - 1)) : 0; // (it flies by)
                if (!model || !model->Asset()->lodInfo[simple].modelSurfs || !model->Asset()->materialHandles)
                    continue;
                const auto& m = *model->Asset();
                const auto& lod = m.lodInfo[simple];
                const auto* surfs = lod.modelSurfs->surfs;
                if (!surfs)
                    if (const auto* real = GlobalAssetPool<XModelSurfs>::GetAssetByName(Clean(lod.modelSurfs->name)))
                        surfs = real->Asset()->surfs;
                float middle[3]{b.midPoint.x, b.midPoint.y, b.midPoint.z}, mid[3];
                m_parts[k].Show(middle, mid);
                for (auto& v : mid)
                    v = (std::floor(v / 8) + .5f) * 8;
                for (int s = 0; surfs && s < lod.numsurfs; s++)
                {
                    const Material* material = m.materialHandles[lod.surfIndex + s];
                    if (!material || !surfs[s].verts0 || !surfs[s].triIndices || staged::Look::Nothing(material))
                        continue;
                    auto* own = m_look->Of(material, true, context, true);
                    if (!own)
                        continue;
                    auto key = Clean(material->info.name);
                    while (props.contains(key) && (props[key].v.size() + surfs[s].vertCount > 65000 || props[key].i.size() / 3 + surfs[s].triCount > 65000))
                        key += "+";
                    auto& to = props[key];
                    to.material = own;
                    to.laf.fields.lightmapIndex = 31;
                    to.laf.fields.reflectionProbeIndex = d.reflectionProbeIndex;
                    to.laf.fields.primaryLightIndex = 0;
                    const auto first_ = to.v.size();
                    for (int v = 0; v < surfs[s].vertCount; v++)
                    {
                        const auto& q = surfs[s].verts0[v];
                        GfxWorldVertex o{};
                        float nn[3]{}, tt[3]{}, at[3];
                        for (int a = 0; a < 3; a++)
                        {
                            o.xyz[a] = d.placement.origin[a];
                            for (int c = 0; c < 3; c++)
                            {
                                o.xyz[a] += d.placement.axis[c][a] * q.xyz.v[c] * d.placement.scale;
                                nn[a] += d.placement.axis[c][a] * Unpacked(q.normal, c);
                                tt[a] += d.placement.axis[c][a] * Unpacked(q.tangent, c);
                            }
                        }
                        m_parts[k].Show(o.xyz, at);
                        o.binormalSign = staged::Look::Corner(q.binormalSign, at, mid, 4);
                        o.color = q.color;
                        o.texCoord[0] = Half(static_cast<unsigned short>(q.texCoord.packed >> 16));
                        o.texCoord[1] = Half(static_cast<unsigned short>(q.texCoord.packed));
                        o.lmapCoord[0] = .5f;
                        o.normal = Packed(nn);
                        o.tangent = Packed(tt);
                        to.v.push_back(o);
                    }
                    for (int t = 0; t < surfs[s].triCount * 3; t++)
                        to.i.push_back(static_cast<unsigned short>(first_ + reinterpret_cast<const unsigned short*>(surfs[s].triIndices)[t]));
                    Grow(to.bounds, b, to.any);
                }
            }
            window = ~size_t{0};
            size_t corners = 0;
            for (const auto& [key, a] : props)
            {
                GfxSurface f{};
                f.material = a.material;
                f.laf = a.laf;
                put(f, a.v, a.i);
                surfaceBounds.push_back({a.bounds});
                Grow(ghost.bounds, a.bounds, any);
                corners += a.v.size();
            }
            con::info("  its props: {} surfaces, {} corners", props.size(), corners);
            ghost.surfaceCount = ghost.surfaceCountNoDecal = static_cast<unsigned short>(surfaces.size() - ghost.startSurfIndex);
            ghost.writable.bounds = ghost.bounds;
            ghost.radius = std::sqrt(ghost.bounds.halfSize.x * ghost.bounds.halfSize.x + ghost.bounds.halfSize.y * ghost.bounds.halfSize.y + ghost.bounds.halfSize.z * ghost.bounds.halfSize.z);
            m_ghosts.push_back(ghost.bounds);
            ghosts.push_back(ghost);
            con::info("  part {} once more: {} surfaces", k, ghost.surfaceCount);
        }
        if (m_look)
            con::info("  staged: {} materials", m_look->Count());
        if (vertices.size() > 4300000)
            con::error("  {} corners: with the models' own that is more than a file's part for them can tell apart (256 MB)", vertices.size());
        if (surfaces.size() > 32767)
            con::error("  {} surfaces: the engine tells 32768 apart", surfaces.size());
        if (placed.size() > 65535)
            con::error("  {} models standing about: 65536 at most", placed.size());

        // which part a place is in, then that part's own tree of cells
        std::vector<cplane_s> planes;
        std::vector<unsigned short> nodes;
        std::vector<unsigned> firstPlane;
        for (const auto& p : m_parts)
        {
            firstPlane.push_back(static_cast<unsigned>(planes.size()));
            const auto cells = static_cast<unsigned>(p.g->dpvsPlanes.cellCount);
            // only those the tree of cells asks for
            std::unordered_set<unsigned> used;
            for (int i = 0; i < p.g->nodeCount && !p.open;)
            {
                if (p.g->dpvsPlanes.nodes[i] > cells)
                {
                    used.insert(p.g->dpvsPlanes.nodes[i] - cells - 1);
                    i += 2;
                }
                else
                    i++;
            }
            m_planeOf.emplace_back(p.g->planeCount, 0u);
            for (const auto n : used)
            {
                auto q = p.g->dpvsPlanes.planes[n];
                q.dist += q.normal[0] * p.move[0] + q.normal[1] * p.move[1] + q.normal[2] * p.move[2];
                m_planeOf.back()[n] = static_cast<unsigned>(planes.size());
                planes.push_back(q);
            }
        }
        const std::function<void(const Between&)> grow = [&](const Between& b)
        {
            if (b.part < 0)
            {
                cplane_s q{};
                q.normal[b.axis] = 1;
                q.dist = b.dist;
                q.type = static_cast<unsigned char>(b.axis);
                const auto at = nodes.size();
                nodes.push_back(static_cast<unsigned short>(planes.size() + cellCount + 1));
                nodes.push_back(0);
                planes.push_back(q);
                grow(*b.above);
                nodes[at + 1] = static_cast<unsigned short>(nodes.size() - at);
                grow(*b.below);
                return;
            }
            if (m_parts[b.part].open)
            {
                nodes.push_back(static_cast<unsigned short>(firstCell[b.part] + 1));
                return;
            }
            const auto& g = *m_parts[b.part].g;
            const auto cells = static_cast<unsigned>(g.dpvsPlanes.cellCount);
            for (int i = 0; i < g.nodeCount;)
            {
                const unsigned v = g.dpvsPlanes.nodes[i];
                if (v > cells)
                {
                    nodes.push_back(static_cast<unsigned short>(m_planeOf[b.part][v - cells - 1] + cellCount + 1));
                    nodes.push_back(g.dpvsPlanes.nodes[i + 1]);
                    i += 2;
                }
                else
                {
                    nodes.push_back(static_cast<unsigned short>(v ? v + firstCell[b.part] : 0));
                    i++;
                }
            }
        };
        grow(*m_between);
        if (planes.size() + cellCount + 1 > 65535 || nodes.size() > 65535)
            con::error("  {} planes, {} nodes: too many", planes.size(), nodes.size());

        // cells
        std::vector<GfxCell> cells;
        for (size_t k = 0; k < m_parts.size(); k++)
        {
            const auto& p = m_parts[k];
            if (p.open)
            {
                GfxCell one;
                std::memset(static_cast<void*>(&one), 0, sizeof(one));
                std::set<unsigned char> probesIn, refsIn;
                bool any = false;
                for (int c = 0; c < p.g->dpvsPlanes.cellCount; c++)
                {
                    const auto& cell = p.g->cells[c];
                    Grow(one.bounds, Moved(cell.bounds, p.move), any);
                    for (int i = 0; i < cell.reflectionProbeCount; i++)
                        probesIn.insert(static_cast<unsigned char>(cell.reflectionProbes[i] + firstProbe[k]));
                    for (int i = 0; i < cell.reflectionProbeReferenceCount; i++)
                        refsIn.insert(static_cast<unsigned char>(cell.reflectionProbeReferences[i] + firstRef[k]));
                }
                std::vector<unsigned char> list(probesIn.begin(), probesIn.end());
                one.reflectionProbeCount = static_cast<decltype(one.reflectionProbeCount)>(list.size());
                one.reflectionProbes = Keep(list);
                list.assign(refsIn.begin(), refsIn.end());
                one.reflectionProbeReferenceCount = static_cast<decltype(one.reflectionProbeReferenceCount)>(list.size());
                one.reflectionProbeReferences = Keep(list);
                cells.push_back(one);
                con::info("  open: {} cells of a part are one, {} probes", p.g->dpvsPlanes.cellCount, probesIn.size());
                continue;
            }
            for (int c = 0; c < p.g->dpvsPlanes.cellCount; c++)
            {
                auto cell = p.g->cells[c];
                cell.bounds = Moved(cell.bounds, p.move);
                std::vector<GfxPortal> portals(cell.portals, cell.portals + cell.portalCount);
                for (auto& q : portals)
                {
                    std::memset(static_cast<void*>(&q.writable), 0, sizeof(q.writable));
                    q.plane.coeffs[3] -= q.plane.coeffs[0] * p.move[0] + q.plane.coeffs[1] * p.move[1] + q.plane.coeffs[2] * p.move[2];
                    std::vector<vec3_t> v(q.vertices, q.vertices + q.vertexCount);
                    for (auto& x : v)
                        for (int a = 0; a < 3; a++)
                            x.v[a] += p.move[a];
                    q.vertices = Keep(v);
                    q.cellIndex = static_cast<unsigned short>(q.cellIndex + firstCell[k]);
                }
                cell.portals = Keep(portals);
                std::vector<unsigned char> list(cell.reflectionProbes, cell.reflectionProbes + cell.reflectionProbeCount);
                for (auto& v : list)
                    v = static_cast<unsigned char>(v + firstProbe[k]);
                cell.reflectionProbes = Keep(list);
                list.assign(cell.reflectionProbeReferences, cell.reflectionProbeReferences + cell.reflectionProbeReferenceCount);
                for (auto& v : list)
                    v = static_cast<unsigned char>(v + firstRef[k]);
                cell.reflectionProbeReferences = Keep(list);
                cells.push_back(cell);
            }
        }

        // in every cell, a tree over what is in it
        std::vector<unsigned short> sorted;
        std::vector<int> treeCounts;
        std::vector<GfxCellTree128> trees(cellCount);
        size_t treeTotal = 0;
        for (auto c = 0u; c < cellCount; c++)
        {
            struct Node
            {
                std::vector<int> s, m;
                int child = 0, children = 0;
            };
            std::vector<Node> n(1);
            n[0].s = cellSurfaces[c];
            n[0].m = cellModels[c];
            for (size_t i = 0; i < n.size(); i++)
            {
                if (n[i].s.size() <= 12 && n[i].m.size() <= 24)
                    continue;
                // halves of halves along the longer side
                std::vector<Node> parts(1);
                parts[0].s = n[i].s;
                parts[0].m = n[i].m;
                for (int pass = 0; pass < 2; pass++)
                {
                    std::vector<Node> next;
                    for (auto& q : parts)
                    {
                        std::vector<std::pair<float, int>> along[2];
                        const auto mid = [&](const int item)
                        {
                            return item >= 0 ? surfaceBounds[item].bounds.midPoint : insts[-1 - item].bounds.midPoint;
                        };
                        std::vector<int> all(q.s);
                        for (const auto m : q.m)
                            all.push_back(-1 - m);
                        if (all.size() < 8)
                        {
                            next.push_back(std::move(q));
                            continue;
                        }
                        float lo[2]{1e9f, 1e9f}, hi[2]{-1e9f, -1e9f};
                        for (const auto item : all)
                            for (int a = 0; a < 2; a++)
                            {
                                lo[a] = std::min(lo[a], mid(item).v[a]);
                                hi[a] = std::max(hi[a], mid(item).v[a]);
                            }
                        const int axis = hi[1] - lo[1] > hi[0] - lo[0];
                        std::ranges::stable_sort(all,
                                                 [&](const int a, const int b)
                                                 {
                                                     return mid(a).v[axis] < mid(b).v[axis];
                                                 });
                        Node half[2];
                        for (size_t x = 0; x < all.size(); x++)
                        {
                            auto& h = half[x >= all.size() / 2];
                            if (all[x] >= 0)
                                h.s.push_back(all[x]);
                            else
                                h.m.push_back(-1 - all[x]);
                        }
                        next.push_back(std::move(half[0]));
                        next.push_back(std::move(half[1]));
                    }
                    parts = std::move(next);
                }
                if (parts.size() < 2)
                    continue;
                n[i].child = static_cast<int>(n.size());
                n[i].children = static_cast<int>(parts.size());
                for (auto& q : parts)
                    n.push_back(std::move(q));
            }
            std::vector<GfxAabbTree> t(n.size());
            std::vector<unsigned short> modelList;
            std::vector<size_t> modelStart(n.size());
            const std::function<void(size_t)> order = [&](const size_t i)
            {
                std::memset(static_cast<void*>(&t[i]), 0, sizeof(GfxAabbTree));
                t[i].startSurfIndex = static_cast<unsigned short>(sorted.size());
                modelStart[i] = modelList.size();
                bool any = false;
                if (n[i].children)
                {
                    t[i].childCount = static_cast<unsigned short>(n[i].children);
                    t[i].childrenOffset = static_cast<int>((n[i].child - i) * sizeof(GfxAabbTree));
                    for (int q = 0; q < n[i].children; q++)
                    {
                        order(n[i].child + q);
                        Grow(t[i].bounds, t[n[i].child + q].bounds, any);
                    }
                }
                else
                {
                    std::ranges::sort(n[i].s);
                    for (const auto s : n[i].s)
                    {
                        sorted.push_back(static_cast<unsigned short>(s));
                        Grow(t[i].bounds, surfaceBounds[s].bounds, any);
                    }
                    for (const auto m : n[i].m)
                    {
                        modelList.push_back(static_cast<unsigned short>(m));
                        Grow(t[i].bounds, insts[m].bounds, any);
                    }
                }
                if (!any)
                    t[i].bounds = cells[c].bounds;
                t[i].surfaceCount = t[i].surfaceCountNoDecal = static_cast<unsigned short>(sorted.size() - t[i].startSurfIndex);
                t[i].startSurfIndexNoDecal = static_cast<unsigned short>(t[i].startSurfIndex + stationary);
                t[i].smodelIndexCount = static_cast<unsigned short>(modelList.size() - modelStart[i]);
            };
            order(0);
            auto* list = Keep(modelList);
            for (size_t i = 0; i < t.size(); i++)
                t[i].smodelIndexes = t[i].smodelIndexCount ? list + modelStart[i] : nullptr;
            treeCounts.push_back(static_cast<int>(t.size()));
            treeTotal += t.size();
            trees[c].aabbTree = Keep(t);
        }
        if (sorted.size() != stationary)
            con::error("  the trees hold {} of {} surfaces", sorted.size(), stationary);
        sorted.insert(sorted.end(), sorted.begin(), sorted.begin() + stationary);

        // shadows and the reach of lamps
        size_t grown = 0;
        std::vector<GfxShadowGeometry> shadows(m_lights.size());
        std::vector<GfxLightRegion> regions(m_lights.size());
        std::memset(static_cast<void*>(shadows.data()), 0, shadows.size() * sizeof(GfxShadowGeometry));
        std::memset(static_cast<void*>(regions.data()), 0, regions.size() * sizeof(GfxLightRegion));
        for (const auto& p : m_parts)
            for (auto i = 1u; i < p.g->primaryLightCount; i++)
            {
                const bool sun = i <= p.g->lastSunPrimaryLightIndex;
                if (!p.lightOf[i] || (sun && static_cast<int>(i) != p.sun))
                    continue;
                const auto& o = p.g->shadowGeom[i];
                std::vector<unsigned short> s, m;
                for (int n = 0; n < o.surfaceCount; n++)
                    if (const auto x = p.newSurface[o.sortedSurfIndex[n]]; x >= 0)
                        s.push_back(static_cast<unsigned short>(x));
                std::ranges::sort(s);
                s.erase(std::ranges::unique(s).begin(), s.end());
                for (int n = 0; n < o.smodelCount; n++)
                    if (const auto x = p.newPlaced[o.smodelIndex[n]]; x >= 0)
                        m.push_back(static_cast<unsigned short>(x));
                // The engine makes this list anew when it loads the map: every surface whose box is within the lamp's reach goes in, however many there are.
                // Joined surfaces have bigger boxes than what they were made of, so there has to be room for all that can come (its test is stricter still).
                if (const auto n = p.lightOf[i]; !sun)
                {
                    const auto& lamp = m_lights[n];
                    size_t room = 0;
                    for (auto x = 0u; x < stationary; x++)
                    {
                        const auto& b = surfaceBounds[x].bounds;
                        float far = 0;
                        for (int a = 0; a < 3; a++)
                        {
                            const float d = std::max(0.0f, std::fabs(b.midPoint.v[a] - lamp.origin[a]) - b.halfSize.v[a] - 4);
                            far += d * d;
                        }
                        room += far <= (lamp.radius + 4) * (lamp.radius + 4) || surfaces[x].laf.fields.primaryLightIndex == n;
                    }
                    if (room > 65535)
                        con::error("  lamp {} reaches {} surfaces", n, room);
                    grown += room > s.size() ? room - s.size() : 0;
                    s.resize(std::max(room, s.size()), 0);
                }
                auto& to = shadows[p.lightOf[i]];
                to.surfaceCount = static_cast<unsigned short>(s.size());
                to.smodelCount = static_cast<unsigned short>(m.size());
                to.sortedSurfIndex = Keep(s);
                to.smodelIndex = Keep(m);
                regions[p.lightOf[i]] = p.g->lightRegion[i]; // (measured from the lamp)
            }

        con::info("  lamps: room for {} more surfaces in their reach", grown);
        std::vector<GfxSky> skies;
        std::vector<GfxHeroOnlyLight> heroes;
        std::map<std::string, MaterialMemory> memory;
        for (const auto& p : m_parts)
        {
            for (int i = 0; i < p.g->skyCount; i++)
            {
                auto sky = p.g->skies[i];
                std::vector<int> s;
                for (int n = 0; n < sky.skySurfCount; n++)
                    if (const auto x = p.newSurface[p.g->dpvs.sortedSurfIndex[sky.skyStartSurfs[n]]]; x >= 0)
                    {
                        const auto at = std::ranges::find(sorted.begin(), sorted.begin() + stationary, static_cast<unsigned short>(x)) - sorted.begin();
                        if (std::ranges::find(s, static_cast<int>(at)) == s.end())
                            s.push_back(static_cast<int>(at));
                    }
                if (s.empty())
                    continue;
                sky.skySurfCount = static_cast<int>(s.size());
                sky.skyStartSurfs = Keep(s);
                if (p.sky >= 0)
                    sky.skyImage = m_parts[p.sky].g->skies[0].skyImage;
                if (sky.skyImage)
                    sky.skyImage = context.LoadDependency<AssetImage>(Clean(sky.skyImage->name))->Asset();
                skies.push_back(sky);
            }
            for (auto i = 0u; i < p.g->heroOnlyLightCount; i++)
            {
                auto h = p.g->heroOnlyLights[i];
                if (!p.solid.Has(h.origin[0], h.origin[1]))
                    continue;
                for (int a = 0; a < 3; a++)
                    h.origin[a] += p.move[a];
                heroes.push_back(h);
            }
            for (int i = 0; i < p.g->materialMemoryCount; i++)
                if (const auto n = Clean(p.g->materialMemory[i].material->info.name); m_materials.contains(n) && m_materials[n])
                {
                    auto& to = memory[n];
                    to.material = m_materials[n];
                    to.memory += p.g->materialMemory[i].memory;
                }
        }
        {
            std::string said;
            for (const auto& a : skies)
                said += std::format(" {}x {}", a.skySurfCount, surfaces[sorted[a.skyStartSurfs[0]]].material->info.name);
            con::info("  skies:{}", said);
        }
        std::vector<MaterialMemory> memories;
        for (const auto& [n, x] : memory)
            memories.push_back(x);
        if (w->sun.spriteMaterial)
            w->sun.spriteMaterial = Ask<AssetMaterial>(w->sun.spriteMaterial->info.name, context, m_materials);
        if (w->sun.flareMaterial)
            w->sun.flareMaterial = Ask<AssetMaterial>(w->sun.flareMaterial->info.name, context, m_materials);

        // and all of it into the map
        w->planeCount = static_cast<int>(planes.size());
        w->nodeCount = static_cast<int>(nodes.size());
        w->surfaceCount = static_cast<unsigned>(surfaces.size());
        w->skyCount = static_cast<int>(skies.size());
        w->skies = Keep(skies);
        w->dpvsPlanes.cellCount = static_cast<int>(cellCount);
        w->dpvsPlanes.planes = Keep(planes);
        w->dpvsPlanes.nodes = Keep(nodes);
        w->dpvsPlanes.sceneEntCellBits = Later<raw_uint>(cellCount * 0x200);
        w->aabbTreeCounts = Keep(treeCounts);
        w->aabbTrees = Keep(trees);
        w->cells = Keep(cells);
        auto& d = w->draw;
        d.reflectionProbeCount = static_cast<unsigned>(probes.size());
        d.reflectionProbes = Keep(probes);
        d.reflectionProbeOrigins = Keep(probeAt);
        d.reflectionProbeTextures = Later<GfxTexture>(probes.size());
        d.reflectionProbeReferenceCount = static_cast<unsigned>(refs.size());
        d.reflectionProbeReferenceOrigins = Keep(refAt);
        d.reflectionProbeReferences = Keep(refs);
        d.lightmapCount = static_cast<int>(lightmaps.size());
        d.lightmaps = Keep(lightmaps);
        d.lightmapPrimaryTextures = Later<GfxTexture>(lightmaps.size());
        d.lightmapSecondaryTextures = Later<GfxTexture>(lightmaps.size());
        d.vertexCount = static_cast<unsigned>(vertices.size());
        d.vd.vertices = Keep(vertices);
        d.vd.worldVb = nullptr;
        d.vld.layerVb = nullptr;
        d.indexCount = static_cast<unsigned>(indices.size());
        d.indices = Keep(indices);
        Grid(w->lightGrid);
        bool any = false;
        for (const auto& b : surfaceBounds)
            Grow(w->bounds, b.bounds, any);
        models[0].bounds = models[0].writable.bounds = w->bounds;
        models[0].radius = std::sqrt(w->bounds.halfSize.x * w->bounds.halfSize.x + w->bounds.halfSize.y * w->bounds.halfSize.y + w->bounds.halfSize.z * w->bounds.halfSize.z);
        models[0].startSurfIndex = 0;
        models[0].surfaceCount = models[0].surfaceCountNoDecal = static_cast<unsigned short>(stationary);
        for (size_t k = 0; k < m_parts.size(); k++) // (the ground of each part is only solid: Clip)
        {
            GfxBrushModel none;
            std::memset(static_cast<void*>(&none), 0, sizeof(none));
            models.push_back(none);
        }
        models.insert(models.end(), ghosts.begin(), ghosts.end());
        for (const auto& boxes : m_pads) // (nothing to see)
        {
            GfxBrushModel none;
            std::memset(static_cast<void*>(&none), 0, sizeof(none));
            bool some = false;
            for (const auto& b : boxes)
                Grow(none.bounds, b, some);
            none.writable.bounds = none.bounds;
            none.radius = std::hypot(std::fabs(none.bounds.midPoint.v[0]) + none.bounds.halfSize.v[0], std::fabs(none.bounds.midPoint.v[1]) + none.bounds.halfSize.v[1], std::fabs(none.bounds.midPoint.v[2]) + none.bounds.halfSize.v[2]);
            models.push_back(none);
        }
        w->modelCount = static_cast<int>(models.size());
        w->models = Keep(models);
        w->materialMemoryCount = static_cast<int>(memories.size());
        w->materialMemory = Keep(memories);
        const auto lamps = m_lights.size() - m_parts.size() - 1;
        w->cellCasterBits = Later<raw_uint>(cellCount * ((cellCount + 31) / 32));
        w->cellHasSunLitSurfsBits = Later<raw_uint>((cellCount + 31) / 32);
        w->sceneDynModel = nullptr;
        w->sceneDynBrush = nullptr;
        w->primaryLightEntityShadowVis = Later<raw_uint>(lamps * 0x2000);
        w->primaryLightDynEntShadowVis[0] = w->primaryLightDynEntShadowVis[1] = nullptr;
        w->nonSunPrimaryLightForModelDynEnt = nullptr;
        w->shadowGeom = Keep(shadows);
        w->lightRegion = Keep(regions);
        std::memset(static_cast<void*>(&w->dpvsDyn), 0, sizeof(w->dpvsDyn));
        w->heroOnlyLightCount = static_cast<unsigned>(heroes.size());
        w->heroOnlyLights = Keep(heroes);
        auto& s = w->dpvs;
        const auto words = [](const size_t n)
        {
            return static_cast<unsigned>((n + 127) / 128 * 4);
        };
        s.smodelCount = static_cast<unsigned>(placed.size());
        s.staticSurfaceCount = s.staticSurfaceCountNoDecal = stationary;
        s.litOpaqueSurfsBegin = 0;
        s.litOpaqueSurfsEnd = s.litTransSurfsBegin = ends[0];
        s.litTransSurfsEnd = s.shadowCasterSurfsBegin = std::max(ends[0], ends[1]);
        s.shadowCasterSurfsEnd = s.emissiveSurfsBegin = std::max(s.litTransSurfsEnd, ends[2]);
        s.emissiveSurfsEnd = std::max(s.shadowCasterSurfsEnd, ends[3]);
        s.smodelVisDataCount = words(placed.size());
        s.surfaceVisDataCount = words(stationary);
        for (int i = 0; i < 3; i++)
        {
            s.smodelVisData[i] = Later<raw_byte>(placed.size());
            s.surfaceVisData[i] = Later<raw_byte>(stationary);
        }
        s.sortedSurfIndex = Keep(sorted);
        s.smodelInsts = Keep(insts);
        s.surfaces = Keep(surfaces);
        s.surfacesBounds = Keep(surfaceBounds);
        s.smodelDrawInsts = Keep(placed);
        s.surfaceMaterials = Later<GfxDrawSurf>(surfaces.size());
        s.surfaceCastsSunShadow = Later<raw_uint128>(s.surfaceVisDataCount);
        if (dimmed)
            con::info("  night: {} baked pictures turned down", dimmed);
        con::info("  seen: {} surfaces of {} joined into {}, {} of {} models standing about, {} vertices, {} triangles, {} cells, {} trees, {} lights, {} materials", keptSurfaces, allSurfaces, surfaces.size(), placed.size(), allPlaced, vertices.size(), indices.size() / 3, cellCount, treeTotal, m_lights.size(), m_materials.size());

        // a place must find the same cell as in the map it came from
        unsigned same = 0, tried = 0;
        const auto find = [](const GfxWorld& g, const float* at)
        {
            const auto n = static_cast<unsigned>(g.dpvsPlanes.cellCount);
            const auto* q = g.dpvsPlanes.nodes;
            while (*q > n)
            {
                const auto& f = g.dpvsPlanes.planes[*q - n - 1];
                q += f.normal[0] * at[0] + f.normal[1] * at[1] + f.normal[2] * at[2] - f.dist > 0 ? 2 : q[1];
            }
            return static_cast<int>(*q) - 1;
        };
        std::mt19937 dice(1);
        unsigned inside = 0, some = 0;
        for (size_t k = 0; k < m_parts.size(); k++)
            for (int i = 0; i < 20000; i++)
            {
                const auto& p = m_parts[k];
                const auto r = [&](const float a, const float b)
                {
                    return a + (b - a) * static_cast<float>(dice() % 100000) / 100000.0f;
                };
                const float at[3]{r(p.solid.x0, p.solid.x1), r(p.solid.y0, p.solid.y1), r(-300, 1500)}, to[3]{at[0] + p.move[0], at[1] + p.move[1], at[2] + p.move[2]};
                const int a = find(*p.g, at), b = find(*w, to);
                tried++;
                same += b == (p.open ? static_cast<int>(firstCell[k]) : a < 0 ? a : a + static_cast<int>(firstCell[k]));
                if (a >= 0)
                {
                    some++;
                    const auto& c = p.g->cells[a].bounds;
                    inside += std::fabs(at[0] - c.midPoint.x) <= c.halfSize.x + 1 && std::fabs(at[1] - c.midPoint.y) <= c.halfSize.y + 1 && std::fabs(at[2] - c.midPoint.z) <= c.halfSize.z + 1;
                }
            }
        (same == tried ? con::info("  cells: {} of {} places find theirs ({} of {} really inside it)", same, tried, inside, some) : con::error("  cells: only {} of {} places find theirs", same, tried));
        return w;
    }

    // ---------------------------------------------------------------- what is solid
    // What the map's own tree leads to: its other brushes and triangles belong to things a script would have put there, and are not there in ours.
    void Holds(Part& p)
    {
        const auto& c = *p.c;
        p.brushHolds.assign(c.info.numBrushes, 0);
        p.partitionHolds.assign(c.partitionCount, 0);
        unsigned over = 0, under = 0; // which child holds what lies beyond a node's plane?
        const std::function<double(int, int, unsigned&)> walk = [&](const int n, const int axis, unsigned& count) -> double
        {
            double sum = 0;
            const auto& x = c.info.leafbrushNodes[n];
            if (x.leafBrushCount > 0)
            {
                for (int i = 0; i < x.leafBrushCount; i++)
                {
                    const int b = x.data.leaf.brushes[i];
                    p.brushHolds[b] = c.info.brushContents[b];
                    if (axis >= 0)
                        sum += c.info.brushBounds[b].midPoint.v[axis];
                    count++;
                }
                return sum;
            }
            if (x.leafBrushCount < 0)
                sum += walk(n + 1, axis, count);
            for (const auto o : x.data.children.childOffset)
                if (o)
                    sum += walk(n + o, axis, count);
            return sum;
        };
        const std::function<void(int)> down = [&](const int n)
        {
            const auto& t = c.aabbTrees[n];
            for (int i = 0; i < t.childCount; i++)
                down(t.u.firstChildIndex + i);
            if (!t.childCount)
                p.partitionHolds[t.u.partitionIndex] |= c.info.materials[t.materialIndex].contents;
        };
        std::vector<int> todo{c.numNodes ? 0 : -1};
        while (!todo.empty())
        {
            const int n = todo.back();
            todo.pop_back();
            if (n >= 0)
            {
                todo.push_back(c.nodes[n].children[0]);
                todo.push_back(c.nodes[n].children[1]);
                continue;
            }
            const auto& l = c.leafs[-1 - n];
            unsigned count = 0;
            if (l.leafBrushNode)
            {
                walk(l.leafBrushNode, -1, count);
                const auto& x = c.info.leafbrushNodes[l.leafBrushNode];
                if (!x.leafBrushCount && x.data.children.childOffset[0] && x.data.children.childOffset[1])
                {
                    unsigned a = 0, b = 0;
                    const double first = walk(l.leafBrushNode + x.data.children.childOffset[0], x.axis, a), second = walk(l.leafBrushNode + x.data.children.childOffset[1], x.axis, b);
                    if (a && b)
                        (first / a > second / b ? over : under)++;
                }
            }
            for (int i = 0; i < l.collAabbCount; i++)
                down(l.firstCollAabbIndex + i);
        }
        std::map<std::string, int> why;
        for (int i = 0; i < c.partitionCount; i++)
            if (!(p.partitionHolds[i] & 0x10001))
                why[std::format("piece {:x}", p.partitionHolds[i])] += c.partitions[i].triCount;
        for (unsigned i = 0; i < c.info.numBrushes; i++)
            if (!(p.brushHolds[i] & 0x10001))
                why[std::format("brush {:x}({:x})", p.brushHolds[i], c.info.brushContents[i])]++;
        std::vector<std::pair<int, std::string>> most;
        for (const auto& [k, n] : why)
            most.emplace_back(n, k);
        std::ranges::sort(most, std::greater());
        std::string said;
        for (size_t i = 0; i < most.size() && i < 9; i++)
            said += std::format(" {}x {}", most[i].first, most[i].second);
        con::info("  not:{}; models {}", said, c.numSubModels);
        const auto held = [](const std::vector<int>& v)
        {
            return std::ranges::count_if(v, [](const int x) { return (x & 0x10001) != 0; });
        };
        con::info("  holds: {} of {} brushes and {} of {} pieces of ground are the map's own; what lies beyond a plane is in the first child {} times, in the second {}", held(p.brushHolds), p.brushHolds.size(), held(p.partitionHolds), p.partitionHolds.size(), over, under);
    }

    // Cubes of 16 units something is to be seen in: the map's own faces, and the props that stay
    class Sight
    {
    public:
        static constexpr float SIZE = 16, LOW = -420, HIGH = 700;

        explicit Sight(const Box& box)
            : m_box(box),
              m_x(static_cast<int>((box.x1 - box.x0) / SIZE) + 1),
              m_y(static_cast<int>((box.y1 - box.y0) / SIZE) + 1),
              m_z(static_cast<int>((HIGH - LOW) / SIZE)),
              m_seen(static_cast<size_t>(m_x) * m_y * m_z)
        {
        }

        std::string from; // whose faces are being added; NCP_SIGHT="x y z" says what is seen there

        void Add(const float (*v)[3])
        {
            static const char* const ask = std::getenv("NCP_SIGHT");
            if (float q[3]; ask && std::sscanf(ask, "%f %f %f", q, q + 1, q + 2) == 3)
            {
                const float t[9]{v[0][0], v[0][1], v[0][2], v[1][0], v[1][1], v[1][2], v[2][0], v[2][1], v[2][2]};
                if (const float d = Far2(t, q[0], q[1], q[2]); d < 400)
                    con::info("  seen {:.1f} away: {} ({:.0f} {:.0f} {:.0f}) ({:.0f} {:.0f} {:.0f}) ({:.0f} {:.0f} {:.0f})", std::sqrt(d), from, t[0], t[1], t[2], t[3], t[4], t[5], t[6], t[7], t[8]);
            }
            float lo[3], hi[3];
            for (int a = 0; a < 3; a++)
            {
                lo[a] = std::min({v[0][a], v[1][a], v[2][a]});
                hi[a] = std::max({v[0][a], v[1][a], v[2][a]});
            }
            if (hi[0] < m_box.x0 || lo[0] > m_box.x1 || hi[1] < m_box.y0 || lo[1] > m_box.y1 || hi[2] < LOW || lo[2] > HIGH)
                return;
            const float reach = std::max({std::hypot(v[1][0] - v[0][0], v[1][1] - v[0][1], v[1][2] - v[0][2]), std::hypot(v[2][0] - v[0][0], v[2][1] - v[0][1], v[2][2] - v[0][2]), 1.0f});
            const int m = std::min(900, static_cast<int>(reach / 10) + 1);
            for (int a = 0; a <= m; a++)
                for (int b = 0; a + b <= m; b++)
                {
                    const float s = static_cast<float>(a) / static_cast<float>(m), r = static_cast<float>(b) / static_cast<float>(m);
                    float q[3];
                    for (int k = 0; k < 3; k++)
                        q[k] = v[0][k] + s * (v[1][k] - v[0][k]) + r * (v[2][k] - v[0][k]);
                    if (const auto i = At(q[0], q[1], Level(q[2])); i != NONE)
                    {
                        m_seen[i] = true;
                        if (auto& in = m_in[i]; in.empty() || in.back() != m_tris.size())
                            in.push_back(static_cast<unsigned>(m_tris.size()));
                    }
                }
            m_tris.push_back({v[0][0], v[0][1], v[0][2], v[1][0], v[1][1], v[1][2], v[2][0], v[2][1], v[2][2]});
        }

        // Is something to be seen this close (up to 16)? By the real distance to the faces: sixteen units more or less let every low heap of rubble pass that is no longer there
        [[nodiscard]] bool Close(const float x, const float y, const float z, const float within) const
        {
            for (int k = Level(z - within); k <= Level(z + within); k++)
                for (int j = -1; j <= 1; j++)
                    for (int i = -1; i <= 1; i++)
                        if (const auto at = At(x + static_cast<float>(i) * SIZE, y + static_cast<float>(j) * SIZE, k); at != NONE && m_seen[at])
                            for (const auto t : m_in.at(at))
                                if (Far2(m_tris[t].data(), x, y, z) <= within * within)
                                    return true;
            return false;
        }

        // does it stand up from a floor one sees, a step to a man's height under it, and nothing to be seen where it is?
        [[nodiscard]] bool Bump(const float x, const float y, const float z) const
        {
            if (Close(x, y, z, 6))
                return false;
            for (float d = 8; d <= 64; d += 8)
                if (Close(x, y, z - d, 4.5f))
                    return true;
            return false;
        }

        static float Far2(const float* t, const float x, const float y, const float z) // from a point to a triangle, squared
        {
            const float ab[3]{t[3] - t[0], t[4] - t[1], t[5] - t[2]}, ac[3]{t[6] - t[0], t[7] - t[1], t[8] - t[2]}, ap[3]{x - t[0], y - t[1], z - t[2]};
            const auto dot = [](const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
            const float aa = dot(ab, ab), bb = dot(ab, ac), cc = dot(ac, ac), d = dot(ab, ap), e = dot(ac, ap), det = aa * cc - bb * bb;
            if (det > 1e-6f)
                if (const float u = (cc * d - bb * e) / det, w = (aa * e - bb * d) / det; u >= 0 && w >= 0 && u + w <= 1)
                {
                    const float q[3]{ap[0] - u * ab[0] - w * ac[0], ap[1] - u * ab[1] - w * ac[1], ap[2] - u * ab[2] - w * ac[2]};
                    return dot(q, q);
                }
            float best = 1e30f;
            for (int i = 0; i < 3; i++)
            {
                const float *a = t + i * 3, *b = t + (i + 1) % 3 * 3, g[3]{b[0] - a[0], b[1] - a[1], b[2] - a[2]}, p[3]{x - a[0], y - a[1], z - a[2]};
                const float l = dot(g, g), s = l > 1e-9f ? std::clamp(dot(g, p) / l, 0.0f, 1.0f) : 0.0f, q[3]{p[0] - s * g[0], p[1] - s * g[1], p[2] - s * g[2]};
                best = std::min(best, dot(q, q));
            }
            return best;
        }

        [[nodiscard]] static int Level(const float z)
        {
            return static_cast<int>(std::floor((z - LOW) / SIZE));
        }

        // is there a floor to see 18 to 74 units below, and nothing in the way of standing on it?
        [[nodiscard]] bool Walked(const float x, const float y, const float z) const
        {
            for (int l = Level(z - 74); l <= Level(z - 18); l++)
                if (Has(x, y, l))
                    return true;
            return false;
        }

        [[nodiscard]] bool Near(const float x, const float y, const float z) const
        {
            const int l = Level(z);
            for (int k = 0; k <= 1; k++)
                for (int j = -1; j <= 1; j++)
                    for (int i = -1; i <= 1; i++)
                        if (Has(x + static_cast<float>(i) * SIZE, y + static_cast<float>(j) * SIZE, l + k))
                            return true;
            return false;
        }

    private:
        static constexpr size_t NONE = ~size_t{0};

        [[nodiscard]] size_t At(const float x, const float y, const int l) const
        {
            const int i = static_cast<int>(std::floor((x - m_box.x0) / SIZE)), j = static_cast<int>(std::floor((y - m_box.y0) / SIZE));
            return i < 0 || j < 0 || l < 0 || i >= m_x || j >= m_y || l >= m_z ? NONE : (static_cast<size_t>(l) * m_y + j) * m_x + i;
        }

        [[nodiscard]] bool Has(const float x, const float y, const int l) const
        {
            const auto i = At(x, y, l);
            return i != NONE && m_seen[i];
        }

        Box m_box;
        int m_x, m_y, m_z;
        std::vector<bool> m_seen;
        std::vector<std::array<float, 9>> m_tris;
        std::unordered_map<size_t, std::vector<unsigned>> m_in; // which of them go through a cube
    };

    // Whatever holds a player up where nobody sees a thing goes: the walls round a battlefield, and what blocked things that are not there any more. What is
    // seen and has nothing solid afterwards gets that from Ground.
    static constexpr int STOPS = 0x2810011; // what a player does not get through: walls, glass, clips for players, vehicles
    // Does a box reach into the way of a vehicle people ride in ("lanes")? 0 no; otherwise how high the vehicle's floor is there, at its lowest. moved: is the box where the part lies in the joined map?
    static float InLane(const Part& p, const Bounds& b, const int moved)
    {
        float low = 0;
        bool any = false;
        for (const auto& l : p.lanes)
        {
            const float x = b.midPoint.v[0] - l.at[0] - (moved ? p.move[0] : 0), y = b.midPoint.v[1] - l.at[1] - (moved ? p.move[1] : 0), floor_ = l.at[2] + (moved ? p.move[2] : 0);
            if (std::fabs(x) > 700 + b.halfSize.v[0] || std::fabs(y) > 700 + b.halfSize.v[1])
                continue;
            const float ahead = std::fabs(l.f[0]) * b.halfSize.v[0] + std::fabs(l.f[1]) * b.halfSize.v[1], aside = std::fabs(l.f[1]) * b.halfSize.v[0] + std::fabs(l.f[0]) * b.halfSize.v[1];
            if (std::fabs(x * l.f[0] + y * l.f[1]) >= p.lane[0] + ahead || std::fabs(y * l.f[0] - x * l.f[1]) >= p.lane[1] + aside)
                continue;
            const float lo = b.midPoint.v[2] - b.halfSize.v[2], hi = b.midPoint.v[2] + b.halfSize.v[2];
            if (hi <= floor_ + .5f || lo >= floor_ + p.lane[2])
                continue;
            low = any ? std::min(low, floor_) : floor_;
            any = true;
        }
        return any ? (low == 0 ? .01f : low) : 0;
    }

    // Is any of a brush of the map inside a vehicle people ride in, anywhere on its way? By its real sides, not by the box round it: whole blocks of ground have one that reaches far
    static bool BrushInLane(const Part& p, const clipMap_t& c, const unsigned i)
    {
        const auto& b = c.info.brushBounds[i];
        if (InLane(p, b, 0) == 0)
            return false;
        for (const auto& l : p.lanes)
        {
            if (std::fabs(b.midPoint.v[0] - l.at[0]) > 700 + b.halfSize.v[0] || std::fabs(b.midPoint.v[1] - l.at[1]) > 700 + b.halfSize.v[1])
                continue;
            for (float s = -p.lane[0]; s <= p.lane[0]; s += 20)
                for (float r = -p.lane[1]; r <= p.lane[1]; r += p.lane[1] / 4)
                    for (float h = 3; h < p.lane[2]; h += 15)
                    {
                        const float q[3]{l.at[0] + l.f[0] * s - l.f[1] * r, l.at[1] + l.f[1] * s + l.f[0] * r, l.at[2] + h};
                        bool in = true;
                        for (int a = 0; a < 3 && in; a++)
                            in = std::fabs(q[a] - b.midPoint.v[a]) < b.halfSize.v[a];
                        for (int k = 0; k < c.info.brushes[i].numsides && in; k++)
                        {
                            const auto& o = *c.info.brushes[i].sides[k].plane;
                            in = o.normal[0] * q[0] + o.normal[1] * q[1] + o.normal[2] * q[2] < o.dist;
                        }
                        if (in)
                            return true;
                    }
        }
        return false;
    }

    void Unseen(Part& p)
    {
        Sight sight(p.solid);
        const auto& g = *p.g;
        const auto& c = *p.c;
        for (auto i = 0u; i < g.dpvs.staticSurfaceCount; i++)
        {
            const auto& f = g.dpvs.surfaces[i];
            const std::string_view name(f.material->info.name);
            const auto& b = g.dpvs.surfacesBounds[i].bounds;
            if (!p.solid.Touches(b) || p.dropSurfaces.contains(static_cast<int>(i)) || p.Omits(b) || name.find("sky") != std::string_view::npos || name.find("cloud") != std::string_view::npos || staged::Look::Nothing(f.material))
                continue;
            sight.from = std::string(name) + std::format(" face {}", i);
            for (unsigned t = 0; t < f.tris.triCount; t++)
            {
                float v[3][3];
                for (int j = 0; j < 3; j++)
                    for (int a = 0; a < 3; a++)
                        v[j][a] = g.draw.vd.vertices[f.tris.firstVertex + g.draw.indices[f.tris.baseIndex + t * 3 + j]].xyz[a];
                sight.Add(v);
            }
        }
        for (const auto& r : p.streets)
        {
            const float a[3][3]{{r[0], r[1], r[4]}, {r[2], r[1], r[4]}, {r[2], r[3], r[4]}}, b[3][3]{{r[0], r[1], r[4]}, {r[2], r[3], r[4]}, {r[0], r[3], r[4]}};
            sight.Add(a);
            sight.Add(b);
        }
        for (const auto& b : p.backs)
        {
            const float one[3][3]{{b.a[0], b.a[1], b.from}, {b.b[0], b.b[1], b.from}, {b.b[0], b.b[1], b.to}}, two[3][3]{{b.a[0], b.a[1], b.from}, {b.b[0], b.b[1], b.to}, {b.a[0], b.a[1], b.to}};
            sight.Add(one);
            sight.Add(two);
        }
        for (const auto& t : p.panes)
        {
            const float one[3][3]{{t[0][0], t[0][1], t[0][2]}, {t[1][0], t[1][1], t[1][2]}, {t[2][0], t[2][1], t[2][2]}};
            sight.Add(one);
        }
        unsigned props = 0;
        for (auto i = 0u; i < g.dpvs.smodelCount; i++)
        {
            const auto& d = g.dpvs.smodelDrawInsts[i];
            if (p.newPlaced[i] < 0 || !p.solid.Touches(g.dpvs.smodelInsts[i].bounds))
                continue;
            const auto* model = GlobalAssetPool<XModel>::GetAssetByName(Clean(d.model->name));
            if (!model || !model->Asset()->lodInfo[0].modelSurfs)
                continue;
            sight.from = std::string(d.model->name) + std::format(" prop {}", i);
            const auto& lod = model->Asset()->lodInfo[0];
            const auto* surfs = lod.modelSurfs->surfs;
            if (!surfs)
                if (const auto* real = GlobalAssetPool<XModelSurfs>::GetAssetByName(Clean(lod.modelSurfs->name)))
                    surfs = real->Asset()->surfs;
            for (int s = 0; surfs && s < lod.numsurfs; s++)
            {
                if (!surfs[s].verts0 || !surfs[s].triIndices)
                    continue;
                for (int t = 0; t < surfs[s].triCount; t++)
                {
                    float v[3][3];
                    for (int j = 0; j < 3; j++)
                    {
                        const auto& q = surfs[s].verts0[reinterpret_cast<const unsigned short*>(surfs[s].triIndices)[t * 3 + j]];
                        for (int a = 0; a < 3; a++)
                        {
                            v[j][a] = d.placement.origin[a];
                            for (int k = 0; k < 3; k++)
                                v[j][a] += d.placement.axis[k][a] * q.xyz.v[k] * d.placement.scale;
                        }
                    }
                    sight.Add(v);
                }
            }
            props++;
        }

        std::map<std::string, unsigned> kinds, stay;
        unsigned gone = 0, bits = 0, deep = 0;
        for (unsigned i = 0; i < c.info.numBrushes; i++)
        {
            const auto& b = c.info.brushBounds[i];
            if (!(p.brushHolds[i] & STOPS) || p.dropBrushes.contains(static_cast<int>(i)) || !p.solid.Touches(b) || b.midPoint.v[2] - b.halfSize.v[2] > Sight::HIGH || b.midPoint.v[2] + b.halfSize.v[2] < Sight::LOW)
                continue;
            const auto& brush = c.info.brushes[i];
            const auto in = [&](const float* q)
            {
                for (int a = 0; a < 3; a++)
                    if (std::fabs(q[a] - b.midPoint.v[a]) > b.halfSize.v[a] + 0.01f)
                        return false;
                for (int s = 0; s < brush.numsides; s++)
                    if (const auto& o = *brush.sides[s].plane; o.normal[0] * q[0] + o.normal[1] * q[1] + o.normal[2] * q[2] > o.dist + 0.5f)
                        return false;
                return true;
            };
            float lo[3], hi[3], step[3];
            int n[3];
            for (int a = 0; a < 3; a++)
            {
                lo[a] = b.midPoint.v[a] - b.halfSize.v[a];
                hi[a] = b.midPoint.v[a] + b.halfSize.v[a];
            }
            lo[0] = std::max(lo[0], p.solid.x0);
            lo[1] = std::max(lo[1], p.solid.y0);
            lo[2] = std::max(lo[2], Sight::LOW + 80);
            hi[0] = std::min(hi[0], p.solid.x1);
            hi[1] = std::min(hi[1], p.solid.y1);
            hi[2] = std::min(hi[2], Sight::HIGH - 20);
            for (int a = 0; a < 3; a++)
            {
                n[a] = std::max(1, static_cast<int>((hi[a] - lo[a]) / 16) + 1);
                step[a] = n[a] > 1 ? (hi[a] - lo[a]) / static_cast<float>(n[a] - 1) : 0;
            }
            unsigned all = 0, seen = 0, bump = 0, touch = 0;
            for (int x = 0; x < n[0]; x++)
                for (int y = 0; y < n[1]; y++)
                    for (int z = 0; z < n[2]; z++)
                    {
                        const float q[3]{n[0] > 1 ? lo[0] + step[0] * static_cast<float>(x) : b.midPoint.v[0], n[1] > 1 ? lo[1] + step[1] * static_cast<float>(y) : b.midPoint.v[1], n[2] > 1 ? lo[2] + step[2] * static_cast<float>(z) : b.midPoint.v[2]};
                        if (!in(q))
                            continue;
                        touch += sight.Near(q[0], q[1], q[2]);
                        bool side = false; // only where somebody could run into it
                        for (const auto& [dx, dy] : {std::pair{14.0f, 0.0f}, {-14.0f, 0.0f}, {0.0f, 14.0f}, {0.0f, -14.0f}})
                        {
                            const float o[3]{q[0] + dx, q[1] + dy, q[2]};
                            side = side || !in(o);
                        }
                        if (!side || !sight.Walked(q[0], q[1], q[2]))
                            continue;
                        all++;
                        seen += sight.Close(q[0], q[1], q[2], 14);
                        bump += sight.Bump(q[0], q[1], q[2]);
                    }
            if (!all)
            {
                if (!touch) // deep inside of something, where nobody gets and nothing is to be seen: there is only room for so many
                {
                    p.dropBrushes.insert(static_cast<int>(i));
                    deep++;
                }
                continue;
            }
            std::string kind = "?";
            for (const auto& row : brush.axialMaterialNum)
                for (const auto m : row)
                    if (m >= 0 && static_cast<unsigned>(m) < c.info.numMaterials)
                        kind = c.info.materials[m].name;
            const bool clip = kind.find("clip") != std::string::npos || !(p.brushHolds[i] & 1);
            if (static_cast<float>(seen) < static_cast<float>(all) * (clip ? .75f : .4f) || (bump * 2 >= all && seen * 10 < all * 9)) // (or it only touches the floor it once stood on)
            {
                p.dropBrushes.insert(static_cast<int>(i));
                kinds[kind]++;
                gone++;
            }
            else
                stay[kind] += all - seen;
        }
        unsigned bare = 0;
        const auto shown = [&](const int i) // each triangle of a piece by itself: what lay there may be gone while the ground beside it is not
        {
            std::vector<char> off(c.partitions[i].triCount);
            int many = 0;
            for (int t = 0; t < c.partitions[i].triCount; t++)
            {
                float v[3][3];
                for (int j = 0; j < 3; j++)
                    for (int a = 0; a < 3; a++)
                        v[j][a] = c.verts[c.triIndices[(c.partitions[i].firstTri + t) * 3 + j] + c.partitions[i].firstVertSegment * 1024u].v[a];
                const float reach = std::max({std::hypot(v[1][0] - v[0][0], v[1][1] - v[0][1], v[1][2] - v[0][2]), std::hypot(v[2][0] - v[0][0], v[2][1] - v[0][1], v[2][2] - v[0][2]), 1.0f});
                const int m = std::min(1200, static_cast<int>(reach / 10) + 2);
                unsigned all = 0, seen = 0, bump = 0;
                for (int a = 0; a <= m; a++)
                    for (int b = 0; a + b <= m; b++)
                    {
                        const float s = static_cast<float>(a) / static_cast<float>(m), r = static_cast<float>(b) / static_cast<float>(m);
                        float q[3];
                        for (int k = 0; k < 3; k++)
                            q[k] = v[0][k] + s * (v[1][k] - v[0][k]) + r * (v[2][k] - v[0][k]);
                        if (q[2] < Sight::LOW + 20 || q[2] > Sight::HIGH - 20 || !p.solid.Has(q[0], q[1])) // (what lies outside is not looked at: a slope may reach in from there)
                            continue;
                        all++;
                        seen += sight.Near(q[0], q[1], q[2] - 8);
                        bump += sight.Bump(q[0], q[1], q[2]);
                    }
                if (float q[3]; std::getenv("NCP_SIGHT") && std::sscanf(std::getenv("NCP_SIGHT"), "%f %f %f", q, q + 1, q + 2) == 3 && Sight::Far2(&v[0][0], q[0], q[1], q[2]) < 100)
                    con::info("  solid there: piece {} triangle {} holds {:x}: {} looked at, {} near something, {} in the way", i, t, p.partitionHolds[i], all, seen, bump);
                if (all && (seen * 100 < all * 45 || bump * 100 >= all * 30)) // (what is left of a heap that is gone lies on the floor: near it, and in the way)
                {
                    off[t] = 1;
                    many++;
                }
            }
            if (many == c.partitions[i].triCount)
                p.dropPartitions.insert(i);
            else if (many)
                p.bareTriangles[i] = std::move(off);
            bare += many;
        };
        for (int i = 0; i < c.partitionCount; i++)
        {
            if (!(p.partitionHolds[i] & STOPS))
                continue;
            unsigned all = 0, seen = 0;
            for (int t = 0; t < c.partitions[i].triCount; t++)
            {
                float v[3][3];
                for (int j = 0; j < 3; j++)
                    for (int a = 0; a < 3; a++)
                        v[j][a] = c.verts[c.triIndices[(c.partitions[i].firstTri + t) * 3 + j] + c.partitions[i].firstVertSegment * 1024u].v[a];
                if (!p.solid.Has(v[0][0], v[0][1]))
                    continue;
                const float reach = std::max({std::hypot(v[1][0] - v[0][0], v[1][1] - v[0][1], v[1][2] - v[0][2]), std::hypot(v[2][0] - v[0][0], v[2][1] - v[0][1], v[2][2] - v[0][2]), 1.0f});
                const int m = std::min(300, static_cast<int>(reach / 16) + 2);
                for (int a = 0; a <= m; a++)
                    for (int b = 0; a + b <= m; b++)
                    {
                        const float s = static_cast<float>(a) / static_cast<float>(m), r = static_cast<float>(b) / static_cast<float>(m);
                        float q[3];
                        for (int k = 0; k < 3; k++)
                            q[k] = v[0][k] + s * (v[1][k] - v[0][k]) + r * (v[2][k] - v[0][k]);
                        if (!sight.Walked(q[0], q[1], q[2]))
                            continue;
                        all++;
                        seen += sight.Near(q[0], q[1], q[2]);
                    }
            }
            if (all && static_cast<float>(seen) < static_cast<float>(all) * .5f)
            {
                p.dropPartitions.insert(i);
                bits++;
            }
            else
                shown(i);
        }
        // Shapes made for bullets fit what is seen better than those made for feet, and where nobody was meant to walk they are all there is.
        unsigned firm = 0, triangles = 0;
        for (int i = 0; i < c.partitionCount; i++)
        {
            if ((p.partitionHolds[i] & 0x10001) || !(p.partitionHolds[i] & 0x2080) || !c.partitions[i].triCount)
                continue;
            unsigned all = 0, seen = 0;
            for (int t = 0; t < c.partitions[i].triCount; t++)
            {
                float v[3][3];
                for (int j = 0; j < 3; j++)
                    for (int a = 0; a < 3; a++)
                        v[j][a] = c.verts[c.triIndices[(c.partitions[i].firstTri + t) * 3 + j] + c.partitions[i].firstVertSegment * 1024u].v[a];
                if (!p.solid.Has(v[0][0], v[0][1]))
                    continue;
                const float reach = std::max({std::hypot(v[1][0] - v[0][0], v[1][1] - v[0][1], v[1][2] - v[0][2]), std::hypot(v[2][0] - v[0][0], v[2][1] - v[0][1], v[2][2] - v[0][2]), 1.0f});
                const int m = std::min(200, static_cast<int>(reach / 24) + 1);
                for (int a = 0; a <= m; a++)
                    for (int b = 0; a + b <= m; b++)
                    {
                        const float s = static_cast<float>(a) / static_cast<float>(m), r = static_cast<float>(b) / static_cast<float>(m);
                        float q[3];
                        for (int k = 0; k < 3; k++)
                            q[k] = v[0][k] + s * (v[1][k] - v[0][k]) + r * (v[2][k] - v[0][k]);
                        if (q[2] < Sight::LOW || q[2] > Sight::HIGH - 20)
                            continue;
                        all++;
                        seen += sight.Near(q[0], q[1], q[2] - 6);
                    }
            }
            if (all && seen * 10 >= all * 8)
            {
                shown(i); // (each of its triangles by itself as well: until 29 December what was shot at of heaps that are gone came back here, as something to run into)
                if (p.dropPartitions.contains(i))
                    continue;
                p.firmPartitions.insert(i);
                p.partitionHolds[i] |= 1;
                firm++;
                triangles += c.partitions[i].triCount;
            }
        }
        // the engine asks what a tree is solid for once, at its root
        std::unordered_set<int> along;
        for (unsigned l = 0; l < c.numLeafs; l++)
            for (int i = 0; i < c.leafs[l].collAabbCount; i++)
            {
                const int root = c.leafs[l].firstCollAabbIndex + i;
                unsigned some = 0, up = 0, off = 0;
                std::vector<int> in;
                const std::function<void(int)> down = [&](const int n)
                {
                    const auto& t = c.aabbTrees[n];
                    for (int k = 0; k < t.childCount; k++)
                        down(t.u.firstChildIndex + k);
                    if (!t.childCount)
                    {
                        some++;
                        in.push_back(t.u.partitionIndex);
                        up += p.firmPartitions.contains(t.u.partitionIndex);
                        off += p.dropPartitions.contains(t.u.partitionIndex);
                    }
                };
                down(root);
                if (up)
                {
                    p.rootFirm[root] = 1; // (which makes everything in it solid: what was only there for bullets and is not wanted must not come along)
                    for (const int q : in)
                        if (!p.firmPartitions.contains(q) && !(p.partitionHolds[q] & STOPS))
                            along.insert(q);
                }
                else if (off && off == some)
                    p.rootFirm[root] = -1;
            }
        p.dropPartitions.insert(along.begin(), along.end());
        con::info("  along: {} pieces only for bullets lie in trees that hold a player now, and went", along.size());
        con::info("  bare: {} triangles where nothing is seen went from pieces that stay", bare);
        con::info("  firm: {} pieces made for bullets ({} triangles) are what one sees, and hold a player now", firm, triangles);
        // brushes that hold nobody are of no use here
        for (unsigned i = 0; i < c.info.numBrushes; i++)
            if (!(c.info.brushContents[i] & 0x10021))
                p.dropBrushes.insert(static_cast<int>(i));

        const auto list = [](const std::map<std::string, unsigned>& m)
        {
            std::vector<std::pair<unsigned, std::string>> v;
            for (const auto& [k, n] : m)
                if (n)
                    v.emplace_back(n, k);
            std::ranges::sort(v, std::greater());
            std::string s;
            for (size_t i = 0; i < v.size() && i < 7; i++)
                s += std::format(" {} {}", v[i].first, v[i].second);
            return s;
        };
        unsigned carved = 0, moved = 0;
        for (unsigned i = 0; i < c.info.numBrushes && !p.lanes.empty(); i++)
            if ((p.brushHolds[i] & STOPS) && !p.dropBrushes.contains(static_cast<int>(i)) && BrushInLane(p, c, i))
            {
                p.dropBrushes.insert(static_cast<int>(i));
                moved++;
            }
        if (!p.lanes.empty())
            con::info("  lanes: {} brushes of the map stood in them", moved);
        for (const auto& gap : p.gaps)
        {
            const auto meets = [&](const float* mid, const float* half)
            {
                for (int a = 0; a < 3; a++)
                    if (std::fabs(mid[a] - gap.midPoint.v[a]) >= half[a] + gap.halfSize.v[a] - .1f)
                        return false;
                return true;
            };
            for (unsigned i = 0; i < c.info.numBrushes; i++)
            {
                const auto& b = c.info.brushBounds[i];
                if (!(p.brushHolds[i] & STOPS) || p.dropBrushes.contains(static_cast<int>(i)) || !meets(b.midPoint.v, b.halfSize.v))
                    continue;
                p.dropBrushes.insert(static_cast<int>(i));
                carved++;
                if (c.info.brushes[i].numsides) // (one that is not a plain box goes as a whole)
                    continue;
                const int along = b.halfSize.v[1] > b.halfSize.v[0];
                for (const float side : {-1.0f, 1.0f}) // what stands before and behind the gap stays
                {
                    const float end = b.midPoint.v[along] + side * b.halfSize.v[along], edge = gap.midPoint.v[along] + side * gap.halfSize.v[along];
                    if ((end - edge) * side < 2)
                        continue;
                    auto x = b;
                    x.midPoint.v[along] = (end + edge) / 2;
                    x.halfSize.v[along] = std::fabs(end - edge) / 2;
                    p.rest.push_back(x);
                }
            }
            for (int i = 0; i < c.partitionCount; i++)
                for (int t = 0; t < c.partitions[i].triCount; t++)
                {
                    float lo[3]{1e9f, 1e9f, 1e9f}, hi[3]{-1e9f, -1e9f, -1e9f}, mid[3], half[3];
                    for (int j = 0; j < 3; j++)
                        for (int a = 0; a < 3; a++)
                        {
                            const float q = c.verts[c.triIndices[(c.partitions[i].firstTri + t) * 3 + j] + c.partitions[i].firstVertSegment * 1024u].v[a];
                            lo[a] = std::min(lo[a], q);
                            hi[a] = std::max(hi[a], q);
                        }
                    for (int a = 0; a < 3; a++)
                    {
                        mid[a] = (lo[a] + hi[a]) / 2;
                        half[a] = (hi[a] - lo[a]) / 2 + .2f;
                    }
                    if (!meets(mid, half))
                        continue;
                    auto& off = p.bareTriangles[i];
                    off.resize(c.partitions[i].triCount);
                    off[t] = 1;
                    carved++;
                }
        }
        if (!p.gaps.empty())
            con::info("  gaps: {} solid things were in the way, {} pieces of them stay beside it", carved, p.rest.size());
        con::info("  deep inside: {} brushes nobody can touch", deep);
        con::info("  unseen: {} brushes and {} pieces of triangles that held a player where nothing is seen ({} props looked at):{}; what is left of that:{}", gone, bits, props, list(kinds), list(stay));
    }

    // Further out than anybody is meant to get, but there is no wall round a city: the ground one sees there holds somebody up as well, in big pieces, and where
    // there is none, it goes on as high as beside it.
    void Outskirts(const Part& p, const double sense, std::vector<Bounds>& boxes)
    {
        constexpr float NONE = 1e9f;
        const float SIZE = p.fine ? 45.0f : 135.0f; // (the inner square is 80 of them wide, or 240)
        const size_t MOST = p.fine ? 900 : 170;
        const auto out = [&](const float room)
        {
            return static_cast<int>(std::clamp(room, 0.0f, 9500.0f) / SIZE);
        };
        const int left = out(p.solid.x0 - p.seen.x0), below = out(p.solid.y0 - p.seen.y0), wide = static_cast<int>(std::lround((p.solid.x1 - p.solid.x0) / SIZE)), deep = static_cast<int>(std::lround((p.solid.y1 - p.solid.y0) / SIZE));
        const int nx = left + wide + out(p.seen.x1 - p.solid.x1), ny = below + deep + out(p.seen.y1 - p.solid.y1);
        const float x0 = p.solid.x0 - static_cast<float>(left) * SIZE, y0 = p.solid.y0 - static_cast<float>(below) * SIZE, level = p.act[2] - p.move[2];
        const Box all{x0, y0, x0 + static_cast<float>(nx) * SIZE, y0 + static_cast<float>(ny) * SIZE};
        const auto inner = [&](const int x, const int y)
        {
            return x >= left && x < left + wide && y >= below && y < below + deep;
        };
        std::vector<float> high(static_cast<size_t>(nx) * ny, NONE);
        std::vector<char> sure(high.size());
        const auto& g = *p.g;
        for (auto i = 0u; i < g.dpvs.litOpaqueSurfsEnd; i++)
        {
            const auto& f = g.dpvs.surfaces[i];
            const std::string_view name(f.material->info.name);
            if (!all.Touches(g.dpvs.surfacesBounds[i].bounds) || p.dropSurfaces.contains(static_cast<int>(i)) || p.Omits(g.dpvs.surfacesBounds[i].bounds) || name.find("sky") != std::string_view::npos || name.find("cloud") != std::string_view::npos)
                continue;
            for (unsigned t = 0; t < f.tris.triCount; t++)
            {
                const float* v[3];
                for (int j = 0; j < 3; j++)
                    v[j] = g.draw.vd.vertices[f.tris.firstVertex + g.draw.indices[f.tris.baseIndex + t * 3 + j]].xyz;
                const float a[3]{v[1][0] - v[0][0], v[1][1] - v[0][1], v[1][2] - v[0][2]}, b[3]{v[2][0] - v[0][0], v[2][1] - v[0][1], v[2][2] - v[0][2]};
                const float d = a[0] * b[1] - a[1] * b[0], n[2]{a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2]};
                if ((sense < 0 ? -d : d) < .55f * std::sqrt(n[0] * n[0] + n[1] * n[1] + d * d) || std::fabs(d) < .01f)
                    continue;
                const auto at = [&](const float q, const float zero, const int most)
                {
                    return std::clamp(static_cast<int>(std::floor((q - zero) / SIZE)), 0, most - 1);
                };
                for (int y = at(std::min({v[0][1], v[1][1], v[2][1]}), y0, ny); y <= at(std::max({v[0][1], v[1][1], v[2][1]}), y0, ny); y++)
                    for (int x = at(std::min({v[0][0], v[1][0], v[2][0]}), x0, nx); x <= at(std::max({v[0][0], v[1][0], v[2][0]}), x0, nx); x++)
                        for (int s = 0; s < 5; s++) // its middle, or somewhere in it
                        {
                            const float px = x0 + (static_cast<float>(x) + (s ? s & 1 ? .2f : .8f : .5f)) * SIZE - v[0][0], py = y0 + (static_cast<float>(y) + (s ? s & 2 ? .2f : .8f : .5f)) * SIZE - v[0][1];
                            const float u = (px * b[1] - b[0] * py) / d, w = (a[0] * py - px * a[1]) / d;
                            if (u < -.001f || w < -.001f || u + w > 1.001f)
                                continue;
                            const float z = v[0][2] + u * a[2] + w * b[2];
                            auto& h = high[static_cast<size_t>(y) * nx + x];
                            if (std::fabs(z - level) >= 420)
                                continue;
                            auto& by = sure[static_cast<size_t>(y) * nx + x]; // by its middle, if that is known: a garden at its edge does not lift the tracks
                            if (h == NONE || (p.fine && !s && !by) || ((!p.fine || !s == static_cast<bool>(by)) && std::fabs(z - level) < std::fabs(h - level)))
                                h = z;
                            by |= !s;
                        }
            }
        }
        for (auto& h : high)
            if (h == NONE && p.sea != Part::DRY)
                h = p.sea;
        std::vector<size_t> todo;
        for (size_t i = 0; i < high.size(); i++)
            if (high[i] != NONE)
                todo.push_back(i);
        for (size_t n = 0; n < todo.size(); n++)
            for (const auto& [dx, dy] : {std::pair{1, 0}, {-1, 0}, {0, 1}, {0, -1}})
            {
                const int x = static_cast<int>(todo[n] % nx) + dx, y = static_cast<int>(todo[n] / nx) + dy;
                if (x < 0 || y < 0 || x >= nx || y >= ny || high[static_cast<size_t>(y) * nx + x] != NONE)
                    continue;
                high[static_cast<size_t>(y) * nx + x] = high[todo[n]];
                todo.push_back(static_cast<size_t>(y) * nx + x);
            }
        std::vector<Bounds> made;
        for (float off = 3; made.empty() || made.size() > MOST; off *= 1.35f) // as true to it as so many boxes can be
        {
            made.clear();
            std::vector<char> done(high.size());
            const auto free_ = [&](const int x, const int y, const float z)
            {
                const auto i = static_cast<size_t>(y) * nx + x;
                return x < nx && y < ny && !inner(x, y) && !done[i] && high[i] != NONE && std::fabs(high[i] - z) <= off;
            };
            for (int y = 0; y < ny; y++)
                for (int x = 0; x < nx; x++)
                {
                    const float z = high[static_cast<size_t>(y) * nx + x];
                    if (!free_(x, y, z))
                        continue;
                    int w = 1, h = 1;
                    while (free_(x + w, y, z))
                        w++;
                    for (bool more = true; more && y + h < ny; h += more)
                        for (int i = 0; more && i < w; i++)
                            more = free_(x + i, y + h, z);
                    for (int j = 0; j < h; j++)
                        for (int i = 0; i < w; i++)
                            done[static_cast<size_t>(y + j) * nx + x + i] = 1;
                    Bounds b{};
                    b.halfSize.v[0] = static_cast<float>(w) * SIZE / 2;
                    b.halfSize.v[1] = static_cast<float>(h) * SIZE / 2;
                    b.halfSize.v[2] = 40;
                    b.midPoint.v[0] = x0 + static_cast<float>(x) * SIZE + b.halfSize.v[0] + p.move[0];
                    b.midPoint.v[1] = y0 + static_cast<float>(y) * SIZE + b.halfSize.v[1] + p.move[1];
                    b.midPoint.v[2] = z - 40 + p.move[2];
                    made.push_back(b);
                }
            if (off > 2000)
                break;
        }
        boxes.insert(boxes.end(), made.begin(), made.end());
    }

    // Where something is to be seen but nothing is solid: boxes to stand on under the ground one sees, and in the walls one sees (in the part's own place).
    std::vector<Bounds> Ground(Part& p)
    {
        constexpr float CELL = 32, LOW = -420, HIGH = 700, BAND = 16;
        constexpr int BANDS = static_cast<int>((HIGH - LOW) / BAND);
        const int nx = static_cast<int>((p.solid.x1 - p.solid.x0) / CELL), ny = static_cast<int>((p.solid.y1 - p.solid.y0) / CELL);
        struct Span
        {
            float lo, hi;
            bool under = true; // right under the middle of the cell, not only somewhere in it
        };
        std::vector<std::vector<Span>> solid(static_cast<size_t>(nx) * ny);
        std::vector<std::vector<float>> floors(solid.size());
        struct Solid // something that stops somebody, with its real shape
        {
            float at[2], half[2], lo, hi;
            const cbrush_t* brush;

            [[nodiscard]] bool Has(const float x, const float y) const
            {
                for (int s = 0; brush && s < brush->numsides; s++)
                    if (const auto& q = *brush->sides[s].plane; std::fabs(q.normal[2]) < .001f && q.normal[0] * x + q.normal[1] * y > q.dist + 10)
                        return false;
                return true;
            }
        };
        std::vector<std::vector<Solid>> chest(solid.size());
        constexpr int FINE = 2; // (walls: so many times finer, that nobody runs into one before they are there)
        const int wx = nx * FINE, wy = ny * FINE;
        std::vector<std::bitset<BANDS>> walls(solid.size() * FINE * FINE);
        std::vector<unsigned char> reaches(walls.size() * BANDS); // how far up in each of its bands
        const float level = p.act[2] - p.move[2];
        const auto cell = [&](const int x, const int y)
        {
            return static_cast<size_t>(y) * nx + x;
        };
        const auto span = [&](const float a, const float b, const float zero, const int n, int& from, int& to)
        {
            from = std::max(0, static_cast<int>(std::floor((a - zero) / CELL)));
            to = std::min(n - 1, static_cast<int>(std::floor((b - zero) / CELL)));
        };
        // every cell whose middle a triangle covers
        const auto flat = [&](const float (*v)[3], const auto& use)
        {
            const float d = (v[1][0] - v[0][0]) * (v[2][1] - v[0][1]) - (v[2][0] - v[0][0]) * (v[1][1] - v[0][1]);
            if (std::fabs(d) < 0.01f)
                return;
            int x0, x1, y0, y1;
            span(std::min({v[0][0], v[1][0], v[2][0]}), std::max({v[0][0], v[1][0], v[2][0]}), p.solid.x0, nx, x0, x1);
            span(std::min({v[0][1], v[1][1], v[2][1]}), std::max({v[0][1], v[1][1], v[2][1]}), p.solid.y0, ny, y0, y1);
            for (int y = y0; y <= y1; y++)
                for (int x = x0; x <= x1; x++)
                {
                    const float px = p.solid.x0 + (static_cast<float>(x) + 0.5f) * CELL, py = p.solid.y0 + (static_cast<float>(y) + 0.5f) * CELL;
                    const float a = ((px - v[0][0]) * (v[2][1] - v[0][1]) - (v[2][0] - v[0][0]) * (py - v[0][1])) / d, b = ((v[1][0] - v[0][0]) * (py - v[0][1]) - (px - v[0][0]) * (v[1][1] - v[0][1])) / d;
                    if (a >= -0.001f && b >= -0.001f && a + b <= 1.001f)
                        use(cell(x, y), v[0][2] + a * (v[1][2] - v[0][2]) + b * (v[2][2] - v[0][2]));
                }
        };
        const auto up = [](const float (*v)[3])
        {
            const float a[3]{v[1][0] - v[0][0], v[1][1] - v[0][1], v[1][2] - v[0][2]}, b[3]{v[2][0] - v[0][0], v[2][1] - v[0][1], v[2][2] - v[0][2]};
            const float n[3]{a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}, l = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
            return l > 0.01f ? n[2] / l : 0.0f;
        };

        // what is solid: triangles, and brushes that hold a player
        const auto& c = *p.c;
        for (int i = 0; i < c.partitionCount; i++)
            for (int t = 0; t < c.partitions[i].triCount && p.partitionHolds[i] & STOPS && !p.dropPartitions.contains(i); t++)
            {
                if (const auto b = p.bareTriangles.find(i); b != p.bareTriangles.end() && b->second[t])
                    continue;
                float v[3][3];
                for (int j = 0; j < 3; j++)
                    for (int a = 0; a < 3; a++)
                        v[j][a] = c.verts[c.triIndices[(c.partitions[i].firstTri + t) * 3 + j] + c.partitions[i].firstVertSegment * 1024u].v[a];
                if (std::fabs(up(v)) > 0.4f)
                    flat(v, [&](const size_t n, const float z) { solid[n].push_back({z - 20, z}); });
                else // a slope too steep to stand on: a wall
                {
                    const float reach = std::max({std::hypot(v[1][0] - v[0][0], v[1][1] - v[0][1], v[1][2] - v[0][2]), std::hypot(v[2][0] - v[0][0], v[2][1] - v[0][1], v[2][2] - v[0][2]), 1.0f});
                    const int m = std::min(400, static_cast<int>(reach / 14) + 1);
                    for (int a = 0; a <= m; a++)
                        for (int b = 0; a + b <= m; b++)
                        {
                            float q[3];
                            for (int k = 0; k < 3; k++)
                                q[k] = v[0][k] + static_cast<float>(a) / static_cast<float>(m) * (v[1][k] - v[0][k]) + static_cast<float>(b) / static_cast<float>(m) * (v[2][k] - v[0][k]);
                            const int x = static_cast<int>(std::floor((q[0] - p.solid.x0) / CELL)), y = static_cast<int>(std::floor((q[1] - p.solid.y0) / CELL));
                            if (x >= 0 && y >= 0 && x < nx && y < ny)
                                chest[cell(x, y)].push_back({{q[0], q[1]}, {8, 8}, q[2] - 10, q[2] + 10, nullptr});
                        }
                }
            }
        for (unsigned i = 0; i < c.info.numBrushes; i++)
        {
            const auto& b = c.info.brushBounds[i];
            if (!(p.brushHolds[i] & STOPS) || p.dropBrushes.contains(static_cast<int>(i)) || !p.solid.Touches(b))
                continue;
            int x0, x1, y0, y1;
            span(b.midPoint.v[0] - b.halfSize.v[0], b.midPoint.v[0] + b.halfSize.v[0], p.solid.x0, nx, x0, x1);
            span(b.midPoint.v[1] - b.halfSize.v[1], b.midPoint.v[1] + b.halfSize.v[1], p.solid.y0, ny, y0, y1);
            for (int y = y0; y <= y1; y++)
                for (int x = x0; x <= x1; x++)
                {
                    float at[2]{p.solid.x0 + (static_cast<float>(x) + 0.5f) * CELL, p.solid.y0 + (static_cast<float>(y) + 0.5f) * CELL}, lo = b.midPoint.v[2] - b.halfSize.v[2], hi = b.midPoint.v[2] + b.halfSize.v[2];
                    for (int a = 0; a < 2; a++) // thin ones count for the cell they are in
                        at[a] = std::clamp(at[a], b.midPoint.v[a] - b.halfSize.v[a], b.midPoint.v[a] + b.halfSize.v[a]);
                    bool in = true, under = std::fabs(p.solid.x0 + (static_cast<float>(x) + 0.5f) * CELL - b.midPoint.v[0]) <= b.halfSize.v[0] - 12 && std::fabs(p.solid.y0 + (static_cast<float>(y) + 0.5f) * CELL - b.midPoint.v[1]) <= b.halfSize.v[1] - 12; // the whole cell
                    for (int s = 0; in && s < c.info.brushes[i].numsides; s++)
                    {
                        const auto& q = *c.info.brushes[i].sides[s].plane;
                        const float d = q.dist - q.normal[0] * at[0] - q.normal[1] * at[1];
                        under = under && (std::fabs(q.normal[2]) >= 0.001f || d >= 12 * (std::fabs(q.normal[0]) + std::fabs(q.normal[1])));
                        if (std::fabs(q.normal[2]) < 0.001f)
                            in = d >= -CELL / 2;
                        else if (q.normal[2] > 0)
                            hi = std::min(hi, d / q.normal[2]);
                        else
                            lo = std::max(lo, d / q.normal[2]);
                    }
                    if (hi > lo)
                        chest[cell(x, y)].push_back({{b.midPoint.v[0], b.midPoint.v[1]}, {b.halfSize.v[0], b.halfSize.v[1]}, lo, hi, &c.info.brushes[i]});
                    if (in && hi > lo)
                        solid[cell(x, y)].push_back({lo, hi, under});
                }
        }

        // what is seen
        const auto& g = *p.g;
        double sense = 0;
        const auto seen = [&](const auto& use)
        {
            for (auto i = 0u; i < g.dpvs.litOpaqueSurfsEnd; i++)
            {
                const auto& f = g.dpvs.surfaces[i];
                const std::string_view name(f.material->info.name);
                if (!p.solid.Touches(g.dpvs.surfacesBounds[i].bounds) || p.dropSurfaces.contains(static_cast<int>(i)) || p.Omits(g.dpvs.surfacesBounds[i].bounds) || name.find("sky") != std::string_view::npos || name.find("cloud") != std::string_view::npos)
                    continue;
                for (unsigned t = 0; t < f.tris.triCount; t++)
                {
                    float v[3][3];
                    for (int j = 0; j < 3; j++)
                        for (int a = 0; a < 3; a++)
                            v[j][a] = g.draw.vd.vertices[f.tris.firstVertex + g.draw.indices[f.tris.baseIndex + t * 3 + j]].xyz[a];
                    use(v, up(v));
                }
            }
        };
        seen([&](const float (*v)[3], const float n) // which way round their corners go: most of what lies flat near the ground is ground
            {
                if (std::fabs(n) > 0.9f && std::fabs(v[0][2]) < 60)
                    sense += (n > 0 ? 1 : -1) * std::fabs(static_cast<double>(v[1][0] - v[0][0]) * (v[2][1] - v[0][1]) - static_cast<double>(v[2][0] - v[0][0]) * (v[1][1] - v[0][1]));
            });
        const auto both = [&](const auto& use)
        {
            seen(use);
            for (const auto& b : p.backs)
            {
                const float one[3][3]{{b.a[0], b.a[1], b.from}, {b.b[0], b.b[1], b.from}, {b.b[0], b.b[1], b.to}}, two[3][3]{{b.a[0], b.a[1], b.from}, {b.b[0], b.b[1], b.to}, {b.a[0], b.a[1], b.to}};
                use(one, 0.0f);
                use(two, 0.0f);
            }
            for (const auto& t : p.panes)
            {
                const float one[3][3]{{t[0][0], t[0][1], t[0][2]}, {t[1][0], t[1][1], t[1][2]}, {t[2][0], t[2][1], t[2][2]}};
                use(one, up(one));
            }
        };
        both([&](const float (*v)[3], const float n0)
            {
                const float n = sense < 0 ? -n0 : n0;
                if (n > 0.55f)
                    flat(v,
                         [&](const size_t at, const float z)
                         {
                             if (z > LOW && z < HIGH)
                                 floors[at].push_back(z);
                         });
                else if (std::fabs(n) < 0.35f)
                {
                    const float reach = std::max({std::hypot(v[1][0] - v[0][0], v[1][1] - v[0][1], v[1][2] - v[0][2]), std::hypot(v[2][0] - v[0][0], v[2][1] - v[0][1], v[2][2] - v[0][2]), 1.0f});
                    const int m = std::min(400, static_cast<int>(reach / 12) + 1);
                    for (int a = 0; a <= m; a++)
                        for (int b = 0; a + b <= m; b++)
                        {
                            const float s = static_cast<float>(a) / static_cast<float>(m), r = static_cast<float>(b) / static_cast<float>(m);
                            float q[3];
                            for (int k = 0; k < 3; k++)
                                q[k] = v[0][k] + s * (v[1][k] - v[0][k]) + r * (v[2][k] - v[0][k]);
                            const int x = static_cast<int>(std::floor((q[0] - p.solid.x0) / CELL * FINE)), y = static_cast<int>(std::floor((q[1] - p.solid.y0) / CELL * FINE)), z = static_cast<int>(std::floor((q[2] - LOW) / BAND));
                            if (x >= 0 && y >= 0 && x < wx && y < wy && z >= 0 && z < BANDS)
                            {
                                walls[static_cast<size_t>(y) * wx + x].set(z);
                                auto& r_ = reaches[(static_cast<size_t>(y) * wx + x) * BANDS + z];
                                r_ = std::max(r_, static_cast<unsigned char>(std::clamp(q[2] - LOW - static_cast<float>(z) * BAND, 1.0f, BAND)));
                            }
                        }
                }
            });

        for (const auto& r : p.streets) // and the new streets
            for (int y = static_cast<int>(std::lround((r[1] - p.solid.y0) / CELL)); y < static_cast<int>(std::lround((r[3] - p.solid.y0) / CELL)); y++)
                for (int x = static_cast<int>(std::lround((r[0] - p.solid.x0) / CELL)); x < static_cast<int>(std::lround((r[2] - p.solid.x0) / CELL)); x++)
                    floors[cell(x, y)].push_back(r[4]);

        for (size_t at = 0; at < floors.size() && p.sea != Part::DRY; at++) // and the water: one wades in it
            if (floors[at].empty())
                floors[at].push_back(p.sea);

        // a seam between two floors, too narrow to be anything but a trap, is floor as well
        unsigned seams = 0;
        for (int pass = 0; pass < 2; pass++)
        {
            std::vector<std::pair<size_t, float>> more;
            for (int y = 0; y < ny; y++)
                for (int x = 0; x < nx; x++)
                    for (const auto& [dx, dy] : {std::pair{1, 0}, {0, 1}})
                        for (const auto& [before, after] : {std::pair{1, 1}, {1, 2}, {2, 1}})
                        {
                            if (x - dx * before < 0 || y - dy * before < 0 || x + dx * after >= nx || y + dy * after >= ny)
                                continue;
                            for (const float a : floors[cell(x - dx * before, y - dy * before)])
                                for (const float b : floors[cell(x + dx * after, y + dy * after)])
                                    if (std::fabs(a - b) < 20 && std::ranges::none_of(floors[cell(x, y)], [&](const float z) { return std::fabs(z - (a + b) / 2) < 24; }))
                                        more.emplace_back(cell(x, y), std::min(a, b));
                        }
            for (const auto& [at, z] : more)
                if (std::ranges::none_of(floors[at], [&](const float o) { return std::fabs(o - z) < 24; }))
                {
                    floors[at].push_back(z);
                    seams++;
                }
        }
        con::info("  seams: {} cells between two floors are floor", seams);

        // cells of one height become one box as far as they go
        std::map<std::pair<int, int>, std::vector<char>> todo; // bottom and top in units of 4
        const auto mark = [&](const size_t at, const float lo, const float hi)
        {
            const int top = static_cast<int>(std::lround(hi / 8)) * 2; // (by eights: every flat floor of these maps lies on one, and a slope is not a box for each hand's breadth)
            auto& m = todo[{top - static_cast<int>(std::lround((hi - lo) / 4)), top}];
            m.resize(solid.size());
            m[at] = 1;
        };
        unsigned open = 0, bare = 0, all = 0;
        const auto within = [&](const size_t at, const float lo, const float hi)
        {
            return std::ranges::any_of(solid[at], [&](const Span& s) { return s.lo <= hi && s.hi >= lo; });
        };
        for (size_t at = 0; at < solid.size(); at++)
        {
            auto& f = floors[at];
            std::ranges::sort(f);
            f.erase(std::unique(f.begin(), f.end(), [](const float a, const float b) { return b - a < 10; }), f.end());
            for (const float z : f)
            {
                if (std::ranges::any_of(f, [&](const float o) { return o > z + 10 && o < z + 44; }))
                    continue; // (another floor so close over it: nobody fits in between)
                all++;
                p.floorSeen.push_back({p.solid.x0 + (static_cast<float>(at % nx) + 0.5f) * CELL, p.solid.y0 + (static_cast<float>(at / nx) + 0.5f) * CELL, z});
                if (std::ranges::any_of(solid[at], [&](const Span& s) { return s.under && s.hi > z - 10 && s.lo < z + 4; }))
                    continue;
                open++;
                mark(at, z - 24, z);
            }
        }
        // solid from side to side at the height of a chest, in the finer cells
        const auto held = [&](const float px, const float py, const float lo, const float hi)
        {
            const int x = static_cast<int>(std::floor((px - p.solid.x0) / CELL)), y = static_cast<int>(std::floor((py - p.solid.y0) / CELL));
            if (x < 0 || y < 0 || x >= nx || y >= ny)
                return true;
            return std::ranges::any_of(chest[cell(x, y)], [&](const Solid& s) { return std::fabs(px - s.at[0]) <= s.half[0] + 6 && std::fabs(py - s.at[1]) <= s.half[1] + 6 && s.lo <= hi && s.hi >= lo && s.Has(px, py); });
        };
        std::map<std::pair<int, int>, std::vector<char>> fronts;
        for (int y = FINE; y + FINE < wy; y++)
            for (int x = FINE; x + FINE < wx; x++)
            {
                const auto at = static_cast<size_t>(y) * wx + x;
                if (walls[at].none())
                    continue;
                std::vector<float> feet; // the ground beside it: all of it, a wall by a cutting has the street over it and the rails at its foot (until 29 December only what was most like the street)
                for (int j = -1; j <= 1; j++)
                    for (int i = -1; i <= 1; i++)
                        for (const float z : floors[cell(x / FINE + i, y / FINE + j)])
                            if (std::ranges::none_of(feet, [&](const float o) { return std::fabs(o - z) < 10; }))
                                feet.push_back(z);
                for (const float foot : feet)
                {
                    if (foot > HIGH - 160)
                        continue;
                    int high = 0;
                    for (const float up_ : {28.0f, 44.0f, 60.0f})
                        high += walls[at].test(std::clamp(static_cast<int>((foot + up_ - LOW) / BAND), 0, BANDS - 1));
                    if (high < 2)
                        continue;
                    const float px = p.solid.x0 + (static_cast<float>(x) + .5f) * CELL / FINE, py = p.solid.y0 + (static_cast<float>(y) + .5f) * CELL / FINE;
                    if (held(px, py, foot + 36, foot + 56))
                        continue;
                    bare++;
                    int top = static_cast<int>((foot + 44 - LOW) / BAND); // as high as it is to be seen, and no higher (until 29 December the edge of a platform was solid to far over one's head)
                    while (top + 1 < BANDS && (walls[at].test(top + 1) || (top + 2 < BANDS && walls[at].test(top + 2))) && LOW + static_cast<float>(top + 2) * BAND < foot + 168)
                        top++;
                    while (top > 0 && !walls[at].test(top))
                        top--;
                    const float over = LOW + static_cast<float>(top) * BAND + reaches[at * BANDS + top];
                    // what one could look or climb over ends where it is seen to; what is far over one's head may end a little lower, and so be one with what stands beside it (there is only room for so many)
                    const bool tall = over > foot + 168;
                    auto& m = fronts[{static_cast<int>(std::floor((foot - 8) / 32)) * 8, tall ? static_cast<int>(std::floor((foot + 168) / 32)) * 8 : static_cast<int>(std::floor((over + 1) / 4))}];
                    m.resize(walls.size());
                    m[at] = 1;
                }
            }
        std::vector<Bounds> boxes;
        const auto join = [&](auto& list, const int across, const int up_, const float size)
        {
            for (auto& [z, m] : list)
                for (int y = 0; y < up_; y++)
                    for (int x = 0; x < across; x++)
                    {
                        const auto on = [&](const int a, const int b) -> char&
                        {
                            return m[static_cast<size_t>(b) * across + a];
                        };
                        if (!on(x, y))
                            continue;
                        int w = 1, h = 1;
                        while (x + w < across && on(x + w, y))
                            w++;
                        for (bool more = true; more && y + h < up_; h += more)
                            for (int i = 0; more && i < w; i++)
                                more = on(x + i, y + h) != 0;
                        for (int j = 0; j < h; j++)
                            for (int i = 0; i < w; i++)
                                on(x + i, y + j) = 0;
                        Bounds b;
                        const float lo[3]{p.solid.x0 + static_cast<float>(x) * size, p.solid.y0 + static_cast<float>(y) * size, static_cast<float>(z.first) * 4}, hi[3]{lo[0] + static_cast<float>(w) * size, lo[1] + static_cast<float>(h) * size, static_cast<float>(z.second) * 4};
                        for (int a = 0; a < 3; a++)
                        {
                            b.midPoint.v[a] = (lo[a] + hi[a]) / 2 + p.move[a];
                            b.halfSize.v[a] = (hi[a] - lo[a]) / 2;
                        }
                        boxes.push_back(b);
                    }
        };
        join(todo, nx, ny, CELL);
        join(fronts, wx, wy, CELL / FINE);
        const auto near_ = boxes.size();
        Outskirts(p, sense, boxes);
        con::info("  outskirts: {} boxes", boxes.size() - near_);
        for (auto b : p.rest)
        {
            for (int a = 0; a < 3; a++)
                b.midPoint.v[a] += p.move[a];
            boxes.push_back(b);
        }
        if (!p.lanes.empty())
        {
            size_t lowered = 0, before = boxes.size();
            std::erase_if(boxes,
                          [&](Bounds& b)
                          {
                              const float floor_ = InLane(p, b, 1);
                              if (floor_ == 0)
                                  return false;
                              const float foot = b.midPoint.v[2] - b.halfSize.v[2];
                              if (floor_ - foot < 4)
                                  return true;
                              b.midPoint.v[2] = (floor_ + foot) / 2; // (what holds somebody up beside the rails stays, as high as the vehicle's floor)
                              b.halfSize.v[2] = (floor_ - foot) / 2;
                              lowered++;
                              return false;
                          });
            con::info("  lanes: {} of our boxes taken out of them, {} made lower", before - boxes.size(), lowered);
        }
        con::info("  ground: {} of {} places seen had nothing solid, {} pieces of wall; {} boxes", open, all, bare, boxes.size());
        return boxes;
    }

    clipMap_t* Joiner::Clip(AssetCreationContext& context)
    {
        for (auto& p : m_parts)
        {
            Holds(p);
            Unseen(p);
        }
        auto* w = m_memory.Alloc<clipMap_t>();
        const auto& first = *m_parts[0].c;
        *w = first;
        w->name = m_memory.Dup(m_name.c_str());

        std::vector<cplane_s> planes;
        std::map<std::array<uint32_t, 5>, unsigned> planeKnown;
        const auto plane = [&](cplane_s q, const float* move)
        {
            if (move)
                q.dist += q.normal[0] * move[0] + q.normal[1] * move[1] + q.normal[2] * move[2];
            std::array<uint32_t, 5> key{};
            std::memcpy(key.data(), &q, 17);
            const auto [at, fresh] = planeKnown.try_emplace(key, static_cast<unsigned>(planes.size()));
            if (fresh)
                planes.push_back(q);
            return at->second;
        };
        std::vector<ClipMaterial> materials;
        std::map<std::tuple<std::string, int, int>, unsigned> materialKnown;
        std::vector<std::vector<unsigned>> materialOf;
        for (const auto& p : m_parts)
        {
            auto& of = materialOf.emplace_back();
            for (auto i = 0u; i < p.c->info.numMaterials; i++)
            {
                const auto& m = p.c->info.materials[i];
                const auto [at, fresh] = materialKnown.try_emplace({m.name, m.surfaceFlags, m.contents}, static_cast<unsigned>(materials.size()));
                if (fresh)
                {
                    materials.push_back(m);
                    materials.back().name = m_memory.Dup(m.name);
                }
                of.push_back(at->second);
            }
        }

        // pointers into lists that still grow are kept as numbers till the end
        std::vector<cbrushside_t> sides;
        std::vector<unsigned> sidePlane;
        std::vector<cbrushedge_t> edges;
        std::vector<cbrush_t> brushes;
        std::vector<int> brushSide, brushEdge;
        std::vector<Bounds> brushBounds;
        std::vector<int> brushContents;
        std::vector<cLeafBrushNode_s> leafNodes(1);
        std::vector<int> leafNodeList(1, -1);
        std::vector<unsigned short> leafBrushes;
        std::vector<cNode_t> nodes;
        std::vector<unsigned> nodePlane;
        std::vector<cLeaf_t> leafs;
        std::vector<CollisionAabbTree> trees;
        std::vector<CollisionPartition> partitions;
        std::vector<int> partitionBorder;
        std::vector<CollisionBorder> borders;
        std::vector<unsigned short> triangles;
        std::vector<unsigned char> walkable;
        std::vector<vec3_t> verts;
        std::memset(static_cast<void*>(leafNodes.data()), 0, sizeof(cLeafBrushNode_s));
        std::memset(static_cast<void*>(&leafNodes[0]), 0, sizeof(cLeafBrushNode_s));

        // a brush of no substance far below, for lists that would otherwise be empty
        {
            cbrush_t b{};
            brushes.push_back(b);
            brushSide.push_back(-1);
            brushEdge.push_back(-1);
            Bounds far{};
            far.midPoint.v[2] = -100000;
            far.halfSize.v[0] = far.halfSize.v[1] = far.halfSize.v[2] = 1;
            brushBounds.push_back(far);
            brushContents.push_back(0);
        }

        std::vector<std::vector<int>> brushOf(m_parts.size());
        for (size_t k = 0; k < m_parts.size(); k++)
            brushOf[k].assign(m_parts[k].c->info.numBrushes, -1);

        const auto brush = [&](const size_t k, const int old, const bool moved) -> int
        {
            auto& p = m_parts[k];
            if (p.dropBrushes.contains(old) || (moved && !p.solid.Touches(p.c->info.brushBounds[old])))
                return 0;
            auto& of = brushOf[k][old];
            if (of >= 0)
                return of;
            const auto& f = p.c->info;
            cbrush_t b = f.brushes[old];
            of = static_cast<int>(brushes.size());
            b.glassPieceIndex = 0;
            brushSide.push_back(b.numsides ? static_cast<int>(sides.size()) : -1);
            unsigned e = 0;
            for (int s = 0; s < b.numsides; s++)
            {
                auto x = b.sides[s];
                e = std::max<unsigned>(e, x.firstAdjacentSideOffset + x.edgeCount);
                sidePlane.push_back(plane(*x.plane, moved ? p.move : nullptr));
                x.plane = nullptr;
                x.materialNum = static_cast<unsigned short>(materialOf[k][x.materialNum]);
                sides.push_back(x);
            }
            for (int d = 0; d < 2; d++)
                for (int a = 0; a < 3; a++)
                {
                    e = std::max<unsigned>(e, b.firstAdjacentSideOffsets[d][a] + b.edgeCount[d][a]);
                    if (b.axialMaterialNum[d][a] >= 0)
                        b.axialMaterialNum[d][a] = static_cast<short>(materialOf[k][b.axialMaterialNum[d][a]]);
                }
            brushEdge.push_back(e ? static_cast<int>(edges.size()) : -1);
            if (e)
                edges.insert(edges.end(), b.baseAdjacentSide, b.baseAdjacentSide + e);
            b.sides = nullptr;
            b.baseAdjacentSide = nullptr;
            brushes.push_back(b);
            brushBounds.push_back(moved ? Moved(f.brushBounds[old], p.move) : f.brushBounds[old]);
            brushContents.push_back(f.brushContents[old]);
            return of;
        };

        // the ground and the walls that were only a picture, as brushes among the map's own
        std::vector<std::vector<int>> own(m_parts.size());
        std::unordered_set<int> added;
        int boxEdges = -1; // (one table for all of them)
        for (size_t k = 0; k < m_parts.size(); k++)
        {
            short stone = 0;
            for (size_t i = 0; i < materials.size() && !stone; i++)
                if (materials[i].contents & 1 && std::string_view(materials[i].name).find("concrete") != std::string_view::npos)
                    stone = static_cast<short>(i);
            auto boxes = m_parts[k].bareGround ? std::vector<Bounds>() : Ground(m_parts[k]);
            for (const auto& b : m_parts[k].bring)
            {
                const Part* from = nullptr;
                if (const auto* like = b.solid > 0 ? Like(b.model, from) : nullptr)
                {
                    auto r = Room(b, *like->model);
                    const float bottom = r.midPoint.v[2] - r.halfSize.v[2];
                    r.halfSize.v[2] *= b.solid;
                    r.midPoint.v[2] = bottom + r.halfSize.v[2];
                    r.halfSize.v[0] *= .92f;
                    r.halfSize.v[1] *= .92f;
                    boxes.push_back(r);
                }
            }
            for (const auto& b : boxes)
            {
                cbrush_t x{};
                for (auto& side : x.axialMaterialNum)
                    for (auto& a : side)
                        a = stone;
                static constexpr cbrushedge_t TOUCH[24]{2, 4, 3, 5, 5, 3, 4, 2, 5, 1, 4, 0, 0, 4, 1, 5, 0, 2, 1, 3, 3, 1, 2, 0};
                if (boxEdges < 0)
                {
                    boxEdges = static_cast<int>(edges.size());
                    edges.insert(edges.end(), std::begin(TOUCH), std::end(TOUCH));
                }
                for (int d = 0; d < 2; d++)
                    for (int a = 0; a < 3; a++)
                    {
                        x.firstAdjacentSideOffsets[d][a] = static_cast<unsigned char>(a * 8 + d * 4);
                        x.edgeCount[d][a] = 4;
                    }
                own[k].push_back(static_cast<int>(brushes.size()));
                added.insert(static_cast<int>(brushes.size()));
                brushes.push_back(x);
                brushSide.push_back(-1);
                brushEdge.push_back(boxEdges);
                brushBounds.push_back(b);
                brushContents.push_back(0x8000001);
            }
        }
        // solid things of our own that are cut out of a box by planes
        for (size_t k = 0; k < m_parts.size(); k++)
        {
            short stone = 0;
            for (size_t i = 0; i < materials.size() && !stone; i++)
                if (materials[i].contents & 1 && std::string_view(materials[i].name).find("concrete") != std::string_view::npos)
                    stone = static_cast<short>(i);
            for (const auto& s : m_parts[k].solids)
            {
                // every side as a polygon: which others it touches, and in which order, seen from outside, clockwise
                std::vector<std::array<float, 4>> all;
                for (int side = 0; side < 6; side++)
                {
                    std::array<float, 4> q{};
                    q[side / 2] = side & 1 ? 1.0f : -1.0f;
                    q[3] = side & 1 ? s.box[3 + side / 2] : -s.box[side / 2];
                    all.push_back(q);
                }
                for (auto c : s.cut)
                {
                    const float l = std::sqrt(c[0] * c[0] + c[1] * c[1] + c[2] * c[2]);
                    for (auto& a : c)
                        a /= l;
                    all.push_back(c);
                }
                cbrush_t x{};
                for (auto& side : x.axialMaterialNum)
                    for (auto& a : side)
                        a = stone;
                std::vector<cbrushedge_t> touch;
                std::vector<std::pair<unsigned char, unsigned char>> list;
                Bounds bounds{};
                float lo[3]{1e9f, 1e9f, 1e9f}, hi[3]{-1e9f, -1e9f, -1e9f};
                for (size_t i = 0; i < all.size(); i++)
                {
                    const auto& n = all[i];
                    const int least = std::fabs(n[0]) < std::fabs(n[1]) ? (std::fabs(n[0]) < std::fabs(n[2]) ? 0 : 2) : (std::fabs(n[1]) < std::fabs(n[2]) ? 1 : 2);
                    double u[3]{}, v[3], e[3]{};
                    e[least] = 1;
                    const double d = n[least];
                    double l = 0;
                    for (int a = 0; a < 3; a++)
                        u[a] = e[a] - d * n[a], l += u[a] * u[a];
                    for (auto& a : u)
                        a /= std::sqrt(l);
                    for (int a = 0; a < 3; a++)
                        v[a] = n[(a + 1) % 3] * u[(a + 2) % 3] - n[(a + 2) % 3] * u[(a + 1) % 3];
                    struct Point
                    {
                        double p[3];
                        int with; // the side that the edge from here on lies against
                    };
                    std::vector<Point> poly;
                    for (const auto& [a, b] : {std::pair{-1, -1}, std::pair{-1, 1}, std::pair{1, 1}, std::pair{1, -1}}) // clockwise from outside
                    {
                        Point q{};
                        q.with = -1;
                        for (int c = 0; c < 3; c++)
                            q.p[c] = n[c] * static_cast<double>(n[3]) + (u[c] * a + v[c] * b) * 600000;
                        poly.push_back(q);
                    }
                    for (size_t j = 0; j < all.size() && poly.size() > 2; j++)
                    {
                        if (j == i)
                            continue;
                        const auto& m = all[j];
                        std::vector<Point> now;
                        const auto out = [&](const Point& q)
                        {
                            return q.p[0] * m[0] + q.p[1] * m[1] + q.p[2] * m[2] - m[3];
                        };
                        for (size_t a = 0; a < poly.size(); a++)
                        {
                            const auto &q = poly[a], &r = poly[(a + 1) % poly.size()];
                            const double dq = out(q), dr = out(r);
                            const auto between = [&](const int with)
                            {
                                Point o{};
                                for (int c = 0; c < 3; c++)
                                    o.p[c] = q.p[c] + (r.p[c] - q.p[c]) * dq / (dq - dr);
                                o.with = with;
                                return o;
                            };
                            if (dq <= .01)
                            {
                                now.push_back(q);
                                if (dr > .01)
                                    now.push_back(between(static_cast<int>(j)));
                            }
                            else if (dr <= .01)
                                now.push_back(between(q.with));
                        }
                        poly.swap(now);
                    }
                    const auto from = static_cast<unsigned char>(touch.size());
                    if (poly.size() > 2)
                        for (size_t a = 0; a < poly.size(); a++)
                        {
                            for (int c = 0; c < 3; c++)
                            {
                                lo[c] = std::min(lo[c], static_cast<float>(poly[a].p[c]));
                                hi[c] = std::max(hi[c], static_cast<float>(poly[a].p[c]));
                            }
                            if (std::hypot(poly[a].p[0] - poly[(a + 1) % poly.size()].p[0], poly[a].p[1] - poly[(a + 1) % poly.size()].p[1], poly[a].p[2] - poly[(a + 1) % poly.size()].p[2]) > .05)
                                touch.push_back(static_cast<cbrushedge_t>(poly[a].with));
                        }
                    list.emplace_back(from, static_cast<unsigned char>(touch.size() - from));
                }
                if (lo[0] >= hi[0] || touch.size() > 255)
                {
                    con::error("\"{}\": something solid at {} {} {} is nothing", m_name, s.box[0], s.box[1], s.box[2]);
                    continue;
                }
                for (int a = 0; a < 3; a++)
                {
                    bounds.midPoint.v[a] = (lo[a] + hi[a]) / 2 + m_parts[k].move[a];
                    bounds.halfSize.v[a] = (hi[a] - lo[a]) / 2;
                    for (int d = 0; d < 2; d++)
                    {
                        x.firstAdjacentSideOffsets[d][a] = list[a * 2 + d].first;
                        x.edgeCount[d][a] = list[a * 2 + d].second;
                    }
                }
                x.numsides = static_cast<unsigned short>(s.cut.size());
                brushSide.push_back(s.cut.empty() ? -1 : static_cast<int>(sides.size()));
                for (size_t i = 6; i < all.size(); i++)
                {
                    cplane_s q{};
                    for (int a = 0; a < 3; a++)
                        q.normal[a] = all[i][a];
                    q.dist = all[i][3];
                    q.type = 3; // (on no axis)
                    cbrushside_t y{};
                    y.materialNum = static_cast<unsigned short>(stone);
                    y.firstAdjacentSideOffset = list[i].first;
                    y.edgeCount = list[i].second;
                    sidePlane.push_back(plane(q, m_parts[k].move));
                    sides.push_back(y);
                }
                brushEdge.push_back(static_cast<int>(edges.size()));
                edges.insert(edges.end(), touch.begin(), touch.end());
                own[k].push_back(static_cast<int>(brushes.size()));
                added.insert(static_cast<int>(brushes.size()));
                brushes.push_back(x);
                brushBounds.push_back(bounds);
                brushContents.push_back(0x8000001);
            }
            if (!m_parts[k].solids.empty())
                con::info("  solids: {} of our own", m_parts[k].solids.size());
        }
        // what a script moves about
        std::vector<std::vector<int>> padOf;
        for (const auto& boxes : m_pads)
        {
            auto& list = padOf.emplace_back();
            const auto like = added.empty() ? 0 : *added.begin();
            for (const auto& b : boxes)
            {
                list.push_back(static_cast<int>(brushes.size()));
                const auto same = brushes[like];
                brushes.push_back(same);
                brushSide.push_back(-1);
                brushEdge.push_back(brushEdge[like]);
                brushBounds.push_back(b);
                brushContents.push_back(0x8000001);
            }
        }
        const std::function<void(std::vector<int>)> grow = [&](std::vector<int> list)
        {
            const auto at = leafNodes.size();
            leafNodes.emplace_back();
            leafNodeList.push_back(-1);
            std::memset(static_cast<void*>(&leafNodes[at]), 0, sizeof(cLeafBrushNode_s));
            leafNodes[at].contents = 1;
            float lo[2]{1e9f, 1e9f}, hi[2]{-1e9f, -1e9f};
            for (const auto i : list)
                for (int a = 0; a < 2; a++)
                {
                    lo[a] = std::min(lo[a], brushBounds[i].midPoint.v[a]);
                    hi[a] = std::max(hi[a], brushBounds[i].midPoint.v[a]);
                }
            const int axis = hi[1] - lo[1] > hi[0] - lo[0];
            if (list.size() <= 6 || hi[axis] - lo[axis] < 1)
            {
                leafNodeList[at] = static_cast<int>(leafBrushes.size());
                for (const auto i : list)
                    leafBrushes.push_back(static_cast<unsigned short>(i));
                leafNodes[at].leafBrushCount = static_cast<short>(list.size());
                return;
            }
            std::ranges::sort(list, [&](const int a, const int b) { return brushBounds[a].midPoint.v[axis] < brushBounds[b].midPoint.v[axis]; });
            const std::vector<int> below(list.begin(), list.begin() + static_cast<long long>(list.size() / 2)), above(list.begin() + static_cast<long long>(list.size() / 2), list.end());
            float top = -1e9f, bottom = 1e9f; // how far the lower half reaches up, and the upper one down
            for (const auto i : below)
                top = std::max(top, brushBounds[i].midPoint.v[axis] + brushBounds[i].halfSize.v[axis]);
            for (const auto i : above)
                bottom = std::min(bottom, brushBounds[i].midPoint.v[axis] - brushBounds[i].halfSize.v[axis]);
            leafNodes[at].axis = static_cast<unsigned char>(axis);
            leafNodes[at].data.children.dist = (top + bottom) / 2;
            leafNodes[at].data.children.range = (bottom - top) / 2 - 1; // (half the gap between the two, as the engine wants it: less than nothing where they overlap)
            leafNodes[at].data.children.childOffset[0] = static_cast<unsigned short>(leafNodes.size() - at);
            grow(above);
            leafNodes[at].data.children.childOffset[1] = static_cast<unsigned short>(leafNodes.size() - at);
            grow(below);
        };

        unsigned holes = 0;
        // a leaf's own little tree of brushes, copied whole
        const auto leafTree = [&](const size_t k, const int root, const bool moved) -> int
        {
            if (!root)
                return 0;
            const auto& f = m_parts[k].c->info;
            int last = root;
            unsigned visited = 0;
            const std::function<void(int)> walk = [&](const int n)
            {
                visited++;
                last = std::max(last, n);
                const auto& x = f.leafbrushNodes[n];
                if (x.leafBrushCount > 0)
                    return;
                if (x.leafBrushCount < 0)
                    walk(n + 1);
                for (const auto o : x.data.children.childOffset)
                    if (o)
                        walk(n + o);
            };
            walk(root);
            if (visited != static_cast<unsigned>(last - root + 1))
                holes++;
            const auto to = static_cast<int>(leafNodes.size());
            for (int n = root; n <= last; n++)
            {
                auto x = f.leafbrushNodes[n];
                int list = -1;
                if (x.leafBrushCount > 0)
                {
                    const auto* b = x.data.leaf.brushes;
                    list = static_cast<int>(leafBrushes.size());
                    int count = 0;
                    for (int i = 0; i < x.leafBrushCount; i++)
                        if (const auto id = brush(k, b[i], moved))
                        {
                            leafBrushes.push_back(static_cast<unsigned short>(id));
                            count++;
                        }
                    if (!count)
                    {
                        leafBrushes.push_back(0);
                        count = 1;
                        x.contents = 0;
                    }
                    x.leafBrushCount = static_cast<short>(count);
                    std::memset(static_cast<void*>(&x.data), 0, sizeof(x.data));
                }
                else if (moved)
                    x.data.children.dist += m_parts[k].move[x.axis];
                leafNodes.push_back(x);
                leafNodeList.push_back(list);
            }
            return to;
        };

        std::map<unsigned, unsigned> solidToo; // a material, and the same one holding a player
        const auto firmOf = [&](const unsigned m)
        {
            const auto [i, fresh] = solidToo.try_emplace(m, static_cast<unsigned>(materials.size()));
            if (fresh)
            {
                auto x = materials[m];
                x.contents |= 1;
                materials.push_back(x);
            }
            return i->second;
        };
        const auto nothing = materials.size(); // solid for nobody
        materials.push_back(materials[0]);
        materials.back().name = m_memory.Dup("ncp_nothing");
        materials.back().contents = materials.back().surfaceFlags = 0;

        // triangles: a leaf asks for trees, those for partitions, those for triangles, those for corners
        std::vector<std::vector<int>> partitionOf(m_parts.size());
        std::vector<std::pair<int, unsigned>> partitionFrom; // part, old number
        for (size_t k = 0; k < m_parts.size(); k++)
            partitionOf[k].assign(m_parts[k].c->partitionCount, -1);
        struct Wanted
        {
            size_t k, to;
            int from, firm;
        };
        std::vector<Wanted> wanted; // trees whose children still have to be copied
        const auto tree = [&](const size_t k, const int old, const int firm)
        {
            auto t = m_parts[k].c->aabbTrees[old];
            for (int a = 0; a < 3; a++)
                t.midPoint[a] += m_parts[k].move[a];
            t.materialIndex = static_cast<unsigned short>(firm < 0 ? nothing : firm > 0 ? firmOf(materialOf[k][t.materialIndex]) : materialOf[k][t.materialIndex]);
            if (t.childCount)
                wanted.push_back({k, trees.size(), old, firm});
            else
            {
                auto& n = partitionOf[k][t.u.partitionIndex];
                if (n < 0)
                {
                    n = static_cast<int>(partitionFrom.size());
                    partitionFrom.emplace_back(static_cast<int>(k), static_cast<unsigned>(t.u.partitionIndex));
                }
                t.u.partitionIndex = n;
            }
            trees.push_back(t);
        };

        const auto leaf = [&](const size_t k, const cLeaf_t& old, const bool moved, const std::vector<int>& mine = {})
        {
            auto x = old;
            const auto& p = m_parts[k];
            if (moved)
                x.bounds = Moved(x.bounds, p.move);
            if (mine.empty())
                x.leafBrushNode = leafTree(k, old.leafBrushNode, moved);
            else
            {
                const auto top = leafNodes.size();
                x.leafBrushNode = static_cast<int>(top);
                x.brushContents |= 1;
                bool any = old.leafBrushNode || old.collAabbCount;
                for (const auto i : mine)
                    Grow(x.bounds, brushBounds[i], any);
                if (!old.leafBrushNode)
                    grow(mine);
                else
                {
                    leafNodes.emplace_back(); // both, wherever one is
                    leafNodeList.push_back(-1);
                    std::memset(static_cast<void*>(&leafNodes[top]), 0, sizeof(cLeafBrushNode_s));
                    leafNodes[top].contents = 1 | p.c->info.leafbrushNodes[old.leafBrushNode].contents;
                    leafNodes[top].data.children.range = -1e6f;
                    leafNodes[top].data.children.childOffset[0] = static_cast<unsigned short>(leafNodes.size() - top);
                    grow(mine);
                    if (leafNodes.size() - top > 65535)
                        holes++;
                    leafNodes[top].data.children.childOffset[1] = static_cast<unsigned short>(leafNodes.size() - top);
                    leafTree(k, old.leafBrushNode, moved);
                }
            }
            x.firstCollAabbIndex = static_cast<unsigned short>(trees.size());
            for (int i = 0; i < old.collAabbCount; i++)
            {
                const auto how = p.rootFirm.find(old.firstCollAabbIndex + i);
                const int firm = how == p.rootFirm.end() ? 0 : how->second;
                tree(k, old.firstCollAabbIndex + i, firm);
                if (firm > 0)
                    x.terrainContents |= 1;
            }
            return x;
        };

        leafs.push_back(first.leafs[0]); // nothing at all
        using Region = std::array<float, 6>; // the room a branch of the tree is about: from, to
        constexpr Region EVERYWHERE{-1e9f, -1e9f, -1e9f, 1e9f, 1e9f, 1e9f};
        const std::function<int(size_t, int, Region)> copy = [&](const size_t k, const int child, const Region room) -> int
        {
            const auto& p = m_parts[k];
            if (child < 0)
            {
                static const cLeaf_t EMPTY{};
                const auto& there = p.c->leafs[-1 - child];
                const bool none = child == -1 || !p.solid.Touches(there.bounds) || (!there.leafBrushNode && !there.collAabbCount);
                std::vector<int> mine;
                for (const auto i : own[k])
                {
                    bool in = true;
                    for (int a = 0; a < 3; a++)
                        in = in && brushBounds[i].midPoint.v[a] + brushBounds[i].halfSize.v[a] > room[a] - 1 && brushBounds[i].midPoint.v[a] - brushBounds[i].halfSize.v[a] < room[a + 3] + 1;
                    if (in)
                        mine.push_back(i);
                }
                if (none && mine.empty())
                    return -1;
                leafs.push_back(leaf(k, none ? EMPTY : there, true, mine));
                return -static_cast<int>(leafs.size());
            }
            const auto at = nodes.size();
            nodes.emplace_back();
            nodePlane.push_back(0);
            Region front = room, back = room;
            const auto& cut = *p.c->nodes[child].plane;
            for (int i = 0; i < 3; i++)
                if (cut.normal[i] > 0.9999f)
                    front[i] = back[i + 3] = cut.dist + p.move[i];
                else if (cut.normal[i] < -0.9999f)
                    front[i + 3] = back[i] = -cut.dist + p.move[i];
            for (int i = 0; i < 3; i++)
            {
                front[i] = std::max(front[i], room[i]);
                front[i + 3] = std::min(front[i + 3], room[i + 3]);
                back[i] = std::max(back[i], room[i]);
                back[i + 3] = std::min(back[i + 3], room[i + 3]);
            }
            const int a = copy(k, p.c->nodes[child].children[0], front), b = copy(k, p.c->nodes[child].children[1], back);
            if (a == b && nodes.size() == at + 1)
            {
                nodes.pop_back();
                nodePlane.pop_back();
                return a;
            }
            nodes[at].children[0] = static_cast<short>(a);
            nodes[at].children[1] = static_cast<short>(b);
            nodePlane[at] = plane(*p.c->nodes[child].plane, p.move);
            return static_cast<int>(at);
        };
        const std::function<int(const Between&)> split = [&](const Between& b) -> int
        {
            if (b.part >= 0)
                return copy(b.part, 0, EVERYWHERE);
            const auto at = nodes.size();
            nodes.emplace_back();
            cplane_s q{};
            q.normal[b.axis] = 1;
            q.dist = b.dist;
            q.type = static_cast<unsigned char>(b.axis);
            nodePlane.push_back(plane(q, nullptr));
            const int above = split(*b.above), below = split(*b.below);
            nodes[at].children[0] = static_cast<short>(above);
            nodes[at].children[1] = static_cast<short>(below);
            return static_cast<int>(at);
        };
        split(*m_between);

        // the first part's brush models, as they were
        std::vector<cmodel_t> models(first.cmodels, first.cmodels + first.numSubModels);
        for (size_t m = 1; m < models.size(); m++)
            models[m].leaf = leaf(0, first.cmodels[m].leaf, false);

        // and one for each part: the ground and the walls that were only a picture there
        const auto ofFirst = models.size();
        for (size_t k = 0; k < m_parts.size(); k++)
        {
            cmodel_t model{}; // (its number is kept: nothing but a name in the list of entities)
            models.push_back(model);
        }
        for (const auto& b : m_ghosts)
        {
            cmodel_t model{};
            model.bounds = model.leaf.bounds = b;
            model.radius = std::sqrt(b.halfSize.x * b.halfSize.x + b.halfSize.y * b.halfSize.y + b.halfSize.z * b.halfSize.z);
            models.push_back(model);
        }
        for (const auto& list : padOf)
        {
            static const cLeaf_t EMPTY{};
            cmodel_t model{};
            model.leaf = leaf(0, EMPTY, false, list);
            model.leaf.brushContents = 0x8000001;
            model.bounds = model.leaf.bounds;
            model.radius = model.bounds.halfSize.x * 1.5f;
            models.push_back(model);
        }
        const auto roots = trees.size();
        for (size_t n = 0; n < wanted.size(); n++)
        {
            const auto q = wanted[n];
            const auto& old = m_parts[q.k].c->aabbTrees[q.from];
            const auto child = static_cast<int>(trees.size());
            for (int i = 0; i < old.childCount; i++)
                tree(q.k, old.u.firstChildIndex + i, q.firm);
            trees[q.to].u.firstChildIndex = child;
        }

        // corners in their old order, so that what one partition uses stays close together
        std::vector<std::vector<int>> vertOf(m_parts.size());
        for (size_t k = 0; k < m_parts.size(); k++)
            vertOf[k].assign(m_parts[k].c->vertCount, -1);
        const auto corner = [&](const int k, const CollisionPartition& q, const int n)
        {
            return m_parts[k].c->triIndices[q.firstTri * 3 + n] + q.firstVertSegment * 1024u;
        };
        unsigned lost = 0;
        for (const auto& [k, old] : partitionFrom)
            for (int n = 0; n < m_parts[k].c->partitions[old].triCount * 3; n++)
            {
                const auto v = corner(k, m_parts[k].c->partitions[old], n);
                if (v < vertOf[k].size())
                    vertOf[k][v] = 0;
                else
                    lost++;
            }
        for (size_t k = 0; k < m_parts.size(); k++)
            for (size_t v = 0; v < vertOf[k].size(); v++)
                if (!vertOf[k][v])
                {
                    vertOf[k][v] = static_cast<int>(verts.size());
                    auto x = m_parts[k].c->verts[v];
                    for (int a = 0; a < 3; a++)
                        x.v[a] += m_parts[k].move[a];
                    verts.push_back(x);
                }
        unsigned tooFar = 0;
        for (const auto& [k, old] : partitionFrom)
        {
            const auto& p = m_parts[k];
            auto q = p.c->partitions[old];
            int low = 1 << 30, high = 0;
            for (int n = 0; n < q.triCount * 3; n++)
            {
                const auto v = vertOf[k][corner(k, q, n)];
                low = std::min(low, v);
                high = std::max(high, v);
            }
            const int segment = high < 65536 ? 0 : low / 1024;
            if (segment > 255 || high - segment * 1024 > 65535)
                tooFar++;
            const auto start = triangles.size() / 3;
            const auto off = p.bareTriangles.find(old);
            const bool none = p.dropPartitions.contains(static_cast<int>(old)); // (its tree may stay for what else is in it)
            const auto goes = [&](const int t) { return none || (off != p.bareTriangles.end() && off->second[t]); };
            int stays = 0;
            for (int n = 0; n < q.triCount * 3; n++)
            {
                if (goes(n / 3))
                    continue;
                stays += n % 3 == 0;
                const auto bit = static_cast<unsigned>(q.firstTri * 3 + n), to = static_cast<unsigned>(triangles.size());
                if (to / 8 >= walkable.size())
                    walkable.resize(to / 8 + 1);
                if (p.c->triEdgeIsWalkable[bit / 8] >> (bit % 8) & 1)
                    walkable[to / 8] |= static_cast<unsigned char>(1 << (to % 8));
                triangles.push_back(static_cast<unsigned short>(vertOf[k][corner(k, q, n)] - segment * 1024));
            }
            const auto holds = [&](const CollisionBorder& b) // does an edge of what stays lie on that line?
            {
                if (none)
                    return false;
                if (off == p.bareTriangles.end())
                    return true;
                for (int t = 0; t < q.triCount; t++)
                {
                    int on = 0;
                    for (int j = 0; j < 3 && !goes(t); j++)
                    {
                        const auto& v = p.c->verts[corner(k, q, t * 3 + j)].v;
                        const float at = b.distEq[1] * v[0] - b.distEq[0] * v[1];
                        on += std::fabs(b.distEq[0] * v[0] + b.distEq[1] * v[1] - b.distEq[2]) < 1.0f && at > b.start - 2 && at < b.start + b.length + 2;
                    }
                    if (on > 1)
                        return true;
                }
                return false;
            };
            const auto edges = borders.size();
            for (int n = 0; n < q.borderCount; n++)
            {
                auto b = q.borders[n];
                if (!holds(b))
                    continue;
                b.distEq[2] += b.distEq[0] * p.move[0] + b.distEq[1] * p.move[1];
                b.start += b.distEq[1] * p.move[0] - b.distEq[0] * p.move[1];
                b.zBase += p.move[2];
                borders.push_back(b);
            }
            q.borderCount = static_cast<decltype(q.borderCount)>(borders.size() - edges);
            partitionBorder.push_back(q.borderCount ? static_cast<int>(edges) : -1);
            q.triCount = static_cast<decltype(q.triCount)>(stays);
            q.firstVertSegment = static_cast<unsigned char>(segment);
            q.firstTri = static_cast<int>(start);
            q.borders = nullptr;
            partitions.push_back(q);
        }

        // things standing about that are solid, in a tree of boxes
        std::vector<cStaticModel_s> placed;
        for (const auto& p : m_parts)
            for (auto i = 0u; i < p.c->numStaticModels; i++)
            {
                auto s = p.c->staticModelList[i];
                if (!s.xmodel || !p.solid.Touches(s.absBounds) || (m_look && staged::Look::Moves(*s.xmodel)) || p.gone.contains(Clean(s.xmodel->name) + std::format("@{:.0f},{:.0f},{:.0f}", s.origin[0], s.origin[1], s.origin[2])) || p.dropCollision.contains(static_cast<int>(i)) || Named(Clean(s.xmodel->name), p.dropModels))
                    continue;
                s.xmodel = m_look ? m_look->Of(s.xmodel, *p.zone, context) : Ask<AssetXModel>(s.xmodel->name, context, m_models);
                if (!s.xmodel)
                    continue;
                for (int a = 0; a < 3; a++)
                    s.origin[a] += p.move[a];
                s.absBounds = Moved(s.absBounds, p.move);
                placed.push_back(s);
            }
        std::vector<SModelAabbNode> modelNodes;
        {
            struct Span
            {
                size_t a, b;
            };
            std::vector<Span> spans{{0, placed.size()}};
            modelNodes.emplace_back();
            for (size_t n = 0; n < spans.size(); n++)
            {
                const auto [a, b] = spans[n];
                Bounds box{};
                bool any = false;
                for (auto i = a; i < b; i++)
                    Grow(box, placed[i].absBounds, any);
                modelNodes[n].bounds = box;
                if (b - a <= 8)
                {
                    modelNodes[n].firstChild = static_cast<unsigned short>(a);
                    modelNodes[n].childCount = static_cast<unsigned short>(b - a);
                    continue;
                }
                std::vector<Span> cut{{a, b}};
                for (int pass = 0; pass < 2; pass++)
                {
                    std::vector<Span> next;
                    for (const auto& c : cut)
                    {
                        if (c.b - c.a < 4)
                        {
                            next.push_back(c);
                            continue;
                        }
                        Bounds x{};
                        bool some = false;
                        for (auto i = c.a; i < c.b; i++)
                            Grow(x, placed[i].absBounds, some);
                        const int axis = x.halfSize.y > x.halfSize.x;
                        std::stable_sort(placed.begin() + static_cast<long long>(c.a),
                                         placed.begin() + static_cast<long long>(c.b),
                                         [&](const cStaticModel_s& l, const cStaticModel_s& r)
                                         {
                                             return l.absBounds.midPoint.v[axis] < r.absBounds.midPoint.v[axis];
                                         });
                        next.push_back({c.a, (c.a + c.b) / 2});
                        next.push_back({(c.a + c.b) / 2, c.b});
                    }
                    cut = std::move(next);
                }
                modelNodes[n].firstChild = static_cast<unsigned short>(placed.size() + spans.size());
                modelNodes[n].childCount = static_cast<unsigned short>(cut.size());
                for (const auto& c : cut)
                {
                    spans.push_back(c);
                    modelNodes.emplace_back();
                }
            }
        }

        // every part is a stage, with its own sun
        std::vector<Stage> stages;
        std::vector<TriggerModel> triggers;
        std::vector<TriggerHull> hulls;
        for (size_t k = 0; k < m_parts.size(); k++)
        {
            const auto& p = m_parts[k];
            Stage s{};
            s.name = m_memory.Dup(std::format("stage {}", k).c_str());
            s.sunPrimaryLightIndex = static_cast<unsigned char>(k + 1);
            s.triggerIndex = 1024; // everywhere else
            if (k)
            {
                s.origin[0] = (p.seen.x0 + p.seen.x1) / 2 + p.move[0];
                s.origin[1] = (p.seen.y0 + p.seen.y1) / 2 + p.move[1];
                s.triggerIndex = static_cast<unsigned short>(triggers.size());
                triggers.push_back({0x28004000, 1, static_cast<unsigned short>(hulls.size())});
                TriggerHull h{};
                h.bounds.halfSize.v[0] = (p.seen.x1 - p.seen.x0) / 2;
                h.bounds.halfSize.v[1] = (p.seen.y1 - p.seen.y0) / 2;
                h.bounds.halfSize.v[2] = 30000;
                h.contents = 0x28004000;
                hulls.push_back(h);
            }
            stages.push_back(s);
        }

        // numbers become pointers
        auto& f = w->info;
        auto* planeList = Keep(planes);
        for (size_t i = 0; i < sides.size(); i++)
            sides[i].plane = planeList + sidePlane[i];
        auto* sideList = Keep(sides);
        auto* edgeList = Keep(edges);
        for (size_t i = 0; i < brushes.size(); i++)
        {
            brushes[i].sides = brushSide[i] < 0 ? nullptr : sideList + brushSide[i];
            brushes[i].baseAdjacentSide = brushEdge[i] < 0 ? nullptr : edgeList + brushEdge[i];
        }
        auto* leafBrushList = Keep(leafBrushes);
        for (size_t i = 0; i < leafNodes.size(); i++)
            if (leafNodeList[i] >= 0)
                leafNodes[i].data.leaf.brushes = leafBrushList + leafNodeList[i];
        for (size_t i = 0; i < nodes.size(); i++)
            nodes[i].plane = planeList + nodePlane[i];
        auto* borderList = Keep(borders);
        for (size_t i = 0; i < partitions.size(); i++)
            partitions[i].borders = partitionBorder[i] < 0 ? nullptr : borderList + partitionBorder[i];
        walkable.resize((triangles.size() + 31) / 32 * 4);

        f.planeCount = static_cast<int>(planes.size());
        f.planes = planeList;
        f.numMaterials = static_cast<unsigned>(materials.size());
        f.materials = Keep(materials);
        f.numBrushSides = static_cast<unsigned>(sides.size());
        f.brushsides = sideList;
        f.numBrushEdges = static_cast<unsigned>(edges.size());
        f.brushEdges = edgeList;
        f.leafbrushNodesCount = static_cast<unsigned>(leafNodes.size());
        f.leafbrushNodes = Keep(leafNodes);
        f.numLeafBrushes = static_cast<unsigned>(leafBrushes.size());
        f.leafbrushes = leafBrushList;
        f.numBrushes = static_cast<unsigned short>(brushes.size());
        f.brushes = reinterpret_cast<cbrush_array_t*>(Keep(brushes));
        f.brushBounds = reinterpret_cast<BoundsArray*>(Keep(brushBounds));
        f.brushContents = Keep(brushContents);
        auto* second = m_memory.Alloc<ClipInfo>();
        *second = f;
        w->pInfo = second;
        w->numStaticModels = static_cast<unsigned>(placed.size());
        w->staticModelList = Keep(placed);
        w->smodelNodeCount = static_cast<unsigned short>(modelNodes.size());
        w->smodelNodes = Keep(modelNodes);
        w->numNodes = static_cast<unsigned>(nodes.size());
        w->nodes = Keep(nodes);
        w->numLeafs = static_cast<unsigned>(leafs.size());
        w->leafs = Keep(leafs);
        w->vertCount = static_cast<unsigned>(verts.size());
        w->verts = Keep(verts);
        w->triCount = static_cast<int>(triangles.size() / 3);
        w->triIndices = Keep(triangles);
        w->triEdgeIsWalkable = Keep(walkable);
        w->borderCount = static_cast<int>(borders.size());
        w->borders = borderList;
        w->partitionCount = static_cast<int>(partitions.size());
        w->partitions = Keep(partitions);
        w->aabbTreeCount = static_cast<int>(trees.size());
        w->aabbTrees = Keep(trees);
        bool any = false;
        models[0].bounds = {};
        for (const auto& l : leafs)
            if (l.leafBrushNode || l.collAabbCount)
                Grow(models[0].bounds, l.bounds, any);
        const auto& hb = models[0].bounds.halfSize;
        models[0].radius = std::sqrt(hb.x * hb.x + hb.y * hb.y + hb.z * hb.z);
        for (size_t m = 0; m < models.size(); m++)
            models[m].info = m >= ofFirst || first.cmodels[m].info ? second : nullptr;
        w->numSubModels = static_cast<unsigned>(models.size());
        w->cmodels = Keep(models);
        w->mapEnts = context.LoadDependency<AssetMapEnts>(m_name)->Asset();
        w->stages = Keep(stages);
        w->stageCount = static_cast<unsigned char>(stages.size());
        std::memset(static_cast<void*>(&w->stageTrigger), 0, sizeof(w->stageTrigger));
        w->stageTrigger.count = static_cast<unsigned>(triggers.size());
        w->stageTrigger.models = Keep(triggers);
        w->stageTrigger.hullCount = static_cast<unsigned>(hulls.size());
        w->stageTrigger.hulls = Keep(hulls);
        for (int i = 0; i < 2; i++)
        {
            w->dynEntCount[i] = 0;
            w->dynEntDefList[i] = nullptr;
            w->dynEntPoseList[i] = nullptr;
            w->dynEntClientList[i] = nullptr;
            w->dynEntCollList[i] = nullptr;
        }
        con::info("  solid: {} brushes, {} sides, {} planes, {} materials, {} nodes, {} leaves, {} triangles, {} corners, {} trees ({} roots), {} models standing about, {} stages", brushes.size(), sides.size(), planes.size(), materials.size(), nodes.size(), leafs.size(), triangles.size() / 3, verts.size(), trees.size(), roots, placed.size(), stages.size());
        if (brushes.size() > 65535 || nodes.size() > 32767 || leafs.size() > 32768 || roots > 65535 || materials.size() > 32767 || placed.size() + modelNodes.size() > 65535 || tooFar || lost || holes)
            con::error("  collision does not fit: {} partitions reach too far, {} corners lost, {} broken trees", tooFar, lost, holes);

        // everything solid at a place must be what was solid there before
        const auto at = [](const clipMap_t& c, const float* p)
        {
            int n = c.numNodes ? 0 : -1;
            while (n >= 0)
            {
                const auto& q = *c.nodes[n].plane;
                n = c.nodes[n].children[q.normal[0] * p[0] + q.normal[1] * p[1] + q.normal[2] * p[2] - q.dist >= 0 ? 0 : 1];
            }
            return -1 - n;
        };
        const auto look = [](const clipMap_t& c, const int l, const float* p, const std::unordered_set<int>* without)
        {
            std::array<int64_t, 4> r{}; // brushes round the place, their contents, triangles near it, sum of their corners
            const std::function<void(int)> walk = [&](const int n)
            {
                const auto& x = c.info.leafbrushNodes[n];
                if (x.leafBrushCount > 0)
                {
                    for (int i = 0; i < x.leafBrushCount; i++)
                    {
                        const int b = x.data.leaf.brushes[i];
                        const auto& o = c.info.brushBounds[b];
                        if (without && without->contains(b))
                            continue;
                        bool in = true;
                        for (int a = 0; a < 3; a++)
                            in &= std::fabs(p[a] - o.midPoint.v[a]) <= o.halfSize.v[a];
                        for (int s = 0; in && s < c.info.brushes[b].numsides; s++)
                        {
                            const auto& q = *c.info.brushes[b].sides[s].plane;
                            in = q.normal[0] * p[0] + q.normal[1] * p[1] + q.normal[2] * p[2] <= q.dist;
                        }
                        if (in)
                        {
                            r[0]++;
                            r[1] += c.info.brushContents[b];
                        }
                    }
                    return;
                }
                if (x.leafBrushCount < 0)
                    walk(n + 1);
                const float d = p[x.axis] - x.data.children.dist;
                const float o = .125f - x.data.children.range; // (as the engine does it)
                if (d >= o)
                    walk(n + x.data.children.childOffset[0]);
                else if (-o >= d)
                    walk(n + x.data.children.childOffset[1]);
                else
                {
                    walk(n + x.data.children.childOffset[0]);
                    walk(n + x.data.children.childOffset[1]);
                }
            };
            if (c.leafs[l].leafBrushNode)
                walk(c.leafs[l].leafBrushNode);
            const std::function<void(int)> down = [&](const int n)
            {
                const auto& t = c.aabbTrees[n];
                for (int i = 0; i < t.childCount; i++)
                    down(t.u.firstChildIndex + i);
                if (!t.childCount)
                {
                    const auto& q = c.partitions[t.u.partitionIndex];
                    for (int i = 0; i < q.triCount; i++)
                    {
                        float lo[3]{1e9f, 1e9f, 1e9f}, hi[3]{-1e9f, -1e9f, -1e9f};
                        double sum = 0;
                        for (int j = 0; j < 3; j++)
                        {
                            const auto& v = c.verts[c.triIndices[(q.firstTri + i) * 3 + j] + q.firstVertSegment * 1024u];
                            for (int a = 0; a < 3; a++)
                            {
                                const float d = v.v[a] - p[a];
                                lo[a] = std::min(lo[a], d);
                                hi[a] = std::max(hi[a], d);
                                sum += (j + 1) * (a + 1) * static_cast<double>(d);
                            }
                        }
                        if (lo[0] > 400 || lo[1] > 400 || lo[2] > 4000 || hi[0] < -400 || hi[1] < -400 || hi[2] < -4000)
                            continue;
                        r[2]++;
                        r[3] += std::llround(sum * 16);
                    }
                }
            };
            for (int i = 0; i < c.leafs[l].collAabbCount; i++)
                down(c.leafs[l].firstCollAabbIndex + i);
            return r;
        };
        std::mt19937 dice(2);
        unsigned tried = 0, same = 0, solid = 0, ground = 0;
        for (size_t k = 0; k < m_parts.size(); k++)
            for (int i = 0; i < 6000; i++)
            {
                const auto& p = m_parts[k];
                const auto r = [&](const float a, const float b)
                {
                    return std::round(a + (b - a) * static_cast<float>(dice() % 100000) / 100000.0f) + 0.5f;
                };
                const float from[3]{r(p.solid.x0, p.solid.x1), r(p.solid.y0, p.solid.y1), r(-300, 900)}, to[3]{from[0] + p.move[0], from[1] + p.move[1], from[2] + p.move[2]};
                const auto a = look(*p.c, at(*p.c, from), from, &p.dropBrushes), b = look(*w, at(*w, to), to, &added);
                tried++;
                same += a[0] == b[0] && a[1] == b[1] && a[2] == b[2] && std::llabs(a[3] - b[3]) <= a[2] * 8 + 2; // (the maps are far apart: a 128th of a unit is what is left of the last digit)
                solid += a[0] > 0;
                ground += a[2] > 0;
            }
        (same == tried ? con::info("  collision: {} of {} places are as they were ({} inside something, {} near triangles)", same, tried, solid, ground) : con::error("  collision: only {} of {} places are as they were ({} inside something, {} near triangles)", same, tried, solid, ground));

        // Does every place of ground one sees hold somebody up, in the map as the engine reads it?
        if (brushes.size() < 65536)
        {
            Part whole;
            whole.c = w;
            Holds(whole);
            for (size_t k = 0; k < m_parts.size(); k++)
            {
                unsigned holds = 0, higher = 0; // higher: on something a step above what is seen
                std::string where;
                for (const auto& f : m_parts[k].floorSeen)
                {
                    const float x = f[0] + m_parts[k].move[0], y = f[1] + m_parts[k].move[1], z = f[2] + m_parts[k].move[2];
                    bool ok = false;
                    bool above = false;
                    {
                        constexpr float EXT[3]{15, 15, 35};
                        const float p1[3]{x, y, z + 35 + 25}, p2[3]{x, y, z + 35 - 28}; // the body's middle
                        float best = 1; // how far it gets
                        bool shut = false;
                        const std::function<void(int, const float*, const float*)> fall = [&](const int n, const float* a, const float* b)
                        {
                            const auto& node = w->info.leafbrushNodes[n];
                            if (!(node.contents & 0x2810011))
                                return;
                            if (node.leafBrushCount > 0)
                            {
                                for (int i = 0; i < node.leafBrushCount; i++)
                                {
                                    const int s = node.data.leaf.brushes[i];
                                    if (!(w->info.brushContents[s] & 0x2810011))
                                        continue;
                                    const auto& box = w->info.brushBounds[s];
                                    if (std::fabs(x - box.midPoint.v[0]) >= box.halfSize.v[0] + EXT[0] || std::fabs(y - box.midPoint.v[1]) >= box.halfSize.v[1] + EXT[1])
                                        continue;
                                    float top = box.midPoint.v[2] + box.halfSize.v[2] + EXT[2];
                                    bool in = true;
                                    for (int q = 0; in && q < w->info.brushes[s].numsides; q++)
                                    {
                                        const auto& o = *w->info.brushes[s].sides[q].plane;
                                        const float d = o.dist + std::fabs(o.normal[0]) * EXT[0] + std::fabs(o.normal[1]) * EXT[1] + std::fabs(o.normal[2]) * EXT[2] - o.normal[0] * x - o.normal[1] * y;
                                        if (std::fabs(o.normal[2]) < .001f)
                                            in = d > 0;
                                        else if (o.normal[2] > 0)
                                            top = std::min(top, d / o.normal[2]);
                                    }
                                    if (in && top <= p1[2] + .5f && top >= p2[2])
                                        best = std::min(best, (p1[2] - top) / (p1[2] - p2[2]));
                                    else if (in && top > p1[2] && box.midPoint.v[2] - box.halfSize.v[2] - EXT[2] < p1[2])
                                        shut = true; // a wall is where somebody would be
                                }
                                return;
                            }
                            if (node.leafBrushCount < 0)
                                fall(n + 1, a, b);
                            const int axis = node.axis;
                            const float t1 = a[axis] - node.data.children.dist, t2 = b[axis] - node.data.children.dist, off = EXT[axis] + .125f - node.data.children.range;
                            if (std::min(t1, t2) >= off)
                                return fall(n + node.data.children.childOffset[0], a, b);
                            if (-off >= std::max(t1, t2))
                                return fall(n + node.data.children.childOffset[1], a, b);
                            fall(n + node.data.children.childOffset[0], a, b);
                            fall(n + node.data.children.childOffset[1], a, b);
                        };
                        const std::function<void(int)> room = [&](const int n)
                        {
                            if (n < 0)
                            {
                                const auto& l = w->leafs[-1 - n];
                                if (l.leafBrushNode && l.brushContents & 0x2810011)
                                    fall(l.leafBrushNode, p1, p2);
                                return;
                            }
                            const auto& q = *w->nodes[n].plane;
                            const float hi = q.normal[0] * x + q.normal[1] * y + std::max(q.normal[2] * p1[2], q.normal[2] * p2[2]) - q.dist, lo = q.normal[0] * x + q.normal[1] * y + std::min(q.normal[2] * p1[2], q.normal[2] * p2[2]) - q.dist, off = std::fabs(q.normal[0]) * EXT[0] + std::fabs(q.normal[1]) * EXT[1] + std::fabs(q.normal[2]) * EXT[2] + .125f;
                            if (hi > -off)
                                room(w->nodes[n].children[0]);
                            if (lo < off)
                                room(w->nodes[n].children[1]);
                        };
                        room(0);
                        ok = best < 1 || shut;
                        above = best < 1 && p1[2] - best * (p1[2] - p2[2]) - 35 > z + 6;
                    }
                    for (const float below : {-2.0f, 3.0f, 9.0f, 15.0f, 21.0f, -8.0f, -15.0f, -22.0f})
                    {
                        if (ok)
                            break;
                        above = below < -5;
                        const float q[3]{x, y, z - below};
                        const int l = at(*w, q);
                        const std::function<void(int)> down = [&](const int n)
                        {
                            const auto& t = w->aabbTrees[n];
                            if (ok || std::fabs(x - t.midPoint[0]) > t.halfSize[0] + 1 || std::fabs(y - t.midPoint[1]) > t.halfSize[1] + 1)
                                return;
                            for (int i = 0; i < t.childCount; i++)
                                down(t.u.firstChildIndex + i);
                            if (t.childCount || !(w->info.materials[t.materialIndex].contents & 0x10001))
                                return;
                            const auto& p = w->partitions[t.u.partitionIndex];
                            for (int i = 0; i < p.triCount && !ok; i++)
                            {
                                const float* v[3];
                                for (int j = 0; j < 3; j++)
                                    v[j] = w->verts[w->triIndices[(p.firstTri + i) * 3 + j] + p.firstVertSegment * 1024u].v;
                                const float d = (v[1][0] - v[0][0]) * (v[2][1] - v[0][1]) - (v[2][0] - v[0][0]) * (v[1][1] - v[0][1]);
                                if (std::fabs(d) < .01f)
                                    continue;
                                const float a = ((x - v[0][0]) * (v[2][1] - v[0][1]) - (v[2][0] - v[0][0]) * (y - v[0][1])) / d, b = ((v[1][0] - v[0][0]) * (y - v[0][1]) - (x - v[0][0]) * (v[1][1] - v[0][1])) / d;
                                const float high = v[0][2] + a * (v[1][2] - v[0][2]) + b * (v[2][2] - v[0][2]) - z;
                                ok = a >= -.01f && b >= -.01f && a + b <= 1.01f && high > -27 && high < (above ? 25 : 6);
                            }
                        };
                        for (int i = 0; i < w->leafs[l].collAabbCount && !ok; i++)
                            down(w->leafs[l].firstCollAabbIndex + i);
                        if (ok)
                            break;
                    }
                    holds += ok;
                    higher += ok && above;
                    if (!ok && where.size() < 90)
                        where += std::format(" ({:.0f} {:.0f} {:.0f})", x, y, z);
                }
                const auto all = m_parts[k].floorSeen.size();
                (holds + all / 500 >= all ? con::info("  floor: part {} holds somebody up at {} of {} places one sees, {} of them a step higher{}", k, holds, all, higher, where) : con::error("  floor: part {} holds somebody up at ONLY {} of {} places one sees, {} of them a step higher{}", k, holds, all, higher, where));
            }
            if (!m_solid_file.empty())
            {
                std::ofstream out(m_solid_file, std::ios::binary), what(m_solid_file + ".what");
                const auto put = [&](const auto& v)
                {
                    out.write(reinterpret_cast<const char*>(&v), sizeof(v));
                };
                for (unsigned i = 0; i < w->info.numBrushes; i++)
                    if (whole.brushHolds[i] & STOPS)
                    {
                        const auto& b = w->info.brushes[i];
                        std::string kind = "?";
                        for (const auto& row : w->info.brushes[i].axialMaterialNum)
                            for (const auto m : row)
                                if (m >= 0 && static_cast<unsigned>(m) < w->info.numMaterials)
                                    kind = w->info.materials[m].name;
                        what << std::format("{:x} {}\n", whole.brushHolds[i], kind);
                        put('B');
                        put(static_cast<int>(added.contains(static_cast<int>(i))));
                        put(w->info.brushBounds[i]);
                        put(static_cast<int>(b.numsides));
                        for (int s = 0; s < b.numsides; s++)
                        {
                            put(b.sides[s].plane->normal);
                            put(b.sides[s].plane->dist);
                        }
                    }
                for (int i = 0; i < w->partitionCount; i++)
                    for (int t = 0; t < w->partitions[i].triCount && whole.partitionHolds[i] & STOPS; t++)
                    {
                        what << std::format("{:x} piece{}\n", whole.partitionHolds[i], i);
                        put('T');
                        for (int j = 0; j < 3; j++)
                            put(w->verts[w->triIndices[(w->partitions[i].firstTri + t) * 3 + j] + w->partitions[i].firstVertSegment * 1024u]);
                    }
                for (unsigned i = 0; i < w->numStaticModels; i++)
                {
                    put('M');
                    put(w->staticModelList[i].absBounds);
                }
            }
        }

        // is a border's line where its triangles' edges are?
        unsigned on = 0, along = 0, all = 0;
        for (const auto& q : partitions)
            for (int n = 0; n < q.borderCount; n += 3)
            {
                const auto& b = q.borders[n];
                bool line = false, begin = false;
                for (int i = 0; i < q.triCount * 3; i++)
                {
                    const auto& v = w->verts[w->triIndices[q.firstTri * 3 + i] + q.firstVertSegment * 1024u];
                    if (std::fabs(b.distEq[0] * v.x + b.distEq[1] * v.y - b.distEq[2]) > 0.6f)
                        continue;
                    line = true;
                    const float t = b.distEq[1] * v.x - b.distEq[0] * v.y;
                    begin |= std::fabs(t - b.start) < 1.5f || std::fabs(t - b.start - b.length) < 1.5f;
                }
                all++;
                on += line;
                along += begin;
            }
        con::info("  borders: {} of {} lie on an edge, {} begin or end at a corner", on, all, along);
        return w;
    }

    // ---------------------------------------------------------------- the assets
    template<typename AssetType> class JoinedLoader final : public AssetCreator<AssetType>
    {
    public:
        explicit JoinedLoader(std::shared_ptr<Joiner> joiner)
            : m_joiner(std::move(joiner))
        {
        }

        AssetCreationResult CreateAsset(const std::string& assetName, AssetCreationContext& context) override
        {
            if (!m_joiner->m_search_path.Open(assetName + ".join.json").IsOpen())
                return AssetCreationResult::NoAction();
            if (!m_joiner->Open(assetName))
                return AssetCreationResult::Failure();
            typename AssetType::Type* asset = nullptr;
            const auto& first = m_joiner->Parts()[0];
            Zone* from = first.zone; // names inside an asset are numbers in the list of the zone it was read from
            if constexpr (std::is_same_v<AssetType, AssetGfxWorld>)
                asset = m_joiner->Gfx(context);
            else if constexpr (std::is_same_v<AssetType, AssetClipMap>)
                asset = m_joiner->Clip(context);
            else if constexpr (std::is_same_v<AssetType, AssetComWorld>)
                asset = m_joiner->Com();
            else if constexpr (std::is_same_v<AssetType, AssetFxWorld>)
                asset = m_joiner->Fx();
            else if constexpr (std::is_same_v<AssetType, AssetGlassWorld>)
                asset = m_joiner->Glass();
            else
            {
                // from the first part, under the new name
                const auto* original = GlobalAssetPool<typename AssetType::Type>::GetAssetByName(first.g->name);
                if (!original)
                    return AssetCreationResult::Failure();
                asset = m_joiner->m_memory.template Alloc<typename AssetType::Type>();
                *asset = *original->Asset();
                from = original->m_zone;
                asset->name = m_joiner->m_memory.Dup(assetName.c_str());
                if constexpr (std::is_same_v<AssetType, AssetMapEnts>)
                {
                    const auto file = m_joiner->m_search_path.Open(assetName + ".ents");
                    if (!file.IsOpen())
                    {
                        con::error("\"{}\": there is no .ents file", assetName);
                        return AssetCreationResult::Failure();
                    }
                    std::string text(static_cast<size_t>(file.m_length), '\0');
                    file.m_stream->read(text.data(), file.m_length);
                    std::erase(text, '\r');
                    for (size_t k = 0; k < m_joiner->Parts().size(); k++) // "*ground2": what is solid under the third part
                    {
                        const auto word = std::format("\"*ground{}\"", k);
                        if (const auto at = text.find(word); at != std::string::npos)
                            text.replace(at, word.size(), std::format("\"*{}\"", first.c->numSubModels + k));
                        const auto other = std::format("\"*ghost{}\"", k); // the part once more, to be seen only
                        if (const auto at = text.find(other); at != std::string::npos)
                            text.replace(at, other.size(), std::format("\"*{}\"", first.c->numSubModels + m_joiner->Parts().size() + k));
                    }
                    for (size_t k = 0; k < m_joiner->Pads(); k++) // (as many as one likes of each)
                    {
                        const auto word = std::format("\"*pad{}\"", k), is = std::format("\"*{}\"", first.c->numSubModels + m_joiner->Parts().size() + m_joiner->Ghosts() + k);
                        for (auto at = text.find(word); at != std::string::npos; at = text.find(word, at + is.size()))
                            text.replace(at, word.size(), is);
                    }
                    if (text.find("\"worldspawn\"") == std::string::npos) // the first part's own: its first entity
                    {
                        const std::string all(original->Asset()->entityString);
                        const auto from = all.find('{'), to = all.find('}');
                        if (from == std::string::npos || to == std::string::npos || all.substr(from, to - from).find("\"worldspawn\"") == std::string::npos)
                        {
                            con::error("\"{}\": the first part does not begin with a worldspawn", assetName);
                            return AssetCreationResult::Failure();
                        }
                        text = all.substr(from, to - from + 1) + "\n" + text;
                    }
                    // G_ParseSpawnVars: { number "value" ... } and nothing else. A key that is a word makes it swallow the next token.
                    std::istringstream lines(text);
                    bool open = false;
                    unsigned count = 0;
                    for (std::string line; std::getline(lines, line);)
                    {
                        const auto quotes = std::ranges::count(line, '"');
                        const bool fine = line.empty() || (line == "{" && !open) || (line == "}" && open) || (open && quotes == 2 && line.back() == '"' && std::atoi(line.c_str()) != 0);
                        if (!fine)
                        {
                            con::error("\"{}\": the game cannot read this entity line: {}", assetName, line);
                            return AssetCreationResult::Failure();
                        }
                        if (line == "{" || line == "}")
                            open = line == "{";
                        count += line == "}";
                    }
                    con::info("  entities: {}", count);
                    asset->entityString = m_joiner->m_memory.Dup(text.c_str());
                    asset->numEntityChars = static_cast<int>(text.size() + 1);
                }
            }
            if (!asset)
                return AssetCreationResult::Failure();
            AssetRegistration<AssetType> registration(assetName, asset);
            GlobalAssetPoolsRegistrationPreparation preparation(registration, m_joiner->m_zone, *from, context);
            AssetMarker<AssetType> marker(preparation);
            marker.Mark(asset);
            auto* added = context.AddAsset(std::move(registration));
            added->m_zone = from;
            return AssetCreationResult::Success(added);
        }

    private:
        std::shared_ptr<Joiner> m_joiner;
    };
} // namespace

namespace IW5::joined_world
{
    void ConfigureJoinedWorldLoaders(AssetCreatorCollection& collection, MemoryManager& memory, ISearchPath& searchPath, Zone& zone)
    {
        const auto joiner = std::make_shared<Joiner>(memory, searchPath, zone);
        collection.AddAssetCreator(std::make_unique<JoinedLoader<AssetGfxWorld>>(joiner));
        collection.AddAssetCreator(std::make_unique<JoinedLoader<AssetClipMap>>(joiner));
        collection.AddAssetCreator(std::make_unique<JoinedLoader<AssetComWorld>>(joiner));
        collection.AddAssetCreator(std::make_unique<JoinedLoader<AssetFxWorld>>(joiner));
        collection.AddAssetCreator(std::make_unique<JoinedLoader<AssetGlassWorld>>(joiner));
        collection.AddAssetCreator(std::make_unique<JoinedLoader<AssetPathData>>(joiner));
        collection.AddAssetCreator(std::make_unique<JoinedLoader<AssetMapEnts>>(joiner));
    }
} // namespace IW5::joined_world
