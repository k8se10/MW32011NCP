#pragma once

#include <cstdint>

// Standalone real-IWI-v8 (IW4/IW5) encoder -- runtime texture-upscale-cache
// feature groundwork (re_notes/x64_migration/texture_upscale_cache_research.md).
// Ported from this project's own tools/iw5oat/src/ObjImage/Image/IwiWriter8.cpp
// (the OpenAssetTools fork this project already vendors and maintains), stripped
// of that project's Texture/Texture2D/Texture3D/TextureCube object model down to
// a flat, no-STL API matching this project's own shipped-code convention
// (asset_capture.cpp's own header comment: "non-STL, same convention every
// other shipped file in this project already follows").
//
// Real, disassembly-verified layout this encoder targets (this project's own
// independent RE of iw5sp.exe's FUN_1401bae80, cross-validated byte-for-byte
// against IwiTypes.h's own community-verified iwi8::IwiHeader struct --
// texture_upscale_cache_research.md's "DEFINITIVE HEADER LAYOUT" round):
//   0x00-0x02  "IWi" tag
//   0x03       version byte (8)
//   0x04-0x07  flags (uint32_t)
//   0x08       format (int8_t, image::iwi8::IwiFormat)
//   0x09       unused (int8_t)
//   0x0A-0x0B  width  (uint16_t)
//   0x0C-0x0D  height (uint16_t)
//   0x0E-0x0F  depth  (uint16_t, 1 for a normal 2D texture)
//   0x10-0x1F  fileSizeForPicmip[4] (uint32_t x4 -- CUMULATIVE running total of
//              header+mips written so far, indexed by mip level, matching the
//              real writer's own accumulation logic exactly, not a per-mip size)
//   0x20...    mip data, SMALLEST mip first (matches the real streaming design
//              and the real writer's own iteration order)

namespace TextureUpscaleIwi
{
    // Mirrors image::iwi8::IwiFormat (IwiTypes.h) for the formats this feature
    // actually needs -- DXT1/3/5 (the three FourCCs already confirmed live via
    // the first-N CreateTexture caller trace) plus the two raw bitmap formats,
    // not the full original enum (wavelet/DXN/etc. are out of scope for this
    // feature, per texture_upscale_cache_research.md).
    enum class Format : int8_t
    {
        Invalid = 0x0,
        BitmapRGBA = 0x1,
        BitmapRGB = 0x2,
        DXT1 = 0xB,
        DXT3 = 0xC,
        DXT5 = 0xD,
    };

    // One mip level's raw, already-encoded (DXT-compressed or raw bitmap,
    // matching `format`) pixel data. The caller owns this memory; the encoder
    // only reads it.
    struct MipLevel
    {
        const uint8_t* data;
        uint32_t size;
    };

    // Encodes a real, valid IWI-v8 file into a newly malloc'd buffer (matching
    // this project's own non-STL, malloc-based shipped-code convention --
    // asset_capture.cpp's own WriteDdsFile precedent). Caller owns and must
    // free() the returned buffer. Returns nullptr (outSize left at 0) on any
    // invalid input (mipCount <= 0 or > 24, a generous array-sizing bound --
    // NOT the real fileSizeForPicmip[4] limit, see below; a null mip buffer,
    // or width/height/depth that don't fit uint16_t).
    //
    // mipCount MAY exceed 4 (fixed 2026-10-01, a real live-confirmed bug --
    // a texture shipped with fewer real mip levels than the native engine's
    // own "complete mipmap chain" size calculation expects crashes/corrupts
    // with D3DERR_INVALIDCALL on the out-of-range LockRect level indices).
    // fileSizeForPicmip itself still only ever gets 4 real entries, matching
    // the real official IwiWriter8.cpp's own `currentMipLevel <
    // extent_v<fileSizeForPicmip>` guard -- only the top/largest 4 levels
    // get a checkpoint; every level is still written to the file, checkpoint
    // or not.
    //
    // `mipsLargestFirst` must be ordered largest-mip-first (index 0 = the full
    // real resolution, matching this feature's own natural "we just upscaled
    // the base image" order) -- the encoder itself reverses this into the real
    // on-disk smallest-first order, matching IwiWriter8.cpp's own iteration.
    //
    // `sourceFlags` (2026-12-07): the SOURCE file's own header flags. The native
    // loader passes these straight to texture creation (FUN_1401ba0c0: bits
    // 0x30000 pick 2D/cube/volume, bits 25/26 pick usage/pool, bit 28 sets an
    // image flag), so they are preserved; only the no-mipmaps bit is rewritten
    // from mipCount. **mipCount must equal NativeMipCount(flags, w, h, depth)**
    // -- the encoder refuses (returns nullptr) otherwise, because the native
    // reader walks exactly that many levels through the file whatever the file
    // holds (see NativeMipCount).
    uint8_t* EncodeIwi8(uint16_t width, uint16_t height, uint16_t depth, Format format,
                         const MipLevel* mipsLargestFirst, int mipCount, uint32_t* outSize,
                         uint32_t sourceFlags = 0);

    // ---- Native loader contract (iw5sp.exe x64, 2026-12-07) -------------------
    // IWI header flag bits the native loader acts on.
    constexpr uint32_t kIwiFlagNoMipMaps = 0x2;        // FUN_1401b9f40: 1 level only
    constexpr uint32_t kIwiFlagMapTypeMask = 0x30000;  // FUN_1401ba0c0: 0 = 2D,
                                                       // 0x10000/0x20000/0x30000 = other map types

    // Exact copy of FUN_1401b9f40 (the mip count FUN_1401ba910/FUN_1401bab10
    // walk when reading an IWI, and the full chain CreateTexture(levels=0)
    // creates): 1 with the no-mipmaps flag, else ceil(log2(max dim)) + 1, each
    // level max(1, dim >> i). Note: NOT "halve until 1x1" -- for a
    // non-power-of-two size (e.g. 1672) this is one level longer.
    inline int NativeMipCount(uint32_t flags, uint32_t width, uint32_t height, uint32_t depth)
    {
        if (flags & kIwiFlagNoMipMaps) return 1;
        int count = 1;
        for (uint32_t u = 1; u < width || u < height || u < depth; u *= 2) ++count;
        return count;
    }

    // Only plain 2D textures can be upscaled: the upscaler works on one 2D base
    // level, and a cube/volume source written back as 2D gets created as the
    // wrong texture type (the material still samples it as a cube -> black).
    inline bool IsUpscalableSource(uint32_t flags, uint32_t depth)
    {
        return (flags & kIwiFlagMapTypeMask) == 0 && depth <= 1;
    }

    // More IWI flag bits (iwi8::IwiFlags, tools/iw5oat IwiTypes.h).
    constexpr uint32_t kIwiFlagClampU = 0x10;
    constexpr uint32_t kIwiFlagClampV = 0x20;
    constexpr uint32_t kIwiFlagNormalMap = 0x40000;

    // A no-mipmaps image that wraps (not clamped on both axes): in this game
    // that is an effect sprite -- blood/spark/dust/ash/godray/steam atlases
    // (flags 0x143/0x343). Their effect materials also sample with mipmapping
    // disabled (common.ff dump, 2026-12-08: gfx_blood_burst_atlas colorMap
    // `"mipMap": "disabled"`), so the GPU always reads the full-size level. A
    // 4x copy drawn at the same small on-screen size can only alias: hard,
    // jagged sprite edges that sparkle frame to frame (live report,
    // 2026-12-08). Writing mips into the file would not help -- the sampler
    // never reads them. HUD/UI art is also no-mipmaps but clamped on both
    // axes (flags 0x173/0x33, ~1350 cached files), is drawn at or above its
    // size, and keeps upscaling.
    inline bool IsMiplessWrappingSprite(uint32_t flags)
    {
        return (flags & kIwiFlagNoMipMaps) &&
               (flags & (kIwiFlagClampU | kIwiFlagClampV)) != (kIwiFlagClampU | kIwiFlagClampV);
    }

    // Should Real-ESRGAN (a photo model) be run on this texture at all?
    // Normal maps hold vectors, not colour: the model would invent "detail" in
    // them and break the lighting. 48 of 1952 real staged captures carry the
    // normal-map flag (2026-12-07); the name check also catches viewport
    // captures, whose staged header has no real flags. Mipless wrapping
    // sprites are skipped too (see IsMiplessWrappingSprite).
    inline bool ShouldEsrganSource(uint32_t flags, const char* name)
    {
        if (flags & kIwiFlagNormalMap) return false;
        if (IsMiplessWrappingSprite(flags)) return false;
        if (name) {
            for (const char* p = name; *p; ++p) {
                if (p[0] == '_' && (p[1] == 'n' || p[1] == 'N') && (p[2] == 'm' || p[2] == 'M') &&
                    (p[3] == 'l' || p[3] == 'L')) return false; // "_nml"
            }
        }
        return true;
    }

    // Byte size of one 2D mip level for an IWI format, or 0 if this project
    // doesn't know the format's exact layout (DXT1 = 8-byte blocks, DXT3/5 =
    // 16-byte blocks, BitmapRGBA = 4 bpp, BitmapRGB = 3 bpp).
    uint32_t LevelByteSize(int8_t format, uint32_t width, uint32_t height);

    // Drops the largest mip levels of a complete IWI v8 file in place until neither side is above
    // maxDimension (the payload is stored smallest level first, so this is a truncation plus a new
    // header). Returns the new size, or `size` unchanged when nothing applies (no mips, cube or
    // volume, unmapped format, already small enough) or the result would not pass
    // MatchesNativeLoadContract. maxDimension 0 = no limit.
    uint32_t TrimToMaxDimension(uint8_t* data, uint32_t size, uint32_t maxDimension);

    // Would the native loader (FUN_1401bae80 -> FUN_1401bac70) accept this
    // whole IWI file without a fatal error or an out-of-bounds read?
    //  - "IWi" tag, version 8;
    //  - fileSizeForPicmip[0] == file size (else fatal "Image file corrupt.");
    //  - width/height in 1..16384 (signed-short reads, D3D9 2D limit);
    //  - for a plain 2D texture of a known format: the payload is exactly the
    //    NativeMipCount levels the reader will walk (more data is wasted
    //    scratch, less makes the reader run past the data).
    // Other map types / formats only get the first three checks (their exact
    // layout isn't mapped). On failure, `outReason` (if given) names the check.
    bool MatchesNativeLoadContract(const uint8_t* data, uint32_t size, const char** outReason = nullptr);
}
