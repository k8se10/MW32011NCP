#include "texture_upscale_ncnn.h"

#ifndef NOMINMAX
#define NOMINMAX // real MSVC C2589/C2059 fix: windows.h's own min/max macros
                 // collide with std::min/std::clamp used below -- must be
                 // defined before windows.h is included.
#endif
#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <algorithm>
#include <thread> // std::thread::hardware_concurrency, EnsureModelLoaded's real num_threads value

#include "net.h"
#include "mat.h"

extern void LogFromController(const char* msg); // defined in dllmain.cpp
extern "C" bool TryGetClcStateX64(int* outValue); // analog_input_hooks_x64.cpp

namespace TextureUpscaleNcnn
{
namespace
{
    SRWLOCK g_netLock = SRWLOCK_INIT; // model load + inference are not
        // documented as thread-safe for concurrent Extractor use on the same
        // ncnn::Net; this project's own background-thread design (one
        // upscale job at a time is the expected real usage) makes a single
        // lock sufficient, not a real throughput bottleneck. SRWLOCK, not
        // std::mutex, matching this project's own established convention
        // (every other lock in this codebase is SRWLOCK/CRITICAL_SECTION).

    // Minimal scope-exit RAII helper for SRWLOCK -- avoids needing a manual
    // Release call at every one of EnsureModelLoaded's own early-return
    // paths. Not std::lock_guard (this project's own non-STL shipped-code
    // convention), just a tiny local wrapper around the same real WinAPI
    // calls every other lock in this codebase already uses directly.
    struct ScopedSrwLock
    {
        SRWLOCK* lock;
        explicit ScopedSrwLock(SRWLOCK* l) : lock(l) { AcquireSRWLockExclusive(lock); }
        ~ScopedSrwLock() { ReleaseSRWLockExclusive(lock); }
        ScopedSrwLock(const ScopedSrwLock&) = delete;
        ScopedSrwLock& operator=(const ScopedSrwLock&) = delete;
    };

    // Real fix, 2026-09-28: a real live/standalone test crashed during
    // process exit, AFTER all real inference work already completed and was
    // verified correct -- a plain static ncnn::Net's own C++ destructor runs
    // during normal static-object teardown, which can race against ncnn's
    // own internal Vulkan global cleanup (also happening via its own static
    // destructors) in an unpredictable order -- a known class of issue for
    // programs mixing global C++ objects with Vulkan/GPU teardown, not a bug
    // in this project's own code. Fixed by deliberately leaking it: a
    // background-thread singleton that lives for the whole process/DLL
    // lifetime doesn't NEED clean teardown at exit anyway (the OS reclaims
    // GPU resources on process exit regardless), so never destructing it at
    // all sidesteps the ordering race entirely rather than trying to control
    // an ordering this project doesn't own (ncnn's own internal statics).
    ncnn::Net* g_net = nullptr;
    bool g_modelLoaded = false;
    bool g_modelLoadFailed = false; // 2026-12-07: a failed load is final for the
        // process -- previously every job re-read the model from disk and
        // leaked another ncnn::Net.

    // Real blob names, read directly from the vendored realesrgan-x4plus.param
    // file's own real Input/output layer declarations -- not guessed.
    constexpr const char* kInputBlobName = "data";
    constexpr const char* kOutputBlobName = "output";
    constexpr int kRealScaleFactor = 4; // this specific model's own real,
        // fixed upscale factor -- matches TextureRenderRes's own default
        // config value ("4x") by design, not a coincidence.

    // Real tiling constants. kTileMaxDim is an input-space (pre-upscale)
    // size -- a NxN input tile produces a 4Nx4N 4x output tile. kTileOverlap
    // is the real per-edge overlap (input space) used to hide convolution
    // border artifacts at tile seams -- standard technique, matching what
    // real tiled-ESRGAN tools (e.g. Real-ESRGAN-ncnn-vulkan's own --tilesize
    // option) use.
    //
    // RAISED 256 -> 512 same day, then REVERTED back to 256 within the same
    // session after a real live test -- the "fewer round trips = faster"
    // theory didn't hold up. Round-trip fixed overhead was never the real
    // bottleneck once GPU submission is correctly serialized (see
    // RunInferenceOnTileRgb's own header comment): total GPU compute time
    // across the backlog is roughly proportional to total pixels processed
    // regardless of tile size, so making tiles 4x bigger just means each
    // individual serialized call takes proportionally ~4x longer, with no
    // net throughput win -- and a real, worse cost: with only one GPU call
    // in flight at a time, a single large 512x512 texture now occupies that
    // one slot for far longer, making the whole queue look completely
    // stalled (a live session queued 986 real jobs and completed ZERO before
    // this was caught). 256 is this model class's own real, proven-safe tile
    // size (matches real tiled-ESRGAN tooling conventions); the actual fix
    // for perceived/real throughput is QueueUpscaleJob's own new size-sorted
    // insertion (this file's sibling, texture_upscale_worker.cpp) --
    // process small/cheap jobs first so completions happen steadily, not one
    // giant serialized call blocking everything behind it.
    constexpr int kTileMaxDim = 256;
    constexpr int kTileOverlap = 16;

    // Runs the real Real-ESRGAN inference on ONE already-RGB, already-sized
    // tile. Caller owns the returned buffer (malloc'd, tileWidth*4 x
    // tileHeight*4 x 3 bytes RGB, no alpha -- alpha is handled once, at the
    // whole-image level, by the public UpscaleRGBA4x below, not per-tile).
    //
    // CORRECTED 2026-09-29 -- the real worker-parallelism pass this session
    // (see texture_upscale_worker.cpp/mod_config.h's own kWorkerThreadCount
    // work) assumed "each thread creates its own Extractor" was unconditionally
    // safe per ncnn's documented CPU-inference concurrency model, and removed
    // the lock around this whole call on that basis. Live-tested and found
    // WRONG for this specific setup: `g_net->opt.use_vulkan_compute = true`
    // (below, EnsureModelLoaded) means every extraction submits real GPU work,
    // and ncnn's Vulkan compute backend does NOT extend that same "just create
    // your own Extractor" safety guarantee to genuinely concurrent submission
    // across threads without its own additional synchronization (multiple
    // command-buffer/queue setup this project doesn't have) -- confirmed live:
    // real jobs failed with "Extractor::extract failed" from virtually the
    // very start of a session (line 7289 of ~237000, well before any real
    // memory pressure), not an intermittent/late-session symptom, ruling out
    // resource exhaustion as the cause. Fixed by serializing just the real GPU
    // submission (create/input/extract) behind the same lock EnsureModelLoaded
    // already uses for the one-time model load -- decode/tiling/compositing/
    // file I/O around this call, in the caller, stay fully parallel across the
    // worker threads; only the actual unsafe part is serialized.
    uint8_t* RunInferenceOnTileRgb(const uint8_t* rgb, int tileWidth, int tileHeight, int* outTileWidth, int* outTileHeight)
    {
        // Same real, already-proven ncnn::Mat::from_pixels API this file's
        // original single-shot implementation used (from_pixels makes its
        // own internal planar copy, so `rgb` is never mutated by this call) --
        // just PIXEL_RGB instead of PIXEL_RGBA2RGB, since `rgb` here is
        // already a tight 3-channel buffer (alpha was already split off by
        // the caller, UpscaleRGBA4x, before tiling).
        ncnn::Mat in = ncnn::Mat::from_pixels(rgb, ncnn::Mat::PIXEL_RGB, tileWidth, tileHeight);
        if (in.empty()) {
            LogFromController("[texture-upscale-ncnn] FAILED: from_pixels produced an empty Mat");
            return nullptr;
        }
        const float normVals[3] = { 1.0f / 255.0f, 1.0f / 255.0f, 1.0f / 255.0f };
        in.substract_mean_normalize(nullptr, normVals);

        ncnn::Mat out;
        {
            // Real GPU submission -- serialized (see this function's own header
            // comment for why, and the real live failures that showed it was
            // needed). Decode/tiling/compositing outside this block stay fully
            // parallel; only this section is single-threaded at a time.
            ScopedSrwLock gpuLock(&g_netLock);
            LARGE_INTEGER t0, t1, freq;
            QueryPerformanceFrequency(&freq);
            QueryPerformanceCounter(&t0);
            ncnn::Extractor ex = g_net->create_extractor();
            if (ex.input(kInputBlobName, in) != 0) {
                LogFromController("[texture-upscale-ncnn] FAILED: Extractor::input failed");
                return nullptr;
            }
            if (ex.extract(kOutputBlobName, out) != 0) {
                LogFromController("[texture-upscale-ncnn] FAILED: Extractor::extract failed");
                return nullptr;
            }
            QueryPerformanceCounter(&t1);

            // GPU share cap (2026-12-10). The inference shares the GPU with the game, and unpaced it ran
            // back to back on every worker thread: full power, which showed up as in-game stutter. After
            // each tile the GPU is now left idle for a fraction of the time the tile took, while still
            // holding the submission lock so no other worker can fill the gap. No limit at menus (0),
            // 25% of the GPU in a level (6), 10% in any loading state.
            int clc = -1;
            const bool haveClc = TryGetClcStateX64(&clc);
            int sharePercent = 100;
            if (haveClc && clc != 0) sharePercent = (clc == 6) ? 25 : 10;
            if (sharePercent < 100) {
                const double busyMs = 1000.0 * static_cast<double>(t1.QuadPart - t0.QuadPart) / static_cast<double>(freq.QuadPart);
                double idleMs = busyMs * (100.0 - sharePercent) / sharePercent;
                if (idleMs > 3000.0) idleMs = 3000.0;
                if (idleMs >= 1.0) Sleep(static_cast<DWORD>(idleMs));
            }
        }
        if (out.w <= 0 || out.h <= 0) {
            LogFromController("[texture-upscale-ncnn] FAILED: output Mat has zero dimensions");
            return nullptr;
        }

        const float denormVals[3] = { 255.0f, 255.0f, 255.0f };
        out.substract_mean_normalize(nullptr, denormVals);

        uint8_t* rgbOut = static_cast<uint8_t*>(malloc(static_cast<size_t>(out.w) * out.h * 3));
        if (!rgbOut) return nullptr;
        out.to_pixels(rgbOut, ncnn::Mat::PIXEL_RGB);

        *outTileWidth = out.w;
        *outTileHeight = out.h;
        return rgbOut;
    }

    // Plain bilinear resize of a single-channel (alpha) plane -- real,
    // standard image-scaling math, used because the vendored Real-ESRGAN
    // model has no alpha channel at all (RGB-only input/output). Good
    // enough for an alpha mask (which is rarely as detail-critical as the
    // color channels this GAN model specializes in), and far cheaper than
    // running a second full inference pass just for alpha.
    void BilinearResizePlane(const uint8_t* src, int srcW, int srcH, uint8_t* dst, int dstW, int dstH)
    {
        if (srcW <= 0 || srcH <= 0 || dstW <= 0 || dstH <= 0) return;
        for (int y = 0; y < dstH; ++y) {
            float srcYf = (static_cast<float>(y) + 0.5f) * (static_cast<float>(srcH) / dstH) - 0.5f;
            int y0 = static_cast<int>(std::floor(srcYf));
            float fy = srcYf - static_cast<float>(y0);
            int y0c = std::clamp(y0, 0, srcH - 1);
            int y1c = std::clamp(y0 + 1, 0, srcH - 1);
            for (int x = 0; x < dstW; ++x) {
                float srcXf = (static_cast<float>(x) + 0.5f) * (static_cast<float>(srcW) / dstW) - 0.5f;
                int x0 = static_cast<int>(std::floor(srcXf));
                float fx = srcXf - static_cast<float>(x0);
                int x0c = std::clamp(x0, 0, srcW - 1);
                int x1c = std::clamp(x0 + 1, 0, srcW - 1);

                float v00 = src[static_cast<size_t>(y0c) * srcW + x0c];
                float v01 = src[static_cast<size_t>(y0c) * srcW + x1c];
                float v10 = src[static_cast<size_t>(y1c) * srcW + x0c];
                float v11 = src[static_cast<size_t>(y1c) * srcW + x1c];
                float top = v00 + (v01 - v00) * fx;
                float bot = v10 + (v11 - v10) * fx;
                float val = top + (bot - top) * fy;
                dst[static_cast<size_t>(y) * dstW + x] = static_cast<uint8_t>(std::clamp(val, 0.0f, 255.0f));
            }
        }
    }

    // Fill the RGB of fully transparent pixels from their opaque neighbours
    // (2026-12-07). Grows outward one ring per pass from the opaque region;
    // anything still unfilled after kMaxPasses gets the mean opaque colour.
    void DilateColorIntoTransparent(uint8_t* rgb, const uint8_t* alpha, int w, int h)
    {
        const size_t n = static_cast<size_t>(w) * h;
        uint8_t* known = static_cast<uint8_t*>(malloc(n));
        uint8_t* next = static_cast<uint8_t*>(malloc(n));
        if (!known || !next) { free(known); free(next); return; }
        uint64_t sum[3] = { 0, 0, 0 }, opaqueCount = 0;
        for (size_t i = 0; i < n; ++i) {
            known[i] = alpha[i] != 0;
            if (known[i]) { sum[0] += rgb[i * 3]; sum[1] += rgb[i * 3 + 1]; sum[2] += rgb[i * 3 + 2]; ++opaqueCount; }
        }
        if (opaqueCount == 0 || opaqueCount == n) { free(known); free(next); return; }
        constexpr int kMaxPasses = 32;
        for (int pass = 0; pass < kMaxPasses; ++pass) {
            memcpy(next, known, n);
            bool changed = false;
            for (int y = 0; y < h; ++y) {
                for (int x = 0; x < w; ++x) {
                    const size_t i = static_cast<size_t>(y) * w + x;
                    if (known[i]) continue;
                    int acc[3] = { 0, 0, 0 }, cnt = 0;
                    for (int dy = -1; dy <= 1; ++dy) {
                        for (int dx = -1; dx <= 1; ++dx) {
                            const int nx = x + dx, ny = y + dy;
                            if ((dx == 0 && dy == 0) || nx < 0 || ny < 0 || nx >= w || ny >= h) continue;
                            const size_t j = static_cast<size_t>(ny) * w + nx;
                            if (!known[j]) continue;
                            acc[0] += rgb[j * 3]; acc[1] += rgb[j * 3 + 1]; acc[2] += rgb[j * 3 + 2]; ++cnt;
                        }
                    }
                    if (cnt) {
                        rgb[i * 3] = static_cast<uint8_t>(acc[0] / cnt);
                        rgb[i * 3 + 1] = static_cast<uint8_t>(acc[1] / cnt);
                        rgb[i * 3 + 2] = static_cast<uint8_t>(acc[2] / cnt);
                        next[i] = 1;
                        changed = true;
                    }
                }
            }
            memcpy(known, next, n);
            if (!changed) break;
        }
        for (size_t i = 0; i < n; ++i) {
            if (known[i]) continue;
            rgb[i * 3] = static_cast<uint8_t>(sum[0] / opaqueCount);
            rgb[i * 3 + 1] = static_cast<uint8_t>(sum[1] / opaqueCount);
            rgb[i * 3 + 2] = static_cast<uint8_t>(sum[2] / opaqueCount);
        }
        free(known);
        free(next);
    }

    inline int WrapOrClamp(int v, int size, bool wrap)
    {
        if (wrap) { v %= size; return v < 0 ? v + size : v; }
        return v < 0 ? 0 : (v >= size ? size - 1 : v);
    }
}

bool EnsureModelLoaded(const char* modelDirOverride)
{
    ScopedSrwLock lock(&g_netLock);
    if (g_modelLoaded) return true;
    if (g_modelLoadFailed) return false;

    char modelDir[MAX_PATH];
    if (modelDirOverride) {
        strncpy_s(modelDir, modelDirOverride, _TRUNCATE);
    } else {
        // Real model location, relative to the deployed d3d9.dll -- deployed
        // automatically by proxy_d3d9.vcxproj's DeployTextureUpscaleAssets
        // target (mirrors the DXVK binary's own DeployDxvk target).
        char exeDir[MAX_PATH];
        GetModuleFileNameA(nullptr, exeDir, MAX_PATH);
        char* lastSlash = strrchr(exeDir, '\\');
        if (lastSlash) *(lastSlash + 1) = '\0';
        sprintf_s(modelDir, "%srealesrgan_models\\", exeDir);
    }

    char paramPath[MAX_PATH], modelPath[MAX_PATH];
    sprintf_s(paramPath, "%srealesrgan-x4plus.param", modelDir);
    sprintf_s(modelPath, "%srealesrgan-x4plus.bin", modelDir);

    g_net = new ncnn::Net(); // deliberately leaked, never delete'd -- see this
        // file's own header comment above g_net's declaration for the real
        // exit-crash reasoning this sidesteps.
    g_net->opt.use_vulkan_compute = true;
    // 2026-09-29 -- explicit, not just ncnn's own auto-detected default:
    // real CPU headroom this session (23% utilization on a real multi-core
    // CPU, per live Task Manager) is genuinely available for the CPU-side
    // work ncnn still does even with Vulkan compute on (input packing/
    // padding, the pre/post substract_mean_normalize calls in
    // RunInferenceOnTileRgb, blob format conversion) -- this doesn't touch
    // the real GPU-submission serialization fixed above, it's a separate,
    // safe lever for the CPU-bound portion specifically.
    g_net->opt.num_threads = static_cast<int>(std::thread::hardware_concurrency());
    if (g_net->opt.num_threads <= 0) g_net->opt.num_threads = 4; // real fallback if the
        // OS ever fails to report a core count -- ncnn requires a positive value.

    if (g_net->load_param(paramPath) != 0) {
        char buf[400];
        sprintf_s(buf, "[texture-upscale-ncnn] FAILED to load param file '%.300s'", paramPath);
        LogFromController(buf);
        delete g_net;
        g_net = nullptr;
        g_modelLoadFailed = true;
        return false;
    }
    if (g_net->load_model(modelPath) != 0) {
        char buf[400];
        sprintf_s(buf, "[texture-upscale-ncnn] FAILED to load model file '%.300s'", modelPath);
        LogFromController(buf);
        delete g_net;
        g_net = nullptr;
        g_modelLoadFailed = true;
        return false;
    }

    g_modelLoaded = true;
    LogFromController("[texture-upscale-ncnn] Real-ESRGAN x4plus model loaded successfully.");
    return true;
}

uint8_t* UpscaleRGBA4x(const uint8_t* rgba, uint32_t width, uint32_t height, uint32_t* outWidth, uint32_t* outHeight,
                       bool wrapX, bool wrapY)
{
    if (outWidth) *outWidth = 0;
    if (outHeight) *outHeight = 0;
    if (!rgba || width == 0 || height == 0) return nullptr;
    // 2026-12-07: refuse outputs the game can't use (D3D9 2D limit 16384),
    // which also keeps every pixel index below inside int range.
    if (width * kRealScaleFactor > 16384 || height * kRealScaleFactor > 16384) {
        char buf[200];
        sprintf_s(buf, "[texture-upscale-ncnn] REFUSED: %ux%u would upscale past 16384", width, height);
        LogFromController(buf);
        return nullptr;
    }
    if (!EnsureModelLoaded()) return nullptr;

    // No lock here: g_net is read-only after the one-time load, each tile gets
    // its own Extractor, and every buffer below is local to this call (2026-09-29).
    const int w = static_cast<int>(width), h = static_cast<int>(height);
    const int outW = w * kRealScaleFactor, outH = h * kRealScaleFactor;
    const size_t srcPixels = static_cast<size_t>(w) * h;

    uint8_t* srcRgb = static_cast<uint8_t*>(malloc(srcPixels * 3));
    uint8_t* srcAlpha = static_cast<uint8_t*>(malloc(srcPixels));
    if (!srcRgb || !srcAlpha) { free(srcRgb); free(srcAlpha); return nullptr; }
    for (size_t i = 0; i < srcPixels; ++i) {
        srcRgb[i * 3 + 0] = rgba[i * 4 + 0];
        srcRgb[i * 3 + 1] = rgba[i * 4 + 1];
        srcRgb[i * 3 + 2] = rgba[i * 4 + 2];
        srcAlpha[i] = rgba[i * 4 + 3];
    }
    DilateColorIntoTransparent(srcRgb, srcAlpha, w, h);

    // Pad the whole image so the model never sees its own zero padding at a
    // texture edge: wrap on tiling axes, replicate on clamped ones.
    const int pad = kTileOverlap;
    const int pw = w + 2 * pad, ph = h + 2 * pad;
    uint8_t* padded = static_cast<uint8_t*>(malloc(static_cast<size_t>(pw) * ph * 3));
    uint8_t* rgbaOut = static_cast<uint8_t*>(malloc(static_cast<size_t>(outW) * outH * 4));
    if (!padded || !rgbaOut) { free(srcRgb); free(srcAlpha); free(padded); free(rgbaOut); return nullptr; }
    for (int y = 0; y < ph; ++y) {
        const int sy = WrapOrClamp(y - pad, h, wrapY);
        for (int x = 0; x < pw; ++x) {
            const int sx = WrapOrClamp(x - pad, w, wrapX);
            memcpy(padded + (static_cast<size_t>(y) * pw + x) * 3, srcRgb + (static_cast<size_t>(sy) * w + sx) * 3, 3);
        }
    }
    free(srcRgb);

    // Tiled inference over the padded image (a small image is one tile).
    // Each tile's core is written straight into the output, shifted by the
    // padding; pixels that fall in the padding are dropped.
    bool ok = true;
    for (int tileY = 0; tileY < ph && ok; tileY += kTileMaxDim) {
        for (int tileX = 0; tileX < pw && ok; tileX += kTileMaxDim) {
            const int coreW = std::min(kTileMaxDim, pw - tileX);
            const int coreH = std::min(kTileMaxDim, ph - tileY);
            const int padX0 = std::min(kTileOverlap, tileX);
            const int padY0 = std::min(kTileOverlap, tileY);
            const int padX1 = std::min(kTileOverlap, pw - (tileX + coreW));
            const int padY1 = std::min(kTileOverlap, ph - (tileY + coreH));
            const int srcTileX = tileX - padX0, srcTileY = tileY - padY0;
            const int srcTileW = coreW + padX0 + padX1, srcTileH = coreH + padY0 + padY1;

            uint8_t* tileBuf = static_cast<uint8_t*>(malloc(static_cast<size_t>(srcTileW) * srcTileH * 3));
            if (!tileBuf) { ok = false; break; }
            for (int ty = 0; ty < srcTileH; ++ty) {
                memcpy(tileBuf + static_cast<size_t>(ty) * srcTileW * 3,
                       padded + (static_cast<size_t>(srcTileY + ty) * pw + srcTileX) * 3,
                       static_cast<size_t>(srcTileW) * 3);
            }
            int tileOutW = 0, tileOutH = 0;
            uint8_t* tileResult = RunInferenceOnTileRgb(tileBuf, srcTileW, srcTileH, &tileOutW, &tileOutH);
            free(tileBuf);
            if (!tileResult || tileOutW != srcTileW * kRealScaleFactor || tileOutH != srcTileH * kRealScaleFactor) {
                char buf[200];
                sprintf_s(buf, "[texture-upscale-ncnn] FAILED: tile at (%d,%d) produced unexpected output size", tileX, tileY);
                LogFromController(buf);
                free(tileResult);
                ok = false;
                break;
            }
            const int cropX0 = padX0 * kRealScaleFactor, cropY0 = padY0 * kRealScaleFactor;
            const int coreOutW = coreW * kRealScaleFactor, coreOutH = coreH * kRealScaleFactor;
            for (int ty = 0; ty < coreOutH; ++ty) {
                const int oy = (tileY - pad) * kRealScaleFactor + ty;
                if (oy < 0 || oy >= outH) continue;
                const uint8_t* srcRow = tileResult + (static_cast<size_t>(cropY0 + ty) * tileOutW + cropX0) * 3;
                for (int tx = 0; tx < coreOutW; ++tx) {
                    const int ox = (tileX - pad) * kRealScaleFactor + tx;
                    if (ox < 0 || ox >= outW) continue;
                    uint8_t* d = rgbaOut + (static_cast<size_t>(oy) * outW + ox) * 4;
                    d[0] = srcRow[tx * 3 + 0];
                    d[1] = srcRow[tx * 3 + 1];
                    d[2] = srcRow[tx * 3 + 2];
                }
            }
            free(tileResult);
        }
    }
    free(padded);
    if (!ok) {
        free(srcAlpha);
        free(rgbaOut);
        return nullptr;
    }

    // Alpha: the model is RGB-only, so the source alpha is resized bilinearly.
    uint8_t* dstAlpha = static_cast<uint8_t*>(malloc(static_cast<size_t>(outW) * outH));
    if (dstAlpha) {
        BilinearResizePlane(srcAlpha, w, h, dstAlpha, outW, outH);
        for (size_t i = 0; i < static_cast<size_t>(outW) * outH; ++i) rgbaOut[i * 4 + 3] = dstAlpha[i];
        free(dstAlpha);
    } else {
        for (size_t i = 0; i < static_cast<size_t>(outW) * outH; ++i) rgbaOut[i * 4 + 3] = 255; // degrade
    }
    free(srcAlpha);

    if (outWidth) *outWidth = static_cast<uint32_t>(outW);
    if (outHeight) *outHeight = static_cast<uint32_t>(outH);
    return rgbaOut;
}

bool DownscaleRGBAArea(const uint8_t* src, uint32_t sw, uint32_t sh, uint8_t* dst, uint32_t dw, uint32_t dh)
{
    if (!src || !dst || sw == 0 || sh == 0 || dw == 0 || dh == 0 || dw > sw || dh > sh) return false;
    // Separable: horizontal pass into floats, then vertical. Each output pixel
    // averages exactly the source area it covers, with fractional edge weights.
    float* tmp = static_cast<float*>(malloc(static_cast<size_t>(dw) * sh * 4 * sizeof(float)));
    if (!tmp) return false;
    const double sx = static_cast<double>(sw) / dw, sy = static_cast<double>(sh) / dh;
    for (uint32_t y = 0; y < sh; ++y) {
        const uint8_t* row = src + static_cast<size_t>(y) * sw * 4;
        for (uint32_t x = 0; x < dw; ++x) {
            const double x0 = x * sx, x1 = (x + 1) * sx;
            double acc[4] = { 0, 0, 0, 0 };
            for (uint32_t i = static_cast<uint32_t>(x0); i < sw && i < x1; ++i) {
                const double wgt = std::min<double>(i + 1, x1) - std::max<double>(i, x0);
                for (int c = 0; c < 4; ++c) acc[c] += wgt * row[i * 4 + c];
            }
            float* t = tmp + (static_cast<size_t>(y) * dw + x) * 4;
            for (int c = 0; c < 4; ++c) t[c] = static_cast<float>(acc[c] / sx);
        }
    }
    for (uint32_t y = 0; y < dh; ++y) {
        const double y0 = y * sy, y1 = (y + 1) * sy;
        for (uint32_t x = 0; x < dw; ++x) {
            double acc[4] = { 0, 0, 0, 0 };
            for (uint32_t j = static_cast<uint32_t>(y0); j < sh && j < y1; ++j) {
                const double wgt = std::min<double>(j + 1, y1) - std::max<double>(j, y0);
                const float* t = tmp + (static_cast<size_t>(j) * dw + x) * 4;
                for (int c = 0; c < 4; ++c) acc[c] += wgt * t[c];
            }
            uint8_t* d = dst + (static_cast<size_t>(y) * dw + x) * 4;
            for (int c = 0; c < 4; ++c) {
                const double v = acc[c] / sy + 0.5;
                d[c] = static_cast<uint8_t>(v < 0 ? 0 : (v > 255 ? 255 : v));
            }
        }
    }
    free(tmp);
    return true;
}
}
