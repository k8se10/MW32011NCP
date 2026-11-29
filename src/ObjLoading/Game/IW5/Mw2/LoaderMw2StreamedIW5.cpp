#include "LoaderMw2StreamedIW5.h"

#include "Utils/Logging/Log.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <format>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <unzip.h>
#include <zip.h>

namespace fs = std::filesystem;

namespace
{
    struct IwdFileRef
    {
        std::string iwdPath;
        std::string entryName;
    };

    std::string NormalizeKey(std::string path)
    {
        std::ranges::replace(path, '\\', '/');
        std::ranges::transform(path, path.begin(), [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return path;
    }

    // Lowercase entry name -> first iwd that has it. Iwds are scanned by name, highest first, as IW engines let
    // later iwds override earlier ones.
    std::unordered_map<std::string, IwdFileRef> IndexIwds(const std::vector<std::string>& folders)
    {
        std::unordered_map<std::string, IwdFileRef> index;
        for (const auto& folder : folders)
        {
            std::vector<fs::path> files;
            std::error_code ec;
            for (const auto& entry : fs::directory_iterator(folder, ec))
            {
                if (entry.is_regular_file() && NormalizeKey(entry.path().extension().string()) == ".iwd")
                    files.push_back(entry.path());
            }
            std::sort(files.rbegin(), files.rend());
            for (const auto& f : files)
            {
                const auto unz = unzOpen64(f.string().c_str());
                if (!unz)
                    continue;
                for (auto ret = unzGoToFirstFile(unz); ret == UNZ_OK; ret = unzGoToNextFile(unz))
                {
                    unz_file_info64 info;
                    char name[512];
                    if (unzGetCurrentFileInfo64(unz, &info, name, sizeof(name), nullptr, 0, nullptr, 0) != UNZ_OK)
                        continue;
                    index.try_emplace(NormalizeKey(name), IwdFileRef{f.string(), name});
                }
                unzClose(unz);
            }
        }
        return index;
    }

    bool ReadIwdFile(const IwdFileRef& ref, std::vector<char>& data)
    {
        const auto unz = unzOpen64(ref.iwdPath.c_str());
        if (!unz)
            return false;
        auto ok = false;
        unz_file_info64 info;
        if (unzLocateFile(unz, ref.entryName.c_str(), 1) == UNZ_OK && unzGetCurrentFileInfo64(unz, &info, nullptr, 0, nullptr, 0, nullptr, 0) == UNZ_OK
            && unzOpenCurrentFile(unz) == UNZ_OK)
        {
            data.resize(static_cast<size_t>(info.uncompressed_size));
            const auto read = data.empty() ? 0 : unzReadCurrentFile(unz, data.data(), static_cast<unsigned>(data.size()));
            ok = read == static_cast<int>(data.size());
            unzCloseCurrentFile(unz);
        }
        unzClose(unz);
        return ok;
    }

    std::vector<std::string>& Mw3MainFolders()
    {
        static std::vector<std::string> folders;
        return folders;
    }

    std::vector<std::string>& StreamedFiles()
    {
        static std::vector<std::string> files;
        return files;
    }
} // namespace

namespace IW5::mw2
{
    void AddMw3MainFolder(const std::string& folder)
    {
        if (std::ranges::find(Mw3MainFolders(), folder) == Mw3MainFolders().end())
            Mw3MainFolders().emplace_back(folder);
    }

    void AddMw2StreamedSoundFile(const std::string& path)
    {
        auto& files = StreamedFiles();
        if (std::ranges::find(files, path) == files.end())
            files.emplace_back(path);
    }

    void WriteMw2StreamedSounds(const std::string& outDir, const std::string& zoneName)
    {
        auto files = std::move(StreamedFiles());
        StreamedFiles().clear();
        if (files.empty())
            return;

        const auto mw3 = IndexIwds(Mw3MainFolders());
        const auto mw2 = IndexIwds(GetMw2MainFolders());

        std::vector<std::pair<std::string, const IwdFileRef*>> toCopy;
        auto inMw3 = 0u;
        for (const auto& file : files)
        {
            const auto key = NormalizeKey(file);
            if (mw3.contains(key))
            {
                inMw3++;
                continue;
            }
            const auto found = mw2.find(key);
            if (found == mw2.end())
            {
                con::warn("Streamed sound \"{}\" is not in the MW2 or MW3 iwd files, the game will not find it", file);
                continue;
            }
            toCopy.emplace_back(key, &found->second);
        }

        con::info("Streamed sounds of MW2: {} used, {} already in MW3, {} to copy", files.size(), inMw3, toCopy.size());
        if (toCopy.empty())
            return;

        const auto iwdPath = (fs::path(outDir) / std::format("{}.iwd", zoneName)).string();
        const auto zip = zipOpen64(iwdPath.c_str(), APPEND_STATUS_CREATE);
        if (!zip)
        {
            con::error("Failed to create \"{}\"", iwdPath);
            return;
        }
        auto written = 0u;
        std::vector<char> data;
        for (const auto& [key, ref] : toCopy)
        {
            if (!ReadIwdFile(*ref, data))
            {
                con::error("Failed to read \"{}\" from \"{}\"", ref->entryName, ref->iwdPath);
                continue;
            }
            zip_fileinfo fileInfo{};
            // Deflate, like the sound files in the MW2 and MW3 iwds (compress_type 8 for all .mp3 and almost all .wav)
            zipOpenNewFileInZip64(zip, ref->entryName.c_str(), &fileInfo, nullptr, 0, nullptr, 0, nullptr, Z_DEFLATED, Z_DEFAULT_COMPRESSION, 1);
            if (!data.empty())
                zipWriteInFileInZip(zip, data.data(), static_cast<unsigned>(data.size()));
            zipCloseFileInZip(zip);
            written++;
        }
        zipClose(zip, nullptr);
        con::info("Created \"{}\" with {} streamed sounds of MW2", iwdPath, written);
    }
} // namespace IW5::mw2
