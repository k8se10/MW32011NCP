#pragma once

#include "Asset/AssetCreatorCollection.h"
#include "SearchPath/ISearchPath.h"
#include "Utils/MemoryManager.h"
#include "Zone/Zone.h"

namespace IW5::joined_world
{
    // One map made of parts of others: <map name>.join.json says which, how far each is moved and how much of it is wanted. The maps themselves are loaded with -l.
    void ConfigureJoinedWorldLoaders(AssetCreatorCollection& collection, MemoryManager& memory, ISearchPath& searchPath, Zone& zone);
} // namespace IW5::joined_world
