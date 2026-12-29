// The archive pass and the upscale worker, run for real on two small made-up archives. No game, no graphics card: only the
// network itself is replaced (it just enlarges). Written after the pass turned out to wait for ever on a PC without a cache
// (2026-12-29): it waited for every known texture to be cached instead of for its own queue to drain.
#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#include "../src/mod_config.h"
#include "../src/overlay_hud.h"
#include "../src/texture_precache_orchestrator.h"
#include "../src/texture_upscale_cache.h"
#include "../src/texture_upscale_iwi_writer.h"
#include "../src/texture_upscale_ncnn.h"
#include "../src/texture_upscale_worker.h"

namespace fs = std::filesystem;
ModConfig g_modConfig;
static int g_failed = 0;
#define CHECK(x) do { if (!(x)) { ++g_failed; printf("FAILED line %d: %s\n", __LINE__, #x); } } while (0)

void LogFromController(const char* msg) { if (getenv("NCP_TEST_LOG")) printf("  %s\n", msg); }
extern "C" bool TryGetClcStateX64(int* out) { *out = 0; return true; }
void ShowOverlayMessageUntilDismissed(const char*, OverlayAnimStyle) {}

// Memory runs out between the pass looking and the worker looking, while the second archive is being read.
static volatile LONG g_tight = 0, g_asked = 0;
bool IsMemorySafeToContinueX64() { return !g_tight || (InterlockedIncrement(&g_asked) & 1); }

namespace TextureUpscaleNcnn {
uint8_t* UpscaleRGBA4x(const uint8_t* rgba, uint32_t w, uint32_t h, uint32_t* ow, uint32_t* oh, bool, bool)
{
    Sleep(2);
    uint8_t* out = static_cast<uint8_t*>(malloc(static_cast<size_t>(w) * h * 64));
    for (uint32_t y = 0; y < h * 4; ++y) for (uint32_t x = 0; x < w * 4; ++x) memcpy(out + (static_cast<size_t>(y) * w * 4 + x) * 4, rgba + (static_cast<size_t>(y / 4) * w + x / 4) * 4, 4);
    *ow = w * 4; *oh = h * 4;
    return out;
}
bool DownscaleRGBAArea(const uint8_t*, uint32_t, uint32_t, uint8_t*, uint32_t, uint32_t) { return false; }
}

static fs::path Here() { char p[MAX_PATH]; GetModuleFileNameA(nullptr, p, MAX_PATH); return fs::path(p).parent_path(); }

static std::vector<uint8_t> Iwi(uint32_t flags)
{
    using namespace TextureUpscaleIwi;
    std::vector<std::vector<uint8_t>> data;
    std::vector<MipLevel> mips;
    const int levels = NativeMipCount(flags, 16, 16, 1);
    for (int i = 0; i < levels; ++i) data.push_back(std::vector<uint8_t>(LevelByteSize((int8_t)Format::DXT1, 16u >> i ? 16u >> i : 1, 16u >> i ? 16u >> i : 1), (uint8_t)(i * 7)));
    for (auto& d : data) mips.push_back({ d.data(), (uint32_t)d.size() });
    uint32_t size = 0;
    uint8_t* p = EncodeIwi8(16, 16, 1, Format::DXT1, mips.data(), levels, &size);
    std::vector<uint8_t> out(p, p + size);
    free(p);
    memcpy(&out[4], &flags, 4);
    return out;
}

static void Put(const std::string& name, uint32_t flags)
{
    const auto b = Iwi(flags);
    std::ofstream(Here() / "build" / "images" / (name + ".iwi"), std::ios::binary).write((const char*)b.data(), b.size());
}
static void MakeArchive(const char* name)
{
    const std::string dir = Here().string();
    system(("cd /d \"" + dir + "\\build\" && %SystemRoot%\\System32\\tar.exe -a -c -f ..\\a.zip images").c_str());
    fs::rename(Here() / "a.zip", Here() / "main" / name);
    fs::remove_all(Here() / "build" / "images");
    fs::create_directories(Here() / "build" / "images");
}
static bool Done(const char* archive)
{
    std::ifstream f(Here() / "texture_upscale_cache" / "iwd_done.txt");
    for (std::string l; std::getline(f, l);) if (l.compare(0, strlen(archive), archive) == 0) return true;
    return false;
}
static bool Cached(const std::string& n) { return TextureUpscaleCache::CacheEntryExists(n.c_str(), 4); }

int main()
{
    setvbuf(stdout, nullptr, _IONBF, 0);
    if (fs::exists(Here() / "iw5sp.exe")) { printf("not in the game's folder\n"); return 2; }
    for (const char* d : { "main", "build", "texture_upscale_cache" }) fs::remove_all(Here() / d);
    fs::create_directories(Here() / "main");
    fs::create_directories(Here() / "build" / "images");
    fs::create_directories(Here() / "texture_upscale_cache");
    { // 500 known textures nobody will ask for today, as the list built into the mod has
        std::ofstream f(Here() / "texture_upscale_cache" / "pending_manifest.txt");
        for (int i = 0; i < 500; ++i) f << "somewhere_else_" << i << "\n";
    }
    const int many = 150; // more than the pass keeps queued at once
    for (int i = 0; i < many; ++i) Put("wall_" + std::to_string(i), 0);
    Put("plain_nrm", TextureUpscaleIwi::kIwiFlagNormalMap); // a normal map by its header
    Put("plain_nml", 0);                                    // one by its name
    MakeArchive("iw_02.iwd"); // read first: highest name first
    for (int i = 0; i < 20; ++i) Put("late_" + std::to_string(i), 0);
    MakeArchive("iw_01.iwd");

    g_modConfig.textureRenderRes = 4;
    g_modConfig.bulkTexturePrecacheEnabled = true;
    g_modConfig.textureUpscaleWorkerThreads = 3;
    TexturePrecacheOrchestrator::EnsurePrecacheStarted();

    const DWORD start = GetTickCount();
    bool worked = false;
    while (!Done("iw_02.iwd") && GetTickCount() - start < 40000) { worked = worked || TexturePrecacheOrchestrator::IsWorking(); Sleep(10); }
    InterlockedExchange(&g_tight, 1);
    CHECK(Done("iw_02.iwd"));
    CHECK(worked);
    int cached = 0;
    for (int i = 0; i < many; ++i) cached += Cached("wall_" + std::to_string(i));
    printf("first archive: %d of %d cached after %.1f s\n", cached, many, (GetTickCount() - start) / 1000.0);
    CHECK(cached == many);
    CHECK(!Cached("plain_nrm") && !Cached("plain_nml"));
    if (!Done("iw_02.iwd")) return 1;

    while (TexturePrecacheOrchestrator::IsWorking() && GetTickCount() - start < 80000) Sleep(10);
    CHECK(!TexturePrecacheOrchestrator::IsWorking());
    CHECK(!Done("iw_01.iwd")); // textures were turned away, so it is not finished: next time again
    CHECK(TextureUpscaleWorker::Outstanding() == 0); // the bar goes away, although 500 known textures are not cached

    // A texture caught while it is drawn has no header. These are normal maps and a sprite all the same.
    g_tight = 0;
    const char* never[] = { "collins_head_nrm_sp", "bv_tudor_window_a_n", "ch_mud_n", "COLLINS_HEAD_NRM_SP" };
    for (const char* n : never) {
        CHECK(TextureUpscaleCache::IsNeverUpscaled(n));
        uint8_t* d = static_cast<uint8_t*>(calloc(1, 128));
        CHECK(!TextureUpscaleWorker::QueueUpscaleJob(n, (int)TextureUpscaleIwi::Format::DXT1, 16, 16, d, 128, 4));
        free(d);
        const auto old = Iwi(0); // one made before the rule existed is not served
        CHECK(TextureUpscaleCache::StoreUpscaledIwi(n, 4, old.data(), (uint32_t)old.size()));
        CHECK(!Cached(n));
        uint32_t size = 0;
        CHECK(TextureUpscaleCache::TryLoadCachedUpscaledIwi(n, 4, &size) == nullptr);
    }
    CHECK(!TextureUpscaleCache::IsNeverUpscaled("weapon_m16_col"));
    CHECK(!TextureUpscaleCache::IsNeverUpscaled(nullptr));
    printf(g_failed ? "texture precache tests: %d FAILED\n" : "texture precache tests: all passed\n", g_failed);
    fflush(stdout);
    TerminateProcess(GetCurrentProcess(), g_failed ? 1 : 0); // the worker threads never end
}
