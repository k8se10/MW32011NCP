#include "GfxWorldDumperIW5.h"

#include "Game/IW5/GameAssetPoolIW5.h"
#include "Pool/GlobalAssetPool.h"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

using namespace IW5;

// Little-endian. str = u16 length + bytes.
//   "NCPW" u32 version(1) str name
//   u32 materials: str name, str technique set, u8 sortKey, u8 cameraRegion, u8 textures: { u8 semantic, u8 sampler, u32 nameHash, str image }, u8 constants: { u32 nameHash, f32[4] }
//   u32 vertices: 44 bytes each (xyz, binormal sign, colour, uv, lightmap uv, packed normal, packed tangent)
//   u32 indices: u16 each, relative to the surface's first vertex
//   u32 surfaces: u32 material, u32 firstVertex, u32 baseIndex, u16 vertexCount, u16 triCount, u8 lightmap, u8 probe, u8 light, u8 flags
//   u32 sky surfaces: u32 surface; str sky image; u32 opaqueBegin, opaqueEnd, transBegin, transEnd, emissiveBegin, emissiveEnd
//   u32 lightmaps: str primary, str secondary
//   u32 models: str name, u8 surfaces: { u32 material, u16 vertices, u16 tris, vertices * 32 bytes (GfxPackedVertex), tris * 3 u16 }
//   u32 placements: u32 model, f32 origin[3], f32 axis[9], f32 scale, u32 ground light, f32 cull distance
//   u32 primary lights: u8 type, f32 colour[3], dir[3], origin[3], radius, cosOuter, cosInner
//   u32 surfaces of what moves (brush models), as above; u32 brush models: u32 first surface (counted through both lists), u32 surfaces

namespace
{
    class Out
    {
    public:
        explicit Out(std::ostream& stream)
            : m_stream(stream)
        {
        }

        template<typename T> void Put(const T& v)
        {
            m_stream.write(reinterpret_cast<const char*>(&v), sizeof(T));
        }

        void Raw(const void* p, const size_t n)
        {
            m_stream.write(static_cast<const char*>(p), static_cast<std::streamsize>(n));
        }

        void Str(const char* s)
        {
            const std::string t(s ? (s[0] == ',' ? s + 1 : s) : "");
            Put(static_cast<uint16_t>(t.size()));
            Raw(t.data(), t.size());
        }

    private:
        std::ostream& m_stream;
    };

    class Materials
    {
    public:
        uint32_t Index(const Material* m)
        {
            if (!m)
                return 0xFFFFFFFFu;
            const auto [it, added] = m_index.try_emplace(m, static_cast<uint32_t>(m_list.size()));
            if (added)
                m_list.push_back(m);
            return it->second;
        }

        const std::vector<const Material*>& List() const
        {
            return m_list;
        }

    private:
        std::unordered_map<const Material*, uint32_t> m_index;
        std::vector<const Material*> m_list;
    };

    // <name>.ncpb: what a tool needs to decide which props, marks and invisible blocks can go. u32 length + bytes for text.
    //   models: str, bounds f32[6]; placements: u32 model, placement f32[13], bounds f32[6]; materials: str, u32 sort key;
    //   surfaces: u32 material, u32 triangles, bounds f32[6]; clip materials: str; brushes: s16 clip material[6], u32 contents, bounds f32[6]; u32 0
    void DumpBlocks(AssetDumpingContext& context, const std::string& name, const GfxWorld& w)
    {
        const auto file = context.OpenAssetFile(name + ".ncpb");
        if (!file)
            return;
        Out out(*file);
        const auto text = [&](const char* s)
        {
            const std::string t(s ? (s[0] == ',' ? s + 1 : s) : "");
            out.Put(static_cast<uint32_t>(t.size()));
            out.Raw(t.data(), t.size());
            return t;
        };
        std::unordered_map<const void*, uint32_t> numbers;
        std::vector<const XModel*> models;
        for (auto i = 0u; i < w.dpvs.smodelCount; i++)
            if (numbers.try_emplace(w.dpvs.smodelDrawInsts[i].model, static_cast<uint32_t>(models.size())).second)
                models.push_back(w.dpvs.smodelDrawInsts[i].model);
        out.Put(static_cast<uint32_t>(models.size()));
        for (const auto* m : models)
        {
            const auto n = text(m->name);
            const auto* real = GlobalAssetPool<XModel>::GetAssetByName(n); // the map may only point at it
            out.Put(real ? real->Asset()->bounds : m->bounds);
        }
        out.Put(static_cast<uint32_t>(w.dpvs.smodelCount));
        for (auto i = 0u; i < w.dpvs.smodelCount; i++)
        {
            out.Put(numbers[w.dpvs.smodelDrawInsts[i].model]);
            out.Put(w.dpvs.smodelDrawInsts[i].placement);
            out.Put(w.dpvs.smodelInsts[i].bounds);
        }
        numbers.clear();
        std::vector<const Material*> materials;
        for (auto i = 0u; i < w.surfaceCount; i++)
            if (numbers.try_emplace(w.dpvs.surfaces[i].material, static_cast<uint32_t>(materials.size())).second)
                materials.push_back(w.dpvs.surfaces[i].material);
        out.Put(static_cast<uint32_t>(materials.size()));
        for (const auto* m : materials)
        {
            text(m->info.name);
            out.Put(static_cast<uint32_t>(m->info.sortKey));
        }
        out.Put(static_cast<uint32_t>(w.surfaceCount));
        for (auto i = 0u; i < w.surfaceCount; i++)
        {
            out.Put(numbers[w.dpvs.surfaces[i].material]);
            out.Put(static_cast<uint32_t>(w.dpvs.surfaces[i].tris.triCount));
            out.Put(w.dpvs.surfacesBounds[i].bounds);
        }
        const auto* clip = GlobalAssetPool<clipMap_t>::GetAssetByName(name);
        const auto* info = clip ? &clip->Asset()->info : nullptr;
        out.Put(info ? static_cast<uint32_t>(info->numMaterials) : 0u);
        for (auto i = 0u; info && i < info->numMaterials; i++)
            text(info->materials[i].name);
        out.Put(info ? static_cast<uint32_t>(info->numBrushes) : 0u);
        for (auto i = 0u; info && i < info->numBrushes; i++)
        {
            out.Raw(info->brushes[i].axialMaterialNum, 12);
            out.Put(info->brushContents[i]);
            out.Put(info->brushBounds[i]);
        }
        out.Put(0u);
    }
} // namespace

namespace gfx_world
{
    DumperIW5::DumperIW5(const AssetPool<AssetGfxWorld::Type>& pool)
        : AbstractAssetDumper(pool)
    {
    }

    void DumperIW5::DumpAsset(AssetDumpingContext& context, const XAssetInfo<AssetGfxWorld::Type>& asset)
    {
        const auto* w = asset.Asset();
        DumpBlocks(context, asset.m_name, *w);
        const auto file = context.OpenAssetFile(asset.m_name + ".ncpw");
        if (!file)
            return;

        Materials materials;
        for (auto i = 0u; i < w->surfaceCount; i++)
            materials.Index(w->dpvs.surfaces[i].material);

        std::unordered_map<const XModel*, uint32_t> modelIndex;
        std::vector<const XModel*> models;
        for (auto i = 0u; i < w->dpvs.smodelCount; i++)
        {
            const auto* model = w->dpvs.smodelDrawInsts[i].model;
            if (model && modelIndex.try_emplace(model, static_cast<uint32_t>(models.size())).second)
                models.push_back(model);
        }

        const auto surfsOf = [](const XModel* m) -> const XSurface*
        {
            const auto& lod = m->lodInfo[0];
            return lod.modelSurfs ? lod.modelSurfs->surfs : lod.surfs;
        };
        const auto materialOf = [](const XModel* m, const int s) -> const Material*
        {
            return m->materialHandles ? m->materialHandles[m->lodInfo[0].surfIndex + s] : nullptr;
        };
        for (const auto* m : models)
            if (surfsOf(m))
                for (auto s = 0; s < m->lodInfo[0].numsurfs; s++)
                    materials.Index(materialOf(m, s));

        Out o(*file);
        o.Raw("NCPW", 4);
        o.Put<uint32_t>(1);
        o.Str(w->baseName);

        o.Put(static_cast<uint32_t>(materials.List().size()));
        for (const auto* m : materials.List())
        {
            o.Str(m->info.name);
            o.Str(m->techniqueSet ? m->techniqueSet->name : "");
            o.Put<uint8_t>(m->info.sortKey);
            o.Put<uint8_t>(m->cameraRegion);
            o.Put<uint8_t>(m->textureCount);
            for (auto t = 0; t < m->textureCount; t++)
            {
                const auto& def = m->textureTable[t];
                o.Put<uint8_t>(def.semantic);
                uint8_t sampler;
                static_assert(sizeof(def.samplerState) == 1);
                memcpy(&sampler, &def.samplerState, 1);
                o.Put(sampler);
                o.Put<uint32_t>(def.nameHash);
                const auto isWater = def.semantic == 11; // TS_WATER_MAP: the union holds a water_t
                o.Str(!isWater && def.u.image ? def.u.image->name : "");
            }
            o.Put<uint8_t>(m->constantCount);
            for (auto c = 0; c < m->constantCount; c++)
            {
                o.Put<uint32_t>(m->constantTable[c].nameHash);
                o.Raw(&m->constantTable[c].literal, 16);
            }
        }

        static_assert(sizeof(GfxWorldVertex) == 44);
        o.Put<uint32_t>(w->draw.vertexCount);
        o.Raw(w->draw.vd.vertices, static_cast<size_t>(w->draw.vertexCount) * sizeof(GfxWorldVertex));
        o.Put<uint32_t>(w->draw.indexCount);
        o.Raw(w->draw.indices, static_cast<size_t>(w->draw.indexCount) * 2);

        o.Put<uint32_t>(w->dpvs.staticSurfaceCount);
        for (auto i = 0u; i < w->dpvs.staticSurfaceCount; i++)
        {
            const auto& s = w->dpvs.surfaces[i];
            o.Put<uint32_t>(materials.Index(s.material));
            o.Put<uint32_t>(s.tris.firstVertex);
            o.Put<uint32_t>(s.tris.baseIndex);
            o.Put<uint16_t>(s.tris.vertexCount);
            o.Put<uint16_t>(s.tris.triCount);
            o.Put(s.laf.packed);
        }

        std::vector<uint32_t> skySurfs;
        const char* skyImage = "";
        for (auto i = 0; i < w->skyCount; i++)
        {
            for (auto k = 0; k < w->skies[i].skySurfCount; k++)
                skySurfs.push_back(static_cast<uint32_t>(w->skies[i].skyStartSurfs[k]));
            if (w->skies[i].skyImage)
                skyImage = w->skies[i].skyImage->name;
        }
        o.Put(static_cast<uint32_t>(skySurfs.size()));
        o.Raw(skySurfs.data(), skySurfs.size() * 4);
        o.Str(skyImage);
        for (const auto v : {w->dpvs.litOpaqueSurfsBegin,
                             w->dpvs.litOpaqueSurfsEnd,
                             w->dpvs.litTransSurfsBegin,
                             w->dpvs.litTransSurfsEnd,
                             w->dpvs.emissiveSurfsBegin,
                             w->dpvs.emissiveSurfsEnd})
            o.Put<uint32_t>(v);

        o.Put<uint32_t>(static_cast<uint32_t>(w->draw.lightmapCount));
        for (auto i = 0; i < w->draw.lightmapCount; i++)
        {
            o.Str(w->draw.lightmaps[i].primary ? w->draw.lightmaps[i].primary->name : "");
            o.Str(w->draw.lightmaps[i].secondary ? w->draw.lightmaps[i].secondary->name : "");
        }

        static_assert(sizeof(GfxPackedVertex) == 32);
        o.Put(static_cast<uint32_t>(models.size()));
        for (const auto* m : models)
        {
            o.Str(m->name);
            const auto* surfs = surfsOf(m);
            const auto count = surfs ? static_cast<uint8_t>(m->lodInfo[0].numsurfs) : static_cast<uint8_t>(0);
            o.Put(count);
            for (auto s = 0; s < count; s++)
            {
                const auto& surf = surfs[s];
                const auto valid = surf.verts0 && surf.triIndices;
                o.Put<uint32_t>(materials.Index(materialOf(m, s)));
                o.Put<uint16_t>(valid ? surf.vertCount : 0);
                o.Put<uint16_t>(valid ? surf.triCount : 0);
                if (valid)
                {
                    o.Raw(surf.verts0, static_cast<size_t>(surf.vertCount) * 32);
                    o.Raw(surf.triIndices, static_cast<size_t>(surf.triCount) * 6);
                }
            }
        }

        std::vector<const GfxStaticModelDrawInst*> placed;
        for (auto i = 0u; i < w->dpvs.smodelCount; i++)
            if (w->dpvs.smodelDrawInsts[i].model)
                placed.push_back(&w->dpvs.smodelDrawInsts[i]);
        o.Put(static_cast<uint32_t>(placed.size()));
        for (const auto* p : placed)
        {
            o.Put<uint32_t>(modelIndex[p->model]);
            o.Raw(&p->placement, sizeof(GfxPackedPlacement));
            o.Put(p->groundLighting.packed);
            o.Put<float>(p->cullDist);
        }

        const ComWorld* com = nullptr;
        const auto* pools = dynamic_cast<GameAssetPoolIW5*>(context.m_zone.m_pools.get());
        if (pools && pools->m_com_world)
            for (const auto* c : *pools->m_com_world)
                com = c->Asset();
        o.Put<uint32_t>(com ? com->primaryLightCount : 0);
        for (auto i = 0u; com && i < com->primaryLightCount; i++)
        {
            const auto& l = com->primaryLights[i];
            o.Put<uint8_t>(l.type);
            o.Raw(l.color, 12);
            o.Raw(l.dir, 12);
            o.Raw(l.origin, 12);
            o.Put(l.radius);
            o.Put(l.cosHalfFovOuter);
            o.Put(l.cosHalfFovInner);
        }

        o.Put(static_cast<uint32_t>(w->surfaceCount - w->dpvs.staticSurfaceCount));
        for (auto i = w->dpvs.staticSurfaceCount; i < static_cast<unsigned>(w->surfaceCount); i++)
        {
            const auto& s = w->dpvs.surfaces[i];
            o.Put<uint32_t>(materials.Index(s.material));
            o.Put<uint32_t>(s.tris.firstVertex);
            o.Put<uint32_t>(s.tris.baseIndex);
            o.Put<uint16_t>(s.tris.vertexCount);
            o.Put<uint16_t>(s.tris.triCount);
            o.Put(s.laf.packed);
        }
        o.Put(static_cast<uint32_t>(w->modelCount));
        for (auto i = 0; i < w->modelCount; i++)
        {
            o.Put<uint32_t>(w->models[i].startSurfIndex);
            o.Put<uint32_t>(w->models[i].surfaceCount);
        }
    }
} // namespace gfx_world
