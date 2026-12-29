#pragma once

// In-game texture list fetch (revived 2026-12-10, rewritten to read the game's own archives).
//
// The runtime capture paths (load-time and viewport) only see textures the current level or screen
// actually uses. This orchestrator covers the rest: it walks the game's main\*.iwd archives (the
// pixel data for loose images lives there, NOT in the zone files: Unlinker on a zone reports "Could
// not find data for image ..." for every texture), unpacks each archive's images\ folder with
// Windows' own tar.exe, and queues every texture to TextureUpscaleWorker. It never touches the
// engine's asset table (creating engine assets from mod code overflowed the 42000-entry table,
// issue #28) and shares texture_upscale_cache\iwd_done.txt with TextureCacheBuilder.exe, so an
// archive finished by either tool is skipped by the other.
//
// Paced so it stays out of the way: its own thread runs below normal priority, tar runs at idle
// priority, it only works while the game is at a menu or actually playing (never while a level is
// loading), and it waits whenever the upscale worker has a backlog.
namespace TexturePrecacheOrchestrator
{
    // Starts the background fetch thread. A no-op unless TextureRenderRes > 1 and BulkTexturePrecache
    // is on (it follows TextureRenderRes), and idempotent: a second call this session does nothing.
    void EnsurePrecacheStarted();

    // True while it still has archives to go through this session.
    bool IsWorking();
}
