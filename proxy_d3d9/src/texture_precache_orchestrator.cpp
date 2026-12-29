#include "texture_precache_orchestrator.h"

#include <windows.h>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <string>
#include <vector>
#include <algorithm>

#include "mod_config.h"
#include "texture_upscale_worker.h"
#include "texture_upscale_cache.h"
#include "overlay_hud.h"

extern void LogFromController(const char* msg);       // defined in dllmain.cpp
extern "C" bool TryGetClcStateX64(int* outValue);     // analog_input_hooks_x64.cpp
extern bool IsMemorySafeToContinueX64();             // image_asset_pool_x64.cpp

namespace TexturePrecacheOrchestrator
{
namespace
{
    bool g_started = false;
    volatile LONG g_working = 0;
    int g_declined = 0; // textures of the current archive the worker would not take: the archive isn't done then

    // The worker queue holds every pending texture in memory, so never feed it faster than it drains.
    constexpr uint32_t kMaxBacklog = 120;
#ifndef NCP_PRECACHE_SETTLE_MS // the offline test shortens it
#define NCP_PRECACHE_SETTLE_MS 20000
#endif

    void GetExeDir(char* out, size_t outSize)
    {
        GetModuleFileNameA(nullptr, out, static_cast<DWORD>(outSize));
        char* lastSlash = strrchr(out, '\\');
        if (lastSlash) *(lastSlash + 1) = '\0';
    }

    // True while the game is at a menu (0) or actually playing (6). The loading states (1-4, 7) are
    // never safe: a load is already the heaviest moment, and stalling it is what froze Dome.
    bool SafeToWorkNow()
    {
        int clc = 0;
        if (!TryGetClcStateX64(&clc)) return false; // hooks not up yet
        return clc == 0 || clc == 6;
    }

    // Waits until the game has been continuously at a menu or in play for stableMs. clcState 0 is also
    // the state during boot, so "safe right now" alone is not enough: the boot-time asset load (zones,
    // shaders, the cached upscales) is exactly when this must stay out of the way (hang dump 2026-12-10,
    // frame 253, main thread waiting on the loader while this thread unpacked an archive).
    void WaitUntilSafe(DWORD stableMs)
    {
        DWORD since = 0;
        for (;;) {
            if (SafeToWorkNow()) {
                if (since == 0) since = GetTickCount();
                if (GetTickCount() - since >= stableMs) return;
            } else {
                since = 0;
            }
            Sleep(1000);
        }
    }

    // Only what is really queued. It used to be "known textures minus cached ones" (until 2026-12-29), which counts
    // everything not even asked for yet, so on a PC without a cache it never fell below the limit and nothing was fetched.
    uint32_t Backlog() { return TextureUpscaleWorker::Outstanding(); }

    void DeleteTree(const char* dir)
    {
        char pattern[MAX_PATH];
        sprintf_s(pattern, "%s\\*", dir);
        WIN32_FIND_DATAA fd;
        HANDLE h = FindFirstFileA(pattern, &fd);
        if (h != INVALID_HANDLE_VALUE) {
            do {
                if (strcmp(fd.cFileName, ".") == 0 || strcmp(fd.cFileName, "..") == 0) continue;
                char path[MAX_PATH];
                sprintf_s(path, "%s\\%s", dir, fd.cFileName);
                if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) DeleteTree(path);
                else DeleteFileA(path);
            } while (FindNextFileA(h, &fd));
            FindClose(h);
        }
        RemoveDirectoryA(dir);
    }

    // Runs tar.exe (reads zip) to unpack the images\ folder of one archive, at idle priority.
    bool ExtractIwdImages(const char* iwdPath, const char* destDir)
    {
        char sysDir[MAX_PATH];
        if (GetSystemDirectoryA(sysDir, MAX_PATH) == 0) return false;
        char cmd[MAX_PATH * 3];
        sprintf_s(cmd, "\"%s\\tar.exe\" -xf \"%s\" -C \"%s\" images", sysDir, iwdPath, destDir);
        STARTUPINFOA si = { sizeof(si) };
        PROCESS_INFORMATION pi = {};
        if (!CreateProcessA(nullptr, cmd, nullptr, nullptr, FALSE, CREATE_NO_WINDOW | IDLE_PRIORITY_CLASS,
                            nullptr, nullptr, &si, &pi)) {
            return false;
        }
        WaitForSingleObject(pi.hProcess, INFINITE);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        return true;
    }

    // Same key format as TextureCacheBuilder.exe, so both tools share iwd_done.txt.
    std::string IwdDoneKey(const WIN32_FIND_DATAA& fd, int scale)
    {
        char key[MAX_PATH + 64];
        sprintf_s(key, "%s|%lu|%lu|%lu|%d", fd.cFileName, fd.nFileSizeLow, fd.ftLastWriteTime.dwLowDateTime,
                  fd.ftLastWriteTime.dwHighDateTime, scale);
        return key;
    }

    // Queues every .iwi under dirPath (deleting each file once handled). Returns how many were queued.
    int WalkAndQueueIwiFiles(const char* dirPath, int scale)
    {
        int queuedCount = 0;
        char searchPattern[MAX_PATH];
        sprintf_s(searchPattern, "%s\\*", dirPath);
        WIN32_FIND_DATAA fd;
        HANDLE h = FindFirstFileA(searchPattern, &fd);
        if (h == INVALID_HANDLE_VALUE) return 0;
        do {
            if (strcmp(fd.cFileName, ".") == 0 || strcmp(fd.cFileName, "..") == 0) continue;
            char fullPath[MAX_PATH];
            sprintf_s(fullPath, "%s\\%s", dirPath, fd.cFileName);
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                queuedCount += WalkAndQueueIwiFiles(fullPath, scale);
                continue;
            }
            const char* ext = strrchr(fd.cFileName, '.');
            if (!ext || _stricmp(ext, ".iwi") != 0) continue;

            char assetName[256];
            strncpy_s(assetName, fd.cFileName, _TRUNCATE);
            char* dot = strrchr(assetName, '.');
            if (dot) *dot = '\0';

            // Already cached or already in the queue: nothing to read.
            if (!TextureUpscaleCache::CacheEntryExists(assetName, scale) && !TextureUpscaleWorker::IsNameInFlight(assetName)) {
                while (Backlog() > kMaxBacklog || !SafeToWorkNow() || !IsMemorySafeToContinueX64()) Sleep(500);

                FILE* f = nullptr;
                if (fopen_s(&f, fullPath, "rb") == 0 && f) {
                    fseek(f, 0, SEEK_END);
                    const long size = ftell(f);
                    fseek(f, 0, SEEK_SET);
                    if (size > 0) {
                        uint8_t* buf = static_cast<uint8_t*>(malloc(static_cast<size_t>(size)));
                        if (buf) {
                            if (fread(buf, 1, static_cast<size_t>(size), f) == static_cast<size_t>(size) &&
                                TextureUpscaleWorker::QueueUpscaleJobFromIwiFile(assetName, buf, static_cast<uint32_t>(size), scale, "archive")) {
                                ++queuedCount;
                            } else if (TextureUpscaleWorker::IsSourceUpscalable(assetName, buf, static_cast<uint32_t>(size)) &&
                                       !TextureUpscaleWorker::IsNameInFlight(assetName)) {
                                ++g_declined; // no memory just now, or no worker: try this archive again next time
                            }
                            free(buf);
                        }
                    }
                    fclose(f);
                }
            }
            DeleteFileA(fullPath);
        } while (FindNextFileA(h, &fd));
        FindClose(h);
        return queuedCount;
    }

    DWORD WINAPI PrecacheThreadProc(LPVOID)
    {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);

        // Stay out of the boot sequence: this thread starts in DllMain, so the game must first sit at a
        // menu or in play, with no load, for 20 s.
        WaitUntilSafe(NCP_PRECACHE_SETTLE_MS);

        char exeDir[MAX_PATH];
        GetExeDir(exeDir, sizeof(exeDir));
        const int scale = g_modConfig.textureRenderRes;

        char cacheDir[MAX_PATH], doneListPath[MAX_PATH], scratchRoot[MAX_PATH];
        sprintf_s(cacheDir, "%stexture_upscale_cache", exeDir);
        CreateDirectoryA(cacheDir, nullptr);
        sprintf_s(doneListPath, "%s\\iwd_done.txt", cacheDir);
        sprintf_s(scratchRoot, "%s\\_precache_scratch", cacheDir);

        std::vector<std::string> done;
        {
            FILE* f = nullptr;
            if (fopen_s(&f, doneListPath, "rb") == 0 && f) {
                char line[MAX_PATH + 64];
                while (fgets(line, sizeof(line), f)) {
                    line[strcspn(line, "\r\n")] = '\0';
                    if (line[0]) done.push_back(line);
                }
                fclose(f);
            }
        }

        std::vector<WIN32_FIND_DATAA> archives;
        char pattern[MAX_PATH];
        sprintf_s(pattern, "%smain\\*.iwd", exeDir);
        WIN32_FIND_DATAA fd;
        HANDLE h = FindFirstFileA(pattern, &fd);
        if (h != INVALID_HANDLE_VALUE) {
            do { if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) archives.push_back(fd); } while (FindNextFileA(h, &fd));
            FindClose(h);
        }
        // Highest name first: archives load in name order with later ones overriding, so the version the
        // game really uses is cached first and an older duplicate is then skipped as already cached.
        std::sort(archives.begin(), archives.end(), [](const WIN32_FIND_DATAA& a, const WIN32_FIND_DATAA& b) {
            return _stricmp(a.cFileName, b.cFileName) > 0;
        });

        int pending = 0;
        for (const WIN32_FIND_DATAA& a : archives)
            if (std::find(done.begin(), done.end(), IwdDoneKey(a, scale)) == done.end()) ++pending;
        char logBuf[300];
        sprintf_s(logBuf, "[texture-precache] list fetch starting: %d of %d archive(s) still to do (scale %dx)",
                  pending, static_cast<int>(archives.size()), scale);
        LogFromController(logBuf);
        if (pending == 0) return 0;
        InterlockedExchange(&g_working, 1);
        while (!TextureUpscaleCache::IsReady()) Sleep(50); // while the packs open, everything counts as cached

        int totalQueued = 0, index = 0;
        for (const WIN32_FIND_DATAA& a : archives) {
            ++index;
            const std::string key = IwdDoneKey(a, scale);
            if (std::find(done.begin(), done.end(), key) != done.end()) continue;

            WaitUntilSafe(NCP_PRECACHE_SETTLE_MS); // not right after a level load either
            CreateDirectoryA(scratchRoot, nullptr);
            char iwdPath[MAX_PATH], tmpDir[MAX_PATH];
            sprintf_s(iwdPath, "%smain\\%s", exeDir, a.cFileName);
            sprintf_s(tmpDir, "%s\\_iwd_%s", scratchRoot, a.cFileName);
            DeleteTree(tmpDir); // leftovers from an interrupted run
            CreateDirectoryA(tmpDir, nullptr);

            if (!ExtractIwdImages(iwdPath, tmpDir)) {
                LogFromController("[texture-precache] could not run tar.exe -- list fetch stopped this session");
                DeleteTree(tmpDir);
                break;
            }
            uint32_t q0 = 0, p0 = 0, failedBefore = 0;
            TextureUpscaleWorker::GetProgressSnapshot(&q0, &p0, &failedBefore);
            g_declined = 0;
            const int queued = WalkAndQueueIwiFiles(tmpDir, scale);
            totalQueued += queued;
            DeleteTree(tmpDir);
            sprintf_s(logBuf, "[texture-precache] archive %d/%d %s: %d texture(s) queued", index,
                      static_cast<int>(archives.size()), a.cFileName, queued);
            LogFromController(logBuf);

            // Mark the archive done only once its textures have all been upscaled without a failure.
            while (Backlog() > 0) Sleep(1000);
            uint32_t q1 = 0, p1 = 0, failedAfter = 0;
            TextureUpscaleWorker::GetProgressSnapshot(&q1, &p1, &failedAfter);
            if (failedAfter == failedBefore && g_declined == 0) {
                done.push_back(key);
                FILE* f = nullptr;
                if (fopen_s(&f, doneListPath, "ab") == 0 && f) {
                    fprintf(f, "%s\r\n", key.c_str());
                    fclose(f);
                }
            }
        }
        RemoveDirectoryA(scratchRoot); // only succeeds when empty
        InterlockedExchange(&g_working, 0);

        sprintf_s(logBuf, "[texture-precache] list fetch pass finished: %d texture(s) queued this session", totalQueued);
        LogFromController(logBuf);
        return 0;
    }
}

bool IsWorking() { return InterlockedCompareExchange(&g_working, 0, 0) != 0; }

void EnsurePrecacheStarted()
{
    if (g_started) return;
    g_started = true;

    if (g_modConfig.textureRenderRes <= 1) return; // upscaling off: nothing to fetch
    if (!g_modConfig.bulkTexturePrecacheEnabled) {
        LogFromController("[texture-precache] list fetch disabled -- the runtime capture path still caches textures as they are used");
        return;
    }
    if (HANDLE t = CreateThread(nullptr, 0, PrecacheThreadProc, nullptr, 0, nullptr)) CloseHandle(t);
    else LogFromController("[texture-precache] list fetch thread failed to start");
}

}
