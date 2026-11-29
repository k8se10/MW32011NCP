#include "LoaderMw2WeaponsIW5.h"

#include "Asset/AssetRegistration.h"
#include "Game/IW4/IW4.h"
#include "Game/IW5/IW5.h"
#include "Pool/GlobalAssetPool.h"
#include "Utils/Logging/Log.h"

#include <cstring>
#include <string>
#include <type_traits>

// MW3 x64 fork: MW2 -> MW3 conversion of weapons.
// - 366 WeaponDef fields have the same name and type in both games: WeaponDefCommonFields.generated.h (genweapon.py).
// - Enums: only weapType_t differs (MW3 inserts WEAPTYPE_NONE = 0, confirmed by data: bullet weapons have type 1 in
//   63 of 83 MW3 weapons). Other enums have identical value tables in the OAT headers.
// - weapAnimFiles_t: 0..34 equal; MW3 inserts 4 blast anims at 35..38, so ADS_UP 35 -> 39, ADS_DOWN 36 -> 40.
// - stateTimers: 40 of 49 MW3 timers have the name of an MW2 WeaponDef field; overlay <- overlayMaterial* etc.
// - Fields without MW2 source, measured on 83 MW3 weapons (common_survival, common_specialops, so_survival_mp_dome):
//   riot shield health/mult 500/0.5 for bullet weapons (57/63), 0/0 for grenade/projectile, 2000/0.75 riot shield;
//   canHoldBreath for sniper class (4/5); blast times by class (sniper 600, rifle/mg/smg/pistol 660, others 1000,
//   turret 0); interruptable times 0 (58/83); turret/airburst/variable zoom/stick flags 0; adsIdleLerp 0 (47/83).
//   MW3 akimbo timers and *Akimbo times get the normal value (MW2 has no separate akimbo timing).

namespace
{
    std::string CleanName(const char* name)
    {
        std::string n(name ? name : "");
        if (!n.empty() && n[0] == ',')
            n.erase(0, 1);
        return n;
    }

    int Iw4ToIw5AnimIndex(const int i)
    {
        return i <= 34 ? i : i + 4; // ADS_UP / ADS_DOWN
    }

    class Helper
    {
    public:
        Helper(MemoryManager& memory, Zone& zone, const Zone& from, AssetCreationContext& context, GenericAssetRegistration& registration)
            : m_memory(memory),
              m_zone(zone),
              m_from(from),
              m_context(context),
              m_registration(registration)
        {
        }

        const char* Str(const char* s) const
        {
            return s ? m_memory.Dup(s) : nullptr;
        }

        IW5::Material* Material(const IW4::Material* m)
        {
            return m && m->info.name ? Dep<IW5::AssetMaterial>(m->info.name) : nullptr;
        }

        IW5::FxEffectDef* Fx(const IW4::FxEffectDef* fx)
        {
            return fx && fx->name ? Dep<IW5::AssetFx>(fx->name) : nullptr;
        }

        IW5::XModel* Model(const IW4::XModel* m)
        {
            return m && m->name ? Dep<IW5::AssetXModel>(m->name) : nullptr;
        }

        IW5::TracerDef* Tracer(const IW4::TracerDef* t)
        {
            return t && t->name ? Dep<IW5::AssetTracer>(t->name) : nullptr;
        }

        IW5::PhysCollmap* Collmap(const IW4::PhysCollmap* c)
        {
            return c && c->name ? Dep<IW5::AssetPhysCollMap>(c->name) : nullptr;
        }

        IW5::SndAliasCustom Sound(const IW4::SndAliasCustom& s)
        {
            IW5::SndAliasCustom out{};
            if (s.sound && s.sound->aliasName)
                out.sound = Dep<IW5::AssetSound>(s.sound->aliasName);
            return out;
        }

        IW5::ScriptString Remap(const IW4::ScriptString value) const
        {
            const auto result = m_zone.m_script_strings.AddOrGetScriptString(m_from.m_script_strings.Value(value));
            m_registration.AddScriptString(result);
            return static_cast<IW5::ScriptString>(result);
        }

        bool m_failed = false;

    private:
        template<typename Asset> typename Asset::Type* Dep(const char* name)
        {
            auto* info = m_context.LoadDependency<Asset>(CleanName(name));
            if (!info)
            {
                con::warn("Weapon dependency \"{}\" not found, left empty", CleanName(name));
                return nullptr;
            }
            m_registration.AddDependency(info);
            return info->Asset();
        }

        MemoryManager& m_memory;
        Zone& m_zone;
        const Zone& m_from;
        AssetCreationContext& m_context;
        GenericAssetRegistration& m_registration;
    };

#include "WeaponDefCommonFields.generated.h"

    class WeaponConverter final : public AssetCreator<IW5::AssetWeapon>
    {
    public:
        WeaponConverter(MemoryManager& memory, Zone& zone)
            : m_memory(memory),
              m_zone(zone)
        {
        }

        AssetCreationResult CreateAsset(const std::string& assetName, AssetCreationContext& context) override
        {
            const auto* info = GlobalAssetPool<IW4::WeaponCompleteDef>::GetAssetByName(assetName);
            if (!info || info->IsReference())
                return AssetCreationResult::NoAction();
            const auto* src = info->Asset();

            auto* w = m_memory.Alloc<IW5::WeaponCompleteDef>();
            AssetRegistration<IW5::AssetWeapon> registration(assetName, w);
            Helper h(m_memory, m_zone, *info->m_zone, context, registration);

            w->szInternalName = m_memory.Dup(assetName.c_str());
            w->szDisplayName = h.Str(src->szDisplayName);
            if (src->hideTags)
            {
                w->hideTags = m_memory.Alloc<IW5::ScriptString>(32);
                for (auto i = 0; i < 32; i++)
                    w->hideTags[i] = h.Remap(src->hideTags[i]);
            }
            w->scopes = m_memory.Alloc<IW5::WeaponAttachment*>(6);
            w->underBarrels = m_memory.Alloc<IW5::WeaponAttachment*>(3);
            w->others = m_memory.Alloc<IW5::WeaponAttachment*>(4);
            w->szXAnims = ConvertAnims(src->szXAnims, h);

            w->fAdsZoomFov = src->fAdsZoomFov;
            w->iAdsTransInTime = src->iAdsTransInTime;
            w->iAdsTransOutTime = src->iAdsTransOutTime;
            w->iClipSize = src->iClipSize;
            w->impactType = static_cast<IW5::ImpactType>(src->impactType);
            w->iFireTime = src->iFireTime;
            w->iFireTimeAkimbo = src->iFireTime;
            w->dpadIconRatio = static_cast<IW5::weaponIconRatioType_t>(src->dpadIconRatio);
            w->penetrateMultiplier = src->penetrateMultiplier;
            w->fAdsViewKickCenterSpeed = src->fAdsViewKickCenterSpeed;
            w->fHipViewKickCenterSpeed = src->fHipViewKickCenterSpeed;
            w->szAltWeaponName = h.Str(src->szAltWeaponName);
            w->altWeapon = 0; // 0 in all 83 MW3 weapons, resolved by name at runtime
            w->iAltRaiseTime = src->iAltRaiseTime;
            w->iAltRaiseTimeAkimbo = src->iAltRaiseTime;
            w->killIcon = h.Material(src->killIcon);
            w->dpadIcon = h.Material(src->dpadIcon);
            w->fireAnimLength = src->fireAnimLength;
            w->fireAnimLengthAkimbo = src->fireAnimLength;
            w->iFirstRaiseTime = src->iFirstRaiseTime;
            w->iFirstRaiseTimeAkimbo = src->iFirstRaiseTime;
            w->ammoDropStockMax = src->ammoDropStockMax;
            w->adsDofStart = src->adsDofStart;
            w->adsDofEnd = src->adsDofEnd;
            w->aiVsAiAccuracyGraphKnotCount = src->aiVsAiAccuracyGraphKnotCount;
            w->aiVsPlayerAccuracyGraphKnotCount = src->aiVsPlayerAccuracyGraphKnotCount;
            w->aiVsAiAccuracyGraphKnots = reinterpret_cast<decltype(w->aiVsAiAccuracyGraphKnots)>(src->aiVsAiAccuracyGraphKnots);
            w->aiVsPlayerAccuracyGraphKnots = reinterpret_cast<decltype(w->aiVsPlayerAccuracyGraphKnots)>(src->aiVsPlayerAccuracyGraphKnots);
            w->motionTracker = src->motionTracker;
            w->enhanced = src->enhanced;
            w->dpadIconShowsAmmo = src->dpadIconShowsAmmo;

            if (src->weapDef)
                w->weapDef = ConvertDef(*src->weapDef, h);

            return AssetCreationResult::Success(context.AddAsset(std::move(registration)));
        }

    private:
        const char** ConvertAnims(const char* const* src, Helper& h)
        {
            if (!src)
                return nullptr;
            auto* out = m_memory.Alloc<const char*>(IW5::WEAP_ANIM_COUNT);
            for (auto i = 0; i < IW4::NUM_WEAP_ANIMS; i++)
                out[Iw4ToIw5AnimIndex(i)] = h.Str(src[i]);
            return out;
        }

        IW5::ScriptString* ConvertScriptStrings(const uint16_t* src, const int srcCount, const int dstCount, Helper& h)
        {
            if (!src)
                return nullptr;
            auto* out = m_memory.Alloc<IW5::ScriptString>(static_cast<size_t>(dstCount));
            for (auto i = 0; i < srcCount && i < dstCount; i++)
                out[i] = h.Remap(src[i]);
            return out;
        }

        IW5::WeaponDef* ConvertDef(const IW4::WeaponDef& s, Helper& h)
        {
            auto* d = m_memory.Alloc<IW5::WeaponDef>();
            ConvertWeaponDefCommonFields(s, *d, h);

            // weapType: MW3 inserts WEAPTYPE_NONE = 0
            d->weapType = static_cast<IW5::weapType_t>(static_cast<int>(s.weapType) + 1);

            d->szXAnimsRightHanded = ConvertAnims(s.szXAnimsRightHanded, h);
            d->szXAnimsLeftHanded = ConvertAnims(s.szXAnimsLeftHanded, h);
            d->notetrackSoundMapKeys = ConvertScriptStrings(s.notetrackSoundMapKeys, 16, 24, h);
            d->notetrackSoundMapValues = ConvertScriptStrings(s.notetrackSoundMapValues, 16, 24, h);
            d->notetrackRumbleMapKeys = ConvertScriptStrings(s.notetrackRumbleMapKeys, 16, 16, h);
            d->notetrackRumbleMapValues = ConvertScriptStrings(s.notetrackRumbleMapValues, 16, 16, h);

            if (s.gunXModel)
            {
                d->gunXModel = m_memory.Alloc<IW5::XModel*>(16);
                for (auto i = 0; i < 16; i++)
                    d->gunXModel[i] = h.Model(s.gunXModel[i]);
            }
            if (s.worldModel)
            {
                d->worldModel = m_memory.Alloc<IW5::XModel*>(16);
                for (auto i = 0; i < 16; i++)
                    d->worldModel[i] = h.Model(s.worldModel[i]);
            }
            if (s.bounceSound)
            {
                d->bounceSound = m_memory.Alloc<IW5::SndAliasCustom>(IW5::SURF_TYPE_COUNT);
                for (auto i = 0; i < IW5::SURF_TYPE_COUNT; i++)
                    d->bounceSound[i] = h.Sound(s.bounceSound[i]);
            }
            d->rollingSound = nullptr;
            d->changeVariableZoomSound = {};

            d->originalAiVsAiAccuracyGraphKnotCount = s.originalAiVsAiAccuracyGraphKnotCount;
            d->originalAiVsPlayerAccuracyGraphKnotCount = s.originalAiVsPlayerAccuracyGraphKnotCount;

            auto& t = d->stateTimers;
            t.iFireDelay = s.iFireDelay;
            t.iMeleeDelay = s.iMeleeDelay;
            t.meleeChargeDelay = s.meleeChargeDelay;
            t.iDetonateDelay = s.iDetonateDelay;
            t.iRechamberTime = s.iRechamberTime;
            t.rechamberTimeOneHanded = s.rechamberTimeOneHanded;
            t.iRechamberBoltTime = s.iRechamberBoltTime;
            t.iHoldFireTime = s.iHoldFireTime;
            t.iDetonateTime = s.iDetonateTime;
            t.iMeleeTime = s.iMeleeTime;
            t.meleeChargeTime = s.meleeChargeTime;
            t.iReloadTime = s.iReloadTime;
            t.reloadShowRocketTime = s.reloadShowRocketTime;
            t.iReloadEmptyTime = s.iReloadEmptyTime;
            t.iReloadAddTime = s.iReloadAddTime;
            t.iReloadStartTime = s.iReloadStartTime;
            t.iReloadStartAddTime = s.iReloadStartAddTime;
            t.iReloadEndTime = s.iReloadEndTime;
            t.iDropTime = s.iDropTime;
            t.iRaiseTime = s.iRaiseTime;
            t.iAltDropTime = s.iAltDropTime;
            t.quickDropTime = s.quickDropTime;
            t.quickRaiseTime = s.quickRaiseTime;
            t.iBreachRaiseTime = s.iBreachRaiseTime;
            t.iEmptyRaiseTime = s.iEmptyRaiseTime;
            t.iEmptyDropTime = s.iEmptyDropTime;
            t.sprintInTime = s.sprintInTime;
            t.sprintLoopTime = s.sprintLoopTime;
            t.sprintOutTime = s.sprintOutTime;
            t.stunnedTimeBegin = s.stunnedTimeBegin;
            t.stunnedTimeLoop = s.stunnedTimeLoop;
            t.stunnedTimeEnd = s.stunnedTimeEnd;
            t.nightVisionWearTime = s.nightVisionWearTime;
            t.nightVisionWearTimeFadeOutEnd = s.nightVisionWearTimeFadeOutEnd;
            t.nightVisionWearTimePowerUp = s.nightVisionWearTimePowerUp;
            t.nightVisionRemoveTime = s.nightVisionRemoveTime;
            t.nightVisionRemoveTimePowerDown = s.nightVisionRemoveTimePowerDown;
            t.nightVisionRemoveTimeFadeInStart = s.nightVisionRemoveTimeFadeInStart;
            t.fuseTime = s.fuseTime;
            t.aiFuseTime = s.aiFuseTime;
            int blast = 1000;
            switch (s.weapClass)
            {
            case IW4::WEAPCLASS_SNIPER:
                blast = 600;
                break;
            case IW4::WEAPCLASS_RIFLE:
            case IW4::WEAPCLASS_MG:
            case IW4::WEAPCLASS_SMG:
            case IW4::WEAPCLASS_PISTOL:
                blast = 660;
                break;
            case IW4::WEAPCLASS_TURRET:
                blast = 0;
                break;
            default:
                break;
            }
            t.blastFrontTime = t.blastRightTime = t.blastBackTime = t.blastLeftTime = blast;
            d->akimboStateTimers = t;

            d->overlay.shader = h.Material(s.overlayMaterial);
            d->overlay.shaderLowRes = h.Material(s.overlayMaterialLowRes);
            d->overlay.shaderEMP = h.Material(s.overlayMaterialEMP);
            d->overlay.shaderEMPLowRes = h.Material(s.overlayMaterialEMPLowRes);
            d->overlay.reticle = static_cast<decltype(d->overlay.reticle)>(s.overlayReticle);
            d->overlay.width = s.overlayWidth;
            d->overlay.height = s.overlayHeight;
            d->overlay.widthSplitscreen = s.overlayWidthSplitscreen;
            d->overlay.heightSplitscreen = s.overlayHeightSplitscreen;

            const auto type = static_cast<int>(s.weapType) + 1;
            d->riotShieldEnableDamage = false;
            d->riotShieldHealth = type == IW5::WEAPTYPE_BULLET ? 500 : (type == IW5::WEAPTYPE_RIOTSHIELD ? 2000 : 0);
            d->riotShieldDamageMult = type == IW5::WEAPTYPE_BULLET ? 0.5f : (type == IW5::WEAPTYPE_RIOTSHIELD ? 0.75f : 0.0f);
            d->canHoldBreath = s.weapClass == IW4::WEAPCLASS_SNIPER;
            d->stowTag = 0;
            d->stowOffsetModel = nullptr;
            return d;
        }

        MemoryManager& m_memory;
        Zone& m_zone;
    };
} // namespace

namespace IW5::mw2
{
    void ConfigureMw2WeaponConverters(AssetCreatorCollection& collection, Zone& zone, MemoryManager& memory)
    {
        collection.AddAssetCreator(std::make_unique<WeaponConverter>(memory, zone));
    }
} // namespace IW5::mw2
