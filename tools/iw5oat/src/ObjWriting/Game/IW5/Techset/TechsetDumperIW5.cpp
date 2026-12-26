#include "TechsetDumperIW5.h"

#include <nlohmann/json.hpp>

#include <format>
#include <string>

using namespace IW5;
using json = nlohmann::json;

namespace
{
    std::string Name(const char* s)
    {
        return s ? (*s == ',' ? s + 1 : s) : "";
    }

    template<typename Shader> std::string Program(AssetDumpingContext& context, const Shader* shader, const char* kind)
    {
        if (!shader)
            return "";
        const auto name = Name(shader->name);
        if (shader->prog.loadDef.program)
        {
            const auto file = context.OpenAssetFile(std::format("shader_bin/{}.{}", name, kind));
            if (file)
                file->write(static_cast<const char*>(static_cast<const void*>(shader->prog.loadDef.program)), shader->prog.loadDef.programSize * 4);
        }
        return name;
    }
} // namespace

namespace techset
{
    DumperIW5::DumperIW5(const AssetPool<AssetTechniqueSet::Type>& pool)
        : AbstractAssetDumper(pool)
    {
    }

    void DumperIW5::DumpAsset(AssetDumpingContext& context, const XAssetInfo<AssetTechniqueSet::Type>& asset)
    {
        const auto* set = asset.Asset();
        json j;
        j["name"] = asset.m_name;
        j["worldVertFormat"] = set->worldVertFormat;
        j["remapped"] = set->remappedTechniqueSet ? Name(set->remappedTechniqueSet->name) : "";
        for (auto i = 0u; i < std::size(set->techniques); i++)
        {
            const auto* t = set->techniques[i];
            if (!t)
                continue;
            json o;
            o["name"] = Name(t->name);
            o["flags"] = t->flags;
            for (auto n = 0u; n < t->passCount; n++)
            {
                const auto& p = t->passArray[n];
                json q;
                q["decl"] = p.vertexDecl ? Name(p.vertexDecl->name) : "";
                q["vs"] = Program(context, p.vertexShader, "vso");
                q["ps"] = Program(context, p.pixelShader, "pso");
                q["counts"] = {p.perPrimArgCount, p.perObjArgCount, p.stableArgCount};
                q["customSamplers"] = p.customSamplerFlags;
                q["args"] = json::array();
                for (auto a = 0; a < p.perPrimArgCount + p.perObjArgCount + p.stableArgCount; a++)
                {
                    const auto& arg = p.args[a];
                    json r{{"type", arg.type}, {"dest", arg.dest}};
                    switch (arg.type)
                    {
                    case MTL_ARG_CODE_VERTEX_CONST:
                    case MTL_ARG_CODE_PIXEL_CONST:
                        r["code"] = {arg.u.codeConst.index, arg.u.codeConst.firstRow, arg.u.codeConst.rowCount};
                        break;
                    case MTL_ARG_CODE_PIXEL_SAMPLER:
                        r["sampler"] = arg.u.codeSampler;
                        break;
                    case MTL_ARG_LITERAL_VERTEX_CONST:
                    case MTL_ARG_LITERAL_PIXEL_CONST:
                        if (arg.u.literalConst)
                            r["literal"] = {(*arg.u.literalConst)[0], (*arg.u.literalConst)[1], (*arg.u.literalConst)[2], (*arg.u.literalConst)[3]};
                        break;
                    default:
                        r["hash"] = arg.u.nameHash;
                        break;
                    }
                    q["args"].push_back(std::move(r));
                }
                o["passes"].push_back(std::move(q));
            }
            j["techniques"][std::to_string(i)] = std::move(o);
        }
        if (const auto file = context.OpenAssetFile(std::format("techset/{}.json", asset.m_name)))
            *file << j.dump(1);
    }
} // namespace techset
