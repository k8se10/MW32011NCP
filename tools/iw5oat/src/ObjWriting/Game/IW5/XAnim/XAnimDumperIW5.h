#pragma once

#include "Dumping/AbstractAssetDumper.h"
#include "Game/IW5/IW5.h"

namespace xanim
{
    // Writes an animation as the game stores it (xanim/<name>.xab), see ObjLoading/Game/IW5/Raw/LoaderRawAssetsIW5.cpp for the format
    class DumperIW5 final : public AbstractAssetDumper<IW5::AssetXAnim>
    {
    public:
        explicit DumperIW5(const AssetPool<IW5::AssetXAnim::Type>& pool);

    protected:
        void DumpAsset(AssetDumpingContext& context, const XAssetInfo<IW5::AssetXAnim::Type>& asset) override;
    };
} // namespace xanim
