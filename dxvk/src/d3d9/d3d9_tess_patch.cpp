#include "d3d9_tess_patch.h"

#include <cstring>
#include <unordered_map>

namespace dxvk {

  namespace {

    struct PositionBits {
      uint32_t x, y, z;

      bool operator == (const PositionBits& other) const {
        return x == other.x && y == other.y && z == other.z;
      }
    };

    struct PositionBitsHash {
      size_t operator () (const PositionBits& p) const {
        uint64_t h = uint64_t(p.x) * 0x9e3779b97f4a7c15ull;
        h ^= (uint64_t(p.y) + 0x632be59bd9b4e019ull + (h << 6) + (h >> 2)) * 0xbf58476d1ce4e5b9ull;
        h ^= (uint64_t(p.z) + 0x94d049bb133111ebull + (h << 6) + (h >> 2)) * 0x94d049bb133111ebull;
        return size_t(h ^ (h >> 31));
      }
    };

    /* -0.0 and 0.0 are the same position */
    uint32_t canonicalFloatBits(uint32_t bits) {
      return bits == 0x80000000u ? 0u : bits;
    }

  }


  void D3D9BuildTessAdjacencyPatches(
    const D3D9TessPatchSource&  source,
          std::vector<uint32_t>& patches) {
    const uint32_t triCount = source.triangleCount;
    patches.assign(size_t(triCount) * 9u, 0u);

    if (!triCount)
      return;

    auto readIndex = [&] (size_t i) -> uint32_t {
      if (source.index32)
        return reinterpret_cast<const uint32_t*>(source.indices)[i];
      return reinterpret_cast<const uint16_t*>(source.indices)[i];
    };

    /* Position id per index value. Vertices that can't be read get a
     * unique id of their own, so they never match anything. */
    std::unordered_map<PositionBits, uint32_t, PositionBitsHash> positionIds;
    std::unordered_map<uint32_t, uint32_t> indexToPosition;
    positionIds.reserve(size_t(triCount) * 2u);
    indexToPosition.reserve(size_t(triCount) * 2u);

    uint32_t nextId = 0u;

    auto positionIdOf = [&] (uint32_t index) -> uint32_t {
      auto cached = indexToPosition.find(index);
      if (cached != indexToPosition.end())
        return cached->second;

      uint32_t id;
      int64_t vertex = int64_t(index) + int64_t(source.baseVertex);
      size_t offset = vertex >= 0
        ? source.positionOffset + size_t(vertex) * source.stride
        : size_t(-1);

      if (vertex < 0 || offset > source.vertexDataSize || source.vertexDataSize - offset < 12u) {
        id = nextId++;
      } else {
        uint32_t bits[3];
        std::memcpy(bits, source.vertexData + offset, sizeof(bits));

        PositionBits key = { canonicalFloatBits(bits[0]), canonicalFloatBits(bits[1]), canonicalFloatBits(bits[2]) };
        auto entry = positionIds.emplace(key, nextId);
        if (entry.second)
          nextId++;
        id = entry.first->second;
      }

      indexToPosition.emplace(index, id);
      return id;
    };

    std::vector<uint32_t> corner(size_t(triCount) * 3u);
    std::vector<uint32_t> position(size_t(triCount) * 3u);

    for (size_t i = 0u; i < corner.size(); i++) {
      corner[i] = readIndex(i);
      position[i] = positionIdOf(corner[i]);
    }

    /* Directed edges by position: (from, to) -> triangle * 3 + edge.
     * Edge k runs from corner k to corner k + 1. */
    auto edgeKey = [] (uint32_t from, uint32_t to) {
      return (uint64_t(from) << 32) | uint64_t(to);
    };

    std::unordered_map<uint64_t, uint32_t> edges;
    edges.reserve(size_t(triCount) * 3u);

    for (uint32_t t = 0u; t < triCount; t++) {
      for (uint32_t k = 0u; k < 3u; k++) {
        uint32_t from = position[t * 3u + k];
        uint32_t to = position[t * 3u + (k + 1u) % 3u];

        if (from != to)
          edges.emplace(edgeKey(from, to), t * 3u + k);
      }
    }

    for (uint32_t t = 0u; t < triCount; t++) {
      uint32_t* patch = &patches[size_t(t) * 9u];

      for (uint32_t k = 0u; k < 3u; k++)
        patch[k] = corner[t * 3u + k];

      for (uint32_t k = 0u; k < 3u; k++) {
        uint32_t k1 = (k + 1u) % 3u;
        uint32_t atK = corner[t * 3u + k];
        uint32_t atK1 = corner[t * 3u + k1];

        uint32_t from = position[t * 3u + k];
        uint32_t to = position[t * 3u + k1];

        // A consistently wound neighbour runs the same edge the other way.
        // Its edge m runs from its corner m (our 'to') to m + 1 (our 'from').
        auto neighbour = from != to ? edges.find(edgeKey(to, from)) : edges.end();

        if (neighbour != edges.end() && neighbour->second / 3u != t) {
          uint32_t t2 = neighbour->second / 3u;
          uint32_t m = neighbour->second % 3u;
          atK = corner[t2 * 3u + (m + 1u) % 3u];
          atK1 = corner[t2 * 3u + m];
        }

        patch[3u + 2u * k] = atK;
        patch[4u + 2u * k] = atK1;
      }
    }
  }

}
