#include "GscDecompileIW5x64.h"

#include "Game/IW5/Script/GscBytecodeIW5.h"
#include "Game/IW5/Script/GscCompileIW5.h"
#include "Utils/Logging/Log.h"

#include <cstdint>
#include <cstring>
#include <format>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <vector>
#include <zlib.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#endif

namespace fs = std::filesystem;

namespace
{
    std::vector<uint8_t> ReadAll(const fs::path& p)
    {
        std::ifstream in(p, std::ios::binary);
        return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    }

    void WriteAll(const fs::path& p, const std::vector<uint8_t>& d)
    {
        fs::create_directories(p.parent_path());
        std::ofstream out(p, std::ios::binary);
        out.write(reinterpret_cast<const char*>(d.data()), static_cast<std::streamsize>(d.size()));
    }

#ifdef _WIN32
    std::wstring Quote(const std::wstring& s)
    {
        if (!s.empty() && s.find_first_of(L" \t\"") == std::wstring::npos)
            return s;
        std::wstring r = L"\"";
        for (const auto c : s)
        {
            if (c == L'"')
                r += L"\\\"";
            else
                r += c;
        }
        return r + L"\"";
    }

    int RunProcess(const fs::path& exe, const std::vector<std::wstring>& args, const fs::path& workDir)
    {
        std::wstring cmd = Quote(exe.wstring());
        for (const auto& a : args)
            cmd += L" " + Quote(a);
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE, 0, nullptr, workDir.wstring().c_str(), &si, &pi))
            return -1;
        WaitForSingleObject(pi.hProcess, INFINITE);
        DWORD exitCode = 0;
        GetExitCodeProcess(pi.hProcess, &exitCode);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        return static_cast<int>(exitCode);
    }
#endif

    std::wstring Widen(const std::string& s)
    {
        return fs::path(s).wstring();
    }
} // namespace

namespace gsc_decompile
{
    fs::path GetExecutableFolder()
    {
#ifdef _WIN32
        wchar_t buffer[MAX_PATH]{};
        GetModuleFileNameW(nullptr, buffer, MAX_PATH);
        return fs::path(buffer).parent_path();
#else
        return fs::current_path();
#endif
    }

    ZoneArch DetectZoneArch(const fs::path& zonePath)
    {
        std::ifstream in(zonePath, std::ios::binary);
        std::vector<uint8_t> head(0x15 + 64 * 1024);
        in.read(reinterpret_cast<char*>(head.data()), static_cast<std::streamsize>(head.size()));
        head.resize(static_cast<size_t>(in.gcount()));
        if (head.size() < 0x17 || std::memcmp(head.data(), "IWffu100", 8) != 0)
            return ZoneArch::UNKNOWN;

        std::vector<uint8_t> out(128);
        z_stream zs{};
        if (inflateInit(&zs) != Z_OK)
            return ZoneArch::UNKNOWN;
        zs.next_in = head.data() + 0x15;
        zs.avail_in = static_cast<uInt>(head.size() - 0x15);
        zs.next_out = out.data();
        zs.avail_out = static_cast<uInt>(out.size());
        inflate(&zs, Z_SYNC_FLUSH);
        const auto got = out.size() - zs.avail_out;
        inflateEnd(&zs);
        if (got < 80)
            return ZoneArch::UNKNOWN;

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

        // XAssetList starts after the 44 byte XFile header.
        // x64: count, pad 0, strings (8), assetCount, pad 0, assets = -1 (8)
        const auto strings64 = u64(52);
        if (u32(48) == 0 && (strings64 == 0 || strings64 == UINT64_MAX) && u32(64) == 0 && u64(68) == UINT64_MAX)
            return ZoneArch::X64;
        // x86: count, strings (4), assetCount, assets = -1 (4)
        const auto strings32 = u32(48);
        if ((strings32 == 0 || strings32 == UINT32_MAX) && u32(56) == UINT32_MAX)
            return ZoneArch::X86;
        return ZoneArch::UNKNOWN;
    }

    int RunBundledX86Tool(const std::string& exeName, const std::vector<std::string>& args)
    {
#ifdef _WIN32
        const auto exe = GetExecutableFolder() / "x86" / exeName;
        if (!fs::exists(exe))
        {
            con::error("The 32-bit OAT was not found at \"{}\"", exe.string());
            return -1;
        }
        std::vector<std::wstring> wargs;
        for (const auto& a : args)
            wargs.emplace_back(Widen(a));
        return RunProcess(exe, wargs, fs::current_path());
#else
        return -1;
#endif
    }

    void DecompileZoneScripts(const fs::path& zoneOutputFolder, const std::string& zoneName, const bool zoneIsX64)
    {
        std::vector<fs::path> scripts;
        std::error_code ec;
        for (const auto& entry : fs::recursive_directory_iterator(zoneOutputFolder, ec))
        {
            if (entry.is_regular_file() && entry.path().extension() == ".gscbin")
                scripts.push_back(entry.path());
        }
        if (scripts.empty())
            return;

        const auto gscTool = GetExecutableFolder() / "gsc-tool.exe";
        if (!fs::exists(gscTool))
        {
            con::warn("gsc-tool.exe not found next to Unlinker.exe, skipping decompiled scripts");
            return;
        }

        // zone_dump/zone_raw/<zone> -> zone_dump/decompiled/<zone>
        auto base = zoneOutputFolder.parent_path();
        if (base.filename() == "zone_raw")
            base = base.parent_path();
        const auto tempRoot = base / "_gsc_x86_tmp";
        const auto tempZone = tempRoot / zoneName;
        const auto decompiledFolder = base / "decompiled" / zoneName;

        fs::remove_all(tempRoot, ec);
        auto failed = 0u;
        for (const auto& script : scripts)
        {
            const auto rel = fs::relative(script, zoneOutputFolder);
            try
            {
                const auto data = ReadAll(script);
                WriteAll(tempZone / rel, zoneIsX64 ? IW5::gsc_bytecode::GscBinX64ToX86(data) : data);
            }
            catch (const std::exception& e)
            {
                con::error("Could not convert script {}: {}", rel.string(), e.what());
                failed++;
            }
        }

        con::info("Decompiling {} scripts with gsc-tool...", scripts.size() - failed);
#ifdef _WIN32
        if (RunProcess(gscTool, {L"-m", L"decomp", L"-g", L"iw5", L"-s", L"pc", Widen(zoneName)}, tempRoot) < 0)
#endif
        {
#ifdef _WIN32
            con::error("Could not start gsc-tool.exe");
#endif
            fs::remove_all(tempRoot, ec);
            return;
        }

        fs::remove_all(decompiledFolder, ec);
        fs::create_directories(decompiledFolder.parent_path(), ec);
        const auto result = tempRoot / "decompiled" / "iw5";
        auto decompiled = 0u;
        if (fs::exists(result))
        {
            for (const auto& entry : fs::recursive_directory_iterator(result, ec))
            {
                if (entry.is_regular_file() && entry.path().extension() == ".gsc")
                    decompiled++;
            }
            ec.clear();
            fs::rename(result, decompiledFolder, ec);
            if (ec)
                fs::copy(result, decompiledFolder, fs::copy_options::recursive | fs::copy_options::overwrite_existing, ec);
        }
        fs::remove_all(tempRoot, ec);

        // Hashes of the .gsc as decompiled, so the Linker only compiles the ones that were edited
        if (fs::is_directory(decompiledFolder))
        {
            std::ofstream hashes(decompiledFolder / IW5::gsc_compile::ORIGINAL_HASHES_FILE_NAME, std::ios::binary);
            for (const auto& entry : fs::recursive_directory_iterator(decompiledFolder, ec))
            {
                if (!entry.is_regular_file() || entry.path().extension() != ".gsc")
                    continue;
                auto rel = fs::relative(entry.path(), decompiledFolder).generic_string();
                hashes << rel << "\t" << IW5::gsc_compile::HashToString(IW5::gsc_compile::HashBytes(ReadAll(entry.path()))) << "\n";
            }
        }

        con::info("Decompiled {} of {} scripts to \"{}\"", decompiled, scripts.size(), decompiledFolder.string());
    }
} // namespace gsc_decompile
