#pragma once

#include "Asset/AssetCreatorCollection.h"
#include "SearchPath/ISearchPath.h"
#include "Utils/MemoryManager.h"
#include "Zone/Zone.h"

namespace IW5::raw
{
    // New animations (xanim/<name>.xab), effects (fx/<name>.json), sounds (sound/<name>.json) and images that travel inside the zone (images/<name>.dds)
    void ConfigureRawAssetLoaders(AssetCreatorCollection& collection, MemoryManager& memory, ISearchPath& searchPath, Zone& zone);
} // namespace IW5::raw
