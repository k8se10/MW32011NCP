#include "LoaderMw2FxIW5.h"

#include "Asset/AssetRegistration.h"
#include "Game/IW4/IW4.h"
#include "Game/IW5/IW5.h"
#include "Pool/GlobalAssetPool.h"
#include "Utils/Logging/Log.h"

#include <cstddef>
#include <cstring>
#include <string>
#include <vector>

// MW3 x64 fork: MW2 -> MW3 conversion of effects (fx) and tracers.
// Values that do not exist in MW2, measured on 483 MW3 x64 effects (common, common_survival):
//   occlusionQueryDepthBias 0, FadeIn 0, FadeOut 0, ScaleRange 1/0 (474/483); FxElemDef.randomSeed 0 (2290/2300).
// MW3 spot light elements need a GfxLightDef that MW2 does not have (1 such element in those MW3 zones): MW2 spot light
// elements are removed.

namespace
{
    std::string CleanName(const char* name)
    {
        std::string n(name ? name : "");
        if (!n.empty() && n[0] == ',')
            n.erase(0, 1);
        return n;
    }

    template<typename T> XAssetInfo<T>* FindMw2(const std::string& name)
    {
        auto* info = GlobalAssetPool<T>::GetAssetByName(name);
        if (!info || info->IsReference())
            return nullptr;
        return info;
    }

    static_assert(sizeof(IW4::FxElemVelStateSample) == sizeof(IW5::FxElemVelStateSample));
    static_assert(sizeof(IW4::FxElemVisStateSample) == sizeof(IW5::FxElemVisStateSample));
    static_assert(sizeof(IW4::FxTrailDef) == sizeof(IW5::FxTrailDef));
    static_assert(sizeof(IW4::FxSparkFountainDef) == sizeof(IW5::FxSparkFountainDef));
    static_assert(sizeof(IW4::TracerDef) == sizeof(IW5::TracerDef));
    // Same layout up to fadeInfo; MW3 appends randomSeed (on x64 it fits in the old tail padding)
    static_assert(offsetof(IW5::FxElemDef, fadeInfo) == offsetof(IW4::FxElemDef, fadeInfo));
    static_assert(offsetof(IW5::FxElemDef, randomSeed) > offsetof(IW4::FxElemDef, fadeInfo));

    class FxConverter final : public AssetCreator<IW5::AssetFx>
    {
    public:
        explicit FxConverter(MemoryManager& memory)
            : m_memory(memory)
        {
        }

        AssetCreationResult CreateAsset(const std::string& assetName, AssetCreationContext& context) override
        {
            const auto* info = FindMw2<IW4::FxEffectDef>(assetName);
            if (!info)
                return AssetCreationResult::NoAction();
            const auto* src = info->Asset();

            auto* fx = m_memory.Alloc<IW5::FxEffectDef>();
            AssetRegistration<IW5::AssetFx> registration(assetName, fx);
            fx->name = m_memory.Dup(assetName.c_str());
            fx->flags = src->flags;
            fx->totalSize = src->totalSize;
            fx->msecLoopingLife = src->msecLoopingLife;
            fx->occlusionQueryDepthBias = 0.0f;
            fx->occlusionQueryFadeIn = 0;
            fx->occlusionQueryFadeOut = 0;
            fx->occlusionQueryScaleRange.base = 1.0f;
            fx->occlusionQueryScaleRange.amplitude = 0.0f;

            const int counts[3]{src->elemDefCountLooping, src->elemDefCountOneShot, src->elemDefCountEmission};
            int newCounts[3]{0, 0, 0};
            std::vector<IW5::FxElemDef> elems;
            auto index = 0;
            for (auto group = 0; group < 3; group++)
            {
                for (auto i = 0; i < counts[group]; i++, index++)
                {
                    const auto& e = src->elemDefs[index];
                    if (e.elemType == IW4::FX_ELEM_TYPE_SPOT_LIGHT)
                    {
                        con::warn("Effect \"{}\": MW2 spot light element removed (MW3 needs a light def)", assetName);
                        continue;
                    }
                    IW5::FxElemDef d{};
                    if (!ConvertElem(e, d, context, registration))
                        return AssetCreationResult::Failure();
                    elems.push_back(d);
                    newCounts[group]++;
                }
            }
            fx->elemDefCountLooping = newCounts[0];
            fx->elemDefCountOneShot = newCounts[1];
            fx->elemDefCountEmission = newCounts[2];
            if (!elems.empty())
            {
                fx->elemDefs = m_memory.Alloc<IW5::FxElemDef>(elems.size());
                std::memcpy(fx->elemDefs, elems.data(), sizeof(IW5::FxElemDef) * elems.size());
            }
            return AssetCreationResult::Success(context.AddAsset(std::move(registration)));
        }

    private:
        template<typename Asset> typename Asset::Type* Dep(const char* name, AssetCreationContext& context, GenericAssetRegistration& registration)
        {
            if (!name)
                return nullptr;
            auto* dep = context.LoadDependency<Asset>(CleanName(name));
            if (!dep)
                return nullptr;
            registration.AddDependency(dep);
            return dep->Asset();
        }

        // Effects referenced by name (runner, impact, death, emitted): include them in the zone and keep the name
        IW5::FxEffectDefRef ConvertRef(const IW4::FxEffectDefRef& r, AssetCreationContext& context, GenericAssetRegistration& registration)
        {
            IW5::FxEffectDefRef out{};
            if (r.name)
            {
                const auto name = CleanName(r.name);
                Dep<IW5::AssetFx>(name.c_str(), context, registration);
                out.name = m_memory.Dup(name.c_str());
            }
            return out;
        }

        bool ConvertVisual(const unsigned char type, const IW4::FxElemVisuals& s, IW5::FxElemVisuals& d, AssetCreationContext& context, GenericAssetRegistration& registration)
        {
            d = {};
            switch (type)
            {
            case IW4::FX_ELEM_TYPE_MODEL:
                d.model = Dep<IW5::AssetXModel>(s.model ? s.model->name : nullptr, context, registration);
                return !s.model || d.model;
            case IW4::FX_ELEM_TYPE_RUNNER:
                d.effectDef = ConvertRef(s.effectDef, context, registration);
                return true;
            case IW4::FX_ELEM_TYPE_SOUND:
                if (s.soundName)
                {
                    Dep<IW5::AssetSound>(s.soundName, context, registration);
                    d.soundName = m_memory.Dup(CleanName(s.soundName).c_str());
                }
                return true;
            case IW4::FX_ELEM_TYPE_OMNI_LIGHT:
                return true;
            default:
                d.material = Dep<IW5::AssetMaterial>(s.material ? s.material->info.name : nullptr, context, registration);
                return !s.material || d.material;
            }
        }

        bool ConvertElem(const IW4::FxElemDef& s, IW5::FxElemDef& d, AssetCreationContext& context, GenericAssetRegistration& registration)
        {
            std::memcpy(&d, &s, offsetof(IW4::FxElemDef, fadeInfo) + sizeof(s.fadeInfo)); // same layout up to fadeInfo
            d.randomSeed = 0;

            d.visuals = {};
            if (s.elemType == IW4::FX_ELEM_TYPE_DECAL)
            {
                if (s.visuals.markArray && s.visualCount)
                {
                    d.visuals.markArray = m_memory.Alloc<IW5::FxElemMarkVisuals>(s.visualCount);
                    for (auto v = 0; v < s.visualCount; v++)
                        for (auto m = 0; m < 2; m++)
                        {
                            const auto* mat = s.visuals.markArray[v].materials[m];
                            d.visuals.markArray[v].materials[m] = Dep<IW5::AssetMaterial>(mat ? mat->info.name : nullptr, context, registration);
                        }
                }
            }
            else if (s.visualCount > 1)
            {
                if (s.visuals.array)
                {
                    d.visuals.array = m_memory.Alloc<IW5::FxElemVisuals>(s.visualCount);
                    for (auto v = 0; v < s.visualCount; v++)
                        if (!ConvertVisual(s.elemType, s.visuals.array[v], d.visuals.array[v], context, registration))
                            return false;
                }
            }
            else if (!ConvertVisual(s.elemType, s.visuals.instance, d.visuals.instance, context, registration))
                return false;

            d.effectOnImpact = ConvertRef(s.effectOnImpact, context, registration);
            d.effectOnDeath = ConvertRef(s.effectOnDeath, context, registration);
            d.effectEmitted = ConvertRef(s.effectEmitted, context, registration);

            d.extended = {};
            if (s.elemType == IW4::FX_ELEM_TYPE_TRAIL)
                d.extended.trailDef = reinterpret_cast<IW5::FxTrailDef*>(s.extended.trailDef);
            else if (s.elemType == IW4::FX_ELEM_TYPE_SPARK_FOUNTAIN)
                d.extended.sparkFountainDef = reinterpret_cast<IW5::FxSparkFountainDef*>(s.extended.sparkFountainDef);
            return true;
        }

        MemoryManager& m_memory;
    };

    class TracerConverter final : public AssetCreator<IW5::AssetTracer>
    {
    public:
        explicit TracerConverter(MemoryManager& memory)
            : m_memory(memory)
        {
        }

        AssetCreationResult CreateAsset(const std::string& assetName, AssetCreationContext& context) override
        {
            const auto* info = FindMw2<IW4::TracerDef>(assetName);
            if (!info)
                return AssetCreationResult::NoAction();
            auto* t = m_memory.Alloc<IW5::TracerDef>();
            std::memcpy(t, info->Asset(), sizeof(*t));
            t->name = m_memory.Dup(assetName.c_str());
            AssetRegistration<IW5::AssetTracer> registration(assetName, t);
            const auto* mat = info->Asset()->material;
            if (mat && mat->info.name)
            {
                auto* dep = context.LoadDependency<IW5::AssetMaterial>(CleanName(mat->info.name));
                if (!dep)
                    return AssetCreationResult::Failure();
                registration.AddDependency(dep);
                t->material = dep->Asset();
            }
            return AssetCreationResult::Success(context.AddAsset(std::move(registration)));
        }

    private:
        MemoryManager& m_memory;
    };
} // namespace

namespace IW5::mw2
{
    void ConfigureMw2FxConverters(AssetCreatorCollection& collection, MemoryManager& memory)
    {
        collection.AddAssetCreator(std::make_unique<FxConverter>(memory));
        collection.AddAssetCreator(std::make_unique<TracerConverter>(memory));
    }
} // namespace IW5::mw2
