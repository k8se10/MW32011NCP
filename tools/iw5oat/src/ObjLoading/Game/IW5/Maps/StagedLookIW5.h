#pragma once

#include "Asset/AssetCreationContext.h"
#include "Asset/AssetRegistration.h"
#include "Game/IW5/CommonIW5.h"
#include "Game/IW5/IW5.h"
#include "Pool/GlobalAssetPool.h"
#include "SearchPath/ISearchPath.h"
#include "Utils/Logging/Log.h"
#include "Utils/MemoryManager.h"
#include "Zone/Zone.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <format>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

// A joined map drawn with shaders of its own (JoinedWorldIW5.cpp, "staged": folder of compiled shaders): copies of the materials of its walls and props that keep
// their pictures and states, with technique sets that keep what the engine hands over (matrices, pictures, lightmaps) and nothing else.
//   <folder>/world.vso, model.vso, cached.vso            corners of the map itself, of a model with a place of its own, of one the engine has put into the map already
//   <folder>/k<kind>m<mode>[n][s][b].pso, z<mode>.pso    kind 0 lit, 1 windows, 2 water, 3 light of its own; mode 0 solid, 1 holes, 2 see-through, 3 adds, 4 multiplies;
//                                                        n normal map, s specular map, b lightmaps; z: how far away, for the engine's own depth picture
namespace staged
{
    using namespace IW5;

    inline std::string Plain(const char* name)
    {
        std::string n(name ? name : "");
        if (!n.empty() && n[0] == ',')
            n.erase(0, 1);
        return n;
    }

    // The thing itself: a map only points at what lies in the files the game has always loaded
    template<typename T> const XAssetInfo<T>* Real(const char* name)
    {
        return name ? GlobalAssetPool<T>::GetAssetByName(Plain(name)) : nullptr;
    }

    class Look
    {
    public:
        Look(MemoryManager& memory, ISearchPath& searchPath, Zone& zone, std::string folder)
            : m_memory(memory),
              m_search_path(searchPath),
              m_zone(zone),
              m_folder(std::move(folder))
        {
        }

        // The material as the show draws it; nullptr if it stays as it is
        Material* Of(const Material* from, const bool world, AssetCreationContext& context, const bool prop = false, const bool loose = false) // prop: a model's, laid out like the map itself
        {
            const auto name = Plain(from->info.name);
            const auto key = (loose ? "l:" : prop ? "p:" : world ? "w:" : "m:") + name;
            if (const auto i = m_materials.find(key); i != m_materials.end())
                return i->second;
            auto& made = m_materials[key];
            if (const auto* real = Real<Material>(from->info.name))
                from = real->Asset();
            if (!from->techniqueSet)
                return made = nullptr;
            const auto tech = Plain(from->techniqueSet->name);
            const auto* technique = Real<MaterialTechniqueSet>(from->techniqueSet->name);
            const auto has = [&](const char* s) { return tech.find(s) != std::string::npos; };
            const auto called = [&](const char* s) { return name.find(s) != std::string::npos; };
            const bool water = has("wc_water") || has("wc_ocean") || called("docks_water"), lit = has("c_l_") || tech.starts_with("m_l_") || tech.starts_with("m_ambient") || has("mc_ambient_t0"), unlit = has("c_unlit_") || tech.starts_with("m_unlit");
            if (has("sky") || has("tools") || has("shadowcaster") || has("custom_objective") || (!water && !lit && !unlit))
                return made = nullptr;
            int kind = water ? 2 : unlit ? 3 : 0;
            const int mode = water ? 0 : has("_t0") ? 1 : has("multiply") ? 4 : has("screen") ? 3 : has("_b0") || has("blend") ? 2 : has("add") || has("_a0") ? 3 : 0; // (screen: light laid over light, it has no use for how solid it is)
            if (!kind && world && !prop)
            {
                bool window = false;
                for (const auto* s : {"window", "vista_0", "vista_complex", "vista_bldg_", "far_buildings", "side_glass", "facade_building", "bg_bldg", "storefront"})
                    window = window || called(s);
                for (const auto* s : {"frame", "railing", "trim", "shade", "ribbed"})
                    window = window && !called(s);
                kind = window ? 1 : 0;
            }
            bool normals = false, specular = false;
            std::vector<MaterialTextureDef> pictures;
            std::vector<XAssetInfoGeneric*> needs;
            for (int i = 0; i < from->textureCount; i++)
            {
                auto t = from->textureTable[i];
                if (t.semantic == TS_WATER_MAP || !t.u.image || (kind > 1 && t.nameHash != Hash("colorMap")))
                    continue;
                const bool n = t.nameHash == Hash("normalMap"), s = t.nameHash == Hash("specularMap");
                if (!n && !s && t.nameHash != Hash("colorMap"))
                    continue;
                auto* info = context.LoadDependency<AssetImage>(Plain(t.u.image->name));
                if (!info)
                    continue;
                normals = normals || n;
                specular = specular || s;
                t.u.image = info->Asset();
                needs.push_back(info);
                pictures.push_back(t);
            }
            if (pictures.empty() && kind != 2)
                return made = nullptr;
            const bool color = std::ranges::any_of(pictures, [](const auto& t) { return t.nameHash == Hash("colorMap"); });
            if (!color && kind != 2)
                return made = nullptr;
            auto* set = Set(technique ? technique->Asset() : from->techniqueSet, tech, kind, mode, normals && kind < 2, specular && kind < 2, world && !prop && lit && kind < 2, color, world, loose, context);
            if (!set)
                return made = nullptr;

            auto* m = m_memory.Alloc<Material>();
            *m = *from;
            const auto own = std::format("{}/staged_{}{}", world ? "wc" : "mc", loose ? "loose_" : prop ? "prop_" : "", name.substr(name.find('/') == std::string::npos ? 0 : name.find('/') + 1));
            m->info.name = m_memory.Dup(own.c_str());
            m->techniqueSet = set->Asset();
            m->textureCount = static_cast<unsigned char>(pictures.size());
            m->textureTable = nullptr;
            if (!pictures.empty())
            {
                m->textureTable = m_memory.Alloc<MaterialTextureDef>(pictures.size());
                std::memcpy(static_cast<void*>(m->textureTable), pictures.data(), pictures.size() * sizeof(MaterialTextureDef));
            }
            m->constantCount = 0;
            m->constantTable = nullptr;
            m->stateBitsTable = m_memory.Alloc<GfxStateBits>(from->stateBitsCount);
            std::memcpy(static_cast<void*>(m->stateBitsTable), from->stateBitsTable, from->stateBitsCount * sizeof(GfxStateBits));
            for (unsigned i = 0; i < from->stateBitsCount; i++) // a wall that was only ever seen from its good side has that side behind it, too (stage.hlsl turns it round)
                m->stateBitsTable[i].loadBits.structured.cullFace = GFXS_CULL_NONE;
            for (int t = 5; t < 41; t++)
                if (m->stateBitsEntry[t] >= 0)
                {
                    auto& s = m->stateBitsTable[static_cast<int>(m->stateBitsEntry[t])].loadBits.structured;
                    if (mode == 2 || mode == 3)
                    {
                        s.blendOpRgb = GFXS_BLENDOP_ADD;
                        s.srcBlendRgb = mode == 2 ? GFXS_BLEND_SRCALPHA : GFXS_BLEND_ONE;
                        s.dstBlendRgb = mode == 2 ? GFXS_BLEND_INVSRCALPHA : GFXS_BLEND_ONE;
                    }
                    if (mode != 4)
                        s.gammaWrite = 1;
                    s.alphaTestDisabled = 1; // (the shader does it)
                }
            AssetRegistration<AssetMaterial> registration(own, m);
            for (auto* n : needs)
                registration.AddDependency(n);
            registration.AddDependency(set);
            context.AddAsset(std::move(registration));
            m_count++;
            return made = m;
        }

        // What the show leaves out: blocks that only throw shadows or hold the editor's paint, and pictures nobody made
        static bool Nothing(const Material* m)
        {
            if (const auto* real = Real<Material>(m->info.name))
                m = real->Asset();
            const auto name = Plain(m->info.name), tech = Plain(m->techniqueSet ? m->techniqueSet->name : "");
            if (tech.find("sky") != std::string::npos)
                return false;
            if (tech.find("shadowcaster") != std::string::npos || tech.find("tools") != std::string::npos || name.find("/tools") != std::string::npos || name.find("neon_blue_add") != std::string::npos)
                return true;
            for (int i = 0; i < m->textureCount; i++)
                if (m->textureTable[i].nameHash == Hash("colorMap") && m->textureTable[i].semantic != TS_WATER_MAP && m->textureTable[i].u.image && Plain(m->textureTable[i].u.image->name) == "default")
                    return true;
            return false;
        }

        // what can float away without leaving a hole (show/level.hpp)
        static bool Loose(const std::string& name)
        {
            for (const auto* k : {"telephone", "tree", "potted", "planter", "bench", "chair", "table", "streetlight", "traffic_signal", "sign", "newsstand", "mailbox", "post_box", "umbrella", "hydrant", "flower", "bush", "hedge", "pedestrian", "road_post", "scaffold", "generator"})
                if (name.find(k) != std::string::npos)
                    return true;
            return false;
        }

        static bool Moves(const XModel& m)
        {
            return Loose(Plain(m.name)) && std::max({m.bounds.halfSize.x, m.bounds.halfSize.y, m.bounds.halfSize.z}) < 276; // seven metres
        }

        // A model whose materials are such ones where they can be
        XModel* Of(const XModel* from, const Zone& zone, AssetCreationContext& context)
        {
            const auto name = Plain(from->name);
            if (const auto i = m_models.find(name); i != m_models.end())
                return i->second;
            auto& made = m_models[name];
            const auto* real = Real<XModel>(from->name);
            const auto* home = real ? real->m_zone : &zone;
            if (real)
                from = real->Asset();
            const auto count = static_cast<unsigned>(from->numsurfs);
            const bool loose = Loose(name) && std::max({from->bounds.halfSize.x, from->bounds.halfSize.y, from->bounds.halfSize.z}) < 276; // seven metres
            std::vector<Material*> materials(count);
            bool any = false;
            for (auto i = 0u; i < count; i++)
                any = (materials[i] = from->materialHandles[i] ? Of(from->materialHandles[i], false, context, false, loose) : nullptr) != nullptr || any;
            if (!any)
            {
                auto* info = context.LoadDependency<AssetXModel>(name);
                return made = info ? info->Asset() : nullptr;
            }
            const auto own = "ncp_staged_" + name;
            auto* m = m_memory.Alloc<XModel>();
            *m = *from;
            m->name = m_memory.Dup(own.c_str());
            AssetRegistration<AssetXModel> registration(own, m);
            m->materialHandles = m_memory.Alloc<Material*>(count);
            for (auto i = 0u; i < count; i++)
            {
                if (materials[i])
                    registration.AddDependency(context.LoadDependency<AssetMaterial>(Plain(materials[i]->info.name)));
                else if (from->materialHandles[i])
                    if (auto* info = context.LoadDependency<AssetMaterial>(Plain(from->materialHandles[i]->info.name)))
                    {
                        registration.AddDependency(info);
                        materials[i] = info->Asset();
                    }
                m->materialHandles[i] = materials[i];
            }
            if (from->boneNames && from->numBones)
            {
                m->boneNames = m_memory.Alloc<ScriptString>(from->numBones);
                for (int i = 0; i < from->numBones; i++)
                {
                    const auto s = m_zone.m_script_strings.AddOrGetScriptString(home->m_script_strings[from->boneNames[i]]);
                    registration.AddScriptString(s);
                    m->boneNames[i] = static_cast<ScriptString>(s);
                }
            }
            for (auto& lod : m->lodInfo)
            {
                lod.smcBaseIndexPlusOne = lod.smcSubIndexMask = lod.smcBucket = 0; // each keeps a place of its own: that is what it turns round when it flies
                if (!lod.modelSurfs)
                    continue;
                auto* info = context.LoadDependency<AssetXModelSurfs>(Plain(lod.modelSurfs->name));
                if (!info)
                    return made = nullptr;
                registration.AddDependency(info);
                lod.modelSurfs = info->Asset();
                lod.surfs = nullptr;
            }
            const auto also = [&]<typename Asset>(typename Asset::Type*& what)
            {
                if (!what)
                    return;
                auto* info = context.LoadDependency<Asset>(Plain(what->name));
                registration.AddDependency(info);
                what = info->Asset();
            };
            also.template operator()<AssetPhysPreset>(m->physPreset);
            also.template operator()<AssetPhysCollMap>(m->physCollmap);
            context.AddAsset(std::move(registration));
            return made = m;
        }

        [[nodiscard]] unsigned Count() const
        {
            return m_count;
        }

        // Where a corner's piece has its middle, into the number that tells which way round its picture lies (stage.hlsl unpacks it)
        static float Corner(const float sign, const float (&p)[3], const float (&mid)[3], const int size)
        {
            const float step = size < 2 ? 0.25f : size == 3 ? 3.0f : 1.0f; // (4: a whole prop)
            float code = 1 + static_cast<float>(size) * 2097152;
            for (int a = 0, k = 1; a < 3; a++, k *= 128)
                code += std::clamp(std::floor((mid[a] - p[a]) / step + 64.5f), 0.0f, 127.0f) * static_cast<float>(k);
            return sign < 0 ? -code : code;
        }

    private:
        static unsigned Hash(const char* s)
        {
            return Common::R_HashString(s, 0);
        }

        template<typename Asset, typename Shader> XAssetInfo<Shader>* Program(const std::string& file, AssetCreationContext& context)
        {
            const auto name = "ncp_staged_" + file;
            if (const auto i = m_programs.find(name); i != m_programs.end())
                return static_cast<XAssetInfo<Shader>*>(i->second);
            const auto in = m_search_path.Open(m_folder + "/" + file);
            if (!in.IsOpen())
            {
                con::error("  staged: no {}", file);
                return nullptr;
            }
            const auto size = static_cast<size_t>(in.m_length);
            auto* shader = m_memory.Alloc<Shader>();
            shader->name = m_memory.Dup(name.c_str());
            shader->prog.loadDef.program = m_memory.Alloc<unsigned>(size / 4);
            in.m_stream->read(reinterpret_cast<char*>(shader->prog.loadDef.program), static_cast<std::streamsize>(size));
            shader->prog.loadDef.programSize = static_cast<uint16_t>(size / 4);
            auto* info = context.AddAsset<Asset>(name, shader);
            m_programs[name] = info;
            return info;
        }

        XAssetInfo<MaterialTechniqueSet>* Set(const MaterialTechniqueSet* from, const std::string& tech, const int kind, const int mode, const bool normals, const bool specular, const bool baked, const bool color, const bool world, const bool loose, AssetCreationContext& context)
        {
            const auto look = std::format("k{}m{}{}{}{}", mode == 4 ? 0 : kind, mode, normals && mode != 4 ? "n" : "", specular && mode != 4 ? "s" : "", baked && mode != 4 ? "b" : "");
            const auto name = std::format("{}_ncp_{}{}{}_{}", tech.substr(0, 2), look, color ? "" : "x", loose ? "l" : "", tech);
            if (const auto i = m_sets.find(name); i != m_sets.end())
                return i->second;
            auto& made = m_sets[name];
            made = nullptr;
            // the corners as every lit technique reads them
            bool cached = false;
            for (const auto* t : from->techniques)
                if (t)
                    for (int p = 0; p < t->passCount; p++)
                        cached = cached || (t->passArray[p].vertexDecl && Plain(t->passArray[p].vertexDecl->name) == "ppcc0t0t0nntt2t1t3");
            auto* wholeInfo = context.LoadDependency<AssetVertexDecl>("ppcc0t0t0nntt2");
            auto* cachedInfo = cached ? context.LoadDependency<AssetVertexDecl>("ppcc0t0t0nntt2t1t3") : nullptr;
            auto* vs = Program<AssetVertexShader, MaterialVertexShader>(world ? "world.vso" : loose ? "loose.vso" : "model.vso", context);
            auto* vsc = cachedInfo ? Program<AssetVertexShader, MaterialVertexShader>("cached.vso", context) : nullptr;
            auto* ps = Program<AssetPixelShader, MaterialPixelShader>(look + ".pso", context);
            auto* pz = Program<AssetPixelShader, MaterialPixelShader>(std::format("z{}.pso", mode == 1 ? 1 : 0), context);
            if (!wholeInfo || !vs || !ps || !pz)
            {
                con::error("  staged: {} cannot be made", name);
                return nullptr;
            }
            auto* set = m_memory.Alloc<MaterialTechniqueSet>();
            *set = *from;
            set->name = m_memory.Dup(name.c_str());
            set->remappedTechniqueSet = nullptr;
            AssetRegistration<AssetTechniqueSet> registration(name, set);
            for (XAssetInfoGeneric* n : {static_cast<XAssetInfoGeneric*>(wholeInfo), static_cast<XAssetInfoGeneric*>(vs), static_cast<XAssetInfoGeneric*>(ps), static_cast<XAssetInfoGeneric*>(pz)})
                registration.AddDependency(n);
            if (cachedInfo)
            {
                registration.AddDependency(cachedInfo);
                registration.AddDependency(vsc);
            }
            std::map<const MaterialTechnique*, MaterialTechnique*> known;
            for (int slot = 0; slot < static_cast<int>(std::size(set->techniques)); slot++)
            {
                auto*& t = set->techniques[slot];
                if (!t)
                    continue;
                if (slot == 2 || slot == 3 || slot == 4 || slot > 40 || !t->passCount) // no shadows of its own, no lamps of the game on top
                {
                    t = nullptr;
                    continue;
                }
                auto*& to = known[t];
                if (!to)
                {
                    const bool depth = slot < 2, one = cachedInfo && Plain(t->passArray[0].vertexDecl->name) == "ppcc0t0t0nntt2t1t3";
                    to = m_memory.Alloc<MaterialTechnique>();
                    *to = *t;
                    to->passCount = 1; // (what multiplies has a second one for the game's haze)
                    to->name = m_memory.Dup(std::format("{}_{}", name, slot).c_str());
                    auto& pass = to->passArray[0];
                    pass.vertexDecl = one ? cachedInfo->Asset() : wholeInfo->Asset();
                    pass.vertexShader = one ? vsc->Asset() : vs->Asset();
                    pass.pixelShader = depth ? pz->Asset() : ps->Asset();
                    std::vector<MaterialShaderArgument> args;
                    const auto code = [&](const unsigned short dest, const unsigned short index, const unsigned char rows)
                    {
                        MaterialShaderArgument a{};
                        a.type = MTL_ARG_CODE_VERTEX_CONST;
                        a.dest = dest;
                        a.u.codeConst.index = index;
                        a.u.codeConst.firstRow = 0;
                        a.u.codeConst.rowCount = rows;
                        args.push_back(a);
                    };
                    code(4, 106, 4); // where it stands
                    pass.perPrimArgCount = 1;
                    code(0, 94, 4); // what is seen
                    pass.perObjArgCount = 1;
                    if (slot == 1)
                    {
                        code(23, 81, 1); // how far away a place in the picture is
                        pass.perObjArgCount = 2;
                    }
                    std::vector<std::pair<const char*, unsigned short>> pictures;
                    if (specular && !depth)
                        pictures.emplace_back("specularMap", static_cast<unsigned short>(5));
                    if (normals && !depth)
                        pictures.emplace_back("normalMap", static_cast<unsigned short>(4));
                    if (color && (!depth || mode == 1))
                        pictures.emplace_back("colorMap", static_cast<unsigned short>(0));
                    std::ranges::sort(pictures, [](const auto& a, const auto& b) { return Hash(a.first) < Hash(b.first); }); // (the engine walks both lists once)
                    for (const auto& [n, sampler] : pictures)
                    {
                        MaterialShaderArgument a{};
                        a.type = MTL_ARG_MATERIAL_PIXEL_SAMPLER;
                        a.dest = sampler;
                        a.u.nameHash = Hash(n);
                        args.push_back(a);
                    }
                    pass.stableArgCount = static_cast<unsigned char>(pictures.size());
                    pass.customSamplerFlags = baked && !depth ? 6 : 0; // both lightmaps
                    pass.args = m_memory.Alloc<MaterialShaderArgument>(args.size());
                    std::memcpy(static_cast<void*>(pass.args), args.data(), args.size() * sizeof(MaterialShaderArgument));
                }
                t = to;
            }
            if (!set->techniques[9])
                con::error("  staged: {} has nothing to draw with", name);
            return made = context.AddAsset(std::move(registration));
        }

        MemoryManager& m_memory;
        ISearchPath& m_search_path;
        Zone& m_zone;
        std::string m_folder;
        unsigned m_count = 0;
        std::unordered_map<std::string, Material*> m_materials;
        std::unordered_map<std::string, XModel*> m_models;
        std::unordered_map<std::string, void*> m_programs;
        std::unordered_map<std::string, XAssetInfo<MaterialTechniqueSet>*> m_sets;
    };
} // namespace staged
