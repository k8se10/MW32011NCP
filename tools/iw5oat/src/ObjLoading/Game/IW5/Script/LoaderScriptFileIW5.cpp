#include "LoaderScriptFileIW5.h"

#include "Game/IW5/IW5.h"
#include "GscBytecodeIW5.h"
#include "GscCompileIW5.h"
#include "Pool/GlobalAssetPool.h"
#include "Utils/Logging/Log.h"

#include <algorithm>
#include <cstring>
#include <unordered_map>
#include <filesystem>
#include <format>
#include <iostream>
#include <optional>
#include <vector>

using namespace IW5;

namespace
{
    class ScriptLoader final : public AssetCreator<AssetScript>
    {
    public:
        ScriptLoader(MemoryManager& memory, ISearchPath& searchPath)
            : m_memory(memory),
              m_search_path(searchPath)
        {
        }

        AssetCreationResult CreateAsset(const std::string& assetName, AssetCreationContext& context) override
        {
            // MW3 x64 fork: an edited .gsc (decompiled folder or next to the .gscbin) is compiled with gsc-tool
            // and converted to the x64 bytecode layout. Unchanged decompiled files are ignored (see the hashes
            // the Unlinker writes), so their original .gscbin is used as is.
            const auto source = ReadFile(std::format("{}.gsc", assetName));
            const auto gscbin = ReadFile(std::format("{}.gscbin", assetName));
            if (source && (IsEdited(assetName, *source) || !gscbin))
            {
                const auto compiled = IW5::gsc_compile::CompileGscToX86GscBin(assetName, *source);
                if (!compiled)
                    return AssetCreationResult::Failure();
                try
                {
#ifdef ARCH_x64
                    const auto x64 = IW5::gsc_bytecode::GscBinX86ToX64(*compiled);
#else
                    const auto& x64 = *compiled; // MW3 x86: gsc-tool already writes the x86 layout
#endif
                    con::info("Compiled script \"{}\" from .gsc", assetName);
                    return CreateFromGscBin(assetName, x64, context);
                }
                catch (const std::exception& e)
                {
                    con::error("Could not convert compiled script {} to x64: {}", assetName, e.what());
                    return AssetCreationResult::Failure();
                }
            }

            if (!gscbin)
                return AssetCreationResult::NoAction();
            return CreateFromGscBin(assetName, *gscbin, context);
        }

    private:
        std::optional<std::vector<uint8_t>> ReadFile(const std::string& path) const
        {
            const auto file = m_search_path.Open(path);
            if (!file.IsOpen())
                return std::nullopt;
            std::vector<uint8_t> data(static_cast<size_t>(file.m_length));
            file.m_stream->read(reinterpret_cast<char*>(data.data()), file.m_length);
            if (file.m_stream->gcount() != file.m_length)
                return std::nullopt;
            return data;
        }

        bool IsEdited(const std::string& assetName, const std::vector<uint8_t>& source)
        {
            if (!m_hashes_loaded)
            {
                m_hashes_loaded = true;
                if (const auto data = ReadFile(IW5::gsc_compile::ORIGINAL_HASHES_FILE_NAME))
                    m_original_hashes = IW5::gsc_compile::ParseHashes(std::string(data->begin(), data->end()));
            }
            auto key = assetName;
            std::replace(key.begin(), key.end(), '\\', '/');
            const auto it = m_original_hashes.find(key + ".gsc");
            if (it == m_original_hashes.end())
                return true;
            return it->second != IW5::gsc_compile::HashToString(IW5::gsc_compile::HashBytes(source));
        }

        AssetCreationResult CreateFromGscBin(const std::string& assetName, const std::vector<uint8_t>& data, AssetCreationContext& context)
        {
            // See https://github.com/xensik/gsc-tool#file-format for an in-depth explanation about the .gscbin format
            const auto fileLength = static_cast<size_t>(data.size());
            const auto* fileBuffer = reinterpret_cast<const char*>(data.data());

            auto* scriptFile = m_memory.Alloc<ScriptFile>();
            scriptFile->name = m_memory.Dup(assetName.c_str());

            // Retrieve data from the buffer
            size_t offset = 0;

            // Read past the name pointer, we will use the one from assetName
            offset += strnlen(fileBuffer, fileLength) + 1;

            std::memcpy(&scriptFile->compressedLen, fileBuffer + offset, sizeof(scriptFile->compressedLen));
            offset += sizeof(scriptFile->compressedLen);

            std::memcpy(&scriptFile->len, fileBuffer + offset, sizeof(scriptFile->len));
            offset += sizeof(scriptFile->len);

            std::memcpy(&scriptFile->bytecodeLen, fileBuffer + offset, sizeof(scriptFile->bytecodeLen));
            offset += sizeof(scriptFile->bytecodeLen);

            if (scriptFile->compressedLen <= 0 || scriptFile->bytecodeLen <= 0)
            {
                con::error("Invalid length of the buffers in {} specified", assetName);
                return AssetCreationResult::Failure();
            }

            if (offset + static_cast<size_t>(scriptFile->compressedLen + scriptFile->bytecodeLen) > fileLength)
            {
                con::error("Specified length in {} GSC BIN structure exceeds the actual file size", assetName);
                return AssetCreationResult::Failure();
            }

            scriptFile->buffer = m_memory.Alloc<char>(scriptFile->compressedLen);
            std::memcpy(const_cast<char*>(scriptFile->buffer), fileBuffer + offset, scriptFile->compressedLen);
            offset += scriptFile->compressedLen;

            scriptFile->bytecode = m_memory.Alloc<unsigned char>(scriptFile->bytecodeLen);
            std::memcpy(scriptFile->bytecode, fileBuffer + offset, scriptFile->bytecodeLen);

            return AssetCreationResult::Success(context.AddAsset<AssetScript>(assetName, scriptFile));
        }

        MemoryManager& m_memory;
        ISearchPath& m_search_path;
        bool m_hashes_loaded = false;
        std::unordered_map<std::string, std::string> m_original_hashes;
    };
} // namespace

namespace script
{
    std::unique_ptr<AssetCreator<AssetScript>> CreateLoaderIW5(MemoryManager& memory, ISearchPath& searchPath)
    {
        return std::make_unique<ScriptLoader>(memory, searchPath);
    }
} // namespace script
