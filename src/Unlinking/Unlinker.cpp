#include "Unlinker.h"

#include "ContentLister/ContentPrinter.h"
#include "Diag/TechsetInfo.h"
#include "GscDecompile/GscDecompileIW5x64.h"
#include "Game/IW5/ZoneArchIW5.h"
#include "IObjLoader.h"
#include "IObjWriter.h"
#include "ObjWriting.h"
#include "SearchPath/IWD.h"
#include "SearchPath/OutputPathFilesystem.h"
#include "UnlinkerArgs.h"
#include "UnlinkerPaths.h"
#include "Utils/ClassUtils.h"
#include "Utils/Logging/Log.h"
#include "Utils/ObjFileStream.h"
#include "Zone/Definition/ZoneDefWriter.h"
#include "ZoneLoading.h"

#include <algorithm>
#include <cassert>
#include <filesystem>
#include <format>
#include <fstream>
#include <regex>

namespace fs = std::filesystem;

namespace
{
    class UnlinkerImpl : public Unlinker
    {
    public:
        UnlinkerImpl(UnlinkerArgs args)
            : m_args(std::move(args))
        {
        }

        bool Start() override
        {
            UnlinkerPaths paths;
            if (!paths.LoadUserPaths(m_args))
                return false;

            if (!LoadZones(paths))
                return false;

            const auto result = UnlinkZones(paths);

            UnloadZones();
            return result;
        }

    private:
        [[nodiscard]] bool ShouldLoadObj() const
        {
            return m_args.m_task != UnlinkerArgs::ProcessingTask::LIST && !m_args.m_skip_obj;
        }

        [[nodiscard]] bool WriteZoneDefinitionFile(const Zone& zone, const fs::path& zoneDefinitionFileFolder) const
        {
            auto zoneDefinitionFilePath(zoneDefinitionFileFolder);
            zoneDefinitionFilePath.append(zone.m_name);
            zoneDefinitionFilePath.replace_extension(".zone");

            std::ofstream zoneDefinitionFile(zoneDefinitionFilePath, std::fstream::out | std::fstream::binary);
            if (!zoneDefinitionFile.is_open())
            {
                con::error("Failed to open file for zone definition file of zone \"{}\".", zone.m_name);
                return false;
            }

            const auto* zoneDefWriter = IZoneDefWriter::GetZoneDefWriterForGame(zone.m_game_id);
            zoneDefWriter->WriteZoneDef(zoneDefinitionFile, zone, m_args.m_use_gdt);

            zoneDefinitionFile.close();

            return true;
        }

        static bool OpenGdtFile(const Zone& zone, const fs::path& outputFolder, std::ofstream& stream)
        {
            auto gdtFilePath(outputFolder);
            gdtFilePath.append("source_data");

            fs::create_directories(gdtFilePath);

            gdtFilePath.append(zone.m_name);
            gdtFilePath.replace_extension(".gdt");

            stream = std::ofstream(gdtFilePath, std::fstream::out | std::fstream::binary);
            if (!stream.is_open())
            {
                con::error("Failed to open file for zone definition file of zone \"{}\".", zone.m_name);
                return false;
            }

            return true;
        }

        void UpdateAssetIncludesAndExcludes(const AssetDumpingContext& context) const
        {
            const auto assetTypeCount = context.m_zone.m_pools->GetAssetTypeCount();

            ObjWriting::Configuration.AssetTypesToHandleBitfield = std::vector<bool>(assetTypeCount);

            std::vector<bool> handledSpecifiedAssets(m_args.m_specified_asset_types.size());
            for (auto i = 0u; i < assetTypeCount; i++)
            {
                const auto assetTypeName = std::string(*context.m_zone.m_pools->GetAssetTypeName(i));

                const auto foundSpecifiedEntry = m_args.m_specified_asset_type_map.find(assetTypeName);
                if (foundSpecifiedEntry != m_args.m_specified_asset_type_map.end())
                {
                    ObjWriting::Configuration.AssetTypesToHandleBitfield[i] = m_args.m_asset_type_handling == UnlinkerArgs::AssetTypeHandling::INCLUDE;
                    assert(foundSpecifiedEntry->second < handledSpecifiedAssets.size());
                    handledSpecifiedAssets[foundSpecifiedEntry->second] = true;
                }
                else
                    ObjWriting::Configuration.AssetTypesToHandleBitfield[i] = m_args.m_asset_type_handling == UnlinkerArgs::AssetTypeHandling::EXCLUDE;
            }

            auto anySpecifiedValueInvalid = false;
            for (auto i = 0u; i < handledSpecifiedAssets.size(); i++)
            {
                if (!handledSpecifiedAssets[i])
                {
                    con::error("Unknown asset type \"{}\"", m_args.m_specified_asset_types[i]);
                    anySpecifiedValueInvalid = true;
                }
            }

            if (anySpecifiedValueInvalid)
            {
                con::error("Valid asset types are:");

                auto first = true;
                std::ostringstream ss;
                for (auto i = 0u; i < assetTypeCount; i++)
                {
                    const auto assetTypeName = std::string(*context.m_zone.m_pools->GetAssetTypeName(i));

                    if (first)
                        first = false;
                    else
                        ss << ", ";
                    ss << assetTypeName;
                }
                con::error(ss.str());
            }
        }

        /**
         * \brief Performs the tasks specified by the command line arguments on the specified zone.
         * \param searchPath The search path for obj data.
         * \param zone The zone to handle.
         * \return \c true if handling the zone was successful, otherwise \c false
         */
        bool HandleZone(ISearchPath& searchPath, Zone& zone) const
        {
            if (m_args.m_task == UnlinkerArgs::ProcessingTask::LIST)
            {
                const ContentPrinter printer(zone);
                printer.PrintContent();
            }
            else if (m_args.m_task == UnlinkerArgs::ProcessingTask::DUMP)
            {
                const auto outputFolderPathStr = m_args.GetOutputFolderPathForZone(zone);
                const fs::path outputFolderPath(outputFolderPathStr);
                fs::create_directories(outputFolderPath);

                fs::path zoneDefinitionFileFolder(outputFolderPath);
                zoneDefinitionFileFolder.append("zone_source");
                fs::create_directories(zoneDefinitionFileFolder);

                if (!WriteZoneDefinitionFile(zone, zoneDefinitionFileFolder))
                    return false;

                OutputPathFilesystem outputFolderOutputPath(outputFolderPath);
                AssetDumpingContext context(zone, outputFolderPathStr, outputFolderOutputPath, searchPath, std::nullopt);

                std::ofstream gdtStream;
                if (m_args.m_use_gdt)
                {
                    if (!OpenGdtFile(zone, outputFolderPath, gdtStream))
                        return false;
                    auto gdt = std::make_unique<GdtOutputStream>(gdtStream);
                    gdt->BeginStream();

                    const auto* game = IGame::GetGameById(zone.m_game_id);
                    gdt->WriteVersion(GdtVersion(game->GetShortName(), 1));

                    context.m_gdt = std::move(gdt);
                }

                UpdateAssetIncludesAndExcludes(context);

                const auto* objWriter = IObjWriter::GetObjWriterForGame(zone.m_game_id);

                auto result = objWriter->DumpZone(context);

                if (m_args.m_use_gdt)
                {
                    context.m_gdt->EndStream();
                    gdtStream.close();
                }

                if (!result)
                {
                    con::error("Dumping zone failed!");
                    return false;
                }

                // MW3 x64 fork: also write decompiled .gsc files to <dump>/decompiled/<zone>
                if (zone.m_game_id == GameId::IW5 && !m_args.m_skip_gsc_decompile)
                    #ifdef ARCH_x64
                    gsc_decompile::DecompileZoneScripts(outputFolderPath, zone.m_name, true);
#else
                    gsc_decompile::DecompileZoneScripts(outputFolderPath, zone.m_name, false);
#endif
                if (zone.m_game_id == GameId::IW5)
                    #ifdef ARCH_x64
                    WriteOriginMarker(outputFolderPath, IW5::zone_arch::FastFileKind::MW3_X64);
#else
                    WriteOriginMarker(outputFolderPath, IW5::zone_arch::FastFileKind::MW3_X86);
#endif
            }

            return true;
        }

        bool LoadZones(UnlinkerPaths& paths)
        {
            for (const auto& zonePath : m_args.m_zones_to_load)
            {
                if (!fs::is_regular_file(zonePath))
                {
                    con::error("Could not find file \"{}\".", zonePath);
                    continue;
                }

                auto absoluteZoneDirectory = absolute(std::filesystem::path(zonePath).remove_filename()).string();

                auto searchPathsForZone = paths.GetSearchPathsForZone(absoluteZoneDirectory);
                auto maybeZone = ZoneLoading::LoadZone(zonePath, std::nullopt);
                if (!maybeZone)
                {
                    con::error("Failed to load zone \"{}\": {}", zonePath, maybeZone.error());
                    return false;
                }

                auto zone = std::move(*maybeZone);

                con::debug("Loaded zone \"{}\"", zone->m_name);

                if (ShouldLoadObj())
                {
                    const auto* objLoader = IObjLoader::GetObjLoaderForGame(zone->m_game_id);
                    objLoader->LoadReferencedContainersForZone(*searchPathsForZone, *zone);
                }

                m_loaded_zones.emplace_back(std::move(zone));
            }

            return true;
        }

        void UnloadZones()
        {
            for (auto i = m_loaded_zones.rbegin(); i != m_loaded_zones.rend(); ++i)
            {
                auto& loadedZone = *i;

                // Copy zone name since we deallocate before logging
                const auto zoneName = loadedZone->m_name;

                if (ShouldLoadObj())
                {
                    const auto* objLoader = IObjLoader::GetObjLoaderForGame(loadedZone->m_game_id);
                    objLoader->UnloadContainersOfZone(*loadedZone);
                }

                loadedZone.reset();

                con::debug("Unloaded zone \"{}\"", zoneName);
            }
            m_loaded_zones.clear();
        }

        // Tells the Linker which game/architecture this dump came from ("x86", "x64" or "mw2")
        static void WriteOriginMarker(const fs::path& outputFolder, const IW5::zone_arch::FastFileKind kind)
        {
            std::ofstream marker(outputFolder / IW5::zone_arch::DUMP_MARKER_FILE_NAME, std::ios::binary);
            marker << IW5::zone_arch::ToString(kind) << std::endl;
        }

        bool UnlinkX86Zone(const std::string& zonePath, const IW5::zone_arch::FastFileKind kind) const
        {
            auto args = m_args.m_passthrough_args;
            args.emplace_back(zonePath);
            const auto result = gsc_decompile::RunBundledX86Tool("Unlinker.exe", args);
            if (result != 0)
            {
                con::error("The 32-bit OAT could not handle \"{}\"", zonePath);
                return false;
            }

            if (m_args.m_task == UnlinkerArgs::ProcessingTask::DUMP && !m_args.m_skip_gsc_decompile)
            {
                const auto zoneName = fs::path(zonePath).stem().string();
                const fs::path outputFolder(m_args.GetOutputFolderPathForZoneName(zoneName));
                if (fs::is_directory(outputFolder))
                {
                    // the bundled 32-bit build of this fork decompiles the scripts itself
                    WriteOriginMarker(outputFolder, kind == IW5::zone_arch::FastFileKind::UNKNOWN ? IW5::zone_arch::FastFileKind::MW3_X86 : kind);
                }
            }
            return true;
        }

        bool UnlinkZones(UnlinkerPaths& paths) const
        {
            for (const auto& zonePath : m_args.m_zones_to_unlink)
            {
                if (!fs::is_regular_file(zonePath))
                {
                    con::error("Could not find file \"{}\".", zonePath);
                    continue;
                }

                auto zoneDirectory = fs::path(zonePath).remove_filename();
                if (zoneDirectory.empty())
                    zoneDirectory = fs::current_path();
                auto absoluteZoneDirectory = absolute(zoneDirectory).string();

                auto searchPathsForZone = paths.GetSearchPathsForZone(absoluteZoneDirectory);

                // MW3 x64 fork: MW3 x86 and MW2 zones are handled by the bundled 32-bit OAT
                const auto kind = IW5::zone_arch::Detect(zonePath);
#ifndef ARCH_x64
                // 32-bit build: handles MW3 x86 and MW2 itself, cannot read MW3 x64 zones
                if (kind == IW5::zone_arch::FastFileKind::MW3_X64)
                {
                    con::error("\"{}\" is an MW3 x64 zone, use the 64-bit Unlinker.exe", zonePath);
                    return false;
                }
#endif
#ifdef ARCH_x64
                if (!diag::IsTechsetInfoRequested() && (kind == IW5::zone_arch::FastFileKind::MW3_X86 || kind == IW5::zone_arch::FastFileKind::MW2))
#else
                if (false)
#endif
                {
                    con::info("\"{}\" is a {} zone, using the 32-bit OAT",
                              zonePath,
                              kind == IW5::zone_arch::FastFileKind::MW2 ? "MW2 (IW4)" : "32-bit (x86) MW3");
                    if (!UnlinkX86Zone(zonePath, kind))
                        return false;
                    continue;
                }

                auto maybeZone = ZoneLoading::LoadZone(zonePath, std::nullopt);
                if (!maybeZone)
                {
#ifdef ARCH_x64
                    if (kind == IW5::zone_arch::FastFileKind::UNKNOWN)
#else
                    if (false)
#endif
                    {
                        con::info("Could not load \"{}\" as an x64 zone ({}), trying the 32-bit OAT", zonePath, maybeZone.error());
                        if (UnlinkX86Zone(zonePath, kind))
                            continue;
                    }
                    con::error("Failed to load zone \"{}\": {}", zonePath, maybeZone.error());
                    return false;
                }

                auto zone = std::move(*maybeZone);

                con::debug("Loaded zone \"{}\"", zone->m_name);

                if (diag::IsTechsetInfoRequested())
                {
                    diag::PrintTechsetInfo(*zone);
                    continue;
                }

                const auto* objLoader = IObjLoader::GetObjLoaderForGame(zone->m_game_id);
                if (ShouldLoadObj())
                    objLoader->LoadReferencedContainersForZone(*searchPathsForZone, *zone);

                if (!HandleZone(*searchPathsForZone, *zone))
                    return false;

                if (ShouldLoadObj())
                    objLoader->UnloadContainersOfZone(*zone);

                // Copy zone name for using it after freeing the zone
                std::string zoneName = zone->m_name;
                zone.reset();
                con::debug("Unloaded zone \"{}\"", zoneName);
            }

            return true;
        }

        UnlinkerArgs m_args;
        std::vector<std::unique_ptr<Zone>> m_loaded_zones;
    };
} // namespace

std::unique_ptr<Unlinker> Unlinker::Create(UnlinkerArgs args)
{
    return std::make_unique<UnlinkerImpl>(std::move(args));
}
