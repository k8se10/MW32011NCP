#pragma once

#include "Dumping/AbstractAssetDumper.h"
#include "Game/IW5/IW5.h"

namespace fx
{
    // Writes a readable text summary of each effect (one block per element: type, sprite material,
    // spawn, life, size, velocity). Research aid only; it does not produce a re-loadable format.
    class DumperIW5 final : public AbstractAssetDumper<IW5::AssetFx>
    {
    public:
        explicit DumperIW5(const AssetPool<IW5::AssetFx::Type>& pool);

    protected:
        void DumpAsset(AssetDumpingContext& context, const XAssetInfo<IW5::AssetFx::Type>& asset) override;
    };
} // namespace fx
