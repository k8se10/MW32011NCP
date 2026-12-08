#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace dxvk {

  /**
   * \brief One indexed triangle-list draw, as seen by the patch builder
   *
   * MW32011DXVK fork (MW32011NCP known_issues issue #3): input for building
   * crack-free (PN-AEN) tessellation patches on the CPU.
   */
  struct D3D9TessPatchSource {
    const void*     indices        = nullptr; ///< First index of the draw
    bool            index32        = false;
    uint32_t        triangleCount  = 0u;
    const uint8_t*  vertexData     = nullptr; ///< Start of the vertex buffer storage
    size_t          vertexDataSize = 0u;      ///< Readable bytes at vertexData
    size_t          positionOffset = 0u;      ///< Stream offset plus the POSITION0 element offset
    uint32_t        stride         = 0u;
    int32_t         baseVertex     = 0;
  };

  /**
   * \brief Builds 9-point patches for crack-free curved surfaces
   *
   * Patch t is { c0, c1, c2, a0, a1, b1, b2, d2, d0 }: the triangle's own
   * corners, then per edge (0-1, 1-2, 2-0) the vertices of the neighbouring
   * triangle that sit at the same two positions (a0 matches c0, a1 matches
   * c1, and so on). An edge without a neighbour repeats its own corners.
   *
   * Vertices are matched by the exact bits of their position, so vertices
   * that were split for a hard edge or a UV seam still find each other.
   * Index values are copied unchanged, so the patches draw with the same
   * base vertex as the original draw. Vertices outside the readable data
   * never get a neighbour.
   */
  void D3D9BuildTessAdjacencyPatches(
    const D3D9TessPatchSource&  source,
          std::vector<uint32_t>& patches);

}
