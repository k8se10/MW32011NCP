#pragma once

#include "Asset/AssetCreatorCollection.h"
#include "Utils/MemoryManager.h"

namespace IW5::mw2
{
    // MW3 x64 fork: MW2 -> MW3 converters for sound, loaded_sound and sndcurve.
    void ConfigureMw2SoundConverters(AssetCreatorCollection& collection, MemoryManager& memory);
} // namespace IW5::mw2
