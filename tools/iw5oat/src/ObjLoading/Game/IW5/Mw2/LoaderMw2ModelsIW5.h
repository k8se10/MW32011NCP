#pragma once

#include "Asset/AssetCreatorCollection.h"
#include "Utils/MemoryManager.h"
#include "Zone/Zone.h"

namespace IW5::mw2
{
    // MW3 x64 fork: MW2 -> MW3 converters for xmodel, xmodelsurfs, xanim, physcollmap and physpreset.
    void ConfigureMw2ModelConverters(AssetCreatorCollection& collection, Zone& zone, MemoryManager& memory);
} // namespace IW5::mw2
