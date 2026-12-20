#include "texture_upscale_iwi_writer.h"

#include <cstdlib>
#include <cstring>

namespace TextureUpscaleIwi
{
namespace
{
#pragma pack(push, 1)
    struct RawIwiVersionHeader
    {
        char tag[3];
        char version;
    };

    // Field order/types match image::iwi8::IwiHeader (tools/iw5oat/src/ObjImage/
    // Image/IwiTypes.h) exactly -- natural MSVC alignment already produces the
    // real, disassembly-confirmed byte offsets with zero implicit padding
    // (verified via the static_assert below), so #pragma pack(1) here is a
    // belt-and-suspenders guarantee, not a correction of anything.
    struct RawIwiHeader
    {
        uint32_t flags;
        int8_t format;
        int8_t unused;
        uint16_t dimensions[3];
        uint32_t fileSizeForPicmip[4];
    };
#pragma pack(pop)

    static_assert(sizeof(RawIwiVersionHeader) == 4, "IWI version header must be exactly 4 bytes");
    static_assert(sizeof(RawIwiHeader) == 28, "IWI header must be exactly 28 bytes (32 total with the version header)");
    constexpr int kMaxPicmipEntries = 4; // matches RawIwiHeader::fileSizeForPicmip's real, fixed size
}

uint8_t* EncodeIwi8(uint16_t width, uint16_t height, uint16_t depth, Format format,
                     const MipLevel* mipsLargestFirst, int mipCount, uint32_t* outSize,
                     uint32_t sourceFlags)
{
    if (outSize) *outSize = 0;
    // Real fix (2026-10-01): mipCount is NOT capped at kMaxPicmipEntries (4).
    // That cap was a real, live-confirmed bug -- it made this encoder only
    // ever able to produce a TRUNCATED mip chain (at most 4 levels), which a
    // caller's own "generate the full real pyramid" change then collided
    // with: the native engine independently computes how many real mip
    // levels a texture of a given width/height SHOULD have (standard
    // complete-mipmap-chain convention, matching 0 passed to D3D9's own
    // CreateTexture) and tries to LockRect every one of them regardless of
    // how many we actually created -- a texture capped at 4 real levels but
    // expected to have far more (e.g. 13 for a 4096x4096 texture) crashed/
    // corrupted with D3DERR_INVALIDCALL on the out-of-range Level indices.
    // The REST of this function was already correct for mipCount > 4 (see
    // the fileSizeForPicmip accumulation loop below, which already guards
    // `arrIdx < kMaxPicmipEntries` per-entry, matching the real official
    // IwiWriter8.cpp's own `currentMipLevel < extent_v<fileSizeForPicmip>`
    // guard -- it only ever recorded a checkpoint for the top/largest 4
    // levels, same real semantics either way) -- this was the one actual
    // blocker. kMaxRealMipLevels below is a generous, non-format-mandated
    // array-sizing bound (not a real native limit, unlike kMaxPicmipEntries
    // itself), comfortably covering any texture size this pipeline could
    // ever produce.
    constexpr int kMaxRealMipLevels = 24;
    if (!mipsLargestFirst || mipCount <= 0 || mipCount > kMaxRealMipLevels) return nullptr;
    if (width == 0 || height == 0 || depth == 0) return nullptr;
    // The native reader takes dimensions as SIGNED shorts (FUN_1401ba910/
    // FUN_1401bab10) and D3D9 (DXVK) caps 2D textures at 16384.
    if (width > 16384 || height > 16384) return nullptr;

    // Native contract (2026-12-07, see the header): keep the source's flags,
    // derive only the no-mipmaps bit, and refuse any chain length the native
    // reader would walk differently.
    uint32_t flags = sourceFlags & ~kIwiFlagNoMipMaps;
    if (mipCount <= 1) flags |= kIwiFlagNoMipMaps; // IwiWriter8's !HasMipMaps() case
    if (!IsUpscalableSource(flags, depth)) return nullptr;
    if (mipCount != NativeMipCount(flags, width, height, depth)) return nullptr;

    uint32_t totalMipBytes = 0;
    for (int i = 0; i < mipCount; ++i) {
        if (!mipsLargestFirst[i].data || mipsLargestFirst[i].size == 0) return nullptr;
        totalMipBytes += mipsLargestFirst[i].size;
    }

    const uint32_t totalSize = static_cast<uint32_t>(sizeof(RawIwiVersionHeader)) +
                                static_cast<uint32_t>(sizeof(RawIwiHeader)) + totalMipBytes;
    uint8_t* buffer = static_cast<uint8_t*>(malloc(totalSize));
    if (!buffer) return nullptr;

    RawIwiVersionHeader versionHeader{};
    versionHeader.tag[0] = 'I';
    versionHeader.tag[1] = 'W';
    versionHeader.tag[2] = 'i';
    versionHeader.version = 8;
    memcpy(buffer, &versionHeader, sizeof(versionHeader));

    RawIwiHeader header{};
    header.flags = flags;
    header.format = static_cast<int8_t>(format);
    header.unused = 0;
    header.dimensions[0] = width;
    header.dimensions[1] = height;
    header.dimensions[2] = depth;

    // Real writer's own accumulation logic (IwiWriter8.cpp DumpImage) --
    // REAL BUG FOUND AND FIXED, 2026-09-28: a live test hit the real engine's
    // own "Image file corrupt." error (FUN_1401bae80's `if (local_58[0] !=
    // lVar3)` check, `lVar3` = the real total file size). `fileSizeForPicmip`
    // is indexed by REAL semantic mip level (0 = largest/base), and each
    // entry is the CUMULATIVE size of that level and every SMALLER level
    // below it -- so `fileSizeForPicmip[0]` must equal the TOTAL file size
    // (base level needs everything), not "after the first mip processed."
    // The earlier version of this loop mapped its own `realMipLevel` (0 =
    // smallest) directly onto the array index -- exactly backwards. Fixed by
    // accumulating from the smallest array slot (mipCount-1, the real
    // smallest mip) up to index 0 (the real base/largest mip, matching
    // `mipsLargestFirst[0]`'s own documented meaning) -- array index and real
    // mip level are the SAME number for this struct, no reversal needed once
    // the accumulation direction itself is correct.
    uint32_t runningSize = static_cast<uint32_t>(sizeof(versionHeader) + sizeof(header));
    for (int arrIdx = mipCount - 1; arrIdx >= 0; --arrIdx) {
        runningSize += mipsLargestFirst[arrIdx].size;
        if (arrIdx < kMaxPicmipEntries) header.fileSizeForPicmip[arrIdx] = runningSize;
    }

    memcpy(buffer + sizeof(versionHeader), &header, sizeof(header));

    // Real mip data, smallest-first (matches the real on-disk order and the
    // real reader, FUN_1401bae80, which streams starting from the smallest
    // stored mip).
    uint8_t* cursor = buffer + sizeof(versionHeader) + sizeof(header);
    for (int realMipLevel = 0; realMipLevel < mipCount; ++realMipLevel) {
        const MipLevel& mip = mipsLargestFirst[mipCount - 1 - realMipLevel];
        memcpy(cursor, mip.data, mip.size);
        cursor += mip.size;
    }

    if (outSize) *outSize = totalSize;
    return buffer;
}

uint32_t LevelByteSize(int8_t format, uint32_t width, uint32_t height)
{
    const uint64_t blocks = static_cast<uint64_t>((width + 3) / 4) * ((height + 3) / 4);
    const uint64_t pixels = static_cast<uint64_t>(width) * height;
    uint64_t bytes = 0;
    switch (static_cast<Format>(format)) {
        case Format::DXT1: bytes = blocks * 8; break;
        case Format::DXT3:
        case Format::DXT5: bytes = blocks * 16; break;
        case Format::BitmapRGBA: bytes = pixels * 4; break;
        case Format::BitmapRGB: bytes = pixels * 3; break;
        default: return 0;
    }
    return bytes > 0xFFFFFFFFull ? 0 : static_cast<uint32_t>(bytes);
}

uint32_t TrimToMaxDimension(uint8_t* data, uint32_t size, uint32_t maxDimension)
{
    constexpr uint32_t kHeaderSize = 0x20;
    if (!maxDimension || !data || size <= kHeaderSize || !MatchesNativeLoadContract(data, size, nullptr)) return size;
    uint32_t flags; memcpy(&flags, data + 0x04, 4);
    const int8_t format = static_cast<int8_t>(data[0x08]);
    uint16_t dims[3]; memcpy(dims, data + 0x0A, 6);
    uint32_t w = dims[0], h = dims[1];
    const uint32_t depth = dims[2] < 1 ? 1u : dims[2];
    if (!IsUpscalableSource(flags, depth) || LevelByteSize(format, 1, 1) == 0) return size;
    uint32_t newSize = size;
    while ((w > maxDimension || h > maxDimension) && NativeMipCount(flags, w, h, depth) > 1) {
        newSize -= LevelByteSize(format, w, h);
        w = w > 1 ? w >> 1 : 1;
        h = h > 1 ? h >> 1 : 1;
    }
    if (newSize == size) return size;

    uint8_t saved[kHeaderSize];
    memcpy(saved, data, kHeaderSize);
    const uint16_t nd[2] = { static_cast<uint16_t>(w), static_cast<uint16_t>(h) };
    memcpy(data + 0x0A, nd, 4);
    // fileSizeForPicmip[i]: the header plus level i and every smaller level.
    const int levels = NativeMipCount(flags, w, h, depth);
    uint32_t running = kHeaderSize;
    uint32_t picmip[kMaxPicmipEntries] = {};
    for (int i = levels - 1; i >= 0; --i) {
        const uint32_t lw = (w >> i) < 1 ? 1 : (w >> i), lh = (h >> i) < 1 ? 1 : (h >> i);
        running += LevelByteSize(format, lw, lh);
        if (i < kMaxPicmipEntries) picmip[i] = running;
    }
    memcpy(data + 0x10, picmip, sizeof(picmip));
    if (running != newSize || !MatchesNativeLoadContract(data, newSize, nullptr)) {
        memcpy(data, saved, kHeaderSize);
        return size;
    }
    return newSize;
}

bool MatchesNativeLoadContract(const uint8_t* data, uint32_t size, const char** outReason)
{
    const char* dummy = nullptr;
    const char*& reason = outReason ? *outReason : dummy;
    constexpr uint32_t kHeaderSize = 0x20;
    if (!data || size <= kHeaderSize) { reason = "too small for a header"; return false; }
    if (data[0] != 'I' || data[1] != 'W' || data[2] != 'i' || data[3] != 8) { reason = "not an IWi v8 file"; return false; }

    uint32_t flags; memcpy(&flags, data + 0x04, 4);
    const int8_t format = static_cast<int8_t>(data[0x08]);
    int16_t dims[3]; memcpy(dims, data + 0x0A, 6);
    uint32_t picmipSize0; memcpy(&picmipSize0, data + 0x10, 4);

    if (picmipSize0 != size) { reason = "fileSizeForPicmip[0] != file size (native fatal 'Image file corrupt.')"; return false; }
    if (dims[0] < 1 || dims[1] < 1 || dims[0] > 16384 || dims[1] > 16384) { reason = "width/height outside 1..16384"; return false; }
    const uint32_t w = static_cast<uint32_t>(dims[0]), h = static_cast<uint32_t>(dims[1]);
    const uint32_t depth = dims[2] < 1 ? 1u : static_cast<uint32_t>(dims[2]);

    if (!IsUpscalableSource(flags, depth)) return true; // cube/volume: layout not mapped
    if (LevelByteSize(format, 1, 1) == 0) return true;   // format layout not mapped

    uint64_t expected = kHeaderSize;
    const int levels = NativeMipCount(flags, w, h, depth);
    for (int i = 0; i < levels; ++i) {
        const uint32_t lw = (w >> i) < 1 ? 1 : (w >> i);
        const uint32_t lh = (h >> i) < 1 ? 1 : (h >> i);
        expected += LevelByteSize(format, lw, lh);
    }
    if (expected != size) { reason = "payload size != the mip chain the native reader walks"; return false; }
    return true;
}

}
