#include "d3d9_tess_vs_pass.h"

#include <cctype>
#include <string>
#include <unordered_map>
#include <vector>

namespace dxvk {

  namespace {

    using namespace dxbc_spv;

    bool semanticIs(const std::string& name, const char* expected) {
      size_t i = 0u;
      for (; expected[i]; i++) {
        if (i >= name.size() || std::tolower(uint8_t(name[i])) != expected[i])
          return false;
      }
      return i == name.size();
    }

    /* Finds the declaration carrying the given semantic name and index 0. */
    ir::SsaDef findSemanticDecl(const ir::Builder& builder, ir::OpCode declOp, const char* semantic) {
      auto [a, b] = builder.getDeclarations();

      for (auto iter = a; iter != b; iter++) {
        if (iter->getOpCode() != ir::OpCode::eSemantic)
          continue;

        uint32_t lit = iter->getFirstLiteralOperandIndex();
        if (uint32_t(iter->getOperand(lit)) != 0u)
          continue;
        if (!semanticIs(iter->getLiteralString(lit + 1u), semantic))
          continue;

        auto decl = ir::SsaDef(iter->getOperand(0u));
        if (builder.getOp(decl).getOpCode() == declOp)
          return decl;
      }

      return ir::SsaDef();
    }

    ir::SsaDef findPositionOutput(const ir::Builder& builder) {
      auto [a, b] = builder.getDeclarations();

      for (auto iter = a; iter != b; iter++) {
        if (iter->getOpCode() == ir::OpCode::eDclOutputBuiltIn
         && ir::BuiltIn(iter->getOperand(iter->getFirstLiteralOperandIndex())) == ir::BuiltIn::ePosition)
          return iter->getDef();
      }

      return ir::SsaDef();
    }

    bool getConstantU32(const ir::Builder& builder, ir::SsaDef def, uint32_t& value) {
      if (!def)
        return false;

      const auto& op = builder.getOp(def);
      if (!op.isConstant() || op.getOperandCount() != 1u)
        return false;

      value = uint32_t(op.getOperand(0u));
      return true;
    }

  }


  bool D3D9AugmentVertexShaderForTessellation(
          dxbc_spv::ir::Builder&    builder,
    const D3D9TessNormalDecode&     decode) {
    using namespace dxbc_spv;

    /* Locate the vertex entry point and its function */
    ir::SsaDef entryPoint = { };
    ir::SsaDef mainFunc = { };

    { auto [a, b] = builder.getDeclarations();

      for (auto iter = a; iter != b; iter++) {
        if (iter->getOpCode() != ir::OpCode::eEntryPoint)
          continue;

        auto stage = ir::ShaderStage(iter->getOperand(iter->getFirstLiteralOperandIndex()));
        if (stage != ir::ShaderStage::eVertex)
          return false;

        entryPoint = iter->getDef();
        mainFunc = ir::SsaDef(iter->getOperand(0u));
      }
    }

    if (!entryPoint || !mainFunc)
      return false;

    auto positionIn  = findSemanticDecl(builder, ir::OpCode::eDclInput, "position");
    auto normalIn    = findSemanticDecl(builder, ir::OpCode::eDclInput, "normal");
    auto positionOut = findPositionOutput(builder);

    if (!positionIn || !normalIn || !positionOut)
      return false;

    /* Gather the body of main and reject what the copy can't handle */
    std::vector<ir::SsaDef> body;
    ir::SsaDef funcEnd = { };

    for (auto def = builder.getNext(mainFunc); def; def = builder.getNext(def)) {
      const auto& op = builder.getOp(def);

      if (op.getOpCode() == ir::OpCode::eFunctionEnd) {
        funcEnd = def;
        break;
      }

      if (op.getOpCode() == ir::OpCode::eFunctionCall && !op.getType().isVoidType())
        return false; // dynamic input reads (loadInputDynamic) may read the position

      if (op.getOpCode() == ir::OpCode::eInputLoad
       && ir::SsaDef(op.getOperand(0u)) == positionIn) {
        uint32_t component;
        if (!getConstantU32(builder, ir::SsaDef(op.getOperand(1u)), component))
          return false;
      }

      body.push_back(def);
    }

    if (!funcEnd)
      return false;

    /* New outputs, linked to the tessellation stages by semantic */
    auto f32   = ir::Type(ir::ScalarType::eF32);
    auto f32x3 = ir::Type(ir::ScalarType::eF32, 3u);
    auto f32x4 = ir::Type(ir::ScalarType::eF32, 4u);

    // Locations are reassigned by semantic when stages are linked; pick ones
    // the SM3 converter never uses so the unlinked shader stays valid.
    auto outP = builder.add(ir::Op::DclOutput(f32x3, entryPoint, 29u, 0u));
    auto outN = builder.add(ir::Op::DclOutput(f32x3, entryPoint, 30u, 0u));
    auto outQ = builder.add(ir::Op::DclOutput(f32x4, entryPoint, 31u, 0u));
    builder.add(ir::Op::Semantic(outP, 0u, D3D9TessSemanticObjectPos));
    builder.add(ir::Op::Semantic(outN, 0u, D3D9TessSemanticObjectNrm));
    builder.add(ir::Op::Semantic(outQ, 0u, D3D9TessSemanticClipOffset));

    /* Pre-code: P, decoded N, P + N, appended after the original body */
    auto emit = [&] (ir::Op op) { return builder.addBefore(funcEnd, std::move(op)); };

    ir::SsaDef p[3], raw[4], n[3], pn[3];

    for (uint32_t c = 0u; c < 3u; c++)
      p[c] = emit(ir::Op::InputLoad(f32, positionIn, builder.makeConstant(c)));

    for (uint32_t c = 0u; c < 4u; c++) {
      auto load = emit(ir::Op::InputLoad(f32, normalIn, builder.makeConstant(c)));
      raw[c] = emit(ir::Op::FMad(f32, load,
        builder.makeConstant(decode.scale[c]),
        builder.makeConstant(decode.bias[c])));
    }

    for (uint32_t c = 0u; c < 3u; c++) {
      n[c] = decode.multiplyByW
        ? emit(ir::Op::FMul(f32, raw[c], raw[3u]))
        : raw[c];
      pn[c] = emit(ir::Op::FAdd(f32, p[c], n[c]));
    }

    for (uint32_t c = 0u; c < 3u; c++) {
      emit(ir::Op::OutputStore(outP, builder.makeConstant(c), p[c]));
      emit(ir::Op::OutputStore(outN, builder.makeConstant(c), n[c]));
    }

    /* Copy of the body evaluated at P + N. Operands are remapped in a second
     * pass so that forward references (structured control flow) resolve. */
    std::unordered_map<ir::SsaDef, ir::SsaDef> remap;
    std::vector<ir::SsaDef> copies;

    for (auto def : body) {
      const auto& op = builder.getOp(def);

      if (op.getOpCode() == ir::OpCode::eInputLoad
       && ir::SsaDef(op.getOperand(0u)) == positionIn) {
        uint32_t component = 0u;
        getConstantU32(builder, ir::SsaDef(op.getOperand(1u)), component);

        if (component < 3u) {
          remap.insert({ def, pn[component] });
          continue;
        }
      }

      if (op.getOpCode() == ir::OpCode::eOutputStore) {
        if (ir::SsaDef(op.getOperand(0u)) != positionOut)
          continue;

        ir::Op copy = op;
        copy.setOperand(0u, outQ);
        auto def2 = emit(std::move(copy));
        copies.push_back(def2);
        continue;
      }

      if (op.getOpCode() == ir::OpCode::eFunctionCall)
        continue; // void helpers (clip planes, dynamic output stores)

      auto def2 = emit(ir::Op(op));
      remap.insert({ def, def2 });
      copies.push_back(def2);
    }

    for (auto def2 : copies) {
      ir::Op op = builder.getOp(def2);
      bool changed = false;

      for (uint32_t i = 0u; i < op.getFirstLiteralOperandIndex(); i++) {
        auto entry = remap.find(ir::SsaDef(op.getOperand(i)));

        if (entry != remap.end()) {
          op.setOperand(i, entry->second);
          changed = true;
        }
      }

      if (changed)
        builder.rewriteOp(def2, std::move(op));
    }

    return true;
  }

}
