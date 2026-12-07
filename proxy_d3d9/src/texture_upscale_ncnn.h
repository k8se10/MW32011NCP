#pragma once

#include <cstdint>

// Real-ESRGAN ncnn inference wrapper -- runtime texture-upscale-cache
// feature (re_notes/x64_migration/texture_upscale_cache_research.md). Uses
// ncnn's standard Mat/Extractor API (not the reference realesrgan.cpp's own
// custom GPU compute-shader pre/post-process pipeline, which is
// significantly more complex to port correctly) -- a real, standard,
// documented ncnn inference pattern, less optimized (a CPU round-trip for
// color-format conversion instead of a GPU-resident shader) but appropriate
// for a background cache-population thread, not a real-time path.
namespace TextureUpscaleNcnn
{
    // Loads the real vendored Real-ESRGAN model (realesrgan-x4plus.bin/.param)
    // once. Safe to call multiple times (idempotent) -- returns true if
    // already loaded or if this call successfully loads it. Must be called
    // from a background thread, never from any hook's own call path -- model
    // load + first inference involve real, slow GPU/shader-compile work.
    //
    // By default, reads from realesrgan_models\ relative to the calling
    // process's own exe path (proxy_d3d9's own live usage -- deployed there
    // by DeployTextureUpscaleAssets). `modelDirOverride`, when non-null, is
    // used instead verbatim (must end in a path separator) -- added
    // 2026-10-01 for TextureCacheBuilder.exe's own self-extracted-to-AppData
    // model, so this shared file needed no other change to support a second,
    // independent caller with a different real model location.
    bool EnsureModelLoaded(const char* modelDirOverride = nullptr);

    // Runs the real Real-ESRGAN 4x upscale on an RGBA8 input buffer
    // (width*height*4 bytes), returning a newly malloc'd RGBA8 output buffer
    // at (width*4)x(height*4) (caller must free()). Returns nullptr on any
    // failure (model not loaded, GPU error, allocation failure) -- logged
    // internally. Real, slow work (real neural-network inference) -- must
    // only ever be called from a background thread.
    //
    // Real alpha handling (2026-09-28): the vendored model is RGB-only (no
    // alpha input/output), so the source alpha plane is upscaled separately
    // via a plain bilinear resize (real, standard image-scaling math, not a
    // stub) and composited back into the result -- earlier versions of this
    // function hardcoded output alpha to fully opaque, which would have
    // silently broken any real texture with meaningful transparency (a real
    // fraction of this engine's UI/HUD art) once this runs against arbitrary
    // game textures rather than only the always-opaque custom background art
    // it was first proven against.
    //
    // Real tiling (2026-09-28): Real-ESRGAN is a fully-convolutional network
    // (no fixed input-size requirement), but running an entire large texture
    // (e.g. a 1672x944 menu background) through in one shot risks excessive
    // GPU memory/time on real hardware -- this function internally tiles any
    // input larger than kTileMaxDim into overlapping chunks, runs inference
    // per tile, and stitches the 4x results back together (standard
    // technique real ESRGAN tools use for large images), completely
    // transparent to the caller -- small inputs (the common case: most real
    // UI/HUD textures) take the single-shot fast path with no tiling
    // overhead at all.
    //
    // Robustness pass (2026-12-07):
    //  - Edges: the whole image is padded by kTileOverlap before inference, so
    //    the model never sees its own zero padding at the texture border. The
    //    padding WRAPS on axes where the texture tiles (wrapX/wrapY -- the IWI
    //    clamp bits are clear), so a repeating texture's left/right and
    //    top/bottom edges still match after upscaling (no seams), and
    //    replicates the edge pixel on clamped axes. Padding is cropped away.
    //  - Transparent pixels: their colour is filled from the nearest opaque
    //    pixels before inference. Captured textures store black (or white)
    //    there, which the model would sharpen right up to the alpha edge and
    //    the upscaled alpha would then expose as a dark/light halo.
    //  - Output is refused above 16384 on either side (D3D9 limit; also keeps
    //    every index inside int range).
    uint8_t* UpscaleRGBA4x(const uint8_t* rgba, uint32_t width, uint32_t height, uint32_t* outWidth, uint32_t* outHeight,
                           bool wrapX = false, bool wrapY = false);

    // Area-weighted (box) downscale of an RGBA8 image to any smaller size,
    // including non-integer ratios (4x model output -> a 3x or 2x target).
    // dst must hold dw*dh*4 bytes. Returns false if dw > sw or dh > sh, or on
    // invalid input. Replaces an integer-only box filter that cropped the image
    // for 3x and divided by zero for 5x-8x (2026-12-07).
    bool DownscaleRGBAArea(const uint8_t* src, uint32_t sw, uint32_t sh, uint8_t* dst, uint32_t dw, uint32_t dh);
}
