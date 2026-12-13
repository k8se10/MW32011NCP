#pragma once

#include "Asset/IAssetCreator.h"
#include "Game/IW5/IW5.h"
#include "SearchPath/ISearchPath.h"
#include "Zone/Zone.h"

#include <memory>

namespace map_ents
{
    // MW3 x64 fork: builds a zone's entity list from an edited .mapents file. Everything else the asset holds
    // (triggers, brush models) is taken from the same asset in a zone given with -l.
    std::unique_ptr<AssetCreator<IW5::AssetMapEnts>> CreateLoaderIW5(MemoryManager& memory, ISearchPath& searchPath, Zone& zone);
    std::unique_ptr<AssetCreator<IW5::AssetAddonMapEnts>> CreateAddonLoaderIW5(MemoryManager& memory, ISearchPath& searchPath, Zone& zone);
} // namespace map_ents
