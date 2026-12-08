#pragma once

#include <ir/ir_builder.h>

namespace dxvk {

  /**
   * \brief How the host's NORMAL vertex input decodes to an object-space normal
   *
   * n = (v * scale + bias).xyz, multiplied by (v * scale + bias).w when
   * multiplyByW is set. The identity decode (scale 1, bias 0, no w multiply)
   * fits a plain float3 normal. Packed formats are described by the host.
   */
  struct D3D9TessNormalDecode {
    float scale[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
    float bias[4]  = { 0.0f, 0.0f, 0.0f, 0.0f };
    bool  multiplyByW = false;
  };

  /* Semantics of the extra vertex outputs the tessellation stages read. */
  constexpr const char* D3D9TessSemanticObjectPos   = "DXVK_TESS_P"; ///< float3 object-space position
  constexpr const char* D3D9TessSemanticObjectNrm   = "DXVK_TESS_N"; ///< float3 decoded object-space normal
  constexpr const char* D3D9TessSemanticClipOffset  = "DXVK_TESS_Q"; ///< float4 clip position of P + N

  /**
   * \brief Prepares a converted SM3 vertex shader for curved-surface tessellation
   *
   * Runs on the IR straight after SM3 conversion, before any lowering.
   * Adds three outputs: the object-space position P, the decoded normal N,
   * and the clip-space position the shader produces for P + N. The last one
   * is computed by appending a copy of the shader body in which every read
   * of the position input returns P + N and only the position output is
   * kept (redirected to the new output).
   *
   * With the corner values of those outputs the evaluation stage can apply
   * the shader's own position transform to any curved point, provided that
   * transform is affine in the position input for a given draw (true when
   * skinning is done on the CPU or not at all).
   *
   * \returns \c false (and leaves the IR untouched) when the shader has no
   *    POSITION0/NORMAL0 input, reads inputs with relative addressing, or
   *    has no position output.
   */
  bool D3D9AugmentVertexShaderForTessellation(
          dxbc_spv::ir::Builder&    builder,
    const D3D9TessNormalDecode&     decode);

}
