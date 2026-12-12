// Offline tests for the texture-upscale cache: compression, IWi encode/validate and damaged files.
// No game needed. Build and run with tools/run_offline_tests.bat.
#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>

#include "../src/texture_upscale_cache.h"
#include "../src/texture_upscale_compress.h"
#include "../src/texture_upscale_iwi_writer.h"

void LogFromController(const char*) {} // the mod's logger; the tests only check return values

namespace {
int g_failed = 0;
#define CHECK(x) do { if (!(x)) { ++g_failed; printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)

std::mt19937 g_rng(20261212);
uint32_t Rand(uint32_t n) { return n ? g_rng() % n : 0; }

std::vector<uint8_t> Compress(const std::vector<uint8_t>& in)
{
    uint32_t size = 0;
    uint8_t* p = TextureUpscaleCompress::CompressBuffer(in.data(), (uint32_t)in.size(), &size);
    std::vector<uint8_t> out;
    if (p) out.assign(p, p + size);
    free(p);
    return out;
}

// True if the decompressor accepted the input (and did not crash).
bool Decompresses(const std::vector<uint8_t>& in, uint32_t outSize)
{
    uint8_t* p = TextureUpscaleCompress::DecompressBuffer(in.data(), (uint32_t)in.size(), outSize);
    const bool ok = p != nullptr;
    free(p);
    return ok;
}

std::vector<uint8_t> Pattern(size_t n)
{
    std::vector<uint8_t> v(n);
    for (size_t i = 0; i < n; ++i) v[i] = (uint8_t)((i / 64) + (i % 7));
    return v;
}

void TestCompression()
{
    for (size_t n : { size_t(1), size_t(100), size_t(2 << 20), size_t((2 << 20) + 1), size_t(7 << 20) }) {
        const auto in = Pattern(n);
        const auto packed = Compress(in);
        CHECK(!packed.empty());
        uint8_t* out = TextureUpscaleCompress::DecompressBuffer(packed.data(), (uint32_t)packed.size(), (uint32_t)n);
        CHECK(out && memcmp(out, in.data(), n) == 0);
        free(out);
    }

    // Damaged input must be refused, never read or written out of bounds.
    const uint32_t n = 5 << 20;
    const auto packed = Compress(Pattern(n));
    auto put = [&](size_t at, uint32_t v) { auto m = packed; memcpy(&m[at], &v, 4); return m; };
    CHECK(!Decompresses(put(0, 0x40000000u), n));   // chunk count whose table size wraps to 8
    CHECK(!Decompresses(put(0, 0xFFFFFFFFu), n));
    CHECK(!Decompresses(put(4, 1u << 30), n));      // chunk size that does not match the count
    CHECK(!Decompresses(put(4, 1024u), n));
    CHECK(!Decompresses(packed, 1u << 20));         // more chunks than the output holds
    CHECK(!Decompresses(packed, n * 4));            // fewer
    for (int i = 0; i < 300; ++i) {
        auto m = packed;
        if (i % 3 == 0) m.resize(Rand((uint32_t)m.size()) + 1);
        else if (i % 3 == 1) for (int k = 0; k < 4; ++k) m[Rand((uint32_t)m.size())] ^= (uint8_t)(1 + Rand(255));
        else { uint32_t v = g_rng(); memcpy(&m[Rand(3) * 4], &v, 4); }
        Decompresses(m, i % 5 == 0 ? Rand(n * 2) + 1 : n);
    }
}

std::vector<uint8_t> MakeIwi(uint16_t w, uint16_t h)
{
    using namespace TextureUpscaleIwi;
    std::vector<std::vector<uint8_t>> data;
    std::vector<MipLevel> mips;
    const int levels = NativeMipCount(0, w, h, 1);
    for (int i = 0; i < levels; ++i) {
        const uint32_t lw = (w >> i) ? (w >> i) : 1, lh = (h >> i) ? (h >> i) : 1;
        data.push_back(Pattern(LevelByteSize((int8_t)Format::DXT5, lw, lh)));
    }
    for (auto& d : data) mips.push_back({ d.data(), (uint32_t)d.size() });
    uint32_t size = 0;
    uint8_t* p = EncodeIwi8(w, h, 1, Format::DXT5, mips.data(), levels, &size);
    std::vector<uint8_t> out;
    if (p) out.assign(p, p + size);
    free(p);
    return out;
}

void WriteFileBytes(const char* path, const std::vector<uint8_t>& b)
{
    FILE* f = nullptr;
    if (fopen_s(&f, path, "wb") == 0 && f) { fwrite(b.data(), 1, b.size(), f); fclose(f); }
}

std::vector<uint8_t> ReadFileBytes(const char* path)
{
    std::vector<uint8_t> b;
    FILE* f = nullptr;
    if (fopen_s(&f, path, "rb") != 0 || !f) return b;
    int c;
    while ((c = fgetc(f)) != EOF) b.push_back((uint8_t)c);
    fclose(f);
    return b;
}

void TestIwiAndCache()
{
    const auto iwi = MakeIwi(256, 128);
    CHECK(!iwi.empty());
    CHECK(TextureUpscaleIwi::MatchesNativeLoadContract(iwi.data(), (uint32_t)iwi.size()));
    for (int i = 0; i < 20000; ++i) { // damaged headers and lengths must not crash the validator
        auto m = iwi;
        if (i & 1) m.resize(Rand((uint32_t)m.size()) + 1);
        for (int k = 0; k < 3; ++k) m[Rand((uint32_t)(m.size() < 32 ? m.size() : 32))] ^= (uint8_t)(1 + Rand(255));
        std::vector<uint8_t> exact(m); // exact-size heap block
        TextureUpscaleIwi::MatchesNativeLoadContract(exact.data(), (uint32_t)exact.size());
    }

    const char* name = "ncp_offline_test";
    CHECK(TextureUpscaleCache::StoreUpscaledIwi(name, 2, iwi.data(), (uint32_t)iwi.size()));
    uint32_t size = 0;
    uint8_t* back = TextureUpscaleCache::TryLoadCachedUpscaledIwi(name, 2, &size);
    CHECK(back && size == iwi.size() && memcmp(back, iwi.data(), size) == 0);
    free(back);

    char path[MAX_PATH];
    GetModuleFileNameA(nullptr, path, MAX_PATH);
    *(strrchr(path, '\\') + 1) = '\0';
    strcat_s(path, "texture_upscale_cache\\ncp_offline_test_2x.iwi");
    const auto good = ReadFileBytes(path);
    CHECK(good.size() > 16);

    for (int i = 0; i < 400; ++i) { // truncated, flipped or absurd files: a miss or the exact original
        auto m = good;
        if (i % 4 == 0) m.resize(Rand((uint32_t)m.size()));
        else if (i % 4 == 1) for (int k = 0; k < 3; ++k) m[Rand((uint32_t)m.size())] ^= (uint8_t)(1 + Rand(255));
        else if (i % 4 == 2) { uint32_t v = g_rng(); memcpy(&m[4], &v, 4); }            // uncompressed size
        else { uint32_t v = (i % 8 == 3) ? g_rng() : 0x40000000u; memcpy(&m[8], &v, 4); } // chunk count
        WriteFileBytes(path, m);
        uint8_t* got = TextureUpscaleCache::TryLoadCachedUpscaledIwi(name, 2, &size);
        if (got) CHECK(TextureUpscaleIwi::MatchesNativeLoadContract(got, size));
        free(got);
    }
    DeleteFileA(path);
}
} // namespace

int main()
{
    setvbuf(stdout, nullptr, _IONBF, 0);
    printf("compression...\n");
    TestCompression();
    printf("iwi and cache...\n");
    TestIwiAndCache();
    printf(g_failed ? "texture cache tests: %d FAILED\n" : "texture cache tests: all passed\n", g_failed);
    return g_failed ? 1 : 0;
}
