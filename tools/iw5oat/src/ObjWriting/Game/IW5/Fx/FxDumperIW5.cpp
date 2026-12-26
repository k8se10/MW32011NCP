#include "FxDumperIW5.h"

#include <nlohmann/json.hpp>

#include <cstring>
#include <format>

using namespace IW5;

namespace
{
    const char* ElemTypeName(const unsigned elemType)
    {
        static const char* const names[] = {"billboard sprite", "oriented sprite", "tail", "trail", "cloud", "spark cloud", "spark fountain",
                                            "model",            "omni light",      "spot light", "sound", "decal", "runner"};
        return elemType < std::size(names) ? names[elemType] : "unknown";
    }

    const char* MaterialName(const Material* material)
    {
        return material && material->info.name ? material->info.name : "(none)";
    }

    // The effect one to one, in the form ObjLoading/Game/IW5/Raw/LoaderRawAssetsIW5.cpp reads
    nlohmann::json AsJson(const FxEffectDef& fx)
    {
        using json = nlohmann::json;
        const auto name = [](const char* s) { return std::string(s ? (*s == ',' ? s + 1 : s) : ""); };
        const auto range = [](const auto& r) { return json::array({r.base, r.amplitude}); };
        const auto range3 = [&](const FxFloatRange* r) { return json::array({range(r[0]), range(r[1]), range(r[2])}); };
        const auto floats = [](const void* p, const size_t n)
        {
            json a = json::array();
            for (size_t i = 0; i < n; i++)
                a.push_back(static_cast<const float*>(p)[i]);
            return a;
        };
        json j;
        j["flags"] = fx.flags;
        j["totalSize"] = fx.totalSize;
        j["loopingLife"] = fx.msecLoopingLife;
        j["looping"] = fx.elemDefCountLooping;
        j["oneShot"] = fx.elemDefCountOneShot;
        j["emission"] = fx.elemDefCountEmission;
        j["elems"] = json::array();
        for (auto i = 0; i < fx.elemDefCountLooping + fx.elemDefCountOneShot + fx.elemDefCountEmission && fx.elemDefs; i++)
        {
            const auto& e = fx.elemDefs[i];
            json o;
            o["type"] = static_cast<int>(e.elemType);
            o["flags"] = e.flags;
            o["spawn"] = json::array({e.spawn.looping.intervalMsec, e.spawn.looping.count});
            o["spawnRange"] = range(e.spawnRange);
            o["fadeInRange"] = range(e.fadeInRange);
            o["fadeOutRange"] = range(e.fadeOutRange);
            o["cullRadius"] = e.spawnFrustumCullRadius;
            o["delay"] = range(e.spawnDelayMsec);
            o["life"] = range(e.lifeSpanMsec);
            o["origin"] = range3(e.spawnOrigin);
            o["offsetRadius"] = range(e.spawnOffsetRadius);
            o["offsetHeight"] = range(e.spawnOffsetHeight);
            o["angles"] = range3(e.spawnAngles);
            o["spin"] = range3(e.angularVelocity);
            o["rotation"] = range(e.initialRotation);
            o["gravity"] = range(e.gravity);
            o["reflection"] = range(e.reflectionFactor);
            o["atlas"] = json::array({e.atlas.behavior, e.atlas.index, e.atlas.fps, e.atlas.loopCount, e.atlas.colIndexBits, e.atlas.rowIndexBits, e.atlas.entryCount});
            o["velocity"] = json::array();
            for (auto k = 0; k <= e.velIntervalCount && e.velSamples; k++)
                o["velocity"].push_back(floats(&e.velSamples[k], 24));
            o["look"] = json::array();
            for (auto k = 0; k <= e.visStateIntervalCount && e.visSamples; k++)
            {
                const auto state = [](const FxElemVisualState& s)
                { return json::array({s.color[0], s.color[1], s.color[2], s.color[3], s.rotationDelta, s.rotationTotal, s.size[0], s.size[1], s.scale}); };
                o["look"].push_back(json::array({state(e.visSamples[k].base), state(e.visSamples[k].amplitude)}));
            }
            o["visuals"] = json::array();
            for (auto k = 0; k < e.visualCount && e.elemType != FX_ELEM_TYPE_DECAL && e.elemType != FX_ELEM_TYPE_OMNI_LIGHT; k++)
            {
                const auto& v = e.visualCount == 1 ? e.visuals.instance : e.visuals.array[k];
                if (!v.anonymous)
                    continue;
                o["visuals"].push_back(e.elemType == FX_ELEM_TYPE_MODEL        ? name(v.model->name)
                                       : e.elemType == FX_ELEM_TYPE_RUNNER     ? name(v.effectDef.name)
                                       : e.elemType == FX_ELEM_TYPE_SOUND      ? name(v.soundName)
                                       : e.elemType == FX_ELEM_TYPE_SPOT_LIGHT ? name(v.lightDef->name)
                                                                               : name(v.material->info.name));
            }
            o["visualCount"] = e.visualCount;
            o["bounds"] = floats(&e.collBounds, 6);
            o["onImpact"] = name(e.effectOnImpact.name);
            o["onDeath"] = name(e.effectOnDeath.name);
            o["emits"] = name(e.effectEmitted.name);
            o["emitDist"] = range(e.emitDist);
            o["emitDistVariance"] = range(e.emitDistVariance);
            o["sortOrder"] = e.sortOrder;
            o["lightingFrac"] = e.lightingFrac;
            o["useItemClip"] = e.useItemClip;
            o["fadeInfo"] = e.fadeInfo;
            o["seed"] = e.randomSeed;
            if (e.elemType == FX_ELEM_TYPE_TRAIL && e.extended.trailDef)
            {
                const auto& t = *e.extended.trailDef;
                json verts = json::array(), inds = json::array();
                for (auto k = 0; k < t.vertCount; k++)
                    verts.push_back(floats(&t.verts[k], 5));
                for (auto k = 0; k < t.indCount; k++)
                    inds.push_back(t.inds[k]);
                o["trail"] = {{"scrollTime", t.scrollTimeMsec},
                              {"repeatDist", t.repeatDist},
                              {"invSplitDist", t.invSplitDist},
                              {"invSplitArcDist", t.invSplitArcDist},
                              {"invSplitTime", t.invSplitTime},
                              {"verts", verts},
                              {"inds", inds}};
            }
            else if ((e.elemType == FX_ELEM_TYPE_SPARK_FOUNTAIN || e.elemType == FX_ELEM_TYPE_SPOT_LIGHT) && e.extended.unknownDef)
            {
                const auto spot = e.elemType == FX_ELEM_TYPE_SPOT_LIGHT;
                auto a = floats(e.extended.unknownDef, (spot ? sizeof(FxSpotLightDef) : sizeof(FxSparkFountainDef)) / 4);
                int whole;
                std::memcpy(&whole, e.extended.unknownDef + 20, 4); // the sixth field is a whole number in both
                a[5] = whole;
                o[spot ? "spot" : "sparks"] = a;
            }
            j["elems"].push_back(o);
        }
        return j;
    }
} // namespace

namespace fx
{
    DumperIW5::DumperIW5(const AssetPool<AssetFx::Type>& pool)
        : AbstractAssetDumper(pool)
    {
    }

    void DumperIW5::DumpAsset(AssetDumpingContext& context, const XAssetInfo<AssetFx::Type>& asset)
    {
        const auto* effect = asset.Asset();
        if (const auto jsonFile = context.OpenAssetFile("fx/" + asset.m_name + ".json"))
            *jsonFile << AsJson(*effect).dump(1);
        const auto assetFile = context.OpenAssetFile("fxdump/" + asset.m_name + ".txt");

        if (!assetFile)
            return;

        auto& out = *assetFile;
        const auto total = effect->elemDefCountLooping + effect->elemDefCountOneShot + effect->elemDefCountEmission;
        out << std::format("effect {}\nflags 0x{:x}  loopingLife {} ms  elements: {} looping, {} one-shot, {} emission\n\n",
                           effect->name ? effect->name : asset.m_name.c_str(),
                           effect->flags,
                           effect->msecLoopingLife,
                           effect->elemDefCountLooping,
                           effect->elemDefCountOneShot,
                           effect->elemDefCountEmission);

        for (auto i = 0; i < total && effect->elemDefs; i++)
        {
            const auto& e = effect->elemDefs[i];
            const char* group = i < effect->elemDefCountLooping                                  ? "looping"
                                : i < effect->elemDefCountLooping + effect->elemDefCountOneShot ? "one-shot"
                                                                                                 : "emission";
            out << std::format("[{}] {} {}  flags 0x{:x}  atlas {}x{} entries {} fps {}\n",
                               i,
                               group,
                               ElemTypeName(e.elemType),
                               e.flags,
                               1 << e.atlas.colIndexBits,
                               1 << e.atlas.rowIndexBits,
                               e.atlas.entryCount,
                               e.atlas.fps);

            if (i < effect->elemDefCountLooping)
                out << std::format("    spawn every {} ms, {} each\n", e.spawn.looping.intervalMsec, e.spawn.looping.count);
            else
                out << std::format("    spawn {}..{} once\n", e.spawn.oneShot.count.base, e.spawn.oneShot.count.base + e.spawn.oneShot.count.amplitude);

            out << std::format("    life {}..{} ms  spawnOffsetRadius {}..{}  spawnOffsetHeight {}..{}  gravity {}..{}\n",
                               e.lifeSpanMsec.base,
                               e.lifeSpanMsec.base + e.lifeSpanMsec.amplitude,
                               e.spawnOffsetRadius.base,
                               e.spawnOffsetRadius.base + e.spawnOffsetRadius.amplitude,
                               e.spawnOffsetHeight.base,
                               e.spawnOffsetHeight.base + e.spawnOffsetHeight.amplitude,
                               e.gravity.base,
                               e.gravity.base + e.gravity.amplitude);
            out << std::format("    spawnOrigin x {}..{} y {}..{} z {}..{}\n",
                               e.spawnOrigin[0].base,
                               e.spawnOrigin[0].base + e.spawnOrigin[0].amplitude,
                               e.spawnOrigin[1].base,
                               e.spawnOrigin[1].base + e.spawnOrigin[1].amplitude,
                               e.spawnOrigin[2].base,
                               e.spawnOrigin[2].base + e.spawnOrigin[2].amplitude);

            if (e.velSamples && e.velIntervalCount >= 0)
            {
                const auto& v = e.velSamples[0];
                out << std::format("    velocity local ({:.1f},{:.1f},{:.1f}) +-({:.1f},{:.1f},{:.1f})  world ({:.1f},{:.1f},{:.1f}) +-({:.1f},{:.1f},{:.1f})\n",
                                   v.local.velocity.base[0], v.local.velocity.base[1], v.local.velocity.base[2],
                                   v.local.velocity.amplitude[0], v.local.velocity.amplitude[1], v.local.velocity.amplitude[2],
                                   v.world.velocity.base[0], v.world.velocity.base[1], v.world.velocity.base[2],
                                   v.world.velocity.amplitude[0], v.world.velocity.amplitude[1], v.world.velocity.amplitude[2]);
            }
            if (e.visSamples)
            {
                const auto& s = e.visSamples[0];
                const auto& l = e.visSamples[e.visStateIntervalCount > 0 ? e.visStateIntervalCount : 0];
                out << std::format("    size at start {:.1f}x{:.1f} (+-{:.1f},{:.1f}) scale {:.2f}  end {:.1f}x{:.1f}  alpha start {} end {}  rotationDelta {:.1f}\n",
                                   s.base.size[0], s.base.size[1], s.amplitude.size[0], s.amplitude.size[1], s.base.scale,
                                   l.base.size[0], l.base.size[1], s.base.color[3], l.base.color[3], s.base.rotationDelta);
            }

            if (e.elemType <= FX_ELEM_TYPE_CLOUD)
            {
                for (auto v = 0; v < e.visualCount; v++)
                {
                    const Material* m = e.visualCount == 1 ? e.visuals.instance.material : (e.visuals.array ? e.visuals.array[v].material : nullptr);
                    out << std::format("    material {}\n", MaterialName(m));
                }
            }
            out << "\n";
        }
    }
} // namespace fx
