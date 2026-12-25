#include "LoaderMapEntsIW5.h"

#include "Asset/GlobalAssetPoolsLoader.h"
#include "Game/IW5/AssetMarkerIW5.h"
#include "Utils/Logging/Log.h"

#include <type_traits>

using namespace IW5;

namespace
{
    template<typename AssetType> class EntityStringLoader final : public AssetCreator<AssetType>
    {
    public:
        EntityStringLoader(MemoryManager& memory, ISearchPath& searchPath, Zone& zone)
            : m_memory(memory),
              m_search_path(searchPath),
              m_zone(zone)
        {
        }

        AssetCreationResult CreateAsset(const std::string& assetName, AssetCreationContext& context) override
        {
            const auto file = m_search_path.Open(assetName);
            if (!file.IsOpen())
                return AssetCreationResult::NoAction();

            auto* original = GlobalAssetPool<typename AssetType::Type>::GetAssetByName(assetName);
            if constexpr (std::is_same_v<AssetType, AssetAddonMapEnts>)
            {
                // An overlay's entities can also be new: a list of its own, with no triggers and no brush models. That is all a level laid over an
                // existing map needs for its spawn points.
                if (!original)
                {
                    const auto length = static_cast<size_t>(file.m_length);
                    auto* asset = m_memory.Alloc<AddonMapEnts>();
                    asset->name = m_memory.Dup(assetName.c_str());
                    asset->entityString = m_memory.Alloc<char>(length + 1);
                    file.m_stream->read(asset->entityString, file.m_length);
                    if (file.m_stream->gcount() != file.m_length)
                        return AssetCreationResult::Failure();
                    asset->entityString[length] = '\0';
                    asset->numEntityChars = static_cast<int>(length + 1);
                    return AssetCreationResult::Success(context.AddAsset(AssetRegistration<AssetType>(assetName, asset)));
                }
            }
            if (!original)
            {
                con::error("\"{}\": load the zone that holds the original with -l", assetName);
                return AssetCreationResult::Failure();
            }

            const auto length = static_cast<size_t>(file.m_length);
            auto* entities = m_memory.Alloc<char>(length + 1);
            file.m_stream->read(entities, file.m_length);
            if (file.m_stream->gcount() != file.m_length)
                return AssetCreationResult::Failure();
            entities[length] = '\0';

            auto* asset = m_memory.Alloc<typename AssetType::Type>();
            *asset = *original->Asset();
            asset->entityString = entities;
            asset->numEntityChars = static_cast<int>(length + 1);

            AssetRegistration<AssetType> registration(assetName, asset);
            GlobalAssetPoolsRegistrationPreparation preparation(registration, m_zone, *original->m_zone, context);
            AssetMarker<AssetType> marker(preparation);
            marker.Mark(asset);

            auto* added = context.AddAsset(std::move(registration));
            added->m_zone = original->m_zone;
            return AssetCreationResult::Success(added);
        }

    private:
        MemoryManager& m_memory;
        ISearchPath& m_search_path;
        Zone& m_zone;
    };
} // namespace

namespace map_ents
{
    std::unique_ptr<AssetCreator<AssetMapEnts>> CreateLoaderIW5(MemoryManager& memory, ISearchPath& searchPath, Zone& zone)
    {
        return std::make_unique<EntityStringLoader<AssetMapEnts>>(memory, searchPath, zone);
    }

    std::unique_ptr<AssetCreator<AssetAddonMapEnts>> CreateAddonLoaderIW5(MemoryManager& memory, ISearchPath& searchPath, Zone& zone)
    {
        return std::make_unique<EntityStringLoader<AssetAddonMapEnts>>(memory, searchPath, zone);
    }
} // namespace map_ents
