#pragma once
#include <cstdint>

// Health of the mod's background workers (2026-12-12): are their threads alive, is work moving, and has
// any been dropped. Each worker fills a WorkerHealth without starting itself; WorkerHealthTick logs
// problems, plus a periodic summary under [Developer] DiagnosticLogging.
struct WorkerHealth
{
    uint32_t threadsWanted = 0;  // 0 = this worker has not been started this session
    uint32_t threadsRunning = 0;
    uint32_t active = 0;         // jobs being worked on now
    uint32_t queued = 0;         // jobs waiting
    uint32_t done = 0;           // finished since launch, including failures
    uint32_t failed = 0;
    uint32_t dropped = 0;        // work given up without being attempted
    uint32_t oldestMs = 0;       // how long the oldest waiting job has waited
};

namespace TextureUpscaleWorker { void GetHealth(WorkerHealth* out); }
namespace TextureCachePrefetch { void GetHealth(WorkerHealth* out); }
void AssetCapture_GetWriteHealth(WorkerHealth* out);

// Cheap to call often from one background thread; does its work every 10 s.
void WorkerHealthTick();
