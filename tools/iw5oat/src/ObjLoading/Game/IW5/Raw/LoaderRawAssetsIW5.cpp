#include "LoaderRawAssetsIW5.h"

#include "Asset/AssetRegistration.h"
#include "Game/IW5/CommonIW5.h"
#include "Game/IW5/IW5.h"
#include "Pool/GlobalAssetPool.h"
#include "Utils/Logging/Log.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstring>
#include <format>
#include <map>
#include <string>
#include <vector>

// Assets that are new to the game, from files a script can write. The files hold what the game stores, one to one; everything clever (fitting key frames,
// integrating velocities) is up to whoever writes them.
//   xanim/<name>.xab   "XAB1", numframes u16, flags, notifyCount, assetType, hasDelta u8, boneCount[10] u8, framerate, frequency f32, seven counts u32
//                      (dataByte, dataShort, dataInt, randomDataShort, randomDataByte, randomDataInt, indices), bone names (zero ended), notifies
//                      (zero ended name, f32 time), then the seven arrays. Indices are u8 below 256 frames, else u16. Delta parts are not supported.
//   fx/<name>.json     what the effect dumper writes (ObjWriting/Game/IW5/Fx)
//   sound/<name>.json  { "like": an alias in a loaded zone, "wav": file | "stream": [dir, name], overrides }
//   techset/<name>.json { "like": a technique set in a loaded zone, "vs": file.vso, "ps": file.pso (compiled, vs_3_0 and ps_3_0),
//                      "vertexTextures": { name of the material's texture: sampler }, "own": true, "zps": file.pso }: every technique of the one it is like, with these shaders
//   images/<name>.dds  DXT1, DXT5 or A8R8G8B8 with its mip levels; the pixels travel in the zone

using namespace IW5;
using json = nlohmann::json;

namespace
{
    std::string CleanName(const char* name)
    {
        std::string n(name ? name : "");
        if (!n.empty() && n[0] == ',')
            n.erase(0, 1);
        return n;
    }

    bool ReadAll(ISearchPath& searchPath, const std::string& path, std::vector<char>& out)
    {
        const auto file = searchPath.Open(path);
        if (!file.IsOpen())
            return false;
        out.resize(static_cast<size_t>(file.m_length));
        file.m_stream->read(out.data(), static_cast<std::streamsize>(out.size()));
        return file.m_stream->gcount() == static_cast<std::streamsize>(out.size());
    }

    class Base
    {
    public:
        Base(MemoryManager& memory, ISearchPath& searchPath, Zone& zone)
            : m_memory(memory),
              m_search_path(searchPath),
              m_zone(zone)
        {
        }

    protected:
        template<typename Asset> typename Asset::Type* Dep(const std::string& name, AssetCreationContext& context, GenericAssetRegistration& registration) const
        {
            if (name.empty())
                return nullptr;
            auto* info = context.LoadDependency<Asset>(name);
            if (!info)
                return nullptr;
            registration.AddDependency(info);
            return info->Asset();
        }

        const char* Dup(const std::string& s) const
        {
            return s.empty() ? nullptr : m_memory.Dup(s.c_str());
        }

        MemoryManager& m_memory;
        ISearchPath& m_search_path;
        Zone& m_zone;
    };

    class XAnimLoader final : public AssetCreator<AssetXAnim>, Base
    {
    public:
        using Base::Base;

        AssetCreationResult CreateAsset(const std::string& assetName, AssetCreationContext& context) override
        {
            std::vector<char> d;
            if (!ReadAll(m_search_path, std::format("xanim/{}.xab", assetName), d))
                return AssetCreationResult::NoAction();

            size_t at = 0;
            bool ok = true;
            const auto take = [&](void* to, const size_t size)
            {
                if (at + size > d.size())
                {
                    ok = false;
                    return;
                }
                std::memcpy(to, d.data() + at, size);
                at += size;
            };
            const auto text = [&]
            {
                std::string s;
                while (at < d.size() && d[at])
                    s += d[at++];
                at++;
                return s;
            };

            char magic[4]{};
            unsigned short frames = 0;
            unsigned char bytes[4]{};
            unsigned counts[7]{};
            auto* a = m_memory.Alloc<XAnimParts>();
            AssetRegistration<AssetXAnim> registration(assetName, a);
            take(magic, 4);
            take(&frames, 2);
            take(bytes, 4);
            take(a->boneCount, 10);
            take(&a->framerate, 4);
            take(&a->frequency, 4);
            take(counts, sizeof(counts));
            if (!ok || std::memcmp(magic, "XAB1", 4) != 0 || bytes[3] || counts[0] > 0xFFFF || counts[1] > 0xFFFF || counts[2] > 0xFFFF || counts[4] > 0xFFFF || counts[5] > 0xFFFF)
            {
                con::error("Animation \"{}\" is not a file this tool can use", assetName);
                return AssetCreationResult::Failure();
            }

            a->name = m_memory.Dup(assetName.c_str());
            a->numframes = frames;
            a->flags = bytes[0];
            a->notifyCount = bytes[1];
            a->assetType = bytes[2];
            const auto string = [&](const std::string& value)
            {
                const auto result = m_zone.m_script_strings.AddOrGetScriptString(value);
                registration.AddScriptString(result);
                return static_cast<ScriptString>(result);
            };
            if (a->boneCount[9])
                a->names = m_memory.Alloc<ScriptString>(a->boneCount[9]);
            for (auto i = 0u; i < a->boneCount[9]; i++)
                a->names[i] = string(text());
            if (a->notifyCount)
                a->notify = m_memory.Alloc<XAnimNotifyInfo>(a->notifyCount);
            for (auto i = 0u; i < a->notifyCount; i++)
            {
                a->notify[i].name = string(text());
                take(&a->notify[i].time, 4);
            }

            a->dataByteCount = static_cast<unsigned short>(counts[0]);
            a->dataShortCount = static_cast<unsigned short>(counts[1]);
            a->dataIntCount = static_cast<unsigned short>(counts[2]);
            a->randomDataShortCount = counts[3];
            a->randomDataByteCount = static_cast<unsigned short>(counts[4]);
            a->randomDataIntCount = static_cast<unsigned short>(counts[5]);
            a->indexCount = counts[6];
            const auto array = [&](auto*& to, const unsigned count)
            {
                using T = std::remove_reference_t<decltype(*to)>;
                if (!count)
                    return;
                to = m_memory.Alloc<T>(count);
                take(to, count * sizeof(T));
            };
            array(a->dataByte, counts[0]);
            array(a->dataShort, counts[1]);
            array(a->dataInt, counts[2]);
            array(a->randomDataShort, counts[3]);
            array(a->randomDataByte, counts[4]);
            array(a->randomDataInt, counts[5]);
            if (frames < 256)
                array(a->indices._1, counts[6]);
            else
                array(a->indices._2, counts[6]);
            if (!ok || at != d.size())
            {
                con::error("Animation \"{}\": the file does not hold what it says", assetName);
                return AssetCreationResult::Failure();
            }
            return AssetCreationResult::Success(context.AddAsset(std::move(registration)));
        }
    };

    class FxLoader final : public AssetCreator<AssetFx>, Base
    {
    public:
        using Base::Base;

        AssetCreationResult CreateAsset(const std::string& assetName, AssetCreationContext& context) override
        {
            std::vector<char> d;
            if (!ReadAll(m_search_path, std::format("fx/{}.json", assetName), d))
                return AssetCreationResult::NoAction();

            try
            {
                const auto j = json::parse(d.begin(), d.end());
                auto* fx = m_memory.Alloc<FxEffectDef>();
                AssetRegistration<AssetFx> registration(assetName, fx);
                fx->name = m_memory.Dup(assetName.c_str());
                fx->flags = j.value("flags", 0);
                fx->msecLoopingLife = j.value("loopingLife", 0);
                fx->elemDefCountLooping = j.value("looping", 0);
                fx->elemDefCountOneShot = j.value("oneShot", 0);
                fx->elemDefCountEmission = j.value("emission", 0);
                fx->occlusionQueryScaleRange.base = 1.0f;
                const auto& elems = j.at("elems");
                if (static_cast<int>(elems.size()) != fx->elemDefCountLooping + fx->elemDefCountOneShot + fx->elemDefCountEmission)
                {
                    con::error("Effect \"{}\": the element counts do not add up", assetName);
                    return AssetCreationResult::Failure();
                }
                fx->elemDefs = m_memory.Alloc<FxElemDef>(elems.size());
                auto size = sizeof(FxEffectDef) + assetName.size() + 1;
                for (auto i = 0u; i < elems.size(); i++)
                {
                    if (!Elem(elems[i], fx->elemDefs[i], context, registration))
                    {
                        con::error("Effect \"{}\": element {} could not be made", assetName, i);
                        return AssetCreationResult::Failure();
                    }
                    const auto& e = fx->elemDefs[i];
                    size += sizeof(FxElemDef) + (e.velIntervalCount + 1) * sizeof(FxElemVelStateSample) + (e.visStateIntervalCount + 1) * sizeof(FxElemVisStateSample)
                            + (e.visualCount > 1 ? e.visualCount * sizeof(FxElemVisuals) : 0);
                }
                fx->totalSize = j.value("totalSize", static_cast<int>(size));
                return AssetCreationResult::Success(context.AddAsset(std::move(registration)));
            }
            catch (const json::exception& e)
            {
                con::error("Effect \"{}\": {}", assetName, e.what());
                return AssetCreationResult::Failure();
            }
        }

    private:
        template<typename T> static void Range(const json& j, const char* key, T& to)
        {
            if (!j.contains(key))
                return;
            j[key].at(0).get_to(to.base);
            j[key].at(1).get_to(to.amplitude);
        }

        static void Range3(const json& j, const char* key, FxFloatRange (&to)[3])
        {
            if (!j.contains(key))
                return;
            for (auto i = 0u; i < 3; i++)
            {
                j[key].at(i).at(0).get_to(to[i].base);
                j[key].at(i).at(1).get_to(to[i].amplitude);
            }
        }

        FxEffectDefRef Ref(const json& j, const char* key, AssetCreationContext& context, GenericAssetRegistration& registration) const
        {
            FxEffectDefRef out{};
            const auto name = j.value(key, std::string());
            if (!name.empty())
            {
                Dep<AssetFx>(name, context, registration);
                out.name = m_memory.Dup(name.c_str());
            }
            return out;
        }

        bool Visual(const unsigned char type, const std::string& name, FxElemVisuals& to, AssetCreationContext& context, GenericAssetRegistration& registration) const
        {
            switch (type)
            {
            case FX_ELEM_TYPE_MODEL:
                return (to.model = Dep<AssetXModel>(name, context, registration)) != nullptr;
            case FX_ELEM_TYPE_SPOT_LIGHT:
                return (to.lightDef = Dep<AssetLightDef>(name, context, registration)) != nullptr;
            case FX_ELEM_TYPE_RUNNER:
                Dep<AssetFx>(name, context, registration);
                to.effectDef.name = m_memory.Dup(name.c_str());
                return true;
            case FX_ELEM_TYPE_SOUND:
                Dep<AssetSound>(name, context, registration);
                to.soundName = m_memory.Dup(name.c_str());
                return true;
            case FX_ELEM_TYPE_OMNI_LIGHT:
                return true;
            default:
                return (to.material = Dep<AssetMaterial>(name, context, registration)) != nullptr;
            }
        }

        bool Elem(const json& j, FxElemDef& e, AssetCreationContext& context, GenericAssetRegistration& registration) const
        {
            e.elemType = static_cast<unsigned char>(j.at("type").get<int>());
            e.flags = j.value("flags", 0);
            if (j.contains("spawn"))
            {
                j["spawn"].at(0).get_to(e.spawn.looping.intervalMsec);
                j["spawn"].at(1).get_to(e.spawn.looping.count);
            }
            Range(j, "spawnRange", e.spawnRange);
            Range(j, "fadeInRange", e.fadeInRange);
            Range(j, "fadeOutRange", e.fadeOutRange);
            e.spawnFrustumCullRadius = j.value("cullRadius", 0.0f);
            Range(j, "delay", e.spawnDelayMsec);
            Range(j, "life", e.lifeSpanMsec);
            Range3(j, "origin", e.spawnOrigin);
            Range(j, "offsetRadius", e.spawnOffsetRadius);
            Range(j, "offsetHeight", e.spawnOffsetHeight);
            Range3(j, "angles", e.spawnAngles);
            Range3(j, "spin", e.angularVelocity);
            Range(j, "rotation", e.initialRotation);
            Range(j, "gravity", e.gravity);
            Range(j, "reflection", e.reflectionFactor);
            if (j.contains("atlas"))
            {
                const auto& a = j["atlas"];
                e.atlas.behavior = static_cast<unsigned char>(a.at(0).get<int>());
                e.atlas.index = static_cast<unsigned char>(a.at(1).get<int>());
                e.atlas.fps = static_cast<unsigned char>(a.at(2).get<int>());
                e.atlas.loopCount = static_cast<unsigned char>(a.at(3).get<int>());
                e.atlas.colIndexBits = static_cast<unsigned char>(a.at(4).get<int>());
                e.atlas.rowIndexBits = static_cast<unsigned char>(a.at(5).get<int>());
                e.atlas.entryCount = static_cast<short>(a.at(6).get<int>());
            }

            static_assert(sizeof(FxElemVelStateSample) == 24 * sizeof(float) * 1);
            const auto& vel = j.at("velocity");
            e.velIntervalCount = static_cast<unsigned char>(vel.size() - 1);
            e.velSamples = m_memory.Alloc<FxElemVelStateSample>(vel.size());
            for (auto i = 0u; i < vel.size(); i++)
                for (auto k = 0u; k < 24; k++)
                    reinterpret_cast<float*>(&e.velSamples[i])[k] = vel[i].at(k).get<float>();

            const auto& vis = j.at("look");
            e.visStateIntervalCount = static_cast<unsigned char>(vis.size() - 1);
            e.visSamples = m_memory.Alloc<FxElemVisStateSample>(vis.size());
            for (auto i = 0u; i < vis.size(); i++)
                for (auto side = 0u; side < 2; side++)
                {
                    auto& s = side ? e.visSamples[i].amplitude : e.visSamples[i].base;
                    const auto& f = vis[i].at(side);
                    for (auto k = 0u; k < 4; k++)
                        s.color[k] = static_cast<unsigned char>(f.at(k).get<int>());
                    s.rotationDelta = f.at(4).get<float>();
                    s.rotationTotal = f.at(5).get<float>();
                    s.size[0] = f.at(6).get<float>();
                    s.size[1] = f.at(7).get<float>();
                    s.scale = f.at(8).get<float>();
                }

            const auto names = j.value("visuals", std::vector<std::string>());
            if (e.elemType == FX_ELEM_TYPE_DECAL)
                return false; // marks on walls: not needed so far
            e.visualCount = static_cast<unsigned char>(e.elemType == FX_ELEM_TYPE_OMNI_LIGHT && names.empty() ? 1 : names.size());
            if (names.size() > 1)
            {
                e.visuals.array = m_memory.Alloc<FxElemVisuals>(names.size());
                for (auto i = 0u; i < names.size(); i++)
                    if (!Visual(e.elemType, names[i], e.visuals.array[i], context, registration))
                        return false;
            }
            else if (names.size() == 1 && !Visual(e.elemType, names[0], e.visuals.instance, context, registration))
                return false;

            if (j.contains("bounds"))
                for (auto k = 0u; k < 6; k++)
                    reinterpret_cast<float*>(&e.collBounds)[k] = j["bounds"].at(k).get<float>();
            e.effectOnImpact = Ref(j, "onImpact", context, registration);
            e.effectOnDeath = Ref(j, "onDeath", context, registration);
            e.effectEmitted = Ref(j, "emits", context, registration);
            Range(j, "emitDist", e.emitDist);
            Range(j, "emitDistVariance", e.emitDistVariance);
            e.sortOrder = static_cast<unsigned char>(j.value("sortOrder", 5));
            e.lightingFrac = static_cast<unsigned char>(j.value("lightingFrac", 0));
            e.useItemClip = static_cast<unsigned char>(j.value("useItemClip", 0));
            e.fadeInfo = static_cast<unsigned char>(j.value("fadeInfo", 0));
            e.randomSeed = j.value("seed", 0);

            if (e.elemType == FX_ELEM_TYPE_TRAIL)
            {
                const auto& t = j.at("trail");
                auto* trail = m_memory.Alloc<FxTrailDef>();
                t.at("scrollTime").get_to(trail->scrollTimeMsec);
                t.at("repeatDist").get_to(trail->repeatDist);
                t.at("invSplitDist").get_to(trail->invSplitDist);
                t.at("invSplitArcDist").get_to(trail->invSplitArcDist);
                t.at("invSplitTime").get_to(trail->invSplitTime);
                const auto& verts = t.at("verts");
                const auto& inds = t.at("inds");
                trail->vertCount = static_cast<int>(verts.size());
                trail->verts = m_memory.Alloc<FxTrailVertex>(verts.size());
                for (auto i = 0u; i < verts.size(); i++)
                    for (auto k = 0u; k < 5; k++)
                        reinterpret_cast<float*>(&trail->verts[i])[k] = verts[i].at(k).get<float>();
                trail->indCount = static_cast<int>(inds.size());
                trail->inds = m_memory.Alloc<unsigned short>(inds.size());
                for (auto i = 0u; i < inds.size(); i++)
                    trail->inds[i] = inds[i].get<unsigned short>();
                e.extended.trailDef = trail;
            }
            else if (e.elemType == FX_ELEM_TYPE_SPARK_FOUNTAIN || e.elemType == FX_ELEM_TYPE_SPOT_LIGHT)
            {
                const auto spot = e.elemType == FX_ELEM_TYPE_SPOT_LIGHT;
                const auto& t = j.at(spot ? "spot" : "sparks");
                const auto size = spot ? sizeof(FxSpotLightDef) : sizeof(FxSparkFountainDef);
                const auto whole = spot ? 5u : 5u; // the one field that is a whole number, in either
                auto* raw = m_memory.Alloc<int>(size / 4);
                for (auto k = 0u; k < size / 4; k++)
                {
                    if (k == whole)
                        raw[k] = t.at(k).get<int>();
                    else
                    {
                        const auto f = t.at(k).get<float>();
                        std::memcpy(&raw[k], &f, 4);
                    }
                }
                if (spot)
                    e.extended.spotLightDef = reinterpret_cast<FxSpotLightDef*>(raw);
                else
                    e.extended.sparkFountainDef = reinterpret_cast<FxSparkFountainDef*>(raw);
            }
            return true;
        }
    };

    class SoundLoader final : public AssetCreator<AssetSound>, Base
    {
    public:
        using Base::Base;

        AssetCreationResult CreateAsset(const std::string& assetName, AssetCreationContext& context) override
        {
            std::vector<char> d;
            if (!ReadAll(m_search_path, std::format("sound/{}.json", assetName), d))
                return AssetCreationResult::NoAction();

            try
            {
                const auto j = json::parse(d.begin(), d.end());
                const auto likeName = j.at("like").get<std::string>();
                const auto* like = GlobalAssetPool<snd_alias_list_t>::GetAssetByName(likeName);
                if (!like || like->IsReference() || like->Asset()->count < 1)
                {
                    con::error("Sound \"{}\": there is no \"{}\" in the zones given with -l", assetName, likeName);
                    return AssetCreationResult::Failure();
                }

                auto* list = m_memory.Alloc<snd_alias_list_t>();
                AssetRegistration<AssetSound> registration(assetName, list);
                list->aliasName = m_memory.Dup(assetName.c_str());
                list->count = 1;
                list->head = m_memory.Alloc<snd_alias_t>();
                auto& a = *list->head;
                std::memcpy(&a, like->Asset()->head, sizeof(a)); // its channel, falloff and speakers; the memory stays loaded with that zone
                a.aliasName = list->aliasName;
                a.subtitle = nullptr;
                a.secondaryAliasName = nullptr;
                a.chainAliasName = nullptr;
                a.sequence = 0;
                a.probability = 1.0f;
                if (a.volumeFalloffCurve)
                    a.volumeFalloffCurve = Dep<AssetSoundCurve>(CleanName(a.volumeFalloffCurve->filename), context, registration);
                a.volMin = j.value("volMin", a.volMin);
                a.volMax = j.value("volMax", a.volMax);
                a.pitchMin = j.value("pitchMin", 1.0f);
                a.pitchMax = j.value("pitchMax", 1.0f);
                a.distMin = j.value("distMin", a.distMin);
                a.distMax = j.value("distMax", a.distMax);
                a.flags = j.value("flags", a.flags);

                auto* file = m_memory.Alloc<SoundFile>();
                file->exists = 1;
                if (j.contains("stream"))
                {
                    file->type = SAT_STREAMED;
                    file->u.streamSnd.dir = m_memory.Dup(j["stream"].at(0).get<std::string>().c_str());
                    file->u.streamSnd.name = m_memory.Dup(j["stream"].at(1).get<std::string>().c_str());
                }
                else
                {
                    file->type = SAT_LOADED;
                    const auto wav = j.at("wav").get<std::string>();
                    auto* sound = Wav(wav, context);
                    if (!sound)
                        return AssetCreationResult::Failure();
                    registration.AddDependency(sound);
                    file->u.loadSnd = sound->Asset();
                }
                // Every loaded sound of the game carries this flag and no streamed one does: it is by this that the engine knows where to look.
                a.flags = (a.flags & ~0x180) | (file->type == SAT_LOADED ? 0x80 : 0x100); // the two bits that say how it is played: both set is neither
                a.soundFile = file;
                return AssetCreationResult::Success(context.AddAsset(std::move(registration)));
            }
            catch (const json::exception& e)
            {
                con::error("Sound \"{}\": {}", assetName, e.what());
                return AssetCreationResult::Failure();
            }
        }

    private:
        XAssetInfo<LoadedSound>* Wav(const std::string& name, AssetCreationContext& context) const
        {
            std::vector<char> d;
            if (!ReadAll(m_search_path, "sound/" + name, d) || d.size() < 44 || std::memcmp(d.data(), "RIFF", 4) != 0 || std::memcmp(d.data() + 8, "WAVE", 4) != 0)
            {
                con::error("Sound file \"{}\" is missing or not a .wav", name);
                return nullptr;
            }
            const char *format = nullptr, *data = nullptr;
            unsigned dataSize = 0;
            for (size_t at = 12; at + 8 <= d.size();)
            {
                unsigned size;
                std::memcpy(&size, d.data() + at + 4, 4);
                if (std::memcmp(d.data() + at, "fmt ", 4) == 0)
                    format = d.data() + at + 8;
                else if (std::memcmp(d.data() + at, "data", 4) == 0 && at + 8 + size <= d.size())
                {
                    data = d.data() + at + 8;
                    dataSize = size;
                }
                at += 8ull + size + (size & 1);
            }
            if (!format || !data || format[0] != 1 || format[14] != 16)
            {
                con::error("Sound file \"{}\" is not 16 bit PCM", name);
                return nullptr;
            }
            auto* s = m_memory.Alloc<LoadedSound>();
            s->name = m_memory.Dup(name.c_str());
            auto& i = s->sound.info;
#ifdef ARCH_x64
            std::memcpy(&i, format, 16); // WAVEFORMATEX, which is how this build of the game keeps it
            i.dataOffset = 44;
            i.data_len = dataSize;
#endif
            s->sound.data = m_memory.Alloc<char>(dataSize);
            std::memcpy(s->sound.data, data, dataSize);
            return context.AddAsset<AssetLoadedSound>(name, s);
        }
    };

    // A material's own shaders. What the engine hands to a shader is described by the technique set: that is taken over from one it has.
    class TechsetLoader final : public AssetCreator<AssetTechniqueSet>, Base
    {
    public:
        using Base::Base;

        AssetCreationResult CreateAsset(const std::string& assetName, AssetCreationContext& context) override
        {
            const auto file = m_search_path.Open(std::format("techset/{}.json", assetName));
            if (!file.IsOpen())
                return AssetCreationResult::NoAction();
            const auto j = json::parse(*file.m_stream);
            const auto like = j.at("like").get<std::string>();
            const auto* original = GlobalAssetPool<MaterialTechniqueSet>::GetAssetByName(like);
            if (!original)
            {
                con::error("Technique set \"{}\": load a zone that holds {} with -l", assetName, like);
                return AssetCreationResult::Failure();
            }
            auto* set = m_memory.Alloc<MaterialTechniqueSet>();
            AssetRegistration<AssetTechniqueSet> registration(assetName, set);
            *set = *original->Asset();
            set->name = m_memory.Dup(assetName.c_str());
            set->remappedTechniqueSet = nullptr;

            const auto code = [&](const std::string& path, unsigned*& program, uint16_t& size) -> bool
            {
                std::vector<char> d;
                if (!ReadAll(m_search_path, path, d) || d.empty() || d.size() % 4 || d.size() / 4 > 0xFFFF)
                {
                    con::error("Technique set \"{}\": {} cannot be used", assetName, path);
                    return false;
                }
                program = m_memory.Alloc<unsigned>(d.size() / 4);
                std::memcpy(program, d.data(), d.size());
                size = static_cast<uint16_t>(d.size() / 4);
                return true;
            };
            auto* vs = m_memory.Alloc<MaterialVertexShader>();
            auto* ps = m_memory.Alloc<MaterialPixelShader>();
            const auto vsName = assetName + ".vs", psName = assetName + ".ps";
            vs->name = m_memory.Dup(vsName.c_str());
            ps->name = m_memory.Dup(psName.c_str());
            if (!code(j.at("vs").get<std::string>(), vs->prog.loadDef.program, vs->prog.loadDef.programSize) || !code(j.at("ps").get<std::string>(), ps->prog.loadDef.program, ps->prog.loadDef.programSize))
                return AssetCreationResult::Failure();
            registration.AddDependency(context.AddAsset<AssetVertexShader>(vsName, vs));
            registration.AddDependency(context.AddAsset<AssetPixelShader>(psName, ps));
            const bool own = j.value("own", false); // lit by itself alone: no shadows, no lamps of the game on top, and "zps" for the engine's picture of how far things are
            MaterialPixelShader* zps = nullptr;
            if (own)
            {
                zps = m_memory.Alloc<MaterialPixelShader>();
                const auto zName = assetName + ".z";
                zps->name = m_memory.Dup(zName.c_str());
                if (!code(j.at("zps").get<std::string>(), zps->prog.loadDef.program, zps->prog.loadDef.programSize))
                    return AssetCreationResult::Failure();
                registration.AddDependency(context.AddAsset<AssetPixelShader>(zName, zps));
            }

            const auto textures = j.value("vertexTextures", std::map<std::string, int>{});
            std::map<const MaterialTechnique*, MaterialTechnique*> made;
            for (auto*& slot : set->techniques)
            {
                if (!slot)
                    continue;
                const auto number = &slot - set->techniques;
                if (own && ((number > 1 && number < 5) || number > 40))
                {
                    slot = nullptr;
                    continue;
                }
                if (slot->passCount != 1 || slot->flags & 0x200) // (the picture of the triangles)
                {
                    slot = nullptr;
                    continue;
                }
                auto& to = made[slot];
                if (!to)
                {
                    to = m_memory.Alloc<MaterialTechnique>();
                    *to = *slot;
                    to->name = m_memory.Dup(assetName.c_str());
                    auto& pass = to->passArray[0];
                    const int before = pass.perPrimArgCount + pass.perObjArgCount;
                    std::vector<MaterialShaderArgument> args(pass.args, pass.args + before + pass.stableArgCount);
                    for (const auto& [name, sampler] : textures)
                    {
                        MaterialShaderArgument a{};
                        a.type = MTL_ARG_MATERIAL_VERTEX_SAMPLER;
                        a.dest = static_cast<unsigned short>(sampler);
                        a.u.nameHash = Common::R_HashString(name.c_str(), 0);
                        args.push_back(a);
                    }
                    std::stable_sort(args.begin() + before, args.end(), [](const MaterialShaderArgument& a, const MaterialShaderArgument& b) { return a.type < b.type; });
                    pass.stableArgCount = static_cast<unsigned char>(args.size() - before);
                    pass.args = m_memory.Alloc<MaterialShaderArgument>(args.size());
                    std::memcpy(pass.args, args.data(), args.size() * sizeof(MaterialShaderArgument));
                    for (int i = 0; i < static_cast<int>(args.size()); i++)
                        if (args[i].type == MTL_ARG_LITERAL_VERTEX_CONST || args[i].type == MTL_ARG_LITERAL_PIXEL_CONST)
                        {
                            auto* v = m_memory.Alloc<float[4]>();
                            std::memcpy(static_cast<void*>(v), args[i].u.literalConst, 16);
                            pass.args[i].u.literalConst = v;
                        }
                    pass.vertexDecl = Dep<AssetVertexDecl>(CleanName(pass.vertexDecl->name), context, registration);
                    pass.vertexShader = vs;
                    pass.pixelShader = own && number < 2 ? zps : ps;
                    if (own) // (the shader reads the whole corner even where the original only wants its place)
                        pass.vertexDecl = Dep<AssetVertexDecl>("ppcc0t0t0nntt2", context, registration);
                    if (!pass.vertexDecl)
                        return AssetCreationResult::Failure();
                }
                slot = to;
            }
            return AssetCreationResult::Success(context.AddAsset(std::move(registration)));
        }
    };

    class ImageLoader final : public AssetCreator<AssetImage>, Base
    {
    public:
        using Base::Base;

        AssetCreationResult CreateAsset(const std::string& assetName, AssetCreationContext& context) override
        {
            std::vector<char> d;
            if (!ReadAll(m_search_path, std::format("images/{}.dds", assetName), d))
                return AssetCreationResult::NoAction();
            unsigned head[32]{};
            if (d.size() < 128 || (std::memcpy(head, d.data(), 128), head[0] != 0x20534444u))
            {
                con::error("Image \"{}\" is not a .dds", assetName);
                return AssetCreationResult::Failure();
            }
            const auto height = head[3], width = head[4], levels = head[7] ? head[7] : 1, code = head[21];
            const auto rgba = !code && head[22] == 32;
            if (!rgba && code != 0x31545844u && code != 0x35545844u)
            {
                con::error("Image \"{}\": only DXT1, DXT5 and A8R8G8B8", assetName);
                return AssetCreationResult::Failure();
            }
            auto whole = 1u;
            for (auto side = std::max(width, height); side > 1; side /= 2)
                whole++;
            if (levels != 1 && levels != whole)
            {
                con::error("Image \"{}\": either all of its mip levels or none", assetName);
                return AssetCreationResult::Failure();
            }
            // the zone keeps the smallest level last, like a .dds
            const auto size = d.size() - 128;
            auto* image = m_memory.Alloc<GfxImage>();
            image->name = m_memory.Dup(assetName.c_str());
            image->mapType = 3;  // flat
            image->semantic = 2; // colour
            image->category = 1; // comes with its pixels; 3 would have the game look for a file (as measured on its own zones, like the rest of this)
            image->width = static_cast<unsigned short>(width);
            image->height = static_cast<unsigned short>(height);
            image->depth = 1;
            image->cardMemory.platform[1] = static_cast<int>(size);
            auto* load = static_cast<GfxImageLoadDef*>(static_cast<void*>(m_memory.AllocRaw(offsetof(GfxImageLoadDef, data) + size)));
            std::memset(load, 0, offsetof(GfxImageLoadDef, data));
            load->levelCount = levels > 1 ? 0 : 1; // 0: all the way down to one pixel
            load->flags = levels > 1 ? 0 : 2;
            load->format = rgba ? 21 : static_cast<int>(code);
            load->resourceSize = static_cast<int>(size);
            std::memcpy(load->data, d.data() + 128, size);
            image->texture.loadDef = load;
            return AssetCreationResult::Success(context.AddAsset<AssetImage>(assetName, image));
        }
    };
} // namespace

namespace IW5::raw
{
    void ConfigureRawAssetLoaders(AssetCreatorCollection& collection, MemoryManager& memory, ISearchPath& searchPath, Zone& zone)
    {
        collection.AddAssetCreator(std::make_unique<XAnimLoader>(memory, searchPath, zone));
        collection.AddAssetCreator(std::make_unique<FxLoader>(memory, searchPath, zone));
        collection.AddAssetCreator(std::make_unique<SoundLoader>(memory, searchPath, zone));
        collection.AddAssetCreator(std::make_unique<TechsetLoader>(memory, searchPath, zone));
        collection.AddAssetCreator(std::make_unique<ImageLoader>(memory, searchPath, zone));
    }
} // namespace IW5::raw
