#pragma once

#include "Dumping/AbstractAssetDumper.h"
#include "Game/IW5/IW5.h"

namespace techset
{
    // Writes what each technique set is made of (techniques, passes, arguments) as json, and the compiled shaders beside it. For reading, and for
    // telling which registers a shader leaves alone; ObjLoading/Game/IW5/Raw/LoaderRawAssetsIW5.cpp makes new sets out of existing ones.
    class DumperIW5 final : public AbstractAssetDumper<IW5::AssetTechniqueSet>
    {
    public:
        explicit DumperIW5(const AssetPool<IW5::AssetTechniqueSet::Type>& pool);

    protected:
        void DumpAsset(AssetDumpingContext& context, const XAssetInfo<IW5::AssetTechniqueSet::Type>& asset) override;
    };
} // namespace techset
