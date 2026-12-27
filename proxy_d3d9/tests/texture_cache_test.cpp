// Offline tests for the texture-upscale cache: compression, IWi encode/validate and damaged files.
// No game needed. Build and run with tools/run_offline_tests.bat.
#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <random>
#include <string>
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

std::vector<uint8_t> ReadFileBytes(const char* path) // shares everything: the cache has its packs open for writing
{
    std::vector<uint8_t> b;
    HANDLE h = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return b;
    DWORD got = 0;
    b.resize(GetFileSize(h, nullptr));
    if (!ReadFile(h, b.data(), (DWORD)b.size(), &got, nullptr)) got = 0;
    b.resize(got);
    CloseHandle(h);
    return b;
}

void TestIwi()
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

}

// ---- the cache on disk: packs, and the loose files from before them ----

std::string CacheDir()
{
    char path[MAX_PATH];
    GetModuleFileNameA(nullptr, path, MAX_PATH);
    *(strrchr(path, '\\') + 1) = '\0';
    return std::string(path) + "texture_upscale_cache";
}
// The pack being written to. Not always number 0: a running game keeps the numbers it writes to for itself.
std::string PackFile()
{
    std::string newest;
    std::error_code e;
    for (const auto& f : std::filesystem::directory_iterator(CacheDir() + "\\packs", e)) newest = max(newest, f.path().string());
    return newest;
}
std::string LooseFile(const char* name) { return CacheDir() + "\\" + name + "_2x.iwi"; }

// Loads a texture and compares it with what was stored.
bool Loads(const char* name, const std::vector<uint8_t>& want)
{
    uint32_t size = 0;
    uint8_t* got = TextureUpscaleCache::TryLoadCachedUpscaledIwi(name, 2, &size);
    const bool same = got && size == want.size() && memcmp(got, want.data(), size) == 0;
    free(got);
    return same;
}

// The older format: one file for each texture, "MWC1", the size, then LZMS.
std::vector<uint8_t> OldFormat(const std::vector<uint8_t>& iwi)
{
    std::vector<uint8_t> out{ 'M', 'W', 'C', '1' };
    const uint32_t size = (uint32_t)iwi.size();
    out.insert(out.end(), (const uint8_t*)&size, (const uint8_t*)&size + 4);
    const auto packed = Compress(iwi);
    out.insert(out.end(), packed.begin(), packed.end());
    return out;
}

// Truncated, flipped or absurd: whatever it is, a miss or something the game can load.
void Damage(std::vector<uint8_t>& m, int i, bool mayCut)
{
    if (i % 4 == 0 && mayCut) m.resize(Rand((uint32_t)m.size()));
    else if (i % 4 <= 1) for (int k = 0; k < 3; ++k) m[Rand((uint32_t)m.size())] ^= (uint8_t)(1 + Rand(255));
    else if (i % 4 == 2) { uint32_t v = g_rng(); memcpy(&m[4], &v, 4); }                // uncompressed size
    else { uint32_t v = (i % 8 == 3) ? g_rng() : 0x40000000u; memcpy(&m[8], &v, 4); }   // chunk count
}
void LoadDamaged(const char* name)
{
    uint32_t size = 0;
    uint8_t* got = TextureUpscaleCache::TryLoadCachedUpscaledIwi(name, 2, &size);
    if (got) CHECK(TextureUpscaleIwi::MatchesNativeLoadContract(got, size));
    free(got);
}

void TestLooseFiles()
{
    const auto iwi = MakeIwi(256, 128), good = OldFormat(iwi);
    TextureUpscaleCache::EnsureCacheDir();
    WriteFileBytes(LooseFile("ncp_loose").c_str(), good);
    CHECK(Loads("ncp_loose", iwi));
    for (int i = 0; i < 400; ++i) {
        auto m = good;
        Damage(m, i, true);
        WriteFileBytes(LooseFile("ncp_loose").c_str(), m);
        LoadDamaged("ncp_loose");
    }
    DeleteFileA(LooseFile("ncp_loose").c_str());
    CHECK(!Loads("ncp_loose", iwi));
    // Moving old files into packs: the file goes, the texture stays.
    WriteFileBytes(LooseFile("ncp_moved").c_str(), good);
    CHECK(TextureUpscaleCache::MigrateLooseFiles(nullptr) == 1);
    CHECK(GetFileAttributesA(LooseFile("ncp_moved").c_str()) == INVALID_FILE_ATTRIBUTES);
    CHECK(Loads("ncp_moved", iwi));
}

// Where the newest texture's data begins in the pack, and how long it is, from the zip directory at the end.
bool NewestInPack(uint32_t& at, uint32_t& size)
{
    const auto b = ReadFileBytes(PackFile().c_str());
    auto u32 = [&](size_t p) { uint32_t v; memcpy(&v, &b[p], 4); return v; };
    if (b.size() < 22 || u32(b.size() - 22) != 0x06054b50) return false;
    size_t p = u32(b.size() - 6), last = 0;
    while (p + 46 <= b.size() && u32(p) == 0x02014b50) { last = p; p += 46 + (b[p + 28] | b[p + 29] << 8); }
    if (!last) return false;
    size = u32(last + 20);
    at = u32(last + 42) + 30 + (b[last + 28] | b[last + 29] << 8);
    return at + size <= b.size();
}
void WriteInPack(uint32_t at, const std::vector<uint8_t>& b)
{
    HANDLE h = CreateFileA(PackFile().c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    CHECK(h != INVALID_HANDLE_VALUE);
    DWORD put = 0;
    SetFilePointer(h, (LONG)at, nullptr, FILE_BEGIN);
    CHECK(WriteFile(h, b.data(), (DWORD)b.size(), &put, nullptr) && put == b.size());
    CloseHandle(h);
}

// A new program looks at the packs from the start, as the game does at its next launch.
// Bits of the answer: 1 = the first texture loads, 2 = the second does.
DWORD NextLaunch()
{
    char exe[MAX_PATH];
    GetModuleFileNameA(nullptr, exe, MAX_PATH);
    std::string line = "\"" + std::string(exe) + "\" --next-launch";
    STARTUPINFOA si{ sizeof(si) };
    PROCESS_INFORMATION pi{};
    DWORD code = 99;
    if (!CreateProcessA(nullptr, &line[0], nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) return code;
    WaitForSingleObject(pi.hProcess, 60000);
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return code;
}

void TestPacks()
{
    const auto one = MakeIwi(256, 128), two = MakeIwi(128, 128);
    auto store = [](const char* name, const std::vector<uint8_t>& iwi) { return TextureUpscaleCache::StoreUpscaledIwi(name, 2, iwi.data(), (uint32_t)iwi.size()); };
    CHECK(store("ncp_damaged", one));
    CHECK(Loads("ncp_damaged", one));
    for (int i = 0; i < 200; ++i) { // damage in a pack costs that one texture, and it can be stored again
        uint32_t at = 0, size = 0;
        CHECK(NewestInPack(at, size));
        const auto all = ReadFileBytes(PackFile().c_str());
        std::vector<uint8_t> blob(all.begin() + at, all.begin() + at + size);
        Damage(blob, i, false);
        WriteInPack(at, blob);
        LoadDamaged("ncp_damaged");
        CHECK(store("ncp_damaged", one));
        CHECK(Loads("ncp_damaged", one));
    }

    CHECK(store("ncp_first", one));
    CHECK(store("ncp_second", two));
    CHECK(NextLaunch() == 3);
    // The game went down while the zip directory was being written: every texture is still found.
    uint32_t at = 0, size = 0;
    CHECK(NewestInPack(at, size));
    const auto whole = ReadFileBytes(PackFile().c_str());
    auto cut = [&](size_t n) {
        HANDLE h = CreateFileA(PackFile().c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
        CHECK(h != INVALID_HANDLE_VALUE);
        SetFilePointer(h, (LONG)n, nullptr, FILE_BEGIN);
        CHECK(SetEndOfFile(h));
        CloseHandle(h);
    };
    cut(whole.size() - 5);
    CHECK(NextLaunch() == 3);
    // ... or in the middle of the last texture: only that one is lost.
    cut(at + size / 2);
    CHECK(NextLaunch() == 1);
}
} // namespace

int main(int argc, char** argv)
{
    setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc > 1 && strcmp(argv[1], "--next-launch") == 0)
        return (Loads("ncp_first", MakeIwi(256, 128)) ? 1 : 0) | (Loads("ncp_second", MakeIwi(128, 128)) ? 2 : 0);
    // The cache folder beside this program is emptied first, so never run it where a game and its real cache are.
    const std::filesystem::path here = std::filesystem::path(CacheDir()).parent_path();
    for (const auto& dir : { here, here.parent_path() }) {
        if (std::filesystem::exists(dir / "iw5sp.exe")) { printf("not in the game's folder\n"); return 2; }
    }
    std::filesystem::remove_all(CacheDir());
    printf("compression...\n");
    TestCompression();
    printf("iwi...\n");
    TestIwi();
    printf("loose files...\n");
    TestLooseFiles();
    printf("packs...\n");
    TestPacks();
    printf(g_failed ? "texture cache tests: %d FAILED\n" : "texture cache tests: all passed\n", g_failed);
    return g_failed ? 1 : 0;
}
