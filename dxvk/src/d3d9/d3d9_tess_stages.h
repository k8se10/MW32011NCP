#pragma once

#include <string>
#include <vector>

#include <ir/ir_builder.h>

namespace dxvk {

  /**
   * \brief One vertex-shader output as seen by the tessellation stages
   */
  struct D3D9TessIoVar {
    std::string semantic;           ///< Semantic name (ignored for the position built-in)
    uint32_t    semanticIndex = 0u;
    uint32_t    location      = 0u;
    uint32_t    component     = 0u;
    uint32_t    componentCount = 4u;
    bool        isPosition    = false; ///< The clip-space position built-in
  };

  /**
   * \brief Tunables baked into the tessellation stages
   */
  struct D3D9TessConfig {
    float strength       = 1.0f;  ///< 0 = flat subdivision, 1 = full PN curvature
    float maxFactor      = 8.0f;  ///< Upper bound for every tessellation factor
    float segmentsPerNdc = 60.0f; ///< Edge segments per NDC unit of on-screen edge length
    bool  clockwise      = true;  ///< Winding of the generated triangles (D3D convention)
  };

  /**
   * \brief Reads the outputs of an augmented vertex shader's IR
   */
  std::vector<D3D9TessIoVar> D3D9CollectTessVertexOutputs(
    const dxbc_spv::ir::Builder&      vsBuilder);

  /**
   * \brief Checks that the outputs contain position and the augmentation outputs
   */
  bool D3D9IsTessCompatible(
    const std::vector<D3D9TessIoVar>& outputs);

  /**
   * \brief Builds the hull (tessellation control) shader
   *
   * Passes every vertex output through per control point and computes
   * per-edge factors from the on-screen length of each edge.
   * \returns \c false if the outputs aren't tessellation-compatible
   */
  bool D3D9BuildTessControlShader(
          dxbc_spv::ir::Builder&      builder,
    const std::vector<D3D9TessIoVar>& outputs,
    const D3D9TessConfig&             config,
    const char*                       name);

  /**
   * \brief Builds the domain (tessellation evaluation) shader
   *
   * Blends every vertex output linearly and places the vertex on the PN
   * triangle surface, mapped to clip space through the vertex shader's own
   * transform (reconstructed from the augmentation outputs).
   * \returns \c false if the outputs aren't tessellation-compatible
   */
  bool D3D9BuildTessEvaluationShader(
          dxbc_spv::ir::Builder&      builder,
    const std::vector<D3D9TessIoVar>& outputs,
    const D3D9TessConfig&             config,
    const char*                       name);

}
