#pragma once

#include <filesystem>
#include <string>

namespace IW5::zone_arch
{
    // MW3 x64 fork: identifies a fastfile without loading it.
    enum class FastFileKind
    {
        UNKNOWN,
        MW2,     // IW4, zone version 0x114
        MW3_X86, // IW5 32-bit
        MW3_X64  // IW5 64-bit (Steam iw5sp.exe 64-bit)
    };

    // Reads the header (version) and, for IW5, inflates the start of the XAssetList: x64 has 4 bytes of padding after
    // each count and 8-byte pointers, x86 has 4-byte pointers. Works for unsigned ("IWffu100", data at 0x15) and
    // signed ("IWff0100", data at 0x4015 after the auth header and the first hash chunk) zones.
    FastFileKind Detect(const std::filesystem::path& fastFilePath);

    const char* ToString(FastFileKind kind);

    // Name of the marker file the Unlinker writes in every dump folder ("x86", "x64" or "mw2").
    inline constexpr const char* DUMP_MARKER_FILE_NAME = "_oat_origem.txt";
} // namespace IW5::zone_arch
