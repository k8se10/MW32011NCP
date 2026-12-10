#pragma once
#include <cstdint>

// Parallel read-ahead for the texture-upscale cache (2026-12-10).
//
// The engine's image loader is a single thread: every cached upscale is opened, read and decompressed
// one after another, and a boot or level load asks for over a thousand of them (hang dumps 2026-12-10:
// the loader thread sat in CreateFile/ReadFile/decompress while the main thread waited). The engine
// loads textures in a repeatable order, so this module remembers which texture followed which (saved
// in texture_upscale_cache\load_chain.txt). When the engine asks for a texture, a small thread pool
// reads and decompresses the textures that followed it last time into a memory-bounded buffer, and
// the engine's next requests are served from memory.
namespace TextureCachePrefetch
{
    // Drop-in for TextureUpscaleCache::TryLoadCachedUpscaledIwi on the ENGINE's load path: same
    // contract (malloc'd buffer the caller frees, nullptr on a miss), but serves from the read-ahead
    // buffer when it can, and records the load order and schedules the next reads.
    uint8_t* LoadForEngine(const char* imageName, int scaleMultiplier, uint32_t* outSize);
}
