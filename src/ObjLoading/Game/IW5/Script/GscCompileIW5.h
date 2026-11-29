#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace IW5::gsc_compile
{
    // MW3 x64 fork: helpers shared by the Unlinker (decompile) and the Linker (compile) for .gsc sources.

    // Name of the file the Unlinker writes next to the decompiled .gsc files.
    // Each line: <relative path with forward slashes>\t<hex FNV-1a 64 of the .gsc as written by gsc-tool>
    inline constexpr const char* ORIGINAL_HASHES_FILE_NAME = "_original_hashes.txt";

    uint64_t HashBytes(const std::vector<uint8_t>& data);
    std::string HashToString(uint64_t hash);

    std::unordered_map<std::string, std::string> ParseHashes(const std::string& content);

    std::filesystem::path GetExecutableFolder();

    // Compiles a .gsc with gsc-tool.exe (next to the executable) and returns the x86 .gscbin it writes.
    // assetName is the script name, for example "maps/_so_survival_chaos". Returns std::nullopt on failure.
    std::optional<std::vector<uint8_t>> CompileGscToX86GscBin(const std::string& assetName, const std::vector<uint8_t>& source);

    // Runs a process and waits for it. Returns the exit code or -1 if it could not be started.
    int RunProcess(const std::filesystem::path& exe, const std::vector<std::wstring>& args, const std::filesystem::path& workDir);
} // namespace IW5::gsc_compile
