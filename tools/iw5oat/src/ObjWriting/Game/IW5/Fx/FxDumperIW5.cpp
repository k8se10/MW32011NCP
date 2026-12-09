#include "FxDumperIW5.h"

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
