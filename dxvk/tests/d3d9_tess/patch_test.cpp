// Offline check of D3D9BuildTessAdjacencyPatches (MW32011DXVK fork).
// Build: g++ -std=c++20 -O1 -I../../src/d3d9 patch_test.cpp ../../src/d3d9/d3d9_tess_patch.cpp -o patch_test.exe
#include "d3d9_tess_patch.h"

#include <cstdio>
#include <cstring>

namespace {

  int failures = 0;

  void expect(bool ok, const char* what) {
    if (!ok) {
      std::printf("FAIL: %s\n", what);
      failures++;
    }
  }

  struct Vertex { float pos[3]; float pad; };

  std::vector<uint32_t> build(const std::vector<Vertex>& verts, const std::vector<uint16_t>& indices, int32_t base = 0) {
    dxvk::D3D9TessPatchSource src;
    src.indices = indices.data();
    src.index32 = false;
    src.triangleCount = uint32_t(indices.size() / 3u);
    src.vertexData = reinterpret_cast<const uint8_t*>(verts.data());
    src.vertexDataSize = verts.size() * sizeof(Vertex);
    src.positionOffset = 0u;
    src.stride = sizeof(Vertex);
    src.baseVertex = base;

    std::vector<uint32_t> patches;
    dxvk::D3D9BuildTessAdjacencyPatches(src, patches);
    return patches;
  }

}

int main() {
  // Two triangles sharing edge (1,2) through split vertices: triangle A uses
  // 0,1,2; triangle B uses its own copies 3 (= pos of 2) and 4 (= pos of 1).
  {
    std::vector<Vertex> v = {
      {{0,0,0}}, {{1,0,0}}, {{0,1,0}},   // A
      {{0,1,0}}, {{1,0,0}}, {{1,1,0}},   // B: 3 = pos 2, 4 = pos 1
    };
    std::vector<uint16_t> idx = { 0,1,2,  3,4,5 };
    auto p = build(v, idx);
    // A: edge 1 runs corner 1 (idx 1) -> corner 2 (idx 2); neighbour B has 4 at pos(1), 3 at pos(2)
    expect(p[0] == 0 && p[1] == 1 && p[2] == 2, "A corners");
    expect(p[5] == 4 && p[6] == 3, "A edge 1-2 neighbour vertices");
    expect(p[3] == 0 && p[4] == 1, "A edge 0-1 boundary repeats own");
    expect(p[7] == 2 && p[8] == 0, "A edge 2-0 boundary repeats own");
    // B: edge 0 runs 3 (pos 2) -> 4 (pos 1); neighbour A has 2 at pos(2), 1 at pos(1)
    expect(p[9 + 3] == 2 && p[9 + 4] == 1, "B edge 0-1 neighbour vertices");
  }

  // Shared (smooth) vertices: neighbour indices equal own indices
  {
    std::vector<Vertex> v = { {{0,0,0}}, {{1,0,0}}, {{0,1,0}}, {{1,1,0}} };
    std::vector<uint16_t> idx = { 0,1,2,  2,1,3 };
    auto p = build(v, idx);
    expect(p[5] == 1 && p[6] == 2, "shared edge keeps shared vertices");
  }

  // -0.0 matches 0.0
  {
    std::vector<Vertex> v = { {{0,0,0}}, {{1,0,0}}, {{0,1,0}}, {{-0.0f,1,0}}, {{1,0,0}}, {{1,1,0}} };
    std::vector<uint16_t> idx = { 0,1,2,  3,4,5 };
    auto p = build(v, idx);
    expect(p[5] == 4 && p[6] == 3, "negative zero matches");
  }

  // Out-of-range vertices never match and don't crash
  {
    std::vector<Vertex> v = { {{0,0,0}}, {{1,0,0}}, {{0,1,0}} };
    std::vector<uint16_t> idx = { 0,1,2,  2,1,9 };
    auto p = build(v, idx);
    expect(p[9 + 0] == 2 && p[9 + 2] == 9, "out-of-range corner kept");
    expect((p[5] == 2 && p[6] == 1) || (p[5] == 1 && p[6] == 2), "in-range edge still pairs");
  }

  // Base vertex applies to position lookups, not to the stored indices
  {
    std::vector<Vertex> v = { {{9,9,9}}, {{0,0,0}}, {{1,0,0}}, {{0,1,0}}, {{0,1,0}}, {{1,0,0}}, {{1,1,0}} };
    std::vector<uint16_t> idx = { 0,1,2,  3,4,5 };
    auto p = build(v, idx, 1);
    expect(p[0] == 0 && p[5] == 4 && p[6] == 3, "base vertex");
  }

  // Closed cube from 24 split vertices (6 faces x 4): every edge finds a neighbour
  {
    const float c[8][3] = { {0,0,0},{1,0,0},{1,1,0},{0,1,0},{0,0,1},{1,0,1},{1,1,1},{0,1,1} };
    const int faces[6][4] = { {0,3,2,1},{4,5,6,7},{0,1,5,4},{2,3,7,6},{1,2,6,5},{0,4,7,3} };
    std::vector<Vertex> v;
    std::vector<uint16_t> idx;
    for (auto& f : faces) {
      uint16_t b = uint16_t(v.size());
      for (int k = 0; k < 4; k++) v.push_back({{ c[f[k]][0], c[f[k]][1], c[f[k]][2] }});
      for (uint16_t t : { 0, 1, 2, 0, 2, 3 }) idx.push_back(uint16_t(b + t));
    }
    auto p = build(v, idx);
    bool allPaired = true;
    for (size_t t = 0; t < idx.size() / 3; t++) {
      for (int k = 0; k < 3; k++) {
        uint32_t own0 = p[t * 9 + k], own1 = p[t * 9 + (k + 1) % 3];
        uint32_t n0 = p[t * 9 + 3 + 2 * k], n1 = p[t * 9 + 4 + 2 * k];
        if (std::memcmp(v[own0].pos, v[n0].pos, 12) || std::memcmp(v[own1].pos, v[n1].pos, 12)) allPaired = false;
        if (own0 == n0 && own1 == n1) {
          // Only the face diagonals share vertices; real edges must pair with another face's copies
          bool diagonal = (own0 / 4 == own1 / 4) && ((own0 % 4) + (own1 % 4)) % 2 == 0;
          if (!diagonal) allPaired = false;
        }
      }
    }
    expect(allPaired, "cube edges pair with the other face's split vertices");
  }

  std::printf(failures ? "%d failure(s)\n" : "all passed\n", failures);
  return failures ? 1 : 0;
}
