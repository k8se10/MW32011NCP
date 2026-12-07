#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace gsc_decompile
{
    // MW3 x64 fork: after a zone is dumped, writes the decompiled .gsc files to <dump base>/decompiled/<zone>
    // using gsc-tool.exe (next to Unlinker.exe). x64 scripts are first converted to the x86 layout in a temporary
    // folder. The .gscbin files in zone_raw are not modified.
    void DecompileZoneScripts(const std::filesystem::path& zoneOutputFolder, const std::string& zoneName, bool zoneIsX64);

    enum class ZoneArch
    {
        UNKNOWN,
        X86,
        X64
    };

    // Looks at the XAssetList at the start of an unsigned IW5 zone ("IWffu100"): x64 has 4 bytes of padding after
    // each count and 8-byte pointers, x86 has 4-byte pointers. Signed zones return UNKNOWN.
    ZoneArch DetectZoneArch(const std::filesystem::path& zonePath);

    // Runs <exe folder>/x86/<exeName> (the original 32-bit OAT) with the given arguments.
    // Returns its exit code, or -1 when it could not be started.
    int RunBundledX86Tool(const std::string& exeName, const std::vector<std::string>& args);

    std::filesystem::path GetExecutableFolder();
} // namespace gsc_decompile
