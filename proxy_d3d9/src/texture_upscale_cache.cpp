#include "texture_upscale_cache.h"

#include <windows.h>
#include <cstdio>
#include <cstring>
#include <cstdlib>

#include "texture_upscale_dxt_codec.h" // TextureUpscaleDxt::CompressedSize --
    // real correctness validation below.
#include "texture_upscale_iwi_writer.h" // TextureUpscaleIwi::Format -- same
    // format enum below.
#include "texture_upscale_compress.h" // real lossless on-disk compression
#include <string>
#include <vector>
#include <unordered_map>
#include <unordered_set>
#include <algorithm>
    // (2026-10-01) -- see that header's own comment for the full rationale.

extern void LogFromController(const char* msg); // defined in dllmain.cpp

namespace TextureUpscaleCache
{
namespace
{
    bool g_cacheDirReady = false;
    char g_cacheDir[MAX_PATH];

    // Sanitizes a real image name into a safe, flat filename component --
    // real names observed live (texture_upscale_cache_research.md's own
    // FindOrLoadAsset/FUN_1401bae80 diagnostic rounds) include characters
    // like '~' and '-' (procedurally-generated composite names) and this
    // project has no static guarantee real names never contain a real path
    // separator ('/' or '\\') -- replace anything outside a conservative
    // safe set with '_' rather than assume. Truncates to fit the destination
    // buffer; a truncated-but-still-unique-enough name is an acceptable
    // degradation for a cache key, never a crash risk.
    void SanitizeForFilename(const char* name, char* out, size_t outSize)
    {
        size_t i = 0;
        for (; name[i] != '\0' && i + 1 < outSize; ++i) {
            char c = name[i];
            bool safe = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                        (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '~';
            out[i] = safe ? c : '_';
        }
        out[i] = '\0';
    }
}

// 2026-12-10: the folder holding the GAME (where texture_upscale_cache\ and custom_assets\ live). Inside the game
// process this is simply the exe's own folder. The standalone TextureCacheBuilder ships as <game>\tools\
// TextureCacheBuilder.exe and compiles this file, so there the exe folder has no iw5sp.exe/iw5mp.exe and the PARENT
// is the game folder; resolving relative to the exe sent the builder's cache to tools\texture_upscale_cache\, which
// the mod never reads.
static void GetGameDirWithSlash(char* out, size_t outSize)
{
    GetModuleFileNameA(nullptr, out, static_cast<DWORD>(outSize));
    char* lastSlash = strrchr(out, '\\');
    if (lastSlash) *(lastSlash + 1) = '\0';
    char probe[MAX_PATH];
    sprintf_s(probe, "%siw5sp.exe", out);
    if (GetFileAttributesA(probe) != INVALID_FILE_ATTRIBUTES) return;
    sprintf_s(probe, "%siw5mp.exe", out);
    if (GetFileAttributesA(probe) != INVALID_FILE_ATTRIBUTES) return;
    char parent[MAX_PATH];
    strcpy_s(parent, out);
    size_t len = strlen(parent);
    if (len > 1 && parent[len - 1] == '\\') parent[len - 1] = '\0';
    char* cut = strrchr(parent, '\\');
    if (!cut) return;
    *(cut + 1) = '\0';
    sprintf_s(probe, "%siw5sp.exe", parent);
    if (GetFileAttributesA(probe) != INVALID_FILE_ATTRIBUTES) strcpy_s(out, outSize, parent);
}

bool EnsureCacheDir()
{
    if (g_cacheDirReady) return true;
    char path[MAX_PATH];
    GetGameDirWithSlash(path, MAX_PATH);
    strcat_s(path, "texture_upscale_cache");
    CreateDirectoryA(path, nullptr); // ignore failure -- ERROR_ALREADY_EXISTS is the
        // common/expected case across sessions; any other failure surfaces naturally
        // as every subsequent read/write also failing, logged once at that point.
    strcpy_s(g_cacheDir, path);
    g_cacheDirReady = true;
    return true;
}

namespace
{
    // Builds the real, full on-disk path for a given (name, scale) cache
    // entry. Returns false if EnsureCacheDir() hasn't succeeded or the
    // sanitized name would produce an empty/degenerate filename.
    bool BuildCacheFilePath(const char* imageName, int scaleMultiplier, char* outPath, size_t outPathSize)
    {
        if (!g_cacheDirReady || !imageName || imageName[0] == '\0') return false;
        char safeName[256];
        SanitizeForFilename(imageName, safeName, sizeof(safeName));
        if (safeName[0] == '\0') return false;
        // "<dir>\<name>_<scale>x.iwi" -- the scale factor is part of the
        // filename itself (not a separate metadata sidecar) so changing
        // TextureRenderRes naturally invalidates old entries by no longer
        // matching any existing filename -- no explicit cache-invalidation
        // pass needed, matching this feature's own locked design.
        int written = sprintf_s(outPath, outPathSize, "%s\\%s_%dx.iwi", g_cacheDir, safeName, scaleMultiplier);
        return written > 0;
    }
}

namespace
{
    // Shared "read a whole file into a malloc'd buffer" helper -- used by
    // both TryLoadCachedUpscaledIwi and TryLoadCustomAsset below, which
    // differ only in how they build the real path, not in how they read it.
    uint8_t* ReadWholeFile(const char* path, uint32_t* outSize)
    {
        if (outSize) *outSize = 0;
        FILE* f = nullptr;
        if (fopen_s(&f, path, "rb") != 0 || !f) return nullptr; // real, expected
            // miss case -- no file at this path yet, not an error worth logging

        fseek(f, 0, SEEK_END);
        long size = ftell(f);
        if (size <= 0) {
            fclose(f);
            return nullptr;
        }
        fseek(f, 0, SEEK_SET);

        uint8_t* buffer = static_cast<uint8_t*>(malloc(static_cast<size_t>(size)));
        if (!buffer) {
            fclose(f);
            return nullptr;
        }
        size_t readBytes = fread(buffer, 1, static_cast<size_t>(size), f);
        fclose(f);
        if (readBytes != static_cast<size_t>(size)) {
            // Real, worth-logging case -- the file exists but is truncated/
            // corrupt. Treat identically to a miss for the caller (fall
            // through to the real, original image), but log it once so a
            // corrupt file doesn't silently and permanently shadow a real
            // texture.
            // Widened 2026-09-30 as part of the same sweep that found and fixed a
            // real, live sprintf_s overflow crash in this file's own corrupt-file
            // log line below -- this one's real worst case (~410 bytes) also
            // exceeded a 300-byte buffer, just hadn't been hit live yet.
            char buf[600];
            sprintf_s(buf, "[texture-upscale-cache] WARNING: '%.256s' read %zu of %ld expected bytes -- "
                "treating as a miss, falling back to the original image", path, readBytes, size);
            LogFromController(buf);
            free(buffer);
            return nullptr;
        }

        if (outSize) *outSize = static_cast<uint32_t>(size);
        return buffer;
    }

    // Real correctness validation (2026-09-30) -- a truncated write (this
    // project has now hit three real crashes/hangs mid-session while the
    // worker was actively writing cache files) can leave a file on disk
    // that reports a plausible size (Windows' own file-size metadata can
    // update before the actual data is flushed) but whose content is
    // garbage -- StoreUpscaledIwi's own temp-file-then-rename discipline
    // protects a concurrent READER from ever seeing a PARTIAL write, but
    // does nothing for a write that was already fully "renamed into place"
    // before a crash cut off the underlying flush. Live-reported: a
    // skybox that looked genuinely corrupt (not a decode/encode bug --
    // manually deleting and letting it recapture through the exact same
    // pipeline produced a correct result) turned out to be exactly this.
    // This feature's own cache ALWAYS writes DXT5 (see ProcessJob's own
    // header comment: "always re-encoded as DXT5 regardless of source
    // format"), always as a single mip -- so a real, cheap, definitive
    // check is possible: the header's own declared format/width/height
    // must produce an EXACT expected total file size; any mismatch means
    // the file is truncated, extended, or otherwise not what this feature
    // itself would ever have written, and is treated as fully corrupt.
    bool ValidateCachedIwi(const uint8_t* data, uint32_t size)
    {
        constexpr uint32_t kIwiHeaderSize = 0x20;
        if (!data || size <= kIwiHeaderSize) return false;
        if (data[0] != 'I' || data[1] != 'W' || data[2] != 'i' || data[3] != 8) return false;
        int8_t format = static_cast<int8_t>(data[0x08]);
        if (format != static_cast<int8_t>(TextureUpscaleIwi::Format::DXT5) &&
            format != static_cast<int8_t>(TextureUpscaleIwi::Format::DXT1)) return false; // the
            // writer emits DXT5, or DXT1 for fully opaque sources (2026-12-07)
        uint16_t width = *reinterpret_cast<const uint16_t*>(data + 0x0A);
        uint16_t height = *reinterpret_cast<const uint16_t*>(data + 0x0C);
        if (width == 0 || height == 0) return false;
        // Real fix (2026-10-01): this used to assume every cache file was
        // always exactly ONE mip level (true before the worker started
        // generating real mip chains -- see texture_upscale_worker.cpp's own
        // "Real mip chain" change) and recomputed an expected size from
        // width/height alone. Once the worker began shipping 1-4 real mip
        // levels, that single-level assumption made EVERY freshly-written
        // file read back smaller than its own real size, so this validator
        // flagged every one of them as corrupt and deleted them on the spot
        // -- a real, self-inflicted "all textures fail" regression, not a
        // genuine corruption. Fixed by trusting the header's own
        // fileSizeForPicmip[0] field instead of re-deriving an expected size
        // independently -- EncodeIwi8 already guarantees that field equals
        // the real total file size (version header + header + every mip
        // present), by construction, regardless of how many levels a given
        // file actually has. Byte offset 0x10 = 4 (version tag) + 4 (flags)
        // + 1 (format) + 1 (unused) + 6 (dimensions[3]) = the first
        // fileSizeForPicmip entry, matching RawIwiHeader's real, disassembly-
        // confirmed field order (see texture_upscale_iwi_writer.cpp).
        uint32_t declaredTotal = *reinterpret_cast<const uint32_t*>(data + 0x10);
        if (declaredTotal != size) return false;
        // 2026-12-07: also require the exact mip chain the native reader walks
        // (NativeMipCount). Files written before this check used the source's
        // level count and flags=0, so the reader walked more levels than the
        // file held; they now fail here and get regenerated.
        return TextureUpscaleIwi::MatchesNativeLoadContract(data, size);
    }

    // Real, minimal on-disk wrapper for the compressed cache format
    // (2026-10-01) -- precedes the real LZMS-compressed IWI bytes in every
    // file this feature writes from here on. `magic` lets a reader tell a
    // genuinely new-format file from a stale pre-compression one left over
    // from before this change (treated as corrupt/miss, same as any other
    // validation failure -- forces a clean recapture rather than trying to
    // read compressed bytes as if they were raw IWI data). `uncompressedSize`
    // is required up front by DecompressBuffer's own real contract (the
    // Windows Compression API needs to know the real target size before
    // decompressing, not just "big enough").
#pragma pack(push, 1)
    struct CompressedCacheHeader
    {
        char magic[4]; // "MWC1"
        uint32_t uncompressedSize;
    };
#pragma pack(pop)
    static_assert(sizeof(CompressedCacheHeader) == 8, "CompressedCacheHeader must be exactly 8 bytes");
}

// ---- Texture packs (2026-12-20) ---------------------------------------------------------------------------------------
// The cache used to be one file per texture (18,000+ of them). Antivirus scans each file as it is opened, so a level that
// needs thousands of textures it has not seen since its last definition update stalls on those opens, and LZMS unpacks
// slowly. Textures now live in packs, texture_upscale_cache\packs\upscale_NNNN.iwd: each an ordinary zip (stored
// entries) of up to 1000 textures, every entry our own "MWX1" header and the full texture compressed with XPRESS, which
// unpacks several times faster. Every pack is opened once, on a background thread at launch, and read by offset from
// then on. Packs are only ever appended to: a texture the upscaler finishes mid-session goes into the open pack and is
// served the next time the game asks for it, and the zip directory is rewritten after each one so the file is always a
// valid zip. One process writes a pack at a time (a named mutex), so the game and TextureCacheBuilder never write the
// same one. Loose files are still read, with a time limit so a slow open can never freeze a load, and are moved into
// packs in the background (MigrateLooseFiles). Nothing is trimmed or re-encoded: every byte of the upscale is kept.
namespace
{
    constexpr uint32_t kPackMaxEntries = 1000;
    constexpr uint64_t kPackMaxBytes = 3500ull << 20; // zip offsets are 32-bit
    constexpr DWORD kLooseReadLimitMs = 500;

#pragma pack(push, 1)
    struct PackBlobHeader { char magic[4]; uint32_t uncompressedSize; }; // "MWX1", then the XPRESS stream
#pragma pack(pop)

    struct PackItem { std::string name; uint32_t crc; uint32_t size; uint32_t local; };
    struct PackFile {
        HANDLE read = INVALID_HANDLE_VALUE, write = INVALID_HANDLE_VALUE;
        HANDLE owner = nullptr; // our hold on the named mutex while we write it
        int number = 0;
        std::vector<PackItem> items;
        uint64_t appendAt = 0; // where the next entry goes (over the old directory)
    };
    struct PackEntry { int file; uint64_t offset; uint32_t size; };

    SRWLOCK g_packLock = SRWLOCK_INIT;
    CRITICAL_SECTION g_packWrite;
    std::vector<PackFile*> g_packs;
    std::unordered_map<std::string, PackEntry> g_packIndex;
    int g_packWriter = -1;
    volatile LONG g_packsReady = 0;
    HANDLE g_packsReadyEvent = nullptr;
    INIT_ONCE g_packOnce = INIT_ONCE_STATIC_INIT;

    typedef DWORD(WINAPI* Crc32_t)(DWORD, const BYTE*, INT);
    DWORD Crc32(const void* data, uint32_t size)
    {
        static Crc32_t crc = reinterpret_cast<Crc32_t>(GetProcAddress(GetModuleHandleA("ntdll.dll"), "RtlComputeCrc32"));
        return crc ? crc(0, static_cast<const BYTE*>(data), static_cast<INT>(size)) : 0;
    }
    bool ReadAt(HANDLE h, uint64_t at, void* buffer, uint32_t size)
    {
        OVERLAPPED o{};
        o.Offset = static_cast<DWORD>(at);
        o.OffsetHigh = static_cast<DWORD>(at >> 32);
        DWORD got = 0;
        return ReadFile(h, buffer, size, &got, &o) && got == size;
    }
    bool WriteAt(HANDLE h, uint64_t at, const void* buffer, uint32_t size)
    {
        OVERLAPPED o{};
        o.Offset = static_cast<DWORD>(at);
        o.OffsetHigh = static_cast<DWORD>(at >> 32);
        DWORD put = 0;
        return WriteFile(h, buffer, size, &put, &o) && put == size;
    }
    uint16_t U16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }
    uint32_t U32(const uint8_t* p) { uint32_t v; memcpy(&v, p, 4); return v; }
    void Put16(std::vector<uint8_t>& o, uint16_t v) { o.push_back(static_cast<uint8_t>(v)); o.push_back(static_cast<uint8_t>(v >> 8)); }
    void Put32(std::vector<uint8_t>& o, uint32_t v) { for (int i = 0; i < 4; ++i) o.push_back(static_cast<uint8_t>(v >> (8 * i))); }

    void PackPath(int number, char* out, size_t outSize) { sprintf_s(out, outSize, "%s\\packs\\upscale_%04d.iwd", g_cacheDir, number); }

    // Reads a pack's directory (or, after a crash before the directory was written, walks its entries) into the index.
    // Called with g_packLock held exclusively.
    void IndexPack(int fileIndex)
    {
        PackFile& f = *g_packs[fileIndex];
        LARGE_INTEGER size{};
        if (!GetFileSizeEx(f.read, &size)) return;
        const uint64_t total = static_cast<uint64_t>(size.QuadPart);
        bool done = false;
        if (total >= 22) {
            uint8_t end[22];
            if (ReadAt(f.read, total - 22, end, 22) && U32(end) == 0x06054b50) {
                const uint32_t cdSize = U32(end + 12), cdAt = U32(end + 16);
                if (static_cast<uint64_t>(cdAt) + cdSize == total - 22) {
                    std::vector<uint8_t> cd(cdSize);
                    if (cdSize == 0 || ReadAt(f.read, cdAt, cd.data(), cdSize)) {
                        size_t p = 0;
                        while (p + 46 <= cd.size() && U32(&cd[p]) == 0x02014b50) {
                            const uint16_t n = U16(&cd[p + 28]), extra = U16(&cd[p + 30]), note = U16(&cd[p + 32]);
                            if (p + 46 + n > cd.size()) break;
                            f.items.push_back({ std::string(reinterpret_cast<const char*>(&cd[p + 46]), n), U32(&cd[p + 16]), U32(&cd[p + 20]), U32(&cd[p + 42]) });
                            p += 46 + static_cast<size_t>(n) + extra + note;
                        }
                        f.appendAt = cdAt;
                        done = true;
                    }
                }
            }
        }
        if (!done) { // no directory: walk the entries one by one and keep the whole ones
            uint64_t at = 0;
            uint8_t head[30];
            while (at + 30 <= total && ReadAt(f.read, at, head, 30) && U32(head) == 0x04034b50) {
                const uint32_t blob = U32(head + 18);
                const uint16_t n = U16(head + 26), extra = U16(head + 28);
                if (n == 0 || n > 400 || at + 30 + n + extra + blob > total) break;
                std::string name(n, '\0');
                if (!ReadAt(f.read, at + 30, &name[0], n)) break;
                f.items.push_back({ name, U32(head + 14), blob, static_cast<uint32_t>(at) });
                at += 30ull + n + extra + blob;
            }
            f.appendAt = at;
        }
        for (const PackItem& it : f.items) {
            const std::string key = it.name.compare(0, 7, "images/") == 0 ? it.name.substr(7) : it.name;
            g_packIndex[key] = { fileIndex, static_cast<uint64_t>(it.local) + 30 + it.name.size(), it.size }; // later ones win
        }
    }

    DWORD WINAPI OpenPacksThread(LPVOID)
    {
        char dir[MAX_PATH], pattern[MAX_PATH];
        sprintf_s(dir, "%s\\packs", g_cacheDir);
        CreateDirectoryA(dir, nullptr);
        sprintf_s(pattern, "%s\\upscale_*.iwd", dir);
        std::vector<int> numbers;
        WIN32_FIND_DATAA fd;
        HANDLE find = FindFirstFileA(pattern, &fd);
        if (find != INVALID_HANDLE_VALUE) {
            do { int n = 0; if (sscanf_s(fd.cFileName, "upscale_%d.iwd", &n) == 1) numbers.push_back(n); } while (FindNextFileA(find, &fd));
            FindClose(find);
        }
        std::sort(numbers.begin(), numbers.end());
        AcquireSRWLockExclusive(&g_packLock);
        for (int n : numbers) {
            char path[MAX_PATH];
            PackPath(n, path, sizeof(path));
            HANDLE h = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (h == INVALID_HANDLE_VALUE) continue;
            PackFile* f = new PackFile();
            f->read = h;
            f->number = n;
            g_packs.push_back(f);
            IndexPack(static_cast<int>(g_packs.size()) - 1);
        }
        const size_t packs = g_packs.size(), textures = g_packIndex.size();
        ReleaseSRWLockExclusive(&g_packLock);
        InterlockedExchange(&g_packsReady, 1);
        SetEvent(g_packsReadyEvent);
        char buf[200];
        sprintf_s(buf, "[texture-upscale-cache] texture packs ready: %zu pack(s), %zu texture(s).", packs, textures);
        LogFromController(buf);
        return 0;
    }

    BOOL CALLBACK StartPacks(PINIT_ONCE, PVOID, PVOID*)
    {
        InitializeCriticalSection(&g_packWrite);
        g_packsReadyEvent = CreateEventA(nullptr, TRUE, FALSE, nullptr);
        if (HANDLE t = CreateThread(nullptr, 0, OpenPacksThread, nullptr, 0, nullptr)) CloseHandle(t);
        else OpenPacksThread(nullptr);
        return TRUE;
    }
    void EnsurePacks() { InitOnceExecuteOnce(&g_packOnce, StartPacks, nullptr, nullptr); }
    bool PacksReady() { EnsurePacks(); return g_packsReady != 0; }
    void WaitPacks() { EnsurePacks(); WaitForSingleObject(g_packsReadyEvent, INFINITE); }

    bool BuildKey(const char* imageName, int scaleMultiplier, char* out, size_t outSize)
    {
        if (!imageName || imageName[0] == '\0') return false;
        char safeName[256];
        SanitizeForFilename(imageName, safeName, sizeof(safeName));
        if (safeName[0] == '\0') return false;
        return sprintf_s(out, outSize, "%s_%dx.iwi", safeName, scaleMultiplier) > 0;
    }

    bool ClaimPack(int number, HANDLE& owner)
    {
        char name[64];
        sprintf_s(name, "Local\\NCP_UpscalePack_%04d", number);
        owner = CreateMutexA(nullptr, FALSE, name);
        if (!owner) return false;
        const DWORD w = WaitForSingleObject(owner, 0);
        if (w == WAIT_OBJECT_0 || w == WAIT_ABANDONED) return true;
        CloseHandle(owner);
        owner = nullptr;
        return false;
    }

    // The pack this process writes to: the newest one if it has room and nobody else writes it, otherwise a new one.
    // Called with g_packWrite held.
    PackFile* Writer()
    {
        if (g_packWriter >= 0) {
            PackFile* w = g_packs[g_packWriter];
            if (w->items.size() < kPackMaxEntries && w->appendAt < kPackMaxBytes) return w;
            ReleaseMutex(w->owner); CloseHandle(w->owner); w->owner = nullptr;
            CloseHandle(w->write); w->write = INVALID_HANDLE_VALUE;
            g_packWriter = -1;
        }
        AcquireSRWLockShared(&g_packLock);
        const int last = g_packs.empty() ? -1 : static_cast<int>(g_packs.size()) - 1;
        int next = last >= 0 ? g_packs[last]->number + 1 : 0;
        ReleaseSRWLockShared(&g_packLock);
        if (last >= 0) {
            PackFile* f = g_packs[last];
            HANDLE owner = nullptr;
            if (f->items.size() < kPackMaxEntries && f->appendAt < kPackMaxBytes && ClaimPack(f->number, owner)) {
                char path[MAX_PATH];
                PackPath(f->number, path, sizeof(path));
                f->write = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
                if (f->write != INVALID_HANDLE_VALUE) { f->owner = owner; g_packWriter = last; return f; }
                ReleaseMutex(owner); CloseHandle(owner);
            }
        }
        for (int tries = 0; tries < 64; ++tries, ++next) { // a new pack
            HANDLE owner = nullptr;
            if (!ClaimPack(next, owner)) continue;
            char path[MAX_PATH];
            PackPath(next, path, sizeof(path));
            HANDLE write = CreateFileA(path, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (write == INVALID_HANDLE_VALUE) { ReleaseMutex(owner); CloseHandle(owner); continue; }
            HANDLE read = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            PackFile* f = new PackFile();
            f->read = read != INVALID_HANDLE_VALUE ? read : write;
            f->write = write;
            f->owner = owner;
            f->number = next;
            AcquireSRWLockExclusive(&g_packLock);
            g_packs.push_back(f);
            g_packWriter = static_cast<int>(g_packs.size()) - 1;
            ReleaseSRWLockExclusive(&g_packLock);
            return f;
        }
        return nullptr;
    }

    // Adds one texture to the open pack, then writes the zip directory after it.
    bool AppendToPack(const char* key, const uint8_t* iwi, uint32_t iwiSize)
    {
        uint32_t packedSize = 0;
        uint8_t* packed = TextureUpscaleCompress::CompressBuffer(iwi, iwiSize, &packedSize, TextureUpscaleCompress::Algorithm::Xpress);
        if (!packed) return false;
        std::vector<uint8_t> blob(sizeof(PackBlobHeader) + packedSize);
        const PackBlobHeader h{ { 'M', 'W', 'X', '1' }, iwiSize };
        memcpy(blob.data(), &h, sizeof(h));
        memcpy(blob.data() + sizeof(h), packed, packedSize);
        free(packed);
        const std::string name = std::string("images/") + key;
        const uint32_t crc = Crc32(blob.data(), static_cast<uint32_t>(blob.size()));
        WaitPacks();
        EnterCriticalSection(&g_packWrite);
        PackFile* f = Writer();
        bool ok = f != nullptr;
        if (ok) {
            std::vector<uint8_t> out;
            Put32(out, 0x04034b50); Put16(out, 20); Put16(out, 0); Put16(out, 0); Put16(out, 0); Put16(out, 0x21);
            Put32(out, crc); Put32(out, static_cast<uint32_t>(blob.size())); Put32(out, static_cast<uint32_t>(blob.size()));
            Put16(out, static_cast<uint16_t>(name.size())); Put16(out, 0);
            out.insert(out.end(), name.begin(), name.end());
            out.insert(out.end(), blob.begin(), blob.end());
            const uint64_t local = f->appendAt;
            f->items.push_back({ name, crc, static_cast<uint32_t>(blob.size()), static_cast<uint32_t>(local) });
            const uint64_t cdAt = local + out.size();
            std::vector<uint8_t> cd;
            for (const PackItem& it : f->items) {
                Put32(cd, 0x02014b50); Put16(cd, 20); Put16(cd, 20); Put16(cd, 0); Put16(cd, 0); Put16(cd, 0); Put16(cd, 0x21);
                Put32(cd, it.crc); Put32(cd, it.size); Put32(cd, it.size);
                Put16(cd, static_cast<uint16_t>(it.name.size())); Put16(cd, 0); Put16(cd, 0); Put16(cd, 0); Put16(cd, 0); Put32(cd, 0);
                Put32(cd, it.local);
                cd.insert(cd.end(), it.name.begin(), it.name.end());
            }
            const uint32_t cdSize = static_cast<uint32_t>(cd.size());
            Put32(cd, 0x06054b50); Put16(cd, 0); Put16(cd, 0);
            Put16(cd, static_cast<uint16_t>(f->items.size())); Put16(cd, static_cast<uint16_t>(f->items.size()));
            Put32(cd, cdSize); Put32(cd, static_cast<uint32_t>(cdAt)); Put16(cd, 0);
            ok = WriteAt(f->write, local, out.data(), static_cast<uint32_t>(out.size())) &&
                 WriteAt(f->write, cdAt, cd.data(), static_cast<uint32_t>(cd.size()));
            if (ok) {
                f->appendAt = cdAt;
                AcquireSRWLockExclusive(&g_packLock);
                g_packIndex[key] = { g_packWriter, local + 30 + name.size(), static_cast<uint32_t>(blob.size()) };
                ReleaseSRWLockExclusive(&g_packLock);
            } else {
                f->items.pop_back();
            }
        }
        LeaveCriticalSection(&g_packWrite);
        return ok;
    }

    // One texture out of a pack (nullptr when it is not in one).
    uint8_t* LoadFromPack(const char* key, uint32_t* outSize)
    {
        EnsurePacks();
        if (!g_packsReady && WaitForSingleObject(g_packsReadyEvent, 2000) != WAIT_OBJECT_0) return nullptr; // opening is quick; never wait long
        AcquireSRWLockShared(&g_packLock);
        auto it = g_packIndex.find(key);
        const bool found = it != g_packIndex.end();
        const PackEntry e = found ? it->second : PackEntry{};
        const HANDLE h = found ? g_packs[e.file]->read : INVALID_HANDLE_VALUE;
        const int number = found ? g_packs[e.file]->number : 0;
        ReleaseSRWLockShared(&g_packLock);
        if (!found || e.size <= sizeof(PackBlobHeader)) return nullptr;
        std::vector<uint8_t> blob(e.size);
        uint8_t* data = nullptr;
        PackBlobHeader head{};
        if (ReadAt(h, e.offset, blob.data(), e.size)) {
            memcpy(&head, blob.data(), sizeof(head));
            if (memcmp(head.magic, "MWX1", 4) == 0)
                data = TextureUpscaleCompress::DecompressBuffer(blob.data() + sizeof(head), e.size - static_cast<uint32_t>(sizeof(head)),
                                                                head.uncompressedSize, TextureUpscaleCompress::Algorithm::Xpress);
        }
        if (!data || !ValidateCachedIwi(data, head.uncompressedSize)) {
            char buf[400];
            sprintf_s(buf, "[texture-upscale-cache] '%.200s' in pack %d is damaged -- skipped, the original texture is used.", key, number);
            LogFromController(buf);
            free(data);
            AcquireSRWLockExclusive(&g_packLock);
            g_packIndex.erase(key);
            ReleaseSRWLockExclusive(&g_packLock);
            return nullptr;
        }
        uint32_t flags = 0;
        memcpy(&flags, data + 4, sizeof(flags));
        if (TextureUpscaleIwi::IsMiplessWrappingSprite(flags)) { free(data); return nullptr; }
        if (outSize) *outSize = head.uncompressedSize;
        return data;
    }
}

// A loose file is read on a worker and given kLooseReadLimitMs: a slow open (antivirus, a busy disk) costs this one
// texture for this load, never the whole load.
static uint8_t* LoadLooseFile(const char* path, const char* imageName, uint32_t* outSize);
namespace
{
    struct LooseJob { char path[MAX_PATH]; char name[256]; uint8_t* data; uint32_t size; HANDLE done; volatile LONG refs; };
    void DropJob(LooseJob* j) { if (InterlockedDecrement(&j->refs) == 0) { free(j->data); CloseHandle(j->done); delete j; } }
    DWORD WINAPI LooseJobThread(LPVOID param)
    {
        LooseJob* j = static_cast<LooseJob*>(param);
        j->data = LoadLooseFile(j->path, j->name, &j->size);
        SetEvent(j->done);
        DropJob(j);
        return 0;
    }
    uint8_t* LoadLooseWithLimit(const char* path, const char* imageName, uint32_t* outSize)
    {
        if (GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES) return nullptr;
        LooseJob* j = new LooseJob{};
        strcpy_s(j->path, path);
        strncpy_s(j->name, imageName ? imageName : "", _TRUNCATE);
        j->done = CreateEventA(nullptr, TRUE, FALSE, nullptr);
        j->refs = 2;
        if (!j->done || !QueueUserWorkItem(LooseJobThread, j, WT_EXECUTELONGFUNCTION)) {
            if (j->done) CloseHandle(j->done);
            delete j;
            return LoadLooseFile(path, imageName, outSize);
        }
        uint8_t* data = nullptr;
        if (WaitForSingleObject(j->done, kLooseReadLimitMs) == WAIT_OBJECT_0) {
            data = j->data;
            j->data = nullptr;
            if (outSize) *outSize = j->size;
        } else {
            static volatile LONG s_logged = 0;
            if (InterlockedIncrement(&s_logged) <= 20) {
                char buf[400];
                sprintf_s(buf, "[texture-upscale-cache] '%.200s' took over %lu ms to read -- the original texture is used this time.",
                          imageName ? imageName : "?", kLooseReadLimitMs);
                LogFromController(buf);
            }
        }
        DropJob(j);
        return data;
    }
}
// One loose cache file (the format before texture packs): read, unpack (LZMS) and check it.
static uint8_t* LoadLooseFile(const char* path, const char* imageName, uint32_t* outSize)
{
    if (outSize) *outSize = 0;
    uint32_t rawSize = 0;
    uint8_t* raw = ReadWholeFile(path, &rawSize);
    if (!raw) return nullptr;

    // Real decompression step (2026-10-01) -- every file this feature
    // writes now starts with CompressedCacheHeader; a file too small to
    // hold one, or with the wrong magic (a stale pre-compression file left
    // over from before this change, or genuine corruption), is treated
    // exactly like any other validation failure below -- deleted, forcing a
    // clean recapture rather than trying to interpret compressed bytes as
    // raw IWI data.
    // Both failure paths below log explicitly (2026-10-01 fix): the original
    // version of this check deleted a mismatched file completely silently,
    // which is exactly why a real format mismatch between this function and
    // StoreUpscaledIwi's own write side (same day, same feature) went
    // unnoticed in the log for an entire test session -- 38 real "upscaled
    // ... and cached" completions, 0 real files surviving on disk, and
    // nothing in the log to explain why. Never leave a cache-eviction path
    // silent again.
    if (rawSize <= sizeof(CompressedCacheHeader)) {
        char buf[600];
        sprintf_s(buf, "[texture-upscale-cache] CORRUPT cache file detected and deleted (too small for "
            "even the compression header, %u bytes): '%.256s' -- will be treated as a miss and "
            "recaptured/regenerated the next time this image is loaded.", rawSize, path);
        LogFromController(buf);
        free(raw);
        DeleteFileA(path);
        return nullptr;
    }
    const CompressedCacheHeader* hdr = reinterpret_cast<const CompressedCacheHeader*>(raw);
    if (hdr->magic[0] != 'M' || hdr->magic[1] != 'W' || hdr->magic[2] != 'C' || hdr->magic[3] != '1') {
        char buf[600];
        sprintf_s(buf, "[texture-upscale-cache] CORRUPT cache file detected and deleted (wrong magic -- "
            "either a stale pre-compression file or genuine corruption): '%.256s' -- will be treated as "
            "a miss and recaptured/regenerated the next time this image is loaded.", path);
        LogFromController(buf);
        free(raw);
        DeleteFileA(path);
        return nullptr;
    }
    uint32_t size = 0;
    uint8_t* data = TextureUpscaleCompress::DecompressBuffer(
        raw + sizeof(CompressedCacheHeader),
        rawSize - static_cast<uint32_t>(sizeof(CompressedCacheHeader)),
        hdr->uncompressedSize);
    // Real, live-confirmed crash (2026-10-01): `hdr` points INTO `raw`'s own
    // memory -- freeing raw here, before reading hdr->uncompressedSize below,
    // was a genuine use-after-free. Depending on whether the freed memory
    // got reused immediately (far more likely under this project's own
    // heavy concurrent worker/compression-thread allocation churn), this
    // either silently read back garbage (explaining intermittent tiny/
    // corrupt cache files logged with a nonsensical byte count) or hard-
    // crashed reading unmapped memory (WinDbg-confirmed: access violation
    // at this exact line, inside TryLoadCachedUpscaledIwi, called from
    // WorkerThreadProc's own post-write verification read). Captured into a
    // real local BEFORE freeing raw -- the fix is simply ordering, not a
    // new allocation.
    uint32_t realUncompressedSize = hdr->uncompressedSize;
    free(raw);
    if (!data) {
        // Real decompression failure -- a genuinely corrupt/truncated
        // compressed blob. Same "delete, force a clean recapture" handling
        // as every other corruption case in this function.
        char buf[600];
        sprintf_s(buf, "[texture-upscale-cache] CORRUPT cache file detected and deleted (decompression "
            "failed): '%.256s' -- will be treated as a miss and recaptured/regenerated the next time "
            "this image is loaded.", path);
        LogFromController(buf);
        DeleteFileA(path);
        return nullptr;
    }
    size = realUncompressedSize;

    if (!ValidateCachedIwi(data, size)) {
        // Real, live-confirmed crash (2026-09-30, FAIL_FAST_INVALID_ARG via
        // sprintf_s): the original buf[300] was genuinely too small for this
        // line's own real worst case (literal text ~170 bytes + up to 256
        // bytes for the truncated path + up to 10 digits for %u) -- the same
        // recurring sprintf_s-overflow bug class this project has hit many
        // times before, this time self-inflicted in this exact fix. Widened
        // with real margin, not just barely over the computed worst case.
        char buf[600];
        sprintf_s(buf, "[texture-upscale-cache] CORRUPT cache file detected and deleted: '%.256s' "
            "(%u bytes) -- will be treated as a miss and recaptured/regenerated the next time this "
            "image is loaded.", path, size);
        LogFromController(buf);
        free(data);
        DeleteFileA(path); // real, deliberate: never let a confirmed-corrupt file linger to be
            // served again or independently rediscovered -- forces a genuine rebuild.
        return nullptr;
    }

    // 2026-12-08: never serve an effect sprite without mipmaps (see
    // TextureUpscaleIwi::IsMiplessWrappingSprite). Caches built before this
    // rule hold such files; the cached header keeps the source's flags, so
    // they are recognised here, deleted, and the original texture is used.
    // The capture paths refuse to queue them again (ShouldEsrganSource).
    {
        uint32_t cachedFlags = 0;
        memcpy(&cachedFlags, data + 4, sizeof(cachedFlags)); // ValidateCachedIwi checked size
        if (TextureUpscaleIwi::IsMiplessWrappingSprite(cachedFlags)) {
            char buf[400];
            sprintf_s(buf, "[texture-upscale-cache] '%.200s' is an effect sprite without mipmaps "
                "(flags 0x%X), cached before 2026-12-08 -- deleted, original texture used.",
                imageName ? imageName : "?", cachedFlags);
            LogFromController(buf);
            free(data);
            DeleteFileA(path);
            return nullptr;
        }
    }

    if (outSize) *outSize = size;
    return data;
}

// Lightweight existence check (2026-09-29) -- GetFileAttributesA, never a
// real file open/read, for the session-continuity basemap's own startup
// coverage count (texture_upscale_worker.cpp's LoadPendingManifest), which
// needs to check up to ~17,000 names quickly without paying a real open+read
// cost per name the way TryLoadCachedUpscaledIwi above does.
bool IsNeverUpscaled(const char* imageName)
{
    static const std::unordered_set<std::string> names = {
#include "texture_names_never.inc"
    };
    if (!imageName || !imageName[0]) return false;
    char safeName[256];
    SanitizeForFilename(imageName, safeName, sizeof(safeName));
    for (char* c = safeName; *c; ++c) if (*c >= 'A' && *c <= 'Z') *c = static_cast<char>(*c + 32);
    return names.count(safeName) != 0;
}

bool IsReady() { return EnsureCacheDir() && PacksReady(); }

uint8_t* TryLoadCachedUpscaledIwi(const char* imageName, int scaleMultiplier, uint32_t* outSize)
{
    if (outSize) *outSize = 0;
    if (IsNeverUpscaled(imageName)) return nullptr; // also hides copies made before 2026-12-29
    if (!EnsureCacheDir()) return nullptr;
    char key[300];
    if (!BuildKey(imageName, scaleMultiplier, key, sizeof(key))) return nullptr;
    if (uint8_t* packed = LoadFromPack(key, outSize)) return packed;
    char path[MAX_PATH];
    if (!BuildCacheFilePath(imageName, scaleMultiplier, path, sizeof(path))) return nullptr;
    return LoadLooseWithLimit(path, imageName, outSize);
}

bool CacheEntryExists(const char* imageName, int scaleMultiplier)
{
    if (!EnsureCacheDir() || IsNeverUpscaled(imageName)) return false;
    char key[300];
    if (!BuildKey(imageName, scaleMultiplier, key, sizeof(key))) return false;
    if (!PacksReady()) return true; // the packs open in the first moments after launch: never upscale anything twice
    AcquireSRWLockShared(&g_packLock);
    const bool packed = g_packIndex.count(key) != 0;
    ReleaseSRWLockShared(&g_packLock);
    if (packed) return true;
    char path[MAX_PATH];
    if (!BuildCacheFilePath(imageName, scaleMultiplier, path, sizeof(path))) return false;
    DWORD attrs = GetFileAttributesA(path);
    return attrs != INVALID_FILE_ATTRIBUTES && !(attrs & FILE_ATTRIBUTE_DIRECTORY);
}

int MigrateLooseFiles(bool (*busy)())
{
    if (!EnsureCacheDir()) return 0;
    WaitPacks();
    char pattern[MAX_PATH];
    sprintf_s(pattern, "%s\\*.iwi", g_cacheDir);
    std::vector<std::string> names;
    WIN32_FIND_DATAA fd;
    HANDLE find = FindFirstFileA(pattern, &fd);
    if (find != INVALID_HANDLE_VALUE) {
        do { if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) names.push_back(fd.cFileName); } while (FindNextFileA(find, &fd));
        FindClose(find);
    }
    if (names.empty()) return 0;
    char buf[200];
    sprintf_s(buf, "[texture-upscale-cache] moving %zu cached textures into packs (in the background, paused while the game loads).", names.size());
    LogFromController(buf);
    int moved = 0;
    for (const std::string& key : names) {
        while (busy && busy()) Sleep(500);
        char path[MAX_PATH];
        sprintf_s(path, "%s\\%s", g_cacheDir, key.c_str());
        AcquireSRWLockShared(&g_packLock);
        const bool packed = g_packIndex.count(key) != 0;
        ReleaseSRWLockShared(&g_packLock);
        if (!packed) {
            uint32_t size = 0;
            uint8_t* data = LoadLooseFile(path, key.c_str(), &size);
            if (!data) continue; // a damaged one is deleted by LoadLooseFile
            const bool ok = AppendToPack(key.c_str(), data, size);
            free(data);
            if (!ok) { LogFromController("[texture-upscale-cache] moving textures into packs stopped: a pack could not be written."); break; }
        }
        DeleteFileA(path);
        if (++moved % 500 == 0) {
            sprintf_s(buf, "[texture-upscale-cache] moved %d of %zu cached textures into packs.", moved, names.size());
            LogFromController(buf);
        }
    }
    sprintf_s(buf, "[texture-upscale-cache] moving cached textures into packs finished: %d of %zu.", moved, names.size());
    LogFromController(buf);
    return moved;
}

bool StoreUpscaledIwi(const char* imageName, int scaleMultiplier, const uint8_t* iwiData, uint32_t iwiSize)
{
    if (!EnsureCacheDir()) return false;
    if (!iwiData || iwiSize == 0) return false;

    char path[MAX_PATH];
    if (!BuildCacheFilePath(imageName, scaleMultiplier, path, sizeof(path))) return false;
    char key[300];
    if (BuildKey(imageName, scaleMultiplier, key, sizeof(key)) && AppendToPack(key, iwiData, iwiSize)) {
        DeleteFileA(path); // an older loose copy, if any
        return true;
    }

    // Real fix (2026-10-01): this previously wrote iwiData raw while the
    // READ side (TryLoadCachedUpscaledIwi) had already been switched to
    // require the new CompressedCacheHeader-wrapped format -- a real,
    // self-inflicted format mismatch that made EVERY freshly-written file
    // fail its own magic-byte check the instant ProcessJob's own
    // post-write verification read it back, silently deleting it (that
    // specific failure path logs nothing, which is why this stayed hidden
    // until the on-disk file count was checked directly: 38 logged
    // "upscaled ... and cached" completions, 0 real files on disk).
    // Compress here, actually writing what the reader now expects.
    uint32_t compressedSize = 0;
    uint8_t* compressed = TextureUpscaleCompress::CompressBuffer(iwiData, iwiSize, &compressedSize);
    if (!compressed) {
        char buf[600];
        sprintf_s(buf, "[texture-upscale-cache] FAILED to compress '%.256s' (%u bytes)", path, iwiSize);
        LogFromController(buf);
        return false;
    }

    CompressedCacheHeader hdr{};
    hdr.magic[0] = 'M'; hdr.magic[1] = 'W'; hdr.magic[2] = 'C'; hdr.magic[3] = '1';
    hdr.uncompressedSize = iwiSize;

    // Write to a temp file then rename into place -- avoids a reader (the
    // synchronous TryLoadCachedUpscaledIwi above, called from the real
    // engine's own image-load hot path) ever observing a partially-written
    // cache file, matching the same "never let a reader see a half-written
    // file" discipline asset_capture.cpp's own background-write-worker
    // already established for this codebase, without needing a second,
    // separate write queue here.
    char tempPath[MAX_PATH];
    sprintf_s(tempPath, "%s.tmp", path);

    // Every buf[] below widened to 600 in the same 2026-09-30 sweep that found
    // and fixed a real, live sprintf_s overflow crash in this file (all four
    // of these real worst-case computations exceed a 300-byte buffer once the
    // %.256s path substitution is near its own real max, just hadn't been hit
    // live yet).
    FILE* f = nullptr;
    if (fopen_s(&f, tempPath, "wb") != 0 || !f) {
        char buf[600];
        sprintf_s(buf, "[texture-upscale-cache] FAILED to open '%.256s' for write", tempPath);
        LogFromController(buf);
        free(compressed);
        return false;
    }
    size_t written = fwrite(&hdr, 1, sizeof(hdr), f);
    written += fwrite(compressed, 1, compressedSize, f);
    fclose(f);
    free(compressed);
    size_t expectedWritten = sizeof(hdr) + compressedSize;
    if (written != expectedWritten) {
        char buf[600];
        sprintf_s(buf, "[texture-upscale-cache] FAILED to write '%.256s' -- wrote %zu of %zu bytes", tempPath, written, expectedWritten);
        LogFromController(buf);
        DeleteFileA(tempPath);
        return false;
    }

    if (!MoveFileExA(tempPath, path, MOVEFILE_REPLACE_EXISTING)) {
        char buf[600];
        sprintf_s(buf, "[texture-upscale-cache] FAILED to finalize '%.256s' (MoveFileExA error=%lu)", path, GetLastError());
        LogFromController(buf);
        DeleteFileA(tempPath);
        return false;
    }

    return true;
}

uint8_t* TryLoadCustomAsset(const char* imageName, uint32_t* outSize)
{
    if (outSize) *outSize = 0;
    if (!imageName || imageName[0] == '\0') return nullptr;

    char safeName[256];
    SanitizeForFilename(imageName, safeName, sizeof(safeName));
    if (safeName[0] == '\0') return nullptr;

    // Real, bundled, shipped-with-the-mod asset directory -- distinct from
    // texture_upscale_cache\ (that one holds runtime-generated upscale
    // entries; this one holds fixed assets the mod itself ships, e.g. the
    // custom main menu background). Deployed alongside d3d9.dll by
    // proxy_d3d9.vcxproj's own build (mirrors the DXVK binary's existing
    // DeployDxvk target) -- never created/written by this project's own
    // runtime code, only ever read.
    char exeDir[MAX_PATH];
    GetGameDirWithSlash(exeDir, MAX_PATH);

    char path[MAX_PATH];
    sprintf_s(path, "%scustom_assets\\%s.iwi", exeDir, safeName);

    uint32_t size = 0;
    uint8_t* data = ReadWholeFile(path, &size);
    if (!data) return nullptr;
    // 2026-12-07: a custom/community IWI that breaks the native load contract
    // either kills the game (fatal 'Image file corrupt.') or makes the reader
    // run past the data. Refuse it and let the original asset load instead.
    const char* reason = nullptr;
    if (!TextureUpscaleIwi::MatchesNativeLoadContract(data, size, &reason)) {
        char buf[600];
        sprintf_s(buf, "[texture-upscale-cache] custom_assets file REJECTED (loading the original instead): "
            "'%.256s' -- %.200s", path, reason ? reason : "?");
        LogFromController(buf);
        free(data);
        return nullptr;
    }
    if (outSize) *outSize = size;
    return data;
}

}
