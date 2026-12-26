#include "XAnimDumperIW5.h"

using namespace IW5;

namespace xanim
{
    DumperIW5::DumperIW5(const AssetPool<AssetXAnim::Type>& pool)
        : AbstractAssetDumper(pool)
    {
    }

    void DumperIW5::DumpAsset(AssetDumpingContext& context, const XAssetInfo<AssetXAnim::Type>& asset)
    {
        const auto* a = asset.Asset();
        const auto assetFile = context.OpenAssetFile("xanim/" + asset.m_name + ".xab");
        if (!assetFile)
            return;

        auto& out = *assetFile;
        const auto put = [&out](const void* data, const size_t size)
        {
            if (size)
                out.write(static_cast<const char*>(data), static_cast<std::streamsize>(size));
        };
        const auto text = [&](const ScriptString s)
        {
            const std::string value = asset.m_zone->m_script_strings[s];
            put(value.c_str(), value.size() + 1);
        };
        const unsigned counts[7]{a->dataByteCount, a->dataShortCount, a->dataIntCount, a->randomDataShortCount, a->randomDataByteCount, a->randomDataIntCount, a->indexCount};
        const unsigned char bytes[4]{a->flags, a->notifyCount, a->assetType, static_cast<unsigned char>(a->deltaPart ? 1 : 0)};

        put("XAB1", 4);
        put(&a->numframes, 2);
        put(bytes, 4);
        put(a->boneCount, 10);
        put(&a->framerate, 4);
        put(&a->frequency, 4);
        put(counts, sizeof(counts));
        for (auto i = 0u; i < a->boneCount[9]; i++)
            text(a->names[i]);
        for (auto i = 0u; i < a->notifyCount; i++)
        {
            text(a->notify[i].name);
            put(&a->notify[i].time, 4);
        }
        put(a->dataByte, counts[0]);
        put(a->dataShort, counts[1] * 2ull);
        put(a->dataInt, counts[2] * 4ull);
        put(a->randomDataShort, counts[3] * 2ull);
        put(a->randomDataByte, counts[4]);
        put(a->randomDataInt, counts[5] * 4ull);
        put(a->indices.data, counts[6] * (a->numframes < 256 ? 1ull : 2ull));
    }
} // namespace xanim
