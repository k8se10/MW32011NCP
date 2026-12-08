// Offline test harness for the D3D9 tessellation shader passes.
// Converts SM3 vertex shader bytecode (.cso), runs the augmentation pass,
// legalizes the IR and emits SPIR-V, so the result can be checked with
// spirv-val without running a game.
//
// Usage: tess_harness <in.cso> <out-prefix> [--ir]
// Writes <out-prefix>.vs.spv, .hs.spv and .ds.spv.
#include <fstream>
#include <iostream>
#include <iterator>
#include <vector>

#include <ir/ir_builder.h>
#include <ir/ir_disasm.h>
#include <ir/ir_legalize.h>
#include <ir/passes/ir_pass_lower_io.h>
#include <sm3/sm3_converter.h>
#include <spirv/spirv_builder.h>
#include <util/util_byte_stream.h>

#include "../../src/d3d9/d3d9_tess_vs_pass.h"
#include "../../src/d3d9/d3d9_tess_stages.h"

using namespace dxbc_spv;

static bool emitSpirv(ir::Builder builder, const std::string& path) {
  { ir::LowerIoPass pass(builder);
    uint32_t cbv = 0u;
    pass.lowerLegacyBuiltInToCbv(ir::BuiltIn::eLegacyConstFloat, 0u, cbv++);
    pass.lowerLegacyBuiltInToCbv(ir::BuiltIn::eLegacyConstInt, 0u, cbv++);
    pass.lowerLegacyBuiltInToCbv(ir::BuiltIn::eLegacyConstBool, 0u, cbv++);
    pass.lowerLegacyBuiltInToCbv(ir::BuiltIn::eLegacyAlphaTest, 0u, cbv++);
    pass.lowerLegacyBuiltInToCbv(ir::BuiltIn::eLegacyFog, 0u, cbv++);
    pass.lowerLegacyBuiltInToCbv(ir::BuiltIn::eLegacyClipPlanes, 0u, cbv++);
    pass.lowerLegacyBuiltInToCbv(ir::BuiltIn::eLegacyPointArgs, 0u, cbv++);
    pass.lowerLegacyBuiltInToCbv(ir::BuiltIn::eLegacySamplerState, 0u, cbv++);
    pass.lowerLegacyBuiltInToCbv(ir::BuiltIn::eLegacyTextureStage, 0u, cbv++);
  }

  spirv::BasicResourceMapping mapping = { };
  spirv::SpirvBuilder::Options spirvOptions = { };
  spirvOptions.includeDebugNames = true;
  spirvOptions.supportedRoundModesF16 = spirvOptions.supportedRoundModesF32 =
  spirvOptions.supportedRoundModesF64 = ir::RoundMode::eNearestEven | ir::RoundMode::eZero;
  spirvOptions.supportedDenormModesF16 = spirvOptions.supportedDenormModesF32 =
  spirvOptions.supportedDenormModesF64 = ir::DenormMode::eFlush | ir::DenormMode::ePreserve;

  spirv::SpirvBuilder spirvBuilder(builder, mapping, spirvOptions);
  spirvBuilder.buildSpirvBinary();

  size_t size = 0u;
  spirvBuilder.getSpirvBinary(size, nullptr);
  std::vector<char> spv(size);
  spirvBuilder.getSpirvBinary(size, spv.data());

  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out.write(spv.data(), spv.size());
  return bool(out);
}

int main(int argc, char** argv) {
  if (argc < 3) {
    std::cerr << "usage: tess_harness <in.cso> <out.spv> [--ir] [--crack-free]" << std::endl;
    return 2;
  }

  std::ifstream in(argv[1], std::ios::binary);
  std::vector<uint8_t> data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());

  ir::Builder builder;
  util::ByteReader reader(data.data(), data.size());
  sm3::Converter::Options sm3Options = { };
  sm3Options.includeDebugNames = true;
  sm3::Converter converter(reader, sm3Options);

  if (!converter.convertShader(builder)) {
    std::cerr << "convert failed" << std::endl;
    return 1;
  }

  // IW5 packed unit vector: (b.xyz/127 - 1) * (b.w/255 + 192/255)
  dxvk::D3D9TessNormalDecode decode;
  for (int i = 0; i < 3; i++) { decode.scale[i] = 1.0f / 127.0f; decode.bias[i] = -1.0f; }
  decode.scale[3] = 1.0f / 255.0f; decode.bias[3] = 192.0f / 255.0f;
  decode.multiplyByW = true;

  bool augmented = dxvk::D3D9AugmentVertexShaderForTessellation(builder, decode);
  std::cout << "augmented: " << (augmented ? "yes" : "no") << std::endl;

  bool dumpIr = argc > 3 && std::string(argv[3]) == "--ir";
  auto outputsEarly = dxvk::D3D9CollectTessVertexOutputs(builder);

  ir::CompileOptions compileOptions = { };
  ir::legalizeIr(builder, compileOptions);

  if (dumpIr) {
    ir::Disassembler::Options disasmOptions = { };
    disasmOptions.useDebugNames = true;
    ir::Disassembler disassembler(builder, disasmOptions);
    disassembler.disassemble(std::cout);
  }

  auto& outputs = outputsEarly;
  std::cout << "vertex outputs:";
  for (const auto& var : outputs)
    std::cout << " " << (var.isPosition ? std::string("SV_POSITION") : var.semantic + std::to_string(var.semanticIndex))
              << "@" << var.location << "x" << var.componentCount;
  std::cout << std::endl << "tess compatible: " << (dxvk::D3D9IsTessCompatible(outputs) ? "yes" : "no") << std::endl;

  std::string prefix = argv[2];
  bool ok = emitSpirv(builder, prefix + ".vs.spv");

  if (!augmented || !dxvk::D3D9IsTessCompatible(outputs))
    return 3;

  dxvk::D3D9TessConfig config;

  for (int i = 3; i < argc; i++) {
    if (std::string(argv[i]) == "--crack-free")
      config.adjacentNormals = true;
  }

  ir::Builder hs;
  ok &= dxvk::D3D9BuildTessControlShader(hs, outputs, config, "tess_hs");
  if (argc > 3 && std::string(argv[3]) == "--ir-raw") { ir::Disassembler d(hs, { }); d.disassemble(std::cout); }
  ir::legalizeIr(hs, compileOptions);
  if (dumpIr) { ir::Disassembler d(hs, { }); d.disassemble(std::cout); }
  ok &= emitSpirv(hs, prefix + ".hs.spv");

  ir::Builder ds;
  ok &= dxvk::D3D9BuildTessEvaluationShader(ds, outputs, config, "tess_ds");
  ir::legalizeIr(ds, compileOptions);
  if (dumpIr) { ir::Disassembler d(ds, { }); d.disassemble(std::cout); }
  ok &= emitSpirv(ds, prefix + ".ds.spv");

  return augmented && ok ? 0 : 3;
}
