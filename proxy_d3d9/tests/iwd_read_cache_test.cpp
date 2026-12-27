// Offline test of the .iwd read cache's file-position tracking: the hook functions are driven directly (nothing
// is hooked) and every read is compared with the file's real contents. Build with tools/run_offline_tests.bat.
#include "../src/iwd_read_cache_x64.cpp" // the cache's state and hooks are file-local

#include <cstdlib>
#include <random>
#include <vector>

// Stand-ins for the parts of the mod the cache refers to.
ModConfig g_modConfig;
bool AddOnLevelsInstalled() { return false; }
void LogFromController(const char*) {}
void NotifyArchiveIoActivityX64(unsigned int) {}
GameExecutable GetDetectedGameExecutable() { return GameExecutable::SP; }
namespace SigScan { Result FindPatternInMainModule(const char*, int) { return {}; } }

namespace {
int g_failed = 0;
#define CHECK(x) do { if (!(x)) { ++g_failed; printf("FAIL line %d: %s\n", __LINE__, #x); return; } } while (0)

std::mt19937 g_rng(20261212);
uint32_t Rand(uint32_t n) { return n ? g_rng() % n : 0; }
constexpr uintptr_t kStreamCaller = 0x1234; // the pretend return address of the game's stream read

struct Open { HANDLE h; const std::vector<uint8_t>* data; uint64_t pos; };

std::vector<uint8_t> MakeFile(const char* path, size_t size)
{
    std::vector<uint8_t> v(size);
    for (auto& b : v) b = (uint8_t)g_rng();
    FILE* f = nullptr;
    if (fopen_s(&f, path, "wb") == 0 && f) { fwrite(v.data(), 1, v.size(), f); fclose(f); }
    return v;
}

void RandomOps(const std::vector<std::vector<uint8_t>>& files, const std::vector<std::string>& paths)
{
    std::vector<Open> open;
    std::vector<uint8_t> buf(70000);
    int served = 0;
    for (int step = 0; step < 200000; ++step) {
        const uint32_t op = Rand(100);
        if (open.empty() || (op < 3 && open.size() < 8)) { // open (handle values get reused after close)
            const size_t which = Rand((uint32_t)files.size());
            HANDLE h = Hook_CreateFileA(paths[which].c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            CHECK(h != INVALID_HANDLE_VALUE);
            open.push_back({ h, &files[which], 0 });
            continue;
        }
        const size_t i = Rand((uint32_t)open.size());
        Open& f = open[i];
        if (op < 6) { // close
            CHECK(Hook_CloseHandle(f.h));
            open.erase(open.begin() + i);
        } else if (op < 16) { // SetFilePointerEx from the start, the current position or the end
            const DWORD method = Rand(3);
            const int64_t base = method == FILE_BEGIN ? 0 : method == FILE_CURRENT ? (int64_t)f.pos : (int64_t)f.data->size();
            const int64_t target = (int64_t)Rand((uint32_t)f.data->size() + 5000);
            LARGE_INTEGER d{}, out{};
            d.QuadPart = target - base;
            CHECK(Hook_SetFilePointerEx(f.h, d, &out, method));
            CHECK(out.QuadPart == target);
            f.pos = (uint64_t)target;
        } else if (op < 22) { // SetFilePointer, relative
            const LONG delta = (LONG)Rand(3000) - (f.pos > 1500 ? 1500 : 0);
            const DWORD r = Hook_SetFilePointer(f.h, delta, nullptr, FILE_CURRENT);
            CHECK(r == (DWORD)(f.pos + delta));
            f.pos += delta;
        } else { // read: from the game's stream call (cached) or from anywhere else (the real ReadFile)
            const DWORD want = Rand((uint32_t)buf.size());
            DWORD got = 0;
            DWORD cached = 0;
            const bool stream = op < 70 && TryServeIwdRead(f.h, buf.data(), want, &got, nullptr, kStreamCaller, cached);
            if (stream) ++served;
            else CHECK(Hook_ReadFile(f.h, buf.data(), want, &got, nullptr));
            const uint64_t avail = f.pos < f.data->size() ? f.data->size() - f.pos : 0;
            CHECK(got == (want < avail ? want : (DWORD)avail));
            CHECK(got == 0 || memcmp(buf.data(), f.data->data() + f.pos, got) == 0);
            f.pos += got;
        }
    }
    CHECK(served > 10000); // the cache really was exercised
    for (auto& f : open) Hook_CloseHandle(f.h);
    printf("%d reads served from the cache\n", served);
}
} // namespace

int main()
{
    g_modConfig.iwdReadAccelEnabled = true;
    g_iwdStreamReadCallerAddr = kStreamCaller;
    g_realReadFile = &ReadFile;
    g_realCreateFileA = &CreateFileA;
    g_realCreateFileW = &CreateFileW;
    g_realCloseHandle = &CloseHandle;
    g_realSetFilePointer = &SetFilePointer;
    g_realSetFilePointerEx = &SetFilePointerEx;

    std::vector<std::vector<uint8_t>> files;
    std::vector<std::string> paths;
    for (int i = 0; i < 4; ++i) { // the last one is not an .iwd and must never be served from a mapping
        char p[64];
        sprintf_s(p, i < 3 ? "cache_test_%d.iwd" : "cache_test_%d.bin", i);
        paths.push_back(p);
        files.push_back(MakeFile(p, 100000 + i * 70001));
    }
    RandomOps(files, paths);
    printf(g_failed ? "iwd read cache tests: %d FAILED\n" : "iwd read cache tests: all passed\n", g_failed);
    return g_failed ? 1 : 0;
}
