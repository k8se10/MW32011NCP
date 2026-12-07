#include "LoaderMw2IW5.h"

#include "LoaderMw2ModelsIW5.h"
#include "LoaderMw2SoundsIW5.h"
#include "LoaderMw2StreamedIW5.h"
#include "LoaderMw2FxIW5.h"
#include "LoaderMw2WeaponsIW5.h"

#include "Asset/AssetRegistration.h"
#include "Game/IW5/WaterH0IW5.h"
#include "Image/ImageCommon.h"
#include "Image/IwiLoader.h"
#include "SearchPath/IWD.h"
#include "Game/IW4/IW4.h"
#include "Game/IW5/IW5.h"
#include "Pool/GlobalAssetPool.h"
#include "TechniqueMapIW4ToIW5.h"
#include "Utils/Logging/Log.h"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <filesystem>
#include <memory>
#include <sstream>
#include <type_traits>
#include <vector>

namespace
{
    std::vector<std::string>& Mw2MainFolders()
    {
        static std::vector<std::string> folders;
        return folders;
    }

    // MW2 iwd files, highest name first (later iwds override earlier ones in IW engines)
    std::vector<std::unique_ptr<ISearchPath>>& Mw2Iwds()
    {
        static std::vector<std::unique_ptr<ISearchPath>> iwds;
        static bool loaded = false;
        if (!loaded)
        {
            loaded = true;
            for (const auto& folder : Mw2MainFolders())
            {
                std::vector<std::filesystem::path> files;
                std::error_code ec;
                for (const auto& entry : std::filesystem::directory_iterator(folder, ec))
                {
                    if (entry.is_regular_file() && entry.path().extension() == ".iwd")
                        files.push_back(entry.path());
                }
                std::sort(files.rbegin(), files.rend());
                for (const auto& f : files)
                {
                    if (auto iwd = iwd::LoadFromFile(f.string()))
                        iwds.emplace_back(std::move(iwd));
                }
            }
        }
        return iwds;
    }

    std::unique_ptr<Texture> LoadMw2Iwi(const std::string& imageName)
    {
        const auto fileName = image::GetFileNameForAsset(imageName, ".iwi");
        for (const auto& iwd : Mw2Iwds())
        {
            const auto file = iwd->Open(fileName);
            if (!file.IsOpen())
                continue;
            std::string data(static_cast<size_t>(file.m_length), '\0');
            file.m_stream->read(data.data(), file.m_length);
            std::istringstream ss(data);
            return iwi::LoadIwi(ss);
        }
        return nullptr;
    }

    // Asset names of references start with ',' (",mc_l_sm_r0c0n0s0")
    std::string AssetName(const char* name)
    {
        std::string n(name ? name : "");
        if (!n.empty() && n[0] == ',')
            n.erase(0, 1);
        return n;
    }

    // Finds the MW2 asset with this name in the zones loaded with -l. References (",name") are ignored.
    template<typename T> const T* FindMw2Asset(const std::string& name)
    {
        const auto* info = GlobalAssetPool<T>::GetAssetByName(name);
        if (!info || info->IsReference())
            return nullptr;
        return info->Asset();
    }

    // MW3 renamed many technique sets with a "_sat" suffix (mc_l_sm_r0c0n0s0 in MW2 is mc_l_sm_r0c0n0s0_sat in MW3
    // common.ff). Measured on 455 MW2 technique sets against MW3 common, common_mp, code_post_gfx, dubai, mp_dome and
    // paris_a: 240 exist with the same name, 150 with "_sat", 65 do not exist (those are converted from MW2).
    // Prefers a complete MW3 technique set (from the MW3 zones given with -l) so MW3 lighting and shadows are used.
    // Engine images ("$identitynormalmap", "$white"...) exist in every MW3 game (code_post_gfx), reference them
    XAssetInfo<IW5::GfxImage>* LoadImageDependency(const std::string& name, AssetCreationContext& context)
    {
        if (!name.empty() && name[0] == '$')
        {
            const auto* mw3 = GlobalAssetPool<IW5::GfxImage>::GetAssetByName(name);
            const auto* mw2 = GlobalAssetPool<IW4::GfxImage>::GetAssetByName(name);
            if ((!mw3 || mw3->IsReference()) && (!mw2 || mw2->IsReference()))
                return static_cast<XAssetInfo<IW5::GfxImage>*>(context.LoadAsReference(IW5::AssetImage::EnumEntry, name));
        }
        return context.LoadDependency<IW5::AssetImage>(name);
    }

    std::string ResolveTechniqueSetName(const std::string& mw2Name)
    {
        const auto isComplete = [](const std::string& n)
        {
            const auto* info = GlobalAssetPool<IW5::MaterialTechniqueSet>::GetAssetByName(n);
            return info && !info->IsReference();
        };
        if (isComplete(mw2Name))
            return mw2Name;
        if (isComplete(mw2Name + "_sat"))
            return mw2Name + "_sat";
        return mw2Name;
    }

    template<typename Asset> class Mw2Converter : public AssetCreator<Asset>
    {
    public:
        explicit Mw2Converter(MemoryManager& memory)
            : m_memory(memory)
        {
        }

    protected:
        MemoryManager& m_memory;
    };

    // ---------------------------------------------------------------- shaders / vertex decls (identical layouts)
    static_assert(sizeof(IW4::MaterialVertexShader) == sizeof(IW5::MaterialVertexShader));
    static_assert(sizeof(IW4::MaterialPixelShader) == sizeof(IW5::MaterialPixelShader));
    static_assert(sizeof(IW4::MaterialVertexDeclaration) == sizeof(IW5::MaterialVertexDeclaration));
    static_assert(sizeof(IW4::MaterialPass) == sizeof(IW5::MaterialPass));
    static_assert(sizeof(IW4::MaterialShaderArgument) == sizeof(IW5::MaterialShaderArgument));
    static_assert(sizeof(IW4::GfxImageLoadDef) == sizeof(IW5::GfxImageLoadDef));
    static_assert(sizeof(IW4::MaterialConstantDef) == sizeof(IW5::MaterialConstantDef));
    static_assert(sizeof(IW4::GfxStateBits) == sizeof(IW5::GfxStateBits));
    static_assert(sizeof(IW4::MaterialTextureDef) == sizeof(IW5::MaterialTextureDef));

    template<typename Asset, typename Iw4Type> class CopyConverter final : public Mw2Converter<Asset>
    {
    public:
        using Mw2Converter<Asset>::Mw2Converter;

        AssetCreationResult CreateAsset(const std::string& assetName, AssetCreationContext& context) override
        {
            const auto* src = FindMw2Asset<Iw4Type>(assetName);
            if (!src)
                return AssetCreationResult::NoAction();
            auto* dst = this->m_memory.template Alloc<typename Asset::Type>();
            std::memcpy(dst, src, sizeof(*dst));
            return AssetCreationResult::Success(context.AddAsset<Asset>(assetName, dst));
        }
    };

    // ---------------------------------------------------------------- image
    class ImageConverter final : public Mw2Converter<IW5::AssetImage>
    {
    public:
        using Mw2Converter::Mw2Converter;

        AssetCreationResult CreateAsset(const std::string& assetName, AssetCreationContext& context) override
        {
            const auto* src = FindMw2Asset<IW4::GfxImage>(assetName);
            if (!src)
                return AssetCreationResult::NoAction();

            auto* img = m_memory.Alloc<IW5::GfxImage>();
            img->name = m_memory.Dup(assetName.c_str());
            img->mapType = static_cast<char>(src->mapType);
            img->semantic = static_cast<char>(src->semantic);
            img->category = static_cast<char>(src->category);
            // MW3 images with their pixels inside the zone (code_post_gfx.ff) all have flags 0 and levelCount 0
            img->flags = 0;
            img->levelCount = 0;
            img->picmip.platform[0] = src->picmip.platform[0];
            img->picmip.platform[1] = src->picmip.platform[1];
            img->noPicmip = src->noPicmip;
            img->track = src->track;
            img->cardMemory.platform[0] = src->cardMemory.platform[0];
            img->cardMemory.platform[1] = src->cardMemory.platform[1];
            img->width = src->width;
            img->height = src->height;
            img->depth = src->depth;

            if (src->texture.loadDef)
            {
                const auto* ld = src->texture.loadDef;
                const auto dataSize = static_cast<size_t>(ld->resourceSize > 0 ? ld->resourceSize : 0);
                const auto total = offsetof(IW5::GfxImageLoadDef, data) + dataSize;
                auto* buffer = static_cast<char*>(m_memory.AllocRaw(total < sizeof(IW5::GfxImageLoadDef) ? sizeof(IW5::GfxImageLoadDef) : total));
                std::memcpy(buffer, ld, total);
                img->texture.loadDef = reinterpret_cast<IW5::GfxImageLoadDef*>(buffer);
                if (dataSize == 0 && !EmbedFromIwd(*img, assetName))
                    con::warn("MW2 image \"{}\" has no pixels in the zone nor in the MW2 iwd files, it will be empty in MW3", assetName);
            }
            else
            {
                img->texture.loadDef = m_memory.Alloc<IW5::GfxImageLoadDef>();
            }

            return AssetCreationResult::Success(context.AddAsset<IW5::AssetImage>(assetName, img));
        }

    private:
        // Embeds the first mip level like the images MW3 keeps inside its own zones (code_post_gfx.ff): loadDef
        // levelCount 1, flags 2 (+0x10000 cube, +0x20000 volume, same in MW2 and MW3), D3D format of the iwi,
        // faces one after the other.
        bool EmbedFromIwd(IW5::GfxImage& img, const std::string& assetName)
        {
            const auto texture = LoadMw2Iwi(assetName);
            if (!texture || !texture->GetFormat())
                return false;

            const auto faces = texture->GetFaceCount();
            const auto levelSize = texture->GetSizeOfMipLevel(0);
            const auto dataSize = levelSize * static_cast<size_t>(faces);
            auto* buffer = static_cast<char*>(m_memory.AllocRaw(offsetof(IW5::GfxImageLoadDef, data) + dataSize));
            auto* ld = reinterpret_cast<IW5::GfxImageLoadDef*>(buffer);
            ld->levelCount = 1;
            ld->flags = 2;
            if (texture->GetTextureType() == TextureType::T_CUBE)
                ld->flags |= 0x10000;
            else if (texture->GetTextureType() == TextureType::T_3D)
                ld->flags |= 0x20000;
            ld->format = static_cast<int>(texture->GetFormat()->GetD3DFormat());
            ld->resourceSize = static_cast<int>(dataSize);
            for (auto f = 0; f < faces; f++)
                std::memcpy(ld->data + levelSize * static_cast<size_t>(f), texture->GetBufferForMipLevel(0, f), levelSize);

            img.texture.loadDef = ld;
            img.width = static_cast<unsigned short>(texture->GetWidth());
            img.height = static_cast<unsigned short>(texture->GetHeight());
            img.depth = static_cast<unsigned short>(texture->GetDepth());
            img.cardMemory.platform[0] = static_cast<int>(dataSize);
            img.cardMemory.platform[1] = static_cast<int>(dataSize);
            return true;
        }
    };

    // ---------------------------------------------------------------- technique set
    class TechniqueSetConverter final : public Mw2Converter<IW5::AssetTechniqueSet>
    {
    public:
        using Mw2Converter::Mw2Converter;

        AssetCreationResult CreateAsset(const std::string& assetName, AssetCreationContext& context) override
        {
            const auto* src = FindMw2Asset<IW4::MaterialTechniqueSet>(assetName);
            if (!src)
                return AssetCreationResult::NoAction();

            con::warn("Technique set \"{}\" does not exist in the MW3 zones given with -l, converting the MW2 one (MW2 shaders: lighting may differ)",
                      assetName);

            auto* set = m_memory.Alloc<IW5::MaterialTechniqueSet>();
            set->name = m_memory.Dup(assetName.c_str());
            set->worldVertFormat = src->worldVertFormat;
            AssetRegistration<IW5::AssetTechniqueSet> registration(assetName, set);

            for (auto i = 0u; i < IW5::mw2::IW4_TECHNIQUE_COUNT; i++)
            {
                if (src->techniques[i])
                    set->techniques[IW5::mw2::Iw4ToIw5TechniqueIndex(i)] = ConvertTechnique(*src->techniques[i], context, registration);
            }
            for (auto i = 0u; i < IW5::mw2::IW5_TECHNIQUE_COUNT; i++)
            {
                const auto fallback = IW5::mw2::Iw5FallbackSlot(i);
                if (!set->techniques[i] && fallback >= 0)
                    set->techniques[i] = set->techniques[fallback];
            }

            return AssetCreationResult::Success(context.AddAsset(std::move(registration)));
        }

    private:
        IW5::MaterialTechnique* ConvertTechnique(const IW4::MaterialTechnique& src, AssetCreationContext& context, GenericAssetRegistration& registration)
        {
            const auto size = offsetof(IW5::MaterialTechnique, passArray) + sizeof(IW5::MaterialPass) * src.passCount;
            auto* tech = static_cast<IW5::MaterialTechnique*>(m_memory.AllocRaw(size));
            std::memcpy(tech, &src, size);
            for (auto p = 0u; p < src.passCount; p++)
            {
                const auto& sp = src.passArray[p];
                auto& dp = tech->passArray[p];
                dp.vertexDecl = sp.vertexDecl ? LoadDep<IW5::AssetVertexDecl>(sp.vertexDecl->name, context, registration) : nullptr;
                dp.vertexShader = sp.vertexShader ? LoadDep<IW5::AssetVertexShader>(sp.vertexShader->name, context, registration) : nullptr;
                dp.pixelShader = sp.pixelShader ? LoadDep<IW5::AssetPixelShader>(sp.pixelShader->name, context, registration) : nullptr;
            }
            return tech;
        }

        template<typename Asset>
        typename Asset::Type* LoadDep(const char* name, AssetCreationContext& context, GenericAssetRegistration& registration)
        {
            if (!name)
                return nullptr;
            auto* info = context.LoadDependency<Asset>(AssetName(name));
            if (!info)
                return nullptr;
            registration.AddDependency(info);
            return info->Asset();
        }
    };

    // ---------------------------------------------------------------- material
    class MaterialConverter final : public Mw2Converter<IW5::AssetMaterial>
    {
    public:
        using Mw2Converter::Mw2Converter;

        AssetCreationResult CreateAsset(const std::string& assetName, AssetCreationContext& context) override
        {
            const auto* src = FindMw2Asset<IW4::Material>(assetName);
            if (!src)
                return AssetCreationResult::NoAction();

            auto* mat = m_memory.Alloc<IW5::Material>();
            AssetRegistration<IW5::AssetMaterial> registration(assetName, mat);

            mat->info.name = m_memory.Dup(assetName.c_str());
            mat->info.gameFlags = src->info.gameFlags;
            mat->info.sortKey = src->info.sortKey;
            mat->info.textureAtlasRowCount = src->info.textureAtlasRowCount;
            mat->info.textureAtlasColumnCount = src->info.textureAtlasColumnCount;
            mat->info.drawSurf.packed = 0; // filled by the game (zero in MW3 zones)
            mat->info.surfaceTypeBits = src->info.surfaceTypeBits;

            std::memset(mat->stateBitsEntry, 0xFF, sizeof(mat->stateBitsEntry));
            for (auto i = 0u; i < IW5::mw2::IW4_TECHNIQUE_COUNT; i++)
                mat->stateBitsEntry[IW5::mw2::Iw4ToIw5TechniqueIndex(i)] = src->stateBitsEntry[i];
            for (auto i = 0u; i < IW5::mw2::IW5_TECHNIQUE_COUNT; i++)
            {
                const auto fallback = IW5::mw2::Iw5FallbackSlot(i);
                if (static_cast<unsigned char>(mat->stateBitsEntry[i]) == 0xFF && fallback >= 0)
                    mat->stateBitsEntry[i] = mat->stateBitsEntry[fallback];
            }

            mat->textureCount = src->textureCount;
            mat->constantCount = src->constantCount;
            mat->stateBitsCount = src->stateBitsCount;
            mat->stateFlags = src->stateFlags;
            mat->cameraRegion = src->cameraRegion;

            if (src->techniqueSet && src->techniqueSet->name)
            {
                auto* techset = context.LoadDependency<IW5::AssetTechniqueSet>(ResolveTechniqueSetName(AssetName(src->techniqueSet->name)));
                if (!techset)
                {
                    con::error("Material \"{}\": technique set \"{}\" not found in MW3 or MW2 zones", assetName, src->techniqueSet->name);
                    return AssetCreationResult::Failure();
                }
                registration.AddDependency(techset);
                mat->techniqueSet = techset->Asset();
            }

            if (src->textureTable && src->textureCount)
            {
                mat->textureTable = m_memory.Alloc<IW5::MaterialTextureDef>(src->textureCount);
                for (auto t = 0u; t < src->textureCount; t++)
                {
                    const auto& st = src->textureTable[t];
                    auto& dt = mat->textureTable[t];
                    dt.nameHash = st.nameHash;
                    dt.nameStart = st.nameStart;
                    dt.nameEnd = st.nameEnd;
                    std::memcpy(&dt.samplerState, &st.samplerState, sizeof(dt.samplerState));
                    dt.semantic = st.semantic;
                    if (st.semantic == IW4::TS_WATER_MAP)
                        dt.u.water = st.u.water ? ConvertWater(*st.u.water, context, registration) : nullptr;
                    else if (st.u.image && st.u.image->name)
                    {
                        auto* image = LoadImageDependency(AssetName(st.u.image->name), context);
                        if (!image)
                        {
                            con::error("Material \"{}\": image \"{}\" not found", assetName, st.u.image->name);
                            return AssetCreationResult::Failure();
                        }
                        registration.AddDependency(image);
                        dt.u.image = image->Asset();
                    }
                }
            }

            if (src->constantTable && src->constantCount)
            {
                mat->constantTable = m_memory.Alloc<IW5::MaterialConstantDef>(src->constantCount);
                std::memcpy(mat->constantTable, src->constantTable, sizeof(IW5::MaterialConstantDef) * src->constantCount);
            }

            if (src->stateBitsTable && src->stateBitsCount)
            {
                mat->stateBitsTable = m_memory.Alloc<IW5::GfxStateBits>(src->stateBitsCount);
                std::memcpy(mat->stateBitsTable, src->stateBitsTable, sizeof(IW5::GfxStateBits) * src->stateBitsCount);
            }

            return AssetCreationResult::Success(context.AddAsset(std::move(registration)));
        }

    private:
        IW5::water_t* ConvertWater(const IW4::water_t& src, AssetCreationContext& context, GenericAssetRegistration& registration)
        {
            auto* water = m_memory.Alloc<IW5::water_t>();
            water->writable.floatTime = src.writable.floatTime;
            water->M = src.M;
            water->N = src.N;
            water->Lx = src.Lx;
            water->Lz = src.Lz;
            water->gravity = src.gravity;
            water->windvel = src.windvel;
            water->winddir[0] = src.winddir[0];
            water->winddir[1] = src.winddir[1];
            water->amplitude = src.amplitude;
            std::memcpy(water->codeConstant, src.codeConstant, sizeof(water->codeConstant));

            const auto count = static_cast<size_t>(src.M > 0 && src.N > 0 ? src.M * src.N : 0);
            if (count && src.H0)
            {
                std::vector<IW5::complex_s> h0(count);
                for (auto i = 0u; i < count; i++)
                {
                    h0[i].real = src.H0[i].real;
                    h0[i].imag = src.H0[i].imag;
                }
                IW5::SetWaterH0(*water, h0, m_memory); // H0X/H0Y on x64, H0 on x86
            }
            if (count && src.wTerm)
            {
                water->wTerm = m_memory.Alloc<float>(count);
                std::memcpy(water->wTerm, src.wTerm, sizeof(float) * count);
            }
            if (src.image && src.image->name)
            {
                auto* image = context.LoadDependency<IW5::AssetImage>(AssetName(src.image->name));
                if (image)
                {
                    registration.AddDependency(image);
                    water->image = image->Asset();
                }
            }
            return water;
        }
    };
} // namespace

namespace IW5::mw2
{
    void AddMw2MainFolder(const std::string& folder)
    {
        Mw2MainFolders().emplace_back(folder);
    }

    const std::vector<std::string>& GetMw2MainFolders()
    {
        return Mw2MainFolders();
    }

    void ConfigureMw2Converters(AssetCreatorCollection& collection, Zone& zone, MemoryManager& memory)
    {
        collection.AddAssetCreator(std::make_unique<ImageConverter>(memory));
        ConfigureMw2ModelConverters(collection, zone, memory);
        ConfigureMw2SoundConverters(collection, memory);
        ConfigureMw2FxConverters(collection, memory);
        ConfigureMw2WeaponConverters(collection, zone, memory);
        collection.AddAssetCreator(std::make_unique<MaterialConverter>(memory));
        collection.AddAssetCreator(std::make_unique<TechniqueSetConverter>(memory));
        collection.AddAssetCreator(std::make_unique<CopyConverter<IW5::AssetVertexShader, IW4::MaterialVertexShader>>(memory));
        collection.AddAssetCreator(std::make_unique<CopyConverter<IW5::AssetPixelShader, IW4::MaterialPixelShader>>(memory));
        collection.AddAssetCreator(std::make_unique<CopyConverter<IW5::AssetVertexDecl, IW4::MaterialVertexDeclaration>>(memory));
    }
} // namespace IW5::mw2
