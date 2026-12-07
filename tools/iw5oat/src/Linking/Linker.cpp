#include "Linker.h"

#include "Game/IW5/Script/GscCompileIW5.h"
#include "Game/IW5/Mw2/LoaderMw2IW5.h"
#include "Game/IW5/Mw2/LoaderMw2StreamedIW5.h"
#include "Game/IW5/ZoneArchIW5.h"

#include "LinkerArgs.h"
#include "LinkerPaths.h"
#include "ObjContainer/SoundBank/SoundBankWriter.h"
#include "ObjWriting.h"
#include "SearchPath/OutputPathFilesystem.h"
#include "SearchPath/SearchPaths.h"
#include "Utils/Logging/Log.h"
#include "Utils/ObjFileStream.h"
#include "Zone/AssetList/AssetList.h"
#include "Zone/AssetList/AssetListReader.h"
#include "Zone/Definition/ZoneDefinitionStream.h"
#include "ZoneCreation/ZoneCreationContext.h"
#include "ZoneCreation/ZoneCreator.h"
#include "ZoneLoading.h"
#include "ZoneWriting.h"

#include <algorithm>
#include <deque>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace fs = std::filesystem;

namespace
{
    class LinkerSearchPathContext
    {
    public:
        explicit LinkerSearchPathContext(const ILinkerSearchPathBuilder& searchPathBuilder)
            : m_search_path_builder(searchPathBuilder)
        {
            m_independent_search_paths = m_search_path_builder.BuildIndependentSearchPaths();
            if (m_independent_search_paths)
                m_search_paths.IncludeSearchPath(m_independent_search_paths.get());
        }

        [[nodiscard]] ISearchPath& GetSearchPaths()
        {
            return m_search_paths;
        }

        void LoadProjectSpecific(const std::string& projectName)
        {
            m_project_specific_search_paths = m_search_path_builder.BuildSearchPathsSpecificToProject(projectName);
            if (m_project_specific_search_paths)
                m_search_paths.IncludeSearchPath(m_project_specific_search_paths.get());
        }

        void UnloadProjectSpecific()
        {
            if (!m_project_specific_search_paths)
                return;

            m_search_paths.RemoveSearchPath(m_project_specific_search_paths.get());
            m_project_specific_search_paths.reset();
        }

        void LoadGameSpecific(const std::string& projectName, const GameId game)
        {
            m_game_specific_search_paths = m_search_path_builder.BuildSearchPathsSpecificToProjectAndGame(projectName, game);
            if (m_game_specific_search_paths)
                m_search_paths.IncludeSearchPath(m_game_specific_search_paths.get());
        }

        void UnloadGameSpecific()
        {
            if (!m_game_specific_search_paths)
                return;

            m_search_paths.RemoveSearchPath(m_game_specific_search_paths.get());
            m_game_specific_search_paths.reset();
        }

    private:
        const ILinkerSearchPathBuilder& m_search_path_builder;
        std::unique_ptr<ISearchPath> m_independent_search_paths;
        std::unique_ptr<ISearchPath> m_project_specific_search_paths;
        std::unique_ptr<ISearchPath> m_game_specific_search_paths;
        SearchPaths m_search_paths;
    };

    class LinkerPathManager
    {
    public:
        explicit LinkerPathManager(const LinkerArgs& args)
            : m_linker_paths(ILinkerPaths::FromArgs(args)),
              m_asset_paths(m_linker_paths->AssetSearchPaths()),
              m_gdt_paths(m_linker_paths->GdtSearchPaths()),
              m_source_paths(m_linker_paths->SourceSearchPaths())
        {
        }

        std::unique_ptr<ILinkerPaths> m_linker_paths;
        LinkerSearchPathContext m_asset_paths;
        LinkerSearchPathContext m_gdt_paths;
        LinkerSearchPathContext m_source_paths;
    };

    class PathProjectContext
    {
    public:
        PathProjectContext(LinkerPathManager& paths, const std::string& projectName)
            : m_paths(paths)
        {
            m_paths.m_asset_paths.LoadProjectSpecific(projectName);
            m_paths.m_gdt_paths.LoadProjectSpecific(projectName);
            m_paths.m_source_paths.LoadProjectSpecific(projectName);
        }

        ~PathProjectContext()
        {
            m_paths.m_asset_paths.UnloadProjectSpecific();
            m_paths.m_gdt_paths.UnloadProjectSpecific();
            m_paths.m_source_paths.UnloadProjectSpecific();
        }

        PathProjectContext(const PathProjectContext& other) = delete;
        PathProjectContext(PathProjectContext&& other) noexcept = delete;
        PathProjectContext& operator=(const PathProjectContext& other) = delete;
        PathProjectContext& operator=(PathProjectContext&& other) noexcept = delete;

    private:
        LinkerPathManager& m_paths;
    };

    class PathGameContext
    {
    public:
        PathGameContext(LinkerPathManager& paths, const std::string& projectName, const GameId game)
            : m_paths(paths)
        {
            m_paths.m_asset_paths.LoadGameSpecific(projectName, game);
            m_paths.m_gdt_paths.LoadGameSpecific(projectName, game);
            m_paths.m_source_paths.LoadGameSpecific(projectName, game);
        }

        ~PathGameContext()
        {
            m_paths.m_asset_paths.UnloadGameSpecific();
            m_paths.m_gdt_paths.UnloadGameSpecific();
            m_paths.m_source_paths.UnloadGameSpecific();
        }

        PathGameContext(const PathGameContext& other) = delete;
        PathGameContext(PathGameContext&& other) noexcept = delete;
        PathGameContext& operator=(const PathGameContext& other) = delete;
        PathGameContext& operator=(PathGameContext&& other) noexcept = delete;

    private:
        LinkerPathManager& m_paths;
    };

    class LinkerImpl final : public Linker
    {
    public:
        LinkerImpl(LinkerArgs args)
            : m_args(std::move(args))
        {
        }

        // MW3 x64 fork: --x86 builds the zone with the bundled 32-bit OAT. Edited .gsc files (decompiled folder,
        // or any .gsc in zone_raw/<project>) are compiled with gsc-tool to <base>/.oat/gsc_x86/<project>, which
        // the 32-bit Linker searches before zone_raw.
        bool StartX86() const
        {
            namespace gc = IW5::gsc_compile;
            const fs::path base(m_args.m_base_folder);
            for (const auto& projectSpecifier : m_args.m_project_specifiers_to_build)
            {
                std::string projectName;
                std::string targetName;
                if (!GetProjectAndTargetFromProjectSpecifier(projectSpecifier, projectName, targetName))
                    return false;

                std::error_code ec;
                const auto outFolder = base / ".oat" / "gsc_x86" / projectName;
                fs::remove_all(outFolder, ec);

                const auto compileFolder = [&](const fs::path& folder, const bool onlyEdited) -> bool
                {
                    if (!fs::is_directory(folder))
                        return true;
                    std::unordered_map<std::string, std::string> hashes;
                    if (onlyEdited)
                    {
                        std::ifstream h(folder / gc::ORIGINAL_HASHES_FILE_NAME, std::ios::binary);
                        hashes = gc::ParseHashes(std::string(std::istreambuf_iterator<char>(h), std::istreambuf_iterator<char>()));
                    }
                    for (const auto& entry : fs::recursive_directory_iterator(folder, ec))
                    {
                        if (!entry.is_regular_file() || entry.path().extension() != ".gsc")
                            continue;
                        const auto rel = fs::relative(entry.path(), folder).generic_string();
                        std::ifstream in(entry.path(), std::ios::binary);
                        const std::vector<uint8_t> source{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
                        if (onlyEdited)
                        {
                            const auto it = hashes.find(rel);
                            if (it != hashes.end() && it->second == gc::HashToString(gc::HashBytes(source)))
                                continue;
                        }
                        const auto assetName = rel.substr(0, rel.size() - 4);
                        const auto compiled = gc::CompileGscToX86GscBin(assetName, source);
                        if (!compiled)
                            return false;
                        const auto dst = outFolder / fs::path(assetName + ".gscbin");
                        fs::create_directories(dst.parent_path(), ec);
                        std::ofstream out(dst, std::ios::binary);
                        out.write(reinterpret_cast<const char*>(compiled->data()), static_cast<std::streamsize>(compiled->size()));
                        con::info("Compiled script \"{}\" from .gsc (x86)", assetName);
                    }
                    return true;
                };

                // the bundled 32-bit build of this fork compiles edited .gsc files itself
                (void)compileFolder;
            }

            const auto exe = gc::GetExecutableFolder() / "x86" / "Linker.exe";
            if (!fs::exists(exe))
            {
                con::error("The 32-bit OAT was not found at \"{}\"", exe.string());
                return false;
            }
            std::vector<std::wstring> args;
            for (const auto& a : m_args.m_passthrough_args)
                args.emplace_back(fs::path(a).wstring());
            args.emplace_back(L"--add-asset-search-path");
            args.emplace_back(L"?base?/.oat/gsc_x86/?project?");
            con::info("Building 32-bit (x86) zone with \"{}\"", exe.string());
            return gc::RunProcess(exe, args, fs::current_path()) == 0;
        }

        // MW3 x64 fork: picks the output format. Order: --x86/--x64, then the MW3 zones given with -l,
        // then the marker the Unlinker writes in the dump (zone_raw/<project>/_oat_origem.txt), then x64.
        std::optional<bool> ShouldBuildX86() const
        {
            namespace za = IW5::zone_arch;
            if (m_args.m_target_x86 && m_args.m_target_x64)
            {
                con::error("Use only one of --x86 and --x64");
                return std::nullopt;
            }
            if (m_args.m_target_x86)
                return true;
            if (m_args.m_target_x64)
                return false;

            std::vector<std::string> x86Zones;
            std::vector<std::string> x64Zones;
            for (const auto& zonePath : m_args.m_zones_to_load)
            {
                const auto kind = za::Detect(zonePath);
                if (kind == za::FastFileKind::MW3_X86)
                    x86Zones.emplace_back(zonePath);
                else if (kind == za::FastFileKind::MW3_X64)
                    x64Zones.emplace_back(zonePath);
            }
            if (!x86Zones.empty() && !x64Zones.empty())
            {
                con::error("The zones given with -l mix MW3 x86 ({}) and MW3 x64 ({}). Use .ff files of one version only.", x86Zones.front(), x64Zones.front());
                return std::nullopt;
            }
            if (!x86Zones.empty())
            {
                con::info("Output format: MW3 x86 (32-bit), detected from \"{}\"", x86Zones.front());
                return true;
            }
            if (!x64Zones.empty())
            {
                con::info("Output format: MW3 x64, detected from \"{}\"", x64Zones.front());
                return false;
            }

            const fs::path base(m_args.m_base_folder);
            for (const auto& projectSpecifier : m_args.m_project_specifiers_to_build)
            {
                std::string projectName;
                std::string targetName;
                if (!GetProjectAndTargetFromProjectSpecifier(projectSpecifier, projectName, targetName))
                    continue;
                // zone_raw in the base folder first, then the Unlinker's own output folder (zone_dump/zone_raw)
                std::ifstream marker(base / "zone_raw" / projectName / za::DUMP_MARKER_FILE_NAME);
                if (!marker.is_open())
                    marker.open(base / "zone_dump" / "zone_raw" / projectName / za::DUMP_MARKER_FILE_NAME);
                std::string origin;
                if (marker >> origin)
                {
                    if (origin == "x86")
                    {
                        con::info("Output format: MW3 x86 (32-bit), the dump of \"{}\" came from an x86 zone", projectName);
                        return true;
                    }
                    if (origin == "x64")
                    {
                        con::info("Output format: MW3 x64, the dump of \"{}\" came from an x64 zone", projectName);
                        return false;
                    }
                }
            }

#ifdef ARCH_x64
            con::info("Output format: MW3 x64 (default). Use --x86 for a 32-bit zone.");
            return false;
#else
            con::info("Output format: MW3 x86 (32-bit Linker)");
            return true;
#endif
        }

        // MW3 x64 fork: when MW2 zones are given with -l, also load the base zones of both games (common and
        // code_post_gfx) from the same folders, so shared assets (technique sets, engine materials like gfx_tracer,
        // loaded sounds) are found without listing them by hand.
        void AddBaseZonesForMw2Conversion()
        {
            namespace za = IW5::zone_arch;
            std::vector<fs::path> mw2Folders;
            std::vector<fs::path> mw3Folders;
            for (const auto& zonePath : m_args.m_zones_to_load)
            {
                const auto kind = za::Detect(zonePath);
                const auto folder = fs::absolute(fs::path(zonePath)).parent_path();
                if (kind == za::FastFileKind::MW2)
                    mw2Folders.push_back(folder);
#ifdef ARCH_x64
                else if (kind == za::FastFileKind::MW3_X64)
#else
                else if (kind == za::FastFileKind::MW3_X86)
#endif
                {
                    mw3Folders.push_back(folder);
                    // <MW3>/zone/<language>/x.ff or <MW3>/zone/x.ff -> <MW3>/main (streamed sounds already in MW3)
                    auto zoneFolder = folder.filename() == "zone" ? folder : folder.parent_path();
                    if (fs::is_directory(zoneFolder.parent_path() / "main"))
                        IW5::mw2::AddMw3MainFolder((zoneFolder.parent_path() / "main").string());
                }
            }
            if (mw2Folders.empty())
                return;

            const auto addIfMissing = [this](const fs::path& folder)
            {
                for (const auto* base : {"common.ff", "code_post_gfx.ff"})
                {
                    const auto candidate = folder / base;
                    if (!fs::is_regular_file(candidate))
                        continue;
                    const auto already = std::any_of(m_args.m_zones_to_load.begin(),
                                                     m_args.m_zones_to_load.end(),
                                                     [&candidate](const std::string& z)
                                                     {
                                                         std::error_code ec;
                                                         return fs::equivalent(fs::path(z), candidate, ec);
                                                     });
                    if (!already)
                    {
                        con::info("Also loading base zone \"{}\" for the MW2 conversion", candidate.string());
                        m_args.m_zones_to_load.emplace(m_args.m_zones_to_load.begin(), candidate.string());
                    }
                }
            };
            addIfMissing(mw2Folders.front());
            if (!mw3Folders.empty())
                addIfMissing(mw3Folders.front());
        }

        bool Start() override
        {
            const auto buildX86 = ShouldBuildX86();
            if (!buildX86)
                return false;
#ifdef ARCH_x64
            if (*buildX86)
#else
            if (!*buildX86)
            {
                con::error("This is the 32-bit Linker, it only builds MW3 x86 zones (use the 64-bit Linker.exe for x64)");
                return false;
            }
            if (false)
#endif
                return StartX86();

            AddBaseZonesForMw2Conversion();

            // MW2 zones given with -l: their textures live in <MW2>/main/*.iwd
            for (const auto& zonePath : m_args.m_zones_to_load)
            {
                if (IW5::zone_arch::Detect(zonePath) != IW5::zone_arch::FastFileKind::MW2)
                    continue;
                auto folder = fs::absolute(fs::path(zonePath)).parent_path();
                if (folder.filename() != "zone")
                    folder = folder.parent_path();
                const auto mainFolder = folder.parent_path() / "main";
                if (fs::is_directory(mainFolder))
                {
                    con::info("MW2 zone \"{}\": textures are read from \"{}\"", zonePath, mainFolder.string());
                    IW5::mw2::AddMw2MainFolder(mainFolder.string());
                }
            }

            LinkerPathManager paths(m_args);

            if (!LoadZones())
                return false;

            auto result = true;
            for (const auto& projectSpecifier : m_args.m_project_specifiers_to_build)
            {
                std::string projectName;
                std::string targetName;
                if (!GetProjectAndTargetFromProjectSpecifier(projectSpecifier, projectName, targetName))
                {
                    result = false;
                    break;
                }

                if (!BuildProject(paths, projectName, targetName))
                {
                    result = false;
                    break;
                }
            }

            UnloadZones();

            return result;
        }

    private:
        std::unique_ptr<ZoneDefinition> ReadZoneDefinition(LinkerPathManager& paths, const std::string& targetName, bool logMissing = true) const
        {
            auto& sourceSearchPath = paths.m_source_paths.GetSearchPaths();
            std::unique_ptr<ZoneDefinition> zoneDefinition;
            {
                const auto definitionFileName = std::format("{}.zone", targetName);
                const auto definitionStream = sourceSearchPath.Open(definitionFileName);
                if (!definitionStream.IsOpen())
                {
                    if (logMissing)
                        con::error("Could not find zone definition file for target \"{}\".", targetName);
                    return nullptr;
                }

                ZoneDefinitionInputStream zoneDefinitionInputStream(*definitionStream.m_stream, targetName, definitionFileName, sourceSearchPath);
                zoneDefinition = zoneDefinitionInputStream.ReadDefinition();
            }

            if (!zoneDefinition)
            {
                con::error("Failed to read zone definition file for target \"{}\".", targetName);
                return nullptr;
            }

            return zoneDefinition;
        }

        bool ReadIgnoreEntries(LinkerPathManager& paths, const std::string& zoneName, const GameId game, AssetList& assetList) const
        {
            {
                AssetListReader assetListReader(paths.m_source_paths.GetSearchPaths(), game);
                const auto maybeReadAssetList = assetListReader.ReadAssetList(zoneName, false);
                if (maybeReadAssetList)
                {
                    assetList.m_entries.reserve(assetList.m_entries.size() + maybeReadAssetList->m_entries.size());
                    for (auto& entry : maybeReadAssetList->m_entries)
                        assetList.m_entries.emplace_back(std::move(entry));

                    return true;
                }
            }

            {
                const auto zoneDefinition = ReadZoneDefinition(paths, zoneName, false);

                if (zoneDefinition)
                {
                    assetList.m_entries.reserve(assetList.m_entries.size() + zoneDefinition->m_assets.size());
                    for (const auto& entry : zoneDefinition->m_assets)
                        assetList.m_entries.emplace_back(entry.m_asset_type, entry.m_asset_name, entry.m_is_reference);

                    return true;
                }
            }

            return false;
        }

        bool ProcessZoneDefinitionIgnores(LinkerPathManager& paths, const std::string& targetName, ZoneCreationContext& context) const
        {
            if (context.m_definition->m_ignores.empty())
                return true;

            for (const auto& ignore : context.m_definition->m_ignores)
            {
                if (ignore == targetName)
                    continue;

                if (!ReadIgnoreEntries(paths, ignore, context.m_definition->m_game, context.m_ignored_assets))
                {
                    con::error("Failed to read asset listing for ignoring assets of project \"{}\".", ignore);
                    return false;
                }
            }
            return true;
        }

        static bool LoadGdtFilesFromZoneDefinition(std::vector<std::unique_ptr<Gdt>>& gdtList, const ZoneDefinition& zoneDefinition, ISearchPath* gdtSearchPath)
        {
            for (const auto& gdtName : zoneDefinition.m_gdts)
            {
                const auto gdtFile = gdtSearchPath->Open(std::format("{}.gdt", gdtName));
                if (!gdtFile.IsOpen())
                {
                    con::error("Failed to open file for gdt \"{}\"", gdtName);
                    return false;
                }

                GdtReader gdtReader(*gdtFile.m_stream);
                auto gdt = std::make_unique<Gdt>();
                if (!gdtReader.Read(*gdt))
                {
                    con::error("Failed to read gdt file \"{}\"", gdtName);
                    return false;
                }

                gdtList.emplace_back(std::move(gdt));
            }

            return true;
        }

        std::unique_ptr<Zone> CreateZoneForDefinition(
            LinkerPathManager& paths, const fs::path& outDir, const fs::path& cacheDir, const std::string& targetName, ZoneDefinition& zoneDefinition) const
        {
            ZoneCreationContext context(&zoneDefinition, &paths.m_asset_paths.GetSearchPaths(), outDir, cacheDir);
            if (!ProcessZoneDefinitionIgnores(paths, targetName, context))
                return nullptr;
            if (!LoadGdtFilesFromZoneDefinition(context.m_gdt_files, zoneDefinition, &paths.m_gdt_paths.GetSearchPaths()))
                return nullptr;

            return zone_creator::CreateZoneForDefinition(zoneDefinition.m_game, context);
        }

        static bool WriteZoneToFile(IOutputPath& outPath, const Zone& zone)
        {
            const auto stream = outPath.Open(std::format("{}.ff", zone.m_name));
            if (!stream)
            {
                con::error("Failed to open file for zone: {}", zone.m_name);
                return false;
            }

            con::info("Building zone \"{}\"", zone.m_name);

            if (!ZoneWriting::WriteZone(*stream, zone))
            {
                con::error("Writing zone failed.");
                return false;
            }

            con::info("Created zone \"{}\"", zone.m_name);

            return true;
        }

        bool BuildFastFile(LinkerPathManager& paths, const std::string& projectName, const std::string& targetName, ZoneDefinition& zoneDefinition) const
        {
            const fs::path outDir(paths.m_linker_paths->BuildOutputFolderPath(projectName, zoneDefinition.m_game));

            OutputPathFilesystem outputPath(outDir);

            const fs::path cacheDir(paths.m_linker_paths->BuildCacheFolderPath(projectName, zoneDefinition.m_game));
            SoundBankWriter::OutputPath = outDir;

            const auto zone = CreateZoneForDefinition(paths, outDir, cacheDir, targetName, zoneDefinition);
            auto result = zone != nullptr;
            if (zone)
                result = WriteZoneToFile(outputPath, *zone);
            if (result)
                IW5::mw2::WriteMw2StreamedSounds(outDir.string(), zone->m_name);

            return result;
        }

        bool BuildProject(LinkerPathManager& paths, const std::string& projectName, const std::string& targetName) const
        {
            std::deque<std::string> targetsToBuild;
            std::unordered_set<std::string> alreadyBuiltTargets;

            targetsToBuild.emplace_back(targetName);

            while (!targetsToBuild.empty())
            {
                const auto currentTarget = std::move(targetsToBuild.front());
                targetsToBuild.pop_front();
                alreadyBuiltTargets.emplace(currentTarget);

                PathProjectContext projectContext(paths, projectName);

                const auto zoneDefinition = ReadZoneDefinition(paths, targetName);
                if (!zoneDefinition)
                    return false;

                PathGameContext gameContext(paths, projectName, zoneDefinition->m_game);

                if (!zoneDefinition->m_assets.empty())
                {
                    if (!BuildFastFile(paths, projectName, targetName, *zoneDefinition))
                        return false;

                    for (const auto& referencedTarget : zoneDefinition->m_targets_to_build)
                    {
                        if (alreadyBuiltTargets.find(referencedTarget) == alreadyBuiltTargets.end())
                        {
                            targetsToBuild.emplace_back(referencedTarget);
                            con::info("Building referenced target \"{}\"", referencedTarget);
                        }
                    }
                }
            }

            return true;
        }

        bool LoadZones()
        {
            for (const auto& zonePath : m_args.m_zones_to_load)
            {
                if (!fs::is_regular_file(zonePath))
                {
                    con::error("Could not find zone file to load \"{}\".", zonePath);
                    return false;
                }

                auto zoneDirectory = fs::path(zonePath).remove_filename();
                if (zoneDirectory.empty())
                    zoneDirectory = fs::current_path();
                auto absoluteZoneDirectory = absolute(zoneDirectory).string();

                auto maybeZone = ZoneLoading::LoadZone(zonePath, std::nullopt);
                if (!maybeZone)
                {
                    con::error("Failed to load zone \"{}\": {}", zonePath, maybeZone.error());
                    return false;
                }

                auto zone = std::move(*maybeZone);

                con::debug("Loaded zone \"{}\"", zone->m_name);

                m_loaded_zones.emplace_back(std::move(zone));
            }

            return true;
        }

        void UnloadZones()
        {
            for (auto i = m_loaded_zones.rbegin(); i != m_loaded_zones.rend(); ++i)
            {
                auto& loadedZone = *i;
                std::string zoneName = loadedZone->m_name;

                loadedZone.reset();

                con::debug("Unloaded zone \"{}\"", zoneName);
            }
            m_loaded_zones.clear();
        }

        static bool GetProjectAndTargetFromProjectSpecifier(const std::string& projectSpecifier, std::string& projectName, std::string& targetName)
        {
            const auto targetNameSeparatorIndex = projectSpecifier.find_first_of('/');
            if (targetNameSeparatorIndex == std::string::npos)
            {
                projectName = projectSpecifier;
                targetName = projectSpecifier;
            }
            else if (projectSpecifier.find_first_of('/', targetNameSeparatorIndex + 1) != std::string::npos)
            {
                con::error("Project specifier cannot have more than one target name: \"{}\"", projectSpecifier);
                return false;
            }
            else
            {
                projectName = projectSpecifier.substr(0, targetNameSeparatorIndex);
                targetName = projectSpecifier.substr(targetNameSeparatorIndex + 1);
            }

            if (projectName.empty())
            {
                con::error("Project name cannot be empty: \"{}\"", projectSpecifier);
                return false;
            }

            if (targetName.empty())
            {
                con::error("Target name cannot be empty: \"{}\"", projectSpecifier);
                return false;
            }

            return true;
        }

        LinkerArgs m_args;
        std::vector<std::unique_ptr<Zone>> m_loaded_zones;
    };
} // namespace

std::unique_ptr<Linker> Linker::Create(LinkerArgs args)
{
    return std::make_unique<LinkerImpl>(std::move(args));
}
