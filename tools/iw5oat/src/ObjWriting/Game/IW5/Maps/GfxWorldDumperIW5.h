#pragma once

#include "Dumping/AbstractAssetDumper.h"
#include "Game/IW5/IW5.h"

namespace gfx_world
{
    // Writes a level's drawn world as one plain binary file, <name>.ncpw: vertices, indices, surfaces with their materials' texture
    // names and lightmaps, the static models with their geometry, sky and primary lights. Export only; the layout is documented in
    // the .cpp. Textures themselves come from the image dumper.
    class DumperIW5 final : public AbstractAssetDumper<IW5::AssetGfxWorld>
    {
    public:
        explicit DumperIW5(const AssetPool<IW5::AssetGfxWorld::Type>& pool);

    protected:
        void DumpAsset(AssetDumpingContext& context, const XAssetInfo<IW5::AssetGfxWorld::Type>& asset) override;
    };
} // namespace gfx_world
