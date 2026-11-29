#include "LoaderMw2SoundsIW5.h"
#include "LoaderMw2StreamedIW5.h"

#include "Asset/AssetRegistration.h"
#include "Game/IW4/IW4.h"
#include "Game/IW5/IW5.h"
#include "Pool/GlobalAssetPool.h"
#include "Utils/Logging/Log.h"

#include <cstring>
#include <format>
#include <string>
#include <unordered_map>
#include <vector>

// MW3 x64 fork: MW2 -> MW3 conversion of sound aliases, loaded sounds and sound curves.
// Measured on 7146 aliases present in MW2 (common, so_ghillies, estate) and MW3 x64 (common, common_survival, paris_a):
//   - flags bits 0 and 3-8 are the same in both games (7047/7146); bits 1-2 (master/slave) are not used in MW3;
//   - bits 9+ hold the channel; MW2 channel -> MW3 channel table below (6771/7146 aliases follow it). MW3 channel
//     names in order come from the channel table of the x64 executable (records of 84 bytes: physics, ambdist1, ...);
//   - MW2 slave/master percentage (one union) -> MW3 slavePercentage, masterPercentage 0;
//   - volModIndex and masterPriority: most common MW3 value per MW3 channel (volModIndex explained by the channel
//     in 13366 of 17851 MW3 aliases; masterPriority is 50 in 10550).
//   - speaker maps: MW3 x64 entries ordered by speaker, then input channel (see ',$default' in patch_survival.ff).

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

    int Mw2ToMw3Channel(const int mw2)
    {
        // MW2 channel -> MW3 channel (MW3 names: 0 physics 1 ambdist1 2 ambdist2 4 auto 5 auto2 6 auto2d 11 element
        // 14 bulletimpact 17 bulletwhizby 18 vehicle 20 menu 21 body 22 body2d 23 reload 24 reload2d 25 item
        // 26 explosion1 32 effects2 42 weapon 44 nonshock 48 voice 49 local 50 local2 51 local3 52 ambient 53 hurt
        // 54 player1 60 announcer 61 shellshock)
        static const std::unordered_map<int, int> TABLE{
            {0, 0},   {1, 1},   {2, 2},   {3, 4},   {4, 5},   {6, 14},  {7, 17},  {9, 11},  {10, 6},  {11, 18},
            {13, 20}, {14, 21}, {15, 22}, {16, 23}, {17, 24}, {18, 25}, {19, 26}, {20, 32}, {21, 42}, {23, 44},
            {24, 48}, {25, 49}, {26, 50}, {27, 51}, {28, 52}, {29, 53}, {30, 54}, {35, 60}, {36, 61},
        };
        const auto it = TABLE.find(mw2);
        return it == TABLE.end() ? -1 : it->second;
    }

    int VolModForChannel(const int ch)
    {
        static const std::unordered_map<int, int> TABLE{
            {0, 55},  {1, 9},   {2, 9},   {3, 39},  {4, 53},  {5, 35},  {6, 10},  {7, 64},  {8, 39},  {9, 39},  {10, 64},
            {11, 10}, {12, 10}, {14, 40}, {15, 42}, {16, 42}, {17, 46}, {18, 49}, {20, 4},  {21, 21}, {22, 20}, {23, 19},
            {24, 18}, {25, 63}, {26, 36}, {27, 38}, {28, 39}, {29, 39}, {30, 70}, {31, 35}, {32, 35}, {34, 10}, {35, 14},
            {36, 67}, {37, 64}, {39, 10}, {40, 51}, {41, 59}, {42, 59}, {43, 18}, {44, 28}, {45, 37}, {46, 70}, {47, 64},
            {48, 26}, {49, 57}, {50, 57}, {51, 57}, {52, 8},  {53, 64}, {54, 64}, {56, 6},  {58, 30}, {60, 32}, {61, 57},
        };
        const auto it = TABLE.find(ch);
        return it == TABLE.end() ? 26 : it->second;
    }

    unsigned char MasterPriorityForChannel(const int ch)
    {
        switch (ch)
        {
        case 30:
        case 46:
        case 47:
            return 81;
        case 58:
        case 60:
            return 75;
        default:
            return 50;
        }
    }

    class Base
    {
    public:
        explicit Base(MemoryManager& memory)
            : m_memory(memory)
        {
        }

    protected:
        const char* Dup(const char* s) const
        {
            return s ? m_memory.Dup(s) : nullptr;
        }

        MemoryManager& m_memory;
    };

    static_assert(sizeof(IW4::SndCurve) == sizeof(IW5::SndCurve));

    class SndCurveConverter final : public AssetCreator<IW5::AssetSoundCurve>, Base
    {
    public:
        using Base::Base;

        AssetCreationResult CreateAsset(const std::string& assetName, AssetCreationContext& context) override
        {
            const auto* info = FindMw2<IW4::SndCurve>(assetName);
            if (!info)
                return AssetCreationResult::NoAction();
            auto* c = m_memory.Alloc<IW5::SndCurve>();
            std::memcpy(c, info->Asset(), sizeof(*c));
            c->filename = m_memory.Dup(assetName.c_str());
            return AssetCreationResult::Success(context.AddAsset<IW5::AssetSoundCurve>(assetName, c));
        }
    };

    IW5::LoadedSound* ConvertLoadedSound(const IW4::LoadedSound& src, const std::string& assetName, MemoryManager& m_memory)
    {
        const auto& s = src.sound;
            auto* l = m_memory.Alloc<IW5::LoadedSound>();
            l->name = m_memory.Dup(assetName.c_str());
            auto& d = l->sound.info;
#ifdef ARCH_x64
        d.format = static_cast<unsigned short>(s.info.format);
        d.channels = static_cast<unsigned short>(s.info.channels);
        d.rate = s.info.rate;
        d.block_size = static_cast<unsigned short>(s.info.block_size);
        d.bits = static_cast<unsigned short>(s.info.bits);
        d.avgBytesPerSec = s.info.rate * s.info.block_size;
        d.cbSize = 0;
        d.unknown0 = 0;
        d.dataOffset = s.info.format == 1 ? 44u : 0u; // 44 = PCM .wav header, the most common value in MW3 x64
        d.data_len = s.info.data_len;
        d.unknown1 = 0;
        d.data_ptr = nullptr;
        d.initial_ptr = nullptr;
#else
        // MW3 x86 uses the same Miles AILSOUNDINFO as MW2
        d.format = s.info.format;
        d.data_ptr = nullptr;
        d.data_len = s.info.data_len;
        d.rate = s.info.rate;
        d.bits = s.info.bits;
        d.channels = s.info.channels;
        d.samples = s.info.samples;
        d.block_size = s.info.block_size;
        d.initial_ptr = nullptr;
#endif
        l->sound.data = s.data; // shared with the loaded MW2 zone
        return l;
    }

    class LoadedSoundConverter final : public AssetCreator<IW5::AssetLoadedSound>, Base
    {
    public:
        using Base::Base;

        AssetCreationResult CreateAsset(const std::string& assetName, AssetCreationContext& context) override
        {
            const auto* info = FindMw2<IW4::LoadedSound>(assetName);
            if (!info)
                return AssetCreationResult::NoAction();
            auto* l = ConvertLoadedSound(*info->Asset(), assetName, m_memory);
            return AssetCreationResult::Success(context.AddAsset<IW5::AssetLoadedSound>(assetName, l));
        }
    };

    class SoundConverter final : public AssetCreator<IW5::AssetSound>, Base
    {
    public:
        using Base::Base;

        AssetCreationResult CreateAsset(const std::string& assetName, AssetCreationContext& context) override
        {
            const auto* info = FindMw2<IW4::snd_alias_list_t>(assetName);
            if (!info)
                return AssetCreationResult::NoAction();
            const auto* src = info->Asset();

            auto* list = m_memory.Alloc<IW5::snd_alias_list_t>();
            AssetRegistration<IW5::AssetSound> registration(assetName, list);
            list->aliasName = m_memory.Dup(assetName.c_str());
            list->count = src->count;
            if (src->head && src->count > 0)
            {
                list->head = m_memory.Alloc<IW5::snd_alias_t>(static_cast<size_t>(src->count));
                for (auto i = 0; i < src->count; i++)
                {
                    if (!ConvertAlias(src->head[i], list->head[i], context, registration))
                        return AssetCreationResult::Failure();
                }
            }
            return AssetCreationResult::Success(context.AddAsset(std::move(registration)));
        }

    private:
        bool ConvertAlias(const IW4::snd_alias_t& s, IW5::snd_alias_t& d, AssetCreationContext& context, GenericAssetRegistration& registration)
        {
            d.aliasName = Dup(s.aliasName);
            d.subtitle = Dup(s.subtitle);
            d.secondaryAliasName = Dup(s.secondaryAliasName);
            d.chainAliasName = Dup(s.chainAliasName);
            d.mixerGroup = Dup(s.mixerGroup);
            d.sequence = s.sequence;
            d.volMin = s.volMin;
            d.volMax = s.volMax;
            d.pitchMin = s.pitchMin;
            d.pitchMax = s.pitchMax;
            d.distMin = s.distMin;
            d.distMax = s.distMax;
            d.velocityMin = s.velocityMin;

            const auto mw2Channel = (s.flags >> 9) & 0x3F;
            auto mw3Channel = Mw2ToMw3Channel(mw2Channel);
            if (mw3Channel < 0)
            {
                con::warn("Sound \"{}\": MW2 channel {} has no known MW3 equivalent, using \"auto\"", s.aliasName ? s.aliasName : "?", mw2Channel);
                mw3Channel = 4;
            }
            d.flags = (s.flags & 0x1F9) | (mw3Channel << 9);
            d.volModIndex = VolModForChannel(mw3Channel);
            d.masterPriority = MasterPriorityForChannel(mw3Channel);
            d.masterPercentage = 0.0f;
            d.slavePercentage = s.slavePercentage;
            d.probability = s.probability;
            d.lfePercentage = s.lfePercentage;
            d.centerPercentage = s.centerPercentage;
            d.startDelay = s.startDelay;
            d.envelopMin = s.envelopMin;
            d.envelopMax = s.envelopMax;
            d.envelopPercentage = s.envelopPercentage;

            if (s.volumeFalloffCurve && s.volumeFalloffCurve->filename)
            {
                auto* curve = context.LoadDependency<IW5::AssetSoundCurve>(CleanName(s.volumeFalloffCurve->filename));
                if (curve)
                {
                    registration.AddDependency(curve);
                    d.volumeFalloffCurve = curve->Asset();
                }
            }

            if (s.soundFile)
            {
                auto* sf = m_memory.Alloc<IW5::SoundFile>();
                sf->type = static_cast<unsigned char>(s.soundFile->type);
                sf->exists = static_cast<unsigned char>(s.soundFile->exists);
                if (s.soundFile->type == IW4::SAT_LOADED)
                {
                    const auto* ls = s.soundFile->u.loadSnd;
                    if (ls && ls->name)
                    {
                        const auto lsName = CleanName(ls->name);
                        const auto* mw3 = GlobalAssetPool<IW5::LoadedSound>::GetAssetByName(lsName);
                        XAssetInfo<IW5::LoadedSound>* loaded;
                        if ((!mw3 || mw3->IsReference()) && !FindMw2<IW4::LoadedSound>(lsName) && ls->sound.data)
                            loaded = context.AddAsset<IW5::AssetLoadedSound>(lsName, ConvertLoadedSound(*ls, lsName, m_memory));
                        else
                        {
                            const auto* anyMw3 = GlobalAssetPool<IW5::LoadedSound>::GetAssetByName(lsName);
                            loaded = (anyMw3 && !anyMw3->IsReference()) || FindMw2<IW4::LoadedSound>(lsName) ? context.LoadDependency<IW5::AssetLoadedSound>(lsName) : nullptr;
                        }
                        if (!loaded)
                        {
                            con::warn("Sound \"{}\": audio \"{}\" has no data in the zones given with -l, referencing it (it must exist in MW3)",
                                      d.aliasName ? d.aliasName : "?",
                                      lsName);
                            loaded = static_cast<XAssetInfo<IW5::LoadedSound>*>(context.LoadAsReference(IW5::AssetLoadedSound::EnumEntry, lsName));
                            if (!loaded)
                                return false;
                        }
                        registration.AddDependency(loaded);
                        sf->u.loadSnd = loaded->Asset();
                    }
                }
                else
                {
                    sf->u.streamSnd.dir = Dup(s.soundFile->u.streamSnd.dir);
                    sf->u.streamSnd.name = Dup(s.soundFile->u.streamSnd.name);
                    // Streamed audio is a file in main/*.iwd: sound/<dir>/<name> (see LoaderMw2StreamedIW5.h)
                    const auto& st = s.soundFile->u.streamSnd;
                    if (st.name && st.name[0])
                    {
                        const std::string dir = st.dir ? st.dir : "";
                        IW5::mw2::AddMw2StreamedSoundFile(dir.empty() ? std::format("sound/{}", st.name) : std::format("sound/{}/{}", dir, st.name));
                    }
                }
                d.soundFile = sf;
            }

            if (s.speakerMap)
                d.speakerMap = ConvertSpeakerMap(*s.speakerMap);
            return true;
        }

        IW5::SpeakerMap* ConvertSpeakerMap(const IW4::SpeakerMap& s)
        {
            auto* d = m_memory.Alloc<IW5::SpeakerMap>();
            d->isDefault = s.isDefault;
            d->name = Dup(s.name);
#ifndef ARCH_x64
            static_assert(sizeof(IW4::MSSChannelMap) == sizeof(IW5::MSSChannelMap)); // MW3 x86 keeps the MW2 layout
            std::memcpy(d->channelMaps, s.channelMaps, sizeof(d->channelMaps));
#else
            for (auto a = 0; a < 2; a++)
            {
                for (auto b = 0; b < 2; b++)
                {
                    const auto& sm = s.channelMaps[a][b];
                    std::vector<IW5::MSSSpeakerLevels> entries;
                    for (auto sp = 0; sp < sm.speakerCount && sp < 6; sp++)
                    {
                        const auto& level = sm.speakers[sp];
                        for (auto in = 0; in < level.numLevels && in < 2; in++)
                        {
                            IW5::MSSSpeakerLevels e{};
                            e.inputChannel = static_cast<unsigned char>(in);
                            e.speaker = static_cast<unsigned char>(level.speaker);
                            e.level = level.levels[in];
                            entries.push_back(e);
                        }
                    }
                    auto& dm = d->channelMaps[a][b];
                    dm.speakerCount = static_cast<int>(entries.size());
                    if (!entries.empty())
                    {
                        dm.speakers = m_memory.Alloc<IW5::MSSSpeakerLevels>(entries.size());
                        std::memcpy(dm.speakers, entries.data(), sizeof(IW5::MSSSpeakerLevels) * entries.size());
                    }
                }
            }
#endif
            return d;
        }
    };
} // namespace

namespace IW5::mw2
{
    void ConfigureMw2SoundConverters(AssetCreatorCollection& collection, MemoryManager& memory)
    {
        collection.AddAssetCreator(std::make_unique<SoundConverter>(memory));
        collection.AddAssetCreator(std::make_unique<LoadedSoundConverter>(memory));
        collection.AddAssetCreator(std::make_unique<SndCurveConverter>(memory));
    }
} // namespace IW5::mw2
