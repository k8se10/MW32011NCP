#include "ZoneArchIW5.h"

#include <cstdint>
#include <cstring>
#include <fstream>
#include <vector>
#include <zlib.h>

namespace fs = std::filesystem;

namespace IW5::zone_arch
{
    FastFileKind Detect(const fs::path& fastFilePath)
    {
        std::ifstream in(fastFilePath, std::ios::binary);
        if (!in.is_open())
            return FastFileKind::UNKNOWN;
        std::vector<uint8_t> head(0x4015 + 64 * 1024);
        in.read(reinterpret_cast<char*>(head.data()), static_cast<std::streamsize>(head.size()));
        head.resize(static_cast<size_t>(in.gcount()));
        if (head.size() < 0x17 || std::memcmp(head.data(), "IWff", 4) != 0)
            return FastFileKind::UNKNOWN;

        uint32_t version;
        std::memcpy(&version, &head[8], 4);
        if (version == 0x114)
            return FastFileKind::MW2;
        if (version != 1)
            return FastFileKind::UNKNOWN;

        size_t dataStart;
        if (std::memcmp(head.data(), "IWffu100", 8) == 0)
            dataStart = 0x15;
        else if (std::memcmp(head.data(), "IWff0100", 8) == 0)
            dataStart = 0x4015;
        else
            return FastFileKind::UNKNOWN;
        if (head.size() <= dataStart + 2)
            return FastFileKind::UNKNOWN;

        std::vector<uint8_t> out(128);
        z_stream zs{};
        if (inflateInit(&zs) != Z_OK)
            return FastFileKind::UNKNOWN;
        zs.next_in = head.data() + dataStart;
        zs.avail_in = static_cast<uInt>(head.size() - dataStart);
        zs.next_out = out.data();
        zs.avail_out = static_cast<uInt>(out.size());
        inflate(&zs, Z_SYNC_FLUSH);
        const auto got = out.size() - zs.avail_out;
        inflateEnd(&zs);
        if (got < 80)
            return FastFileKind::UNKNOWN;

        const auto u32 = [&out](const size_t o)
        {
            uint32_t v;
            std::memcpy(&v, &out[o], 4);
            return v;
        };
        const auto u64 = [&out](const size_t o)
        {
            uint64_t v;
            std::memcpy(&v, &out[o], 8);
            return v;
        };

        // XAssetList starts after the 44 byte XFile header
        const auto strings64 = u64(52);
        if (u32(48) == 0 && (strings64 == 0 || strings64 == UINT64_MAX) && u32(64) == 0 && u64(68) == UINT64_MAX)
            return FastFileKind::MW3_X64;
        const auto strings32 = u32(48);
        if ((strings32 == 0 || strings32 == UINT32_MAX) && u32(56) == UINT32_MAX)
            return FastFileKind::MW3_X86;
        return FastFileKind::UNKNOWN;
    }

    const char* ToString(const FastFileKind kind)
    {
        switch (kind)
        {
        case FastFileKind::MW2:
            return "mw2";
        case FastFileKind::MW3_X86:
            return "x86";
        case FastFileKind::MW3_X64:
            return "x64";
        default:
            return "unknown";
        }
    }
} // namespace IW5::zone_arch
