#include "worker_health.h"

#include <windows.h>
#include <cstdio>

extern void LogFromController(const char* msg); // defined in dllmain.cpp

namespace
{
    constexpr DWORD kCheckMs = 10000;
    constexpr DWORD kSummaryMs = 60000;
    constexpr DWORD kStallMs = 120000; // the upscaler is paced, so allow for slow single jobs

    struct Watched
    {
        const char* name;
        void (*get)(WorkerHealth*);
        bool dropsAreFaults; // a read-ahead over its memory budget is normal; a lost file write is not
        uint32_t lastDone = 0, lastDropped = 0;
        DWORD progressMs = 0;
        bool stallLogged = false, threadsLogged = false;
    };

    Watched g_watched[] = {
        { "texture upscale", TextureUpscaleWorker::GetHealth, true },
        { "texture read-ahead", TextureCachePrefetch::GetHealth, false },
        { "capture disk write", AssetCapture_GetWriteHealth, true },
    };

    void LogLine(const char* tag, const char* name, const WorkerHealth& h, const char* what)
    {
        char buf[320];
        snprintf(buf, sizeof(buf),
                 "%s %s: %s (threads %u/%u, active %u, queued %u, done %u, failed %u, dropped %u, oldest %u s)",
                 tag, name, what, h.threadsRunning, h.threadsWanted, h.active, h.queued, h.done, h.failed,
                 h.dropped, h.oldestMs / 1000);
        LogFromController(buf);
    }
}

void WorkerHealthTick()
{
    static DWORD lastCheckMs = 0, lastSummaryMs = 0;
    const DWORD now = GetTickCount();
    if (now - lastCheckMs < kCheckMs) return;
    lastCheckMs = now;
    const bool summary = now - lastSummaryMs >= kSummaryMs;
    if (summary) lastSummaryMs = now;

    for (Watched& w : g_watched) {
        WorkerHealth h;
        w.get(&h);
        if (h.threadsWanted == 0) continue;

        if (h.threadsRunning < h.threadsWanted && !w.threadsLogged) {
            w.threadsLogged = true;
            LogLine("[worker-health]", w.name, h, "fewer threads running than expected");
        }
        if (w.dropsAreFaults && h.dropped != w.lastDropped) LogLine("[worker-health]", w.name, h, "work was dropped");
        w.lastDropped = h.dropped;

        if (h.queued == 0 || h.done != w.lastDone) {
            w.lastDone = h.done;
            w.progressMs = now;
            w.stallLogged = false;
        } else if (now - w.progressMs >= kStallMs && !w.stallLogged) {
            w.stallLogged = true;
            LogLine("[worker-health]", w.name, h, "queued work has not moved for 2 minutes");
        }

        if (summary && (h.queued || h.active)) LogLine("[worker-health-diag]", w.name, h, "status");
    }
}
