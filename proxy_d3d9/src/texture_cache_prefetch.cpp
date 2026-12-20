#include "texture_cache_prefetch.h"
#include "worker_health.h"

#include <windows.h>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <string>
#include <unordered_map>
#include <deque>
#include <vector>

#include "texture_upscale_cache.h"

extern void LogFromController(const char* msg); // dllmain.cpp

namespace TextureCachePrefetch
{
namespace
{
    constexpr int kPoolThreads = 4;                    // reads in flight; each decompress also fans out
    constexpr int kChainDepth = 64;                    // how far ahead of the engine to read
    constexpr size_t kBudgetBytes = 1536ull << 20;     // decoded textures held in memory at most
    constexpr DWORD kStaleMs = 120000;                 // unclaimed entries are freed after this
    constexpr size_t kMaxChainEntries = 80000;
    const char* const kStartKey = "\x01start";

    struct Entry { uint8_t* data = nullptr; uint32_t size = 0; bool ready = false; DWORD madeMs = 0; };

    CRITICAL_SECTION g_lock;
    INIT_ONCE g_once = INIT_ONCE_STATIC_INIT;
    HANDLE g_workEvent = nullptr;
    std::unordered_map<std::string, std::string> g_next;   // name -> the texture that followed it last time
    std::unordered_map<std::string, Entry> g_buf;          // read-ahead results
    std::deque<std::string> g_queue;                       // names waiting for a pool thread
    size_t g_bytes = 0;
    int g_scale = 0;
    std::string g_prev;                                    // previous texture the engine asked for
    bool g_dirty = false;
    bool g_poolRunning = false;                            // false = no read-ahead; every load reads directly
    int g_hits = 0, g_loads = 0;
    HANDLE g_poolThreads[kPoolThreads] = {};
    uint32_t g_readsDone = 0, g_overBudget = 0;           // guarded by g_lock
    volatile LONG g_active = 0;

    void ChainPath(char* out, size_t n)
    {
        char exe[MAX_PATH];
        GetModuleFileNameA(nullptr, exe, MAX_PATH);
        char* s = strrchr(exe, '\\');
        if (s) *(s + 1) = '\0';
        sprintf_s(out, n, "%stexture_upscale_cache\\load_chain.txt", exe);
    }

    void LoadChain()
    {
        char path[MAX_PATH];
        ChainPath(path, sizeof(path));
        FILE* f = nullptr;
        if (fopen_s(&f, path, "rb") != 0 || !f) return;
        char line[1200];
        while (fgets(line, sizeof(line), f)) {
            line[strcspn(line, "\r\n")] = '\0';
            char* tab = strchr(line, '\t');
            if (!tab) continue;
            *tab = '\0';
            g_next[line] = tab + 1;
        }
        fclose(f);
    }

    void SaveChain() // caller holds g_lock
    {
        char path[MAX_PATH], tmp[MAX_PATH];
        ChainPath(path, sizeof(path));
        sprintf_s(tmp, "%s.tmp", path);
        FILE* f = nullptr;
        if (fopen_s(&f, tmp, "wb") != 0 || !f) return;
        size_t n = 0;
        for (const auto& kv : g_next) {
            if (++n > kMaxChainEntries) break;
            fprintf(f, "%s\t%s\r\n", kv.first.c_str(), kv.second.c_str());
        }
        fclose(f);
        MoveFileExA(tmp, path, MOVEFILE_REPLACE_EXISTING);
        g_dirty = false;
    }

    // Queues the textures that followed `from` last time. Caller holds g_lock.
    void ScheduleChainFrom(const std::string& from)
    {
        if (!g_poolRunning) return;
        std::string cur = from;
        bool added = false;
        for (int i = 0; i < kChainDepth; ++i) {
            auto it = g_next.find(cur);
            if (it == g_next.end()) break;
            cur = it->second;
            if (g_buf.find(cur) == g_buf.end()) {
                g_buf[cur].madeMs = GetTickCount(); // placeholder (ready=false) claims the name
                g_queue.push_back(cur);
                added = true;
            }
        }
        if (added) SetEvent(g_workEvent);
    }

    DWORD WINAPI PoolThread(LPVOID)
    {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL); // loads gate the main thread
        for (;;) {
            std::string name;
            bool have = false;
            EnterCriticalSection(&g_lock);
            if (!g_queue.empty() && g_bytes < kBudgetBytes) {
                name = g_queue.front();
                g_queue.pop_front();
                have = true;
            }
            const bool more = !g_queue.empty() && g_bytes < kBudgetBytes;
            const int scale = g_scale; // snapshot: a config reload may change it while we read
            LeaveCriticalSection(&g_lock);
            if (!have) { WaitForSingleObject(g_workEvent, 250); continue; }
            if (more) SetEvent(g_workEvent); // keep sibling threads going

            uint32_t size = 0;
            InterlockedIncrement(&g_active);
            uint8_t* data = TextureUpscaleCache::TryLoadCachedUpscaledIwi(name.c_str(), scale, &size);
            InterlockedDecrement(&g_active);

            EnterCriticalSection(&g_lock);
            ++g_readsDone;
            auto it = g_buf.find(name);
            if (it == g_buf.end() || scale != g_scale) { // taken by the engine, or read for an old scale
                if (data) free(data);
            } else if (!data || g_bytes + size > kBudgetBytes) {
                if (data) { free(data); ++g_overBudget; } // over budget: the engine reads it directly instead
                g_buf.erase(it);                     // not cached: nothing to serve
            } else {
                it->second.data = data;
                it->second.size = size;
                it->second.ready = true;
                it->second.madeMs = GetTickCount();
                g_bytes += size;
            }
            LeaveCriticalSection(&g_lock);
        }
    }

    DWORD WINAPI HousekeepingThread(LPVOID)
    {
        for (;;) {
            Sleep(10000);
            EnterCriticalSection(&g_lock);
            const DWORD now = GetTickCount();
            for (auto it = g_buf.begin(); it != g_buf.end();) {
                if (now - it->second.madeMs > kStaleMs) {
                    if (it->second.ready) { g_bytes -= it->second.size; free(it->second.data); }
                    it = g_buf.erase(it);
                } else ++it;
            }
            if (g_dirty) SaveChain();
            LeaveCriticalSection(&g_lock);
        }
    }

    // The game asked for a texture in the last few seconds: a level is loading, so background work waits.
    volatile LONGLONG g_lastEngineLoad = 0;
    bool EngineLoading() { return GetTickCount64() - static_cast<ULONGLONG>(g_lastEngineLoad) < 4000; }

    // Moves the old loose cache files into texture packs, at idle priority, pausing while a level loads (2026-12-20).
    DWORD WINAPI MigrateThread(LPVOID)
    {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_IDLE);
        TextureUpscaleCache::MigrateLooseFiles(&EngineLoading);
        return 0;
    }

    BOOL CALLBACK InitOnce(PINIT_ONCE, PVOID, PVOID*)
    {
        InitializeCriticalSection(&g_lock);
        g_workEvent = CreateEventA(nullptr, FALSE, FALSE, nullptr);
        LoadChain();
        int started = 0;
        if (g_workEvent) {
            for (int i = 0; i < kPoolThreads; ++i) {
                g_poolThreads[i] = CreateThread(nullptr, 0, PoolThread, nullptr, 0, nullptr); // kept for health checks
                if (g_poolThreads[i]) ++started;
            }
        }
        g_poolRunning = started > 0; // with no consumer, nothing is ever queued
        if (HANDLE t = CreateThread(nullptr, 0, HousekeepingThread, nullptr, 0, nullptr)) CloseHandle(t);
        if (HANDLE t = CreateThread(nullptr, 0, MigrateThread, nullptr, 0, nullptr)) CloseHandle(t);
        else LogFromController("[texture-prefetch] housekeeping thread failed to start -- load order not saved");
        if (started < kPoolThreads) {
            char warn[160];
            sprintf_s(warn, "[texture-prefetch] only %d of %d read-ahead threads started (err=%lu)", started, kPoolThreads, GetLastError());
            LogFromController(warn);
        }
        char buf[200];
        sprintf_s(buf, "[texture-prefetch] load chain: %u known successors, %d pool threads, %u MB budget",
                  static_cast<unsigned>(g_next.size()), started, static_cast<unsigned>(kBudgetBytes >> 20));
        LogFromController(buf);
        return TRUE;
    }
}

void GetHealth(WorkerHealth* out)
{
    BOOL pending = FALSE;
    if (!InitOnceBeginInitialize(&g_once, INIT_ONCE_CHECK_ONLY, &pending, nullptr)) return; // never start it from here
    for (HANDLE t : g_poolThreads) {
        ++out->threadsWanted;
        if (t && WaitForSingleObject(t, 0) == WAIT_TIMEOUT) ++out->threadsRunning;
    }
    const DWORD now = GetTickCount();
    EnterCriticalSection(&g_lock);
    out->queued = static_cast<uint32_t>(g_queue.size());
    for (const std::string& name : g_queue) {
        auto it = g_buf.find(name);
        if (it != g_buf.end() && now - it->second.madeMs > out->oldestMs) out->oldestMs = now - it->second.madeMs;
    }
    // A full read-ahead buffer holds the queue on purpose until the engine claims entries: not a stall.
    if (g_bytes >= kBudgetBytes) out->queued = 0;
    out->done = g_readsDone;
    out->dropped = g_overBudget;
    LeaveCriticalSection(&g_lock);
    out->active = static_cast<uint32_t>(InterlockedCompareExchange(&g_active, 0, 0));
}

uint8_t* LoadForEngine(const char* imageName, int scaleMultiplier, uint32_t* outSize)
{
    if (outSize) *outSize = 0;
    if (!imageName || !*imageName) return nullptr;
    InterlockedExchange64(&g_lastEngineLoad, static_cast<LONGLONG>(GetTickCount64()));
    InitOnceExecuteOnce(&g_once, InitOnce, nullptr, nullptr);

    const std::string name(imageName);
    uint8_t* result = nullptr;
    bool waiting = false;

    EnterCriticalSection(&g_lock);
    if (g_scale != scaleMultiplier) { // drop read-ahead made for another scale
        for (auto& kv : g_buf) if (kv.second.ready) free(kv.second.data);
        g_buf.clear();
        g_queue.clear();
        g_bytes = 0;
        g_scale = scaleMultiplier;
    }
    // Record the load order, and seed the very first name so the boot chain can start next session.
    const std::string& prev = g_prev.empty() ? std::string(kStartKey) : g_prev;
    auto link = g_next.find(prev);
    if (link == g_next.end() || link->second != name) { g_next[prev] = name; g_dirty = true; }
    g_prev = name;

    auto it = g_buf.find(name);
    if (it != g_buf.end() && it->second.ready) {
        result = it->second.data;
        if (outSize) *outSize = it->second.size;
        g_bytes -= it->second.size;
        g_buf.erase(it);
        ++g_hits;
    } else if (it != g_buf.end()) {
        waiting = true;                               // a pool thread is reading it right now
    }
    // Read ahead of this one (and, on the very first request, of the recorded boot start).
    if (g_loads == 0) ScheduleChainFrom(kStartKey);
    ++g_loads;
    ScheduleChainFrom(name);
    LeaveCriticalSection(&g_lock);

    if (result) return result;

    if (waiting) {                                    // bounded wait for the in-flight read
        for (int i = 0; i < 200 && !result; ++i) { // short: a queued-but-unstarted name must not stall the engine
            Sleep(1);
            EnterCriticalSection(&g_lock);
            auto w = g_buf.find(name);
            if (w != g_buf.end() && w->second.ready) {
                result = w->second.data;
                if (outSize) *outSize = w->second.size;
                g_bytes -= w->second.size;
                g_buf.erase(w);
                ++g_hits;
            } else if (w == g_buf.end()) {
                LeaveCriticalSection(&g_lock);
                break;                                // pool thread found it uncached
            }
            LeaveCriticalSection(&g_lock);
        }
        if (result) return result;
    }

    // Not prefetched: take the placeholder (if any) so the pool does not also load it, and read directly.
    EnterCriticalSection(&g_lock);
    auto p = g_buf.find(name);
    if (p != g_buf.end() && !p->second.ready) g_buf.erase(p);
    LeaveCriticalSection(&g_lock);
    return TextureUpscaleCache::TryLoadCachedUpscaledIwi(imageName, scaleMultiplier, outSize);
}

}
