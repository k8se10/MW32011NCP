#include "GscCompileIW5.h"

#include "Utils/Logging/Log.h"

#include <format>
#include <fstream>
#include <iterator>
#include <sstream>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#endif

namespace fs = std::filesystem;

namespace IW5::gsc_compile
{
    uint64_t HashBytes(const std::vector<uint8_t>& data)
    {
        uint64_t h = 0xcbf29ce484222325ull;
        for (const auto b : data)
        {
            h ^= b;
            h *= 0x100000001b3ull;
        }
        return h;
    }

    std::string HashToString(const uint64_t hash)
    {
        return std::format("{:016x}", hash);
    }

    std::unordered_map<std::string, std::string> ParseHashes(const std::string& content)
    {
        std::unordered_map<std::string, std::string> result;
        std::istringstream ss(content);
        std::string line;
        while (std::getline(ss, line))
        {
            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            const auto tab = line.find('\t');
            if (tab == std::string::npos)
                continue;
            result[line.substr(0, tab)] = line.substr(tab + 1);
        }
        return result;
    }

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

    int RunProcess(const fs::path& exe, const std::vector<std::wstring>& args, const fs::path& workDir)
    {
#ifdef _WIN32
        const auto quote = [](const std::wstring& s)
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
        };
        std::wstring cmd = quote(exe.wstring());
        for (const auto& a : args)
            cmd += L" " + quote(a);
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
#else
        return -1;
#endif
    }

    std::optional<std::vector<uint8_t>> CompileGscToX86GscBin(const std::string& assetName, const std::vector<uint8_t>& source)
    {
        const auto gscTool = GetExecutableFolder() / "gsc-tool.exe";
        if (!fs::exists(gscTool))
        {
            con::error("Cannot compile {}.gsc: gsc-tool.exe not found next to the executable", assetName);
            return std::nullopt;
        }

        std::error_code ec;
#ifdef _WIN32
        const auto pid = GetCurrentProcessId();
#else
        const auto pid = 0;
#endif
        const auto tempRoot = fs::temp_directory_path() / std::format("oat_gsc_{}", pid);
        fs::remove_all(tempRoot, ec);
        const auto sourcePath = tempRoot / "src" / fs::path(assetName + ".gsc");
        fs::create_directories(sourcePath.parent_path(), ec);
        {
            std::ofstream out(sourcePath, std::ios::binary);
            out.write(reinterpret_cast<const char*>(source.data()), static_cast<std::streamsize>(source.size()));
        }

        const auto rc = RunProcess(gscTool, {L"-m", L"comp", L"-g", L"iw5", L"-s", L"pc", L"src"}, tempRoot);
        const auto compiled = tempRoot / "compiled" / "iw5" / fs::path(assetName + ".gscbin");
        if (rc < 0 || !fs::exists(compiled))
        {
            con::error("gsc-tool could not compile {}.gsc", assetName);
            fs::remove_all(tempRoot, ec);
            return std::nullopt;
        }

        std::ifstream in(compiled, std::ios::binary);
        std::vector<uint8_t> result{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
        in.close();
        fs::remove_all(tempRoot, ec);
        return result;
    }
} // namespace IW5::gsc_compile
