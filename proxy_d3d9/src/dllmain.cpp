// proxy_d3d9 — MW3 (iw5sp.exe / iw5mp.exe) native controller mod injection point.
//
// ARCHITECTURE (2026-12-08): on x64 this project now builds the CORE MOD, plugins\mw32011ncp.dll, loaded by a
// separate thin loader that ships as d3d9.dll (loader/ -- export forwarding, plugin API host, update checker). The
// loader asks this DLL which real d3d9 to forward to (NcpCore_LoadRealD3D9: DXVK for GraphicsApi=Vulkan, otherwise
// the system one) and raises the Direct3DCreate9 events this DLL hooks CreateDevice from (MW3NCP_OnDirect3DCreate9).
// The export forwarding, Direct3DCreate9 export and plugin loading below are compiled for the frozen Win32 build only,
// which is still a single monolithic d3d9.dll. See loader/src/loader_main.cpp.
//
// (Original Win32 description:) This DLL ships as "d3d9.dll" next to iw5sp.exe/iw5mp.exe. The game's normal DLL
// search order loads it before the real system d3d9.dll, giving us code execution
// at process start with zero external injector.
//
// All non-Direct3DCreate9 exports are pure tail-jump forwards to the real system
// d3d9.dll (resolved by explicit SysWOW64/System32 path, never by bare name, since
// a bare LoadLibraryW(L"d3d9.dll") from inside a DLL already loaded AS "d3d9.dll"
// would resolve back to ourselves via the loader's loaded-module-by-name cache).
// Direct3DCreate9 is the one export we implement directly so we can observe/hook
// the returned IDirect3D9 interface later (CreateDevice -> device vtable -> Present).

#include <atomic>
#include <windows.h>
#include <psapi.h>
#include <cstdio>
#include <share.h>
#include "second_copy.h"
#include "game_exe_detect.h"
#include "mod_config.h"
#include "native_config_backup.h" // BackupOrRestoreNativeConfigCfg -- see that
    // header's own comment for the real crash-loop incident this closes.
#include "overlay_hud.h"
#include "plugin_loader.h"
#include "../third_party/minhook/include/MinHook.h"
#include "frame_benchmark.h" // 2026-08-27 -- times LogFlushThreadProc's own real
    // fflush() cost (issue #96 follow-up, background-thread visibility gap)

#include "level_build_x64.h"
void InstallAnalogInputHooks(); // defined in analog_input_hooks.cpp -- Win32 only,
    // see that file's own __declspec(naked)/__asm blocks; not built for x64 at all
void InstallAnalogInputHooksX64(); // defined in analog_input_hooks_x64.cpp -- 2026-09-03
    // x64 migration, real signature-scanned hooks (CLAUDE.md SS5/SS10.3 policy).
    // Deliberately a separate function, not an overload, so the platform split is
    // visible at the call site below, not hidden in a single shared name.
void InstallFindOrLoadAssetImageDiagHookX64(); // defined in analog_input_hooks_x64.cpp --
    // 2026-09-28, groundwork for the runtime texture-upscale-cache feature. SP-only
    // (signature only ever verified against iw5sp.exe); read-only diagnostic, no
    // behavior change.
void InstallImageFileLoadDiagHookX64(); // defined in analog_input_hooks_x64.cpp --
    // 2026-09-28, same groundwork, found by tracing real callers back from the
    // already-hooked CreateTexture device call (asset_capture.cpp's first-N caller
    // trace) rather than forward from FindOrLoadAsset, which the live test showed
    // doesn't see real in-level gameplay texture content. SP-only; read-only.
void InstallLooseFileOpenDiagHookX64(); // defined in analog_input_hooks_x64.cpp --
    // 2026-09-28, empirical half of the "does a loose file override work"
    // question for the texture-upscale-cache feature. SP-only; read-only.
void InstallReadBytesSubstitutionHookX64(); // defined in analog_input_hooks_x64.cpp --
    // 2026-09-28, the second of the texture-upscale-cache feature's two real
    // substitution hooks (FUN_1402b5ec0). SP-only; pass-through unless a
    // substitution is actively armed by Hook_ImageFileLoadX64.
void InstallImageScratchPoolWideningHookX64(); // defined in analog_input_hooks_x64.cpp --
    // 2026-09-29, real root-cause fix for the native 26MB loose-image-scratch
    // pool a 4x-upscaled substituted texture can exceed (FUN_1401ba830).
void InstallPendingImagePassHookX64(); // analog_input_hooks_x64.cpp -- issue #25
void InstallMaterialPoolDiagHookX64(); // analog_input_hooks_x64.cpp, issue #27 diagnostic
void InstallEngineErrorLogX64(); // engine_errors_x64.cpp -- what the engine says when it gives up
void FixEngineSkinX64(); // engine_skin_x64.cpp -- characters' skin without the hand-written stand-ins for MMX
void RaiseEngineLimitsX64(); // engine_limits_x64.cpp -- room for more animated models and more of the map in one picture
void InstallImagePoolExpandHookX64(); // defined in analog_input_hooks_x64.cpp --
    // 2026-09-29, real native 4448-image pool expansion. REPLACES the removed
    // ImagePoolOverflowFallback mechanism after it caused a real, confirmed
    // full system crash live (known_issues_x64.md issue #13). Always installs
    // (logs a firing confirmation unconditionally); actual expansion is inert
    // unless [Experimental] ImagePoolRealExpansion=1 (default OFF -- see that
    // function's own header comment for the real, honestly-documented residual
    // risk this config gate exists for).
void InstallZoneIndexRaceFixX64(); // defined in analog_input_hooks_x64.cpp --
    // 2026-09-30, real fix for a confirmed native engine data race (unsynchronized
    // zone-index writes on the database/zone-streaming thread racing the main
    // thread's own asset-registration reads of the same global) -- see that
    // function's own header comment for the full decompiled finding.
void InstallSuppressImproperQuitCheckX64(); // defined in analog_input_hooks_x64.cpp --
    // 2026-10-01, suppresses the real native CoD/IW-engine "did not exit
    // properly, run in Safe Mode?" dialog -- see that function's own header
    // comment for the full decompiled finding.
void ExtractTextureCacheBuilderIfNeededX64(); // defined in
    // texture_cache_builder_extract_x64.cpp -- 2026-10-01, extracts the
    // embedded TextureCacheBuilder.exe into the game's own install
    // directory on every mod init, so a player never has to find/download/
    // copy it themselves. SP/MP-agnostic (see that file's own comment).
extern "C" void ResolveImageLoadTriggerX64_Exported(); // defined in analog_input_hooks_x64.cpp --
    // 2026-09-29, proactive level-load texture preload -- resolves the real
    // native "force-load this image now" function (FUN_1401b9760). The queue/
    // pump side of this feature (overlay_hud.cpp) is a no-op unless
    // [Video] ProactiveLevelTexturePreload=1, default OFF for its first live
    // test. See that function's own header comment for the real risk this
    // config gate exists for.
extern "C" void ResolveAssetPoolGlobalsX64_Exported(); // defined in analog_input_hooks_x64.cpp --
    // 2026-09-29, level-load asset-pool enumeration groundwork (real map/asset-
    // loading RE, direct instruction). Read-only: resolves the shared 42000-slot
    // native asset table + its hash-bucket array, does not install any hook or
    // call into the engine. See that function's own header comment for the full
    // finding.
namespace TexturePrecacheOrchestrator { void EnsurePrecacheStarted(); } // defined in
    // texture_precache_orchestrator.cpp, 2026-09-28 -- real, opt-out, only starts a
    // background thread when TextureRenderRes>1 and the on-disk marker is stale/missing.
#if defined(_M_X64) || defined(_WIN64)
void InstallRenderScaleHookX64(); // defined in analog_input_hooks_x64.cpp -- 2026-09-23,
    // split out of InstallAnalogInputHooksX64() specifically so it can be called under
    // BOTH SP and MP (see that function's own header comment for why this one hook is
    // safe to port to MP while the rest of the SP-only gameplay/menu-nav/visual-suite
    // hooks aren't yet).
void InstallMenuNavigationHooksX64(); // defined in analog_input_hooks_x64.cpp -- 2026-09-27,
    // MP controller-pipeline port (mp_port_plan.md step 4): the first real MP gameplay
    // hook. Exe-aware internally (GetDetectedGameExecutable()) -- picks the SP or MP
    // anchor signature itself, so this same call site works for both.
void InstallMpAnchorAndSprintHooksX64(); // defined in analog_input_hooks_x64.cpp -- 2026-09-27,
    // MP controller-pipeline port (mp_port_plan.md step 7): Sprint, Hold Breath, and
    // CrouchProne auto-stand-on-sprint, the first real MP GAMEPLAY (not menu/performance)
    // hooks. No-op under SP (checks GetDetectedGameExecutable() itself) -- safe to call
    // unconditionally, matching this file's own established convention for MP-port
    // functions.
void InstallOcclusionLodScaleFixX64(); // defined in analog_input_hooks_x64.cpp -- MP port,
    // mp_port_plan.md step 2: kOcclusionScreenAreaSignature already hits identically in
    // both exes (signature_resolution_sp_mp_2026-09-27.txt), and the hook body only
    // touches its own RIP-resolved globals plus g_modConfig -- no SP-specific data.
void InstallPauseBlurStepCapX64(); // defined in analog_input_hooks_x64.cpp -- MP port,
    // mp_port_plan.md step 2: kBlurLoopSignature already hits identically in both exes.
    // The hook body's own menu-active check (IsMenuActiveX64_Exported) is a known no-op
    // under MP for now (separate, bigger problem, not fixed here) -- MP gets the
    // liveBlurStepCapX64 branch only, a real but graceful degradation, not a crash risk.
void InstallCrossExePerformanceHooksX64(); // defined in analog_input_hooks_x64.cpp --
    // 2026-09-27, MP port, mp_port_plan.md step 2: sqrt-domain-error diag, screen-capture-
    // cmd diag, the render-view-select hook, and its three real skip optimizations
    // (shadow-activation/master-sequencer/orchestrator-extras), plus the memdetect fix --
    // every signature here already hits identically in both exes with no SP-specific
    // data dependency. See that function's own header comment for the full confirmation.
void InstallConsoleFontInitSkipHooksX64(); // defined in analog_input_hooks_x64.cpp --
    // 2026-09-27, MP port: kConsoleFontInitSignature already hits identically in both
    // exes. The console-shutdown diagnostic hooks stay SP-only (their own MP twins are
    // only MED-confidence, never independently verified, and are real MinHook detour
    // targets where a wrong match is a real crash risk).
void InstallProjectionMatrixDiagHookX64(); // defined in analog_input_hooks_x64.cpp --
    // 2026-09-27, MP port, mp_port_plan.md step 6: kProjectionMatrixBuildSignature
    // already hits identically in both exes. This hook is what populates
    // g_engineMainCmdBufStateX64, the real vehicle MP's own new "in level" substitute
    // signal (TryGetInLevelFlagX64 -> IsRealEngineViewActiveX64) depends on.
#endif
extern "C" void HookD3D9CreateDevice(void* realD3D9); // defined in d3d9_hook.cpp
#if defined(_M_X64) || defined(_WIN64)
void InstallWaitCoalescingHooksX64(); // defined in wait_coalescing_x64.cpp, 2026-09-16
void InstallBinkSkipFixX64(); // bink_skip_fix_x64.cpp, known issue #32
void RaiseZonePoolForModZonesX64(); // defined in iwd_read_cache_x64.cpp, 2026-12-26
void InstallIwdReadCacheHooksX64(); // defined in iwd_read_cache_x64.cpp, 2026-09-16
bool ExtractEmbeddedDxvkX64(char* outPath, size_t outPathSize); // dxvk_streamline_extract_x64.cpp,
    // 2026-09-24 -- declared here, at true file scope, NOT inside the anonymous
    // namespace TryLoadVendoredDxvk() itself lives in below (this project's own
    // documented internal-linkage pitfall, CLAUDE.md S5 -- an extern declaration
    // written INSIDE an anonymous namespace still gets that namespace's internal
    // linkage regardless of the extern keyword; confirmed here via a real
    // -Wundefined-internal warning before this line was added).
bool ExtractEmbeddedStreamlineX64(char* outDir, size_t outDirSize); // dxvk_streamline_extract_x64.cpp,
    // 2026-09-24 -- same file, called a second time from TryLoadVendoredDxvk()
    // (see that function's own comment) so DXVK_VULKAN_LOADER_OVERRIDE can be
    // set to the real extracted sl.interposer.dll path BEFORE DXVK's own
    // d3d9.dll is loaded/its Vulkan instance is created. Pure file I/O (no
    // LoadLibrary of the Streamline binaries themselves) -- safe to call this
    // early from DllMain, unlike TryInitStreamlineX64() itself (see that
    // function's own loader-lock comment for why THAT one stays deferred to
    // Hook_CreateDevice).
#endif

// Deliberately NOT including <d3d9.h>: its prototypes for Direct3DCreate9/D3DPERF_*/etc.
// would collide with the untyped naked-stub exports below (whose whole point is to not
// need the real signatures). IDirect3D9 stays an opaque pointer until task #3 actually
// needs its vtable (CreateDevice -> Present hook) — at that point pull in d3d9.h in a
// separate translation unit that doesn't also define these forwarding stubs.
struct IDirect3D9;

// One resolved function pointer per forwarded (non-Direct3DCreate9) export.
// Populated in ResolveRealExports(); consumed by the x86 naked tail-jump stubs
// further down this file AND (2026-09-03, x64 migration) by
// forward_stubs_x64.asm's own `EXTERN g_real_X:QWORD` declarations -- a real,
// previously-undiscovered link-time bug, found once this migration's build got
// past the compile stage for the first time: these were originally declared
// INSIDE the anonymous namespace below, giving them C++-mangled internal
// linkage that a separately-assembled MASM translation unit's plain,
// undecorated `EXTERN` declarations can never match (LNK2019 on every one, once
// the x64 build finally reached the link stage). Fixed by moving them here,
// outside the namespace, with real `extern "C"` linkage -- correct and needed
// for x64 (MASM), harmless for x86 (still only ever referenced from this same
// file's own ResolveRealExports() and the FORWARD_STUB macro, whether the name
// is internal or external doesn't change their behavior there).
extern "C" {
void* g_real_D3DPERF_BeginEvent = nullptr;
void* g_real_D3DPERF_EndEvent = nullptr;
void* g_real_D3DPERF_GetStatus = nullptr;
void* g_real_D3DPERF_QueryRepeatFrame = nullptr;
void* g_real_D3DPERF_SetMarker = nullptr;
void* g_real_D3DPERF_SetOptions = nullptr;
void* g_real_D3DPERF_SetRegion = nullptr;
void* g_real_DebugSetLevel = nullptr;
void* g_real_DebugSetMute = nullptr;
void* g_real_Direct3D9EnableMaximizedWindowedModeShim = nullptr;
void* g_real_Direct3DCreate9Ex = nullptr;
void* g_real_Direct3DCreate9On12 = nullptr;
void* g_real_Direct3DCreate9On12Ex = nullptr;
void* g_real_Direct3DShaderValidatorCreate9 = nullptr;
void* g_real_PSGPError = nullptr;
void* g_real_PSGPSampleTexture = nullptr;
}  // extern "C"

namespace {

HMODULE g_realD3D9 = nullptr;
// 2026-09-23: real status flag, set true only on TryLoadVendoredDxvk()'s own
// success path -- exposed via IsDxvkActive() (file scope, below the namespace
// this sits in) so d3d9_hook.cpp's InitGraphicsApiMode() can report the ACTUAL
// backend instead of a hardcoded assumption. Found via the first live
// GraphicsApi=Vulkan test: that function's own final log line unconditionally
// claimed "not implemented yet, falling back to LegacyD3D9" even on a session
// where DXVK had already loaded successfully (confirmed by the user's own
// screenshot showing DXVK's real Vulkan HUD) -- a real, misleading bug in the
// log output itself, not a functional one (CreateDevice always went through
// whichever module g_realD3D9 actually pointed at regardless of this log
// line's wording), but confusing enough to slow down reading the log for this
// exact investigation.
bool g_dxvkActive = false;

// 2026-09-24 -- real, cheap, live-testable diagnostic for renderer_architecture_map.md
// section 4/6's own still-open question: "whether the render backend runs on its own
// thread on PC". Captured here at the very top of DLL_PROCESS_ATTACH -- for an
// implicitly-linked DLL (d3d9.dll IS in iw5sp.exe/iw5mp.exe's own import table), this
// runs on the process's real main/primary thread during process startup, before any
// worker thread this project has already mapped (the render/scene-setup pool, Bink,
// the window-message pump, etc.) has spawned -- a real, reliable ground-truth reference
// to compare Hook_EndScene/Hook_Reset/Hook_CreateDevice's own calling thread against.
DWORD g_mainThreadId = 0;

FILE* g_log = nullptr;

// Live-reported 2026-08-08 (performance pass targeting worst-case circa-2008
// hardware): the original Log() called fflush() on EVERY single call, unconditionally
// -- a real, synchronous disk write forced on every one of this project's ~180 log
// call sites, several of which (issue #67 -- proxy_d3d9.log had grown to 22GB) fire
// unconditionally on every frame or every menu item. On slow storage (spinning HDDs,
// the realistic worst case for a 2011 game's minimum-spec audience) a forced flush
// can cost single-digit milliseconds EACH -- multiplied across dozens of log lines a
// frame, this alone could visibly tank frame time independent of anything else this
// project does. Fixed by flushing at most once every kLogFlushIntervalMs instead of
// every call -- stdio's own internal buffering absorbs everything in between.
//
// "We still need conclusive logs" (explicit direction) -- a periodic-only flush risks
// losing the last <1s of buffered lines if the process is killed HARD (not a clean
// exit) before the next scheduled flush, which would be a real regression for a log
// whose whole purpose is diagnosing crashes. Solved with a real, additive
// AddVectoredExceptionHandler (confirmed safe: this engine already registers its own,
// see re_notes/known_issues.md's iw5sp research citing FUN_006c0ec0 -- vectored
// handlers are designed to coexist, unlike SetUnhandledExceptionFilter's single
// global slot, which this project deliberately does NOT use to avoid any risk of
// displacing the game's own crash reporter) that flushes the log and always returns
// EXCEPTION_CONTINUE_SEARCH -- never actually handles/suppresses anything, purely
// observes and flushes before the exception continues exactly as it would have
// without this handler installed at all. This means a genuine crash still has a
// fully flushed log up to the last line written, while ordinary per-frame diagnostic
// spam no longer pays a disk-flush cost on every single call.
constexpr DWORD kLogFlushIntervalMs = 1000;

// While the game starts every line goes to the file at once (2027-01-01). Plugins and hooks are put in before Windows lets
// any of our threads run, the flush thread included, so a start that got stuck or crashed there left a log that ended in the
// middle of a sentence, up to 4 KB before the place that mattered (GitHub issue #476). It is a few hundred short lines in
// all; once the start is over the flush thread takes over and nothing of this costs a frame anything.
constexpr ULONGLONG kLogDirectMs = 30000;
std::atomic<bool> g_logDirect{true};

// 2026-09-22 -- LIVE-CONFIRMED root cause of a real, reported per-hit stutter
// ("lags a shit ton... taking actual player damage") via x64dbg: paused the
// process at the exact reported lag moment and found the MAIN thread sitting
// inside this exact function's own fflush() -> _write_internal call chain, not
// inside anything render/gameplay-related. A vectored exception handler sees
// EVERY exception raised anywhere in the process -- first-chance, including
// ones a completely unrelated module (the game's own engine, a C++ exception
// used for internal control flow, Steam Overlay, a driver) throws and catches
// internally as normal, benign control flow, not just genuine unhandled
// crashes. This handler was doing a real, synchronous, blocking disk write
// (fflush) for every single one of those, unconditionally, on whichever
// thread happened to raise it -- for the vast majority of exceptions, that's
// the game's own main thread.
//
// FIRST FIX ATTEMPT (same day) filtered to exception codes that look
// genuinely fatal (access violation, stack overflow, etc.) -- live-retested,
// did NOT fix it. Real reason, found on reflection: this project's own code
// is full of `__try`/`__except(EXCEPTION_EXECUTE_HANDLER)` guards around
// probing possibly-invalid memory (TryResolveGscInternedString and every
// other SEH-guarded read this codebase uses for defensive reads out of the
// game's own process memory) -- a real, EXPECTED, internally-caught
// EXCEPTION_ACCESS_VIOLATION from one of those still matched that filter and
// still triggered a synchronous flush, since a vectored handler fires on the
// first-chance exception regardless of whether an inner __except is about to
// catch it a few frames up. A real native code path specifically taken on an
// unarmored hit (matching this project's own x86-era `visionset_pain`
// research into native code with a distinct unarmored-only path) plausibly
// hits exactly this shape.
//
// REAL FIX: don't fflush() from inside a vectored handler at all. The
// periodic background thread (LogFlushThreadProc below) already flushes
// every kLogFlushIntervalMs (1s) regardless -- accepting the same tradeoff
// this file's own comment already flagged when that design was chosen
// (losing at most the last <1s of buffered lines on a hard, unclean kill),
// which is a real but minor diagnostic risk next to a live-confirmed,
// repeatedly-reproducing performance bug. Handler kept installed (still
// "never handle, only observe" -- EXCEPTION_CONTINUE_SEARCH, never
// suppresses anything) purely so a future, more targeted mechanism (e.g. a
// real is-this-actually-unhandled check, which a VEH callback structurally
// cannot do on its own) has an obvious place to land later.
LONG WINAPI FlushLogOnCrash(EXCEPTION_POINTERS* /*exceptionInfo*/)
{
    return EXCEPTION_CONTINUE_SEARCH; // never handle -- observe only, no flush (see above)
}

// MOVED OFF THE CALLING THREAD (2026-08-25, live-reported: recurring hitching
// continued after the poll-thread/vibration/config-hot-reload fixes, then directly:
// "i/o is a huge candidate"). The periodic-throttle design above (only flush once
// every kLogFlushIntervalMs, not every call) was already a real fix for the "22GB
// log" issue -- but the ACTUAL fflush() still ran synchronously on whichever
// thread's Log() call happened to cross the interval, which for the vast majority
// of this project's ~180 call sites is the game's own main thread. Exactly the same
// bug class as CheckConfigHotReload's GetFileAttributesExA (known_issues.md issue
// #87, cause 3): a disk write that's normally cheap but a well-documented stutter
// source when antivirus real-time protection intercepts it, invisible to
// frametime_benchmark.csv (no instrumentation column for it) and to Afterburner (a
// sub-frame main-thread stall doesn't reliably show as a Present-to-Present gap).
// Fixed by giving the flush its own dedicated thread: `fprintf` itself stays on the
// calling thread (cheap, buffered, no disk I/O per call -- MSVC's CRT already
// internally locks a FILE* per operation, so concurrent fprintf/fflush from
// different threads on the same stream is safe without an explicit lock here), but
// the periodic fflush() that used to piggyback on whichever call crossed the
// threshold now happens on this background thread instead, completely decoupled
// from every real log call site.
DWORD WINAPI LogFlushThreadProc(LPVOID)
{
    const ULONGLONG began = GetTickCount64();
    for (;;) {
        Sleep(kLogFlushIntervalMs);
        if (g_logDirect.load(std::memory_order_relaxed) && GetTickCount64() - began > kLogDirectMs) g_logDirect.store(false, std::memory_order_relaxed);
        if (g_log) {
            // Timed (2026-08-27, issue #96 follow-up) -- this thread's own real
            // fflush() cost was completely invisible to frametime_benchmark.csv
            // before now (that tool predates this thread by over a week). A
            // cheap no-op when FrametimeBenchmarkLogging is off (guarded inside
            // FrameBenchmark_AddLogFlushThreadMs itself).
            LARGE_INTEGER freq{}, start{}, end{};
            QueryPerformanceFrequency(&freq);
            QueryPerformanceCounter(&start);
            fflush(g_log);
            QueryPerformanceCounter(&end);
            FrameBenchmark_AddLogFlushThreadMs(
                (static_cast<double>(end.QuadPart - start.QuadPart) * 1000.0) / static_cast<double>(freq.QuadPart));
        }
    }
    return 0; // unreachable -- lives for the whole process, matching this project's
              // existing "install once, never uninstall" background-thread pattern
}

// Issue #92, 2026-08-26 -- [Experimental] ResourceUsageLogging. Real motivation,
// direct user theory: the crash seen at InternalRenderScalePercent=225/300 under
// ForceD3D9On12 might be real address-space/memory exhaustion (D3D9On12 maintains
// both a D3D9-side and D3D12-side representation of every resource, real overhead
// on top of this project's own much-larger-than-normal render targets at high
// scale) rather than a pure GPU/TDR stall. iw5sp.exe's own PE header was checked
// directly and DOES have IMAGE_FILE_LARGE_ADDRESS_AWARE set (Characteristics=
// 0x0123), so the specific "capped at 2GB" theory doesn't hold -- but a 32-bit
// process is still hard-capped at ~4GB total even with that flag, so the broader
// "running out of address space" theory stays live and worth checking directly
// rather than reasoning about further.
//
// Own dedicated thread (this project's own established background-thread
// architecture, known_issues.md issue #87 -- division of labor, one thread per
// distinct job, Sleep-loop since there's no natural external wake event for
// "check memory periodically"). Uses K32GetProcessMemoryInfo (exported directly
// from kernel32.dll since Vista, no psapi.lib linking needed -- <psapi.h> is
// header-only for the struct definitions) and GlobalMemoryStatusEx, both real,
// standard Win32 APIs. Gated behind the config flag EVERY iteration (not just at
// thread start) so it can be toggled live via hot-reload without a restart.
DWORD WINAPI ResourceLogThreadProc(LPVOID)
{
    for (;;) {
        Sleep(1000);
        if (!g_modConfig.resourceUsageLogging) continue;

        // Timed (2026-08-27, issue #96 follow-up) -- this thread's own real
        // K32GetProcessMemoryInfo/GlobalMemoryStatusEx syscall cost was
        // completely invisible to frametime_benchmark.csv before now. A cheap
        // no-op when FrametimeBenchmarkLogging is off (guarded inside
        // FrameBenchmark_AddResourceLogThreadMs itself) -- note this can be
        // measuring real cost even while ResourceUsageLogging itself is on and
        // ForceD3D9On12 isn't in play, since this thread's own syscalls run
        // unconditionally once resourceUsageLogging is true, independent of why.
        LARGE_INTEGER resBenchFreq{}, resBenchStart{}, resBenchEnd{};
        QueryPerformanceFrequency(&resBenchFreq);
        QueryPerformanceCounter(&resBenchStart);

        PROCESS_MEMORY_COUNTERS_EX pmc{};
        pmc.cb = sizeof(pmc);
        BOOL gotPmc = K32GetProcessMemoryInfo(GetCurrentProcess(),
            reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc), sizeof(pmc));

        MEMORYSTATUSEX ms{};
        ms.dwLength = sizeof(ms);
        BOOL gotMs = GlobalMemoryStatusEx(&ms);

        // Real disk I/O diagnostic (2026-09-23) -- direct user observation: GPU usage,
        // system RAM, and VRAM (now confirmed via the real DXGI vram-diag-real numbers)
        // all stay flat during the reported ADS/damage/pause/transition lag -- nothing
        // is visibly WORKING hard during the stutter, which is the classic signature of
        // a blocking STALL (e.g. a synchronous disk read on the main thread for an asset
        // not yet resident) rather than genuine compute cost. GetProcessIoCounters is a
        // real, standard, cheap Win32 API (same class as K32GetProcessMemoryInfo above)
        // giving cumulative-since-process-start read/write operation counts and byte
        // totals -- logged both as running totals and as the DELTA since the last ~1s
        // sample, since a real stall during one specific window should show up as a
        // clear spike in bytes-read-this-second relative to the otherwise-near-zero
        // baseline once initial level load finishes (most assets already cached in RAM).
        IO_COUNTERS io{};
        BOOL gotIo = GetProcessIoCounters(GetCurrentProcess(), &io);
        static ULONGLONG s_lastReadBytes = 0, s_lastReadOps = 0;
        double readBytesDeltaMB = 0.0;
        ULONGLONG readOpsDelta = 0;
        if (gotIo) {
            if (s_lastReadBytes != 0) { // skip the first sample -- no prior baseline yet
                readBytesDeltaMB = static_cast<double>(io.ReadTransferCount - s_lastReadBytes) / (1024.0 * 1024.0);
                readOpsDelta = io.ReadOperationCount - s_lastReadOps;
            }
            s_lastReadBytes = io.ReadTransferCount;
            s_lastReadOps = io.ReadOperationCount;
        }

        QueryPerformanceCounter(&resBenchEnd);
        FrameBenchmark_AddResourceLogThreadMs(
            (static_cast<double>(resBenchEnd.QuadPart - resBenchStart.QuadPart) * 1000.0) / static_cast<double>(resBenchFreq.QuadPart));

        char buf[500];
        sprintf_s(buf,
            "[resource-diag] workingSetMB=%.1f privateBytesMB=%.1f pagefileUsageMB=%.1f | "
            "sysMemLoad=%lu%% availPhysMB=%.1f availVirtualMB=%.1f (this process' own remaining virtual address space) | "
            "diskReadMBThisSecond=%.2f diskReadOpsThisSecond=%llu diskReadTotalMB=%.1f",
            gotPmc ? pmc.WorkingSetSize / (1024.0 * 1024.0) : -1.0,
            gotPmc ? pmc.PrivateUsage / (1024.0 * 1024.0) : -1.0,
            gotPmc ? pmc.PagefileUsage / (1024.0 * 1024.0) : -1.0,
            gotMs ? ms.dwMemoryLoad : 0UL,
            gotMs ? ms.ullAvailPhys / (1024.0 * 1024.0) : -1.0,
            gotMs ? ms.ullAvailVirtual / (1024.0 * 1024.0) : -1.0,
            gotIo ? readBytesDeltaMB : -1.0,
            gotIo ? static_cast<unsigned long long>(readOpsDelta) : 0ULL,
            gotIo ? static_cast<double>(io.ReadTransferCount) / (1024.0 * 1024.0) : -1.0);
        if (g_log) fprintf(g_log, "%s\n", buf); // Log() itself isn't declared yet at this
                                                  // point in the file -- same buffered
                                                  // write Log() does, LogFlushThreadProc
                                                  // covers the periodic disk flush either way
    }
    return 0; // unreachable -- lives for the whole process, matching this project's
              // existing "install once, never uninstall" background-thread pattern
}

void LogInit()
{
    char path[MAX_PATH];
    GetModuleFileNameA(nullptr, path, MAX_PATH); // full path of the .exe that loaded us
    char* lastSlash = strrchr(path, '\\');
    if (lastSlash) *(lastSlash + 1) = '\0';
    strcat_s(path, "proxy_d3d9");
    strcat_s(path, SecondCopy::Tag());
    strcat_s(path, ".log");
    // Live-confirmed 2026-08-16 (real user's proxy_d3d9.log): "a" (append) mode meant
    // this file was NEVER trimmed -- it had grown to 2.6GB / 22.5M lines across every
    // launch since install, not just one session. Directly implicated in a real,
    // reported "random hitching in extended play sessions" bug: appending to an
    // already-multi-GB, likely-fragmented file is a much worse fit for "random,
    // gets-worse-over-time" stalls than anything session-local, and explains why the
    // report came in against an OLDER version too (this has been true since logging
    // was added, not introduced by a recent change). Switched to "w" (truncate) so
    // every launch starts from a clean, small file -- this project's log has always
    // been a live/current-session diagnostic tool (grep'd for recent tags during this
    // exact investigation), never a historical record anyone reads back across
    // sessions, so there's no loss from not keeping old sessions around.
    //
    // _fsopen with _SH_DENYWR (not fopen_s, which opens exclusively on Windows) so the
    // log can still be read live while the game is running -- needed for diagnosing
    // bugs where the game gets stuck in a bad state and can't be closed normally to
    // release the file.
    g_log = _fsopen(path, "w", _SH_DENYWR);
    if (g_log) {
        fprintf(g_log, "---- proxy_d3d9 attach ----\n");
        fflush(g_log); // always flush this one line -- marks a real session boundary
                         // even if the process crashes before the periodic flush below
                         // ever fires once. This one, one-time flush stays inline
                         // (LogInit runs once, at DLL attach, not on a hot path).
        AddVectoredExceptionHandler(1, FlushLogOnCrash); // call FIRST (1), see this
            // block's own comment above for why this is safe alongside the game's own
        if (!CreateThread(nullptr, 0, ResourceLogThreadProc, nullptr, 0, nullptr)) {
            fprintf(g_log, "[resource-diag] CreateThread FAILED for the resource-usage logging thread -- ResourceUsageLogging disabled this session regardless of config\n");
        }
        if (!CreateThread(nullptr, 0, LogFlushThreadProc, nullptr, 0, nullptr)) {
            // Can't log this failure through the very mechanism that just failed to
            // get a flush thread -- fall back silently; the log still works (every
            // fprintf still lands in stdio's own buffer), it just never flushes to
            // disk except on a crash (FlushLogOnCrash) until the process exits and the
            // CRT flushes on its own, matching this project's other "log the failure
            // and move on" background-thread-start failure handling (e.g.
            // controller_input.cpp's EnsurePollThreadStarted).
        }
    }
}

void Log(const char* msg)
{
    if (!g_log) return;
    fprintf(g_log, "%s\n", msg); // buffered, cheap -- see LogFlushThreadProc
                                   // for the actual (now off-thread) flush
    if (g_logDirect.load(std::memory_order_relaxed)) fflush(g_log); // the game is starting, see kLogDirectMs
}

// GraphicsApi=Vulkan, real loading logic (2026-09-23, SP-only gate UNLOCKED FOR MP
// 2026-12-12 -- see d3d9_hook.cpp's IsGraphicsApiVulkanModeAllowed() for the full
// decision record, including the real-world DXVK/Proton precedent it's built on
// and the explicit note that Streamline/DLSS/ray tracing/tessellation keep their
// OWN separate SP-only gates, untouched by this). Matches
// d3d9_hook.cpp's own IsGraphicsApiVulkanModeAllowed() gate exactly (just
// GraphicsApi==Vulkan now, no exe check) -- kept as a second, independent check
// here rather than sharing one function across the two translation units, since
// this one runs before ResolveRealExports() while that one runs per-CreateDevice;
// both must reach the identical answer regardless.
//
// Real architecture (vulkan_dlss_pipeline_research.md S4.5's own correction):
// DXVK's own maintainers explicitly reject export-forwarding to a renamed DXVK
// DLL ("DXVK needs to be the last DLL in the chain") -- the real, precedented
// pattern instead (DXVK issue #1498) is a wrapper that explicitly calls DXVK's
// own Direct3DCreate9 and hooks the returned objects, exactly what this
// function now does: when Vulkan mode is actually allowed, load a real,
// separately-named DXVK build (`dxvk\d3d9.dll`, next to this DLL) INSTEAD of
// the real system d3d9.dll, so every existing forwarded export and
// Direct3DCreate9 call in this file transparently goes through DXVK's own
// D3D9-to-Vulkan translation from here on -- no other code in this file needs
// to know which backend is actually active.
//
// UPDATED 2026-09-30 (the paragraph above describes the original 2026-09-23
// design; both since superseded): DXVK is bundled two ways now, see
// ModConfig::dxvkUseBundledFile (mod_config.h) for the full rationale --
// DxvkUseBundledFile=1 (default) loads "<game dir>\dxvk\d3d9.dll" directly,
// exactly the "drop a real dxvk\d3d9.dll next to this DLL" case this
// original comment already anticipated; DxvkUseBundledFile=0 falls back to
// the 2026-09-24 embed-as-RCDATA-resource-and-extract-to-AppData design.
// Either way, this always falls back further to the real system d3d9.dll on
// any failure, loudly logged so a tester can tell which backend actually
// loaded from proxy_d3d9.log alone.
bool TryLoadVendoredDxvk()
{
    if (g_modConfig.graphicsApi != GraphicsApi::Vulkan) return false;

    // 2026-09-24: the DXVK fork build is now embedded inside this DLL as an
    // RCDATA resource (proxy_d3d9.rc) rather than a loose file a player had
    // to manually place -- extracted fresh on every launch to
    // %LOCALAPPDATA%\MW32011NCP\runtime_x64\dxvk\d3d9.dll, then loaded from
    // there. Direct instruction: "we shouldnt need to have extra dlls in
    // the game folder. it should all be inside our dll." See
    // dxvk_streamline_extract_x64.cpp for the extraction itself -- x64-only
    // (matches this whole feature's own existing SP-only/x64-only scope);
    // the extern declaration above is itself x64-guarded, so this call must
    // be too for the x86 build (still compiled, per this project's own
    // vcxproj, even though the x86 line itself is discontinued) to link.
#if !defined(_M_X64) && !defined(_WIN64)
    Log("[graphics-api] GraphicsApi=Vulkan selected, but this feature is x64-only -- "
        "falling back to the real system d3d9.dll under this (x86) build.");
    return false;
#else
    // MW32011DXVK fork patch, 2026-09-24: when Streamline is also enabled,
    // point DXVK's own Vulkan loader at the real extracted sl.interposer.dll
    // via DXVK_VULKAN_LOADER_OVERRIDE (vulkan_loader.cpp, this fork's own
    // second opt-in patch) BEFORE DXVK's d3d9.dll is even loaded, so its
    // eventual vkCreateInstance/vkCreateDevice calls route through
    // Streamline's own real, NVIDIA-signed interposer -- required for
    // Streamline's mandatory Vulkan swapchain hooks (manual-hooking guide
    // section 2.7; slSetVulkanInfo alone, already wired, is not sufficient).
    // Extraction here is pure file I/O (CreateFileA/WriteFile), never
    // LoadLibrary of the Streamline binaries themselves -- safe from DllMain,
    // unlike actually loading/initializing them (TryInitStreamlineX64, still
    // correctly deferred to Hook_CreateDevice for that reason). Also sets
    // DXVK_CONFIG=dxvk.enableNvCudaInteropNative=True (this fork's first
    // patch) the same way, so both patches are active together whenever
    // Streamline is the reason Vulkan mode is being used at all.
    // DXVK_CONFIG collects every fork option this session needs; options are
    // separated by ';'. Set once below, after both features have had a say.
    char dxvkConfig[256] = "";
    // Campaign and Survival only, like everything built on these two (2026-12-27: Multiplayer got here too once
    // Vulkan was allowed there, and NVIDIA's interposer was loaded into iw5mp.exe for nothing).
    const bool singlePlayer = GetDetectedGameExecutable() == GameExecutable::SP;
    if (!singlePlayer && (g_modConfig.streamlineEnabled || g_modConfig.rayTracingEnabled))
        Log("[graphics-api] not the single player game: DLSS and ray tracing stay out, plain Vulkan only.");
    if (singlePlayer && g_modConfig.streamlineEnabled) {
        char slDir[MAX_PATH];
        if (ExtractEmbeddedStreamlineX64(slDir, sizeof(slDir))) {
            char slInterposerPath[MAX_PATH];
            sprintf_s(slInterposerPath, "%ssl.interposer.dll", slDir);
            SetEnvironmentVariableA("DXVK_VULKAN_LOADER_OVERRIDE", slInterposerPath);
            strcat_s(dxvkConfig, "dxvk.enableNvCudaInteropNative=True");
            char buf[500];
            sprintf_s(buf, "[graphics-api] StreamlineEnabled=1 -- DXVK_VULKAN_LOADER_OVERRIDE set to "
                "'%s', DXVK_CONFIG set to enable the NVX CUDA interop extensions DLSS needs.",
                slInterposerPath);
            Log(buf);
        } else {
            Log("[graphics-api] StreamlineEnabled=1, but the embedded Streamline binaries could not "
                "be extracted this early -- DXVK will use its normal Vulkan loader search instead "
                "(Streamline will still try its own extraction/load later from Hook_CreateDevice, "
                "but its swapchain hooks will be unavailable this session).");
        }
    }
    // Ray-traced lighting (2026-12-08): ask MW32011DXVK to enable
    // VK_KHR_acceleration_structure / ray_query / deferred_host_operations on
    // its device (fork option dxvk.enableRayQueryInterop). DXVK only enables
    // them when the GPU supports all three; rt_device_x64 checks the result.
    if (singlePlayer && g_modConfig.rayTracingEnabled) {
        if (dxvkConfig[0]) strcat_s(dxvkConfig, ";");
        strcat_s(dxvkConfig, "dxvk.enableRayQueryInterop=True");
    }
    // One copy of each texture instead of two (fork option d3d9.dropManagedCopies).
    if (g_modConfig.dropTextureCopies) {
        if (dxvkConfig[0]) strcat_s(dxvkConfig, ";");
        strcat_s(dxvkConfig, "d3d9.dropManagedCopies=True");
    }
    if (dxvkConfig[0]) {
        SetEnvironmentVariableA("DXVK_CONFIG", dxvkConfig);
        char buf[400];
        sprintf_s(buf, "[graphics-api] DXVK_CONFIG=%s", dxvkConfig);
        Log(buf);
    }

    // PreferredGpuName (2026-12-12): DXVK's own real, documented mechanism for
    // picking among several physical devices is DXVK_FILTER_DEVICE_NAME -- a
    // case-insensitive substring match against each Vulkan device's own
    // VkPhysicalDeviceProperties::deviceName. Set directly, no fork patch needed;
    // unlike DXVK_CONFIG this one has no ";"-joined multi-option form, so it's set
    // on its own. Must happen before the DXVK d3d9.dll below is loaded (it reads
    // its environment once, at vkCreateInstance/device-selection time).
    if (g_modConfig.preferredGpuName[0]) {
        SetEnvironmentVariableA("DXVK_FILTER_DEVICE_NAME", g_modConfig.preferredGpuName);
        char buf[200];
        sprintf_s(buf, "[graphics-api] PreferredGpuName='%s' -- DXVK_FILTER_DEVICE_NAME set; "
            "no match falls back to DXVK's own normal device choice.", g_modConfig.preferredGpuName);
        Log(buf);
    }

    char dxvkPath[MAX_PATH];
    bool haveDxvkPath = false;

    // 2026-09-30: try the real, standalone bundled file first (see
    // ModConfig::dxvkUseBundledFile's own comment, mod_config.h, for the
    // full rationale -- a live ERROR_SHARING_VIOLATION on the old
    // extract-every-launch path silently dropped a whole test session to
    // LegacyD3D9 with no visible symptom beyond a log line). Same directory
    // proxy_d3d9.vcxproj already copies third_party\dxvk\x64\d3d9.dll to
    // ($(OutDir)dxvk\), so a MW32011DXVK fork build can be dropped in and
    // picked up on the next launch with zero proxy_d3d9 rebuild needed.
    if (g_modConfig.dxvkUseBundledFile) {
        char exePath[MAX_PATH];
        GetModuleFileNameA(nullptr, exePath, MAX_PATH);
        char* lastSlash = strrchr(exePath, '\\');
        if (lastSlash) *(lastSlash + 1) = '\0';
        sprintf_s(dxvkPath, "%sdxvk\\d3d9.dll", exePath);

        DWORD attrs = GetFileAttributesA(dxvkPath);
        if (attrs != INVALID_FILE_ATTRIBUTES && !(attrs & FILE_ATTRIBUTE_DIRECTORY)) {
            haveDxvkPath = true;
            char buf[600];
            sprintf_s(buf, "[graphics-api] GraphicsApi=Vulkan: using the bundled DXVK build at "
                "'%s' directly -- no extraction, DxvkUseBundledFile=1.", dxvkPath);
            Log(buf);
        } else {
            Log("[graphics-api] DxvkUseBundledFile=1, but no bundled 'dxvk\\d3d9.dll' was found "
                "next to the game -- falling back to the embedded-resource-extraction path.");
        }
    }

    if (!haveDxvkPath && !ExtractEmbeddedDxvkX64(dxvkPath, sizeof(dxvkPath))) {
        Log("[graphics-api] GraphicsApi=Vulkan selected under iw5sp.exe, but the embedded "
            "DXVK build could not be extracted -- falling back to the real system d3d9.dll.");
        return false;
    }

    HMODULE dxvkModule = LoadLibraryA(dxvkPath);
    if (!dxvkModule) {
        char buf[600];
        sprintf_s(buf, "[graphics-api] GraphicsApi=Vulkan selected under iw5sp.exe, but the "
            "extracted DXVK build at '%s' failed to load (err=%lu) -- falling back to the "
            "real system d3d9.dll.", dxvkPath, GetLastError());
        Log(buf);
        return false;
    }

    // Real safety net, 2026-09-23: ResolveRealExports() (called right after this
    // function returns) treats a missing Direct3DCreate9 export as FATAL and fails
    // this DLL's entire init -- correct behavior for the real system d3d9.dll (it
    // genuinely can never be missing this export), but wrong for a real, this-mod-
    // vendored third-party binary that could in principle be corrupted, wrong-
    // architecture, or a stale/bad file a future rebuild leaves behind. Validate the
    // one export this whole pipeline actually depends on BEFORE committing to this
    // module as g_realD3D9, so a broken DXVK build degrades to the safe LegacyD3D9
    // fallback (matching this function's own "always logged, never silently broken"
    // design) instead of taking the entire game down at DLL init.
    if (!GetProcAddress(dxvkModule, "Direct3DCreate9")) {
        char buf[600];
        sprintf_s(buf, "[graphics-api] GraphicsApi=Vulkan: vendored DXVK build at '%s' loaded "
            "but is missing its Direct3DCreate9 export (corrupted/wrong-architecture file?) "
            "-- falling back to the real system d3d9.dll instead of risking a broken init.",
            dxvkPath);
        Log(buf);
        FreeLibrary(dxvkModule);
        return false;
    }

    g_realD3D9 = dxvkModule;
    g_dxvkActive = true;
    char buf[600];
    sprintf_s(buf, "[graphics-api] GraphicsApi=Vulkan: loaded vendored DXVK build from '%s' "
        "-- every d3d9 export from here on routes through DXVK's own D3D9-to-Vulkan "
        "translation instead of the real system d3d9.dll.", dxvkPath);
    Log(buf);

    // MW32011NCP, 2026-09-24: TryInitStreamlineX64() deliberately NOT called
    // here -- a real, live-reproduced hang (the game never got past its own
    // splash, no crash dump, log stopped dead after "attach") confirmed
    // loading sl.interposer.dll from inside DllMain's own DLL_PROCESS_ATTACH
    // deadlocks on the loader lock. This is the SAME real bug class this
    // codebase already has a documented precedent for (see Hook_CreateDevice's
    // own comment, d3d9_hook.cpp, "issue #76's loader-lock hang... from an
    // unrelated overly-early engine call"). Streamline now initializes from
    // Hook_CreateDevice instead, once the real device exists and DllMain's
    // own loader-lock window has long since closed -- see that function's
    // own call site for the real fix.
    return true;
#endif // _M_X64 || _WIN64
}

// Loads the real system d3d9.dll by an explicit, unambiguous path so we never
// collide with our own module (which is also named d3d9.dll). GetSystemDirectoryA
// called from this 32-bit process returns ...\System32, but Windows' WOW64 file
// system redirector transparently maps that to ...\SysWOW64 for a 32-bit process's
// actual file access — no manual SysWOW64 path handling needed.
//
// 2026-09-23: now tries TryLoadVendoredDxvk() first (GraphicsApi=Vulkan, SP-only --
// see that function's own comment for the full architecture). Falls through to the
// real system d3d9.dll unconditionally whenever that returns false, whether because
// Vulkan mode isn't selected/allowed, or because it IS but no vendored DXVK build
// exists yet -- LegacyD3D9 behavior is always the safe, always-available fallback.
bool LoadRealD3D9()
{
    if (TryLoadVendoredDxvk()) return true;

    char sysDir[MAX_PATH];
    GetSystemDirectoryA(sysDir, MAX_PATH);
    strcat_s(sysDir, "\\d3d9.dll");
    g_realD3D9 = LoadLibraryA(sysDir);
    if (!g_realD3D9) {
        char buf[512];
        sprintf_s(buf, "FATAL: failed to load real d3d9.dll from '%s' (err=%lu)", sysDir, GetLastError());
        Log(buf);
        return false;
    }
    char buf[512];
    sprintf_s(buf, "Loaded real d3d9.dll from '%s'", sysDir);
    Log(buf);
    return true;
}

typedef IDirect3D9* (WINAPI* Direct3DCreate9_t)(UINT);
Direct3DCreate9_t g_real_Direct3DCreate9 = nullptr;

#if !defined(_M_X64) && !defined(_WIN64) // x64: the loader (loader/) resolves and forwards the real exports

// Fallbacks for a forwarded export the loaded d3d9.dll doesn't have
// (2026-12-07). Without these the forwarder jumps to address 0 on first call.
// Possible with DxvkUseBundledFile=1 and a third-party DXVK build; the vendored
// DXVK and the system d3d9.dll export all 16 (checked).
extern "C" INT_PTR WINAPI MissingD3D9ExportReturnZero() { return 0; } // void/int/BOOL/pointer exports
constexpr long kD3DErrNotAvailable = static_cast<long>(0x8876086AL); // D3DERR_NOTAVAILABLE
extern "C" long WINAPI MissingDirect3DCreate9Ex(UINT, void** out) { if (out) *out = nullptr; return kD3DErrNotAvailable; }
extern "C" long WINAPI MissingDirect3DCreate9On12Ex(UINT, void*, UINT, void** out) { if (out) *out = nullptr; return kD3DErrNotAvailable; }

bool ResolveRealExports()
{
    struct Entry { const char* name; void** slot; };
    Entry entries[] = {
        { "D3DPERF_BeginEvent", &g_real_D3DPERF_BeginEvent },
        { "D3DPERF_EndEvent", &g_real_D3DPERF_EndEvent },
        { "D3DPERF_GetStatus", &g_real_D3DPERF_GetStatus },
        { "D3DPERF_QueryRepeatFrame", &g_real_D3DPERF_QueryRepeatFrame },
        { "D3DPERF_SetMarker", &g_real_D3DPERF_SetMarker },
        { "D3DPERF_SetOptions", &g_real_D3DPERF_SetOptions },
        { "D3DPERF_SetRegion", &g_real_D3DPERF_SetRegion },
        { "DebugSetLevel", &g_real_DebugSetLevel },
        { "DebugSetMute", &g_real_DebugSetMute },
        { "Direct3D9EnableMaximizedWindowedModeShim", &g_real_Direct3D9EnableMaximizedWindowedModeShim },
        { "Direct3DCreate9Ex", &g_real_Direct3DCreate9Ex },
        { "Direct3DCreate9On12", &g_real_Direct3DCreate9On12 },
        { "Direct3DCreate9On12Ex", &g_real_Direct3DCreate9On12Ex },
        { "Direct3DShaderValidatorCreate9", &g_real_Direct3DShaderValidatorCreate9 },
        { "PSGPError", &g_real_PSGPError },
        { "PSGPSampleTexture", &g_real_PSGPSampleTexture },
    };

    bool ok = true;
    for (auto& e : entries) {
        *e.slot = reinterpret_cast<void*>(GetProcAddress(g_realD3D9, e.name));
        if (!*e.slot) {
            char buf[256];
            sprintf_s(buf, "WARNING: real d3d9.dll missing export '%s' -- callers get a 'not available' stub", e.name);
            Log(buf);
#if defined(_M_X64) || defined(_WIN64) // x86 stdcall stubs would need exact arg counts
            if (e.slot == &g_real_Direct3DCreate9Ex) *e.slot = reinterpret_cast<void*>(&MissingDirect3DCreate9Ex);
            else if (e.slot == &g_real_Direct3DCreate9On12Ex) *e.slot = reinterpret_cast<void*>(&MissingDirect3DCreate9On12Ex);
            else *e.slot = reinterpret_cast<void*>(&MissingD3D9ExportReturnZero);
#endif
            // Not fatal: MW3 (2011) is not expected to call these obscure exports directly.
        }
    }

    g_real_Direct3DCreate9 = reinterpret_cast<Direct3DCreate9_t>(GetProcAddress(g_realD3D9, "Direct3DCreate9"));
    if (!g_real_Direct3DCreate9) {
        Log("FATAL: real d3d9.dll missing Direct3DCreate9 — cannot proxy, game will fail to init D3D9.");
        ok = false;
    }
    return ok;
}
#endif // !_M_X64 && !_WIN64

} // namespace

// Diagnostic logging entry point for other translation units (e.g.
// analog_input_hooks.cpp) -- Log()/g_log above stay internal-linkage, this is just a
// thin forwarder so hook code can log without duplicating the log-file setup.
void LogFromController(const char* msg)
{
    // 2026-12-10: every [..-diag] style line is off unless [Developer] DiagnosticLogging=1 (or UnboundedDevLog).
    // The sound, render-view, sun-shadow and depth-view diagnostics wrote ~1M lines (200+ MB) per session
    // during play. Errors and FATAL lines always pass.
    if (msg && msg[0] == '[' && !g_modConfig.diagnosticLogging && !g_modConfig.unboundedDevLog) {
        const char* end = strchr(msg, ']');
        if (end) {
            const size_t n = static_cast<size_t>(end - msg);
            auto tagEnds = [&](const char* suf) { const size_t l = strlen(suf); return n >= l && strncmp(end - l, suf, l) == 0; };
            const bool diagTag = tagEnds("-diag") || tagEnds("-diag-real") || tagEnds("-streamline-depth") ||
                                 tagEnds("-renderview-rate") || tagEnds("-capture-outcome-ok") ||
                                 tagEnds("-diag-gate") || tagEnds("-material-pool") || tagEnds("-renderview-seq") ||
                                 tagEnds("-postfx-skip") || tagEnds("fx-lookup");
            if (diagTag && !strstr(msg, "FATAL") && !strstr(msg, "FAILED") && !strstr(msg, "failed")) return;
        }
    }
    Log(msg);
}

// Real status accessor for other translation units (d3d9_hook.cpp's
// InitGraphicsApiMode() specifically) -- see g_dxvkActive's own comment above for
// why this exists. Safe to call any time after DllMain has run LoadRealD3D9();
// before that, correctly reports false (the compiled-in default).
bool IsDxvkActive()
{
    return g_dxvkActive;
}

// Real status accessor for g_mainThreadId (see its own comment above) -- same
// "internal-linkage global, real external-linkage accessor function" pattern as
// IsDxvkActive() immediately above, not a raw extern (g_mainThreadId sits inside
// this file's own anonymous namespace, so a plain `extern DWORD g_mainThreadId;`
// in another translation unit would never link -- the exact linkage bug class
// CLAUDE.md's own "checking is far cheaper than digging" section already documents
// a prior real instance of).
DWORD GetMainThreadId()
{
    return g_mainThreadId;
}

// [Video] ForceD3D9On12 (issue #92, 2026-08-26) -- local, minimal declarations for
// the real Direct3DCreate9On12 export, kept out of a d3d9.h include for the same
// reason the naked forwarding stubs below avoid it (see this file's own top
// comment). Signature and struct layout confirmed via Microsoft's own DirectX-Specs
// documentation (TranslationLayerResourceInterop.md), not guessed:
//   IDirect3D9* WINAPI Direct3DCreate9On12(UINT SDKVersion, D3D9ON12_ARGS* pOverrideList, UINT NumOverrideEntries);
// D3D_SDK_VERSION is 32 (0x20) -- the same real value this project's own RE already
// confirmed the game itself passes to the ordinary Direct3DCreate9 (FUN_0067a320's
// decompile, re_notes/known_issues.md issue #88). Passing NumOverrideEntries=0
// behaves identically to the ordinary Direct3DCreate9 per Microsoft's own docs, so a
// real override entry (Enable9On12=TRUE, everything else zeroed -- lets D3D9On12
// create its own D3D12 device/queue internally) is required to actually force it on.
namespace {
constexpr UINT kD3D9SdkVersion = 32;

struct D3D9ON12_ARGS_LOCAL {
    BOOL Enable9On12;
    void* pD3D12Device;
    void* ppD3D12Queues[2];
    UINT NumQueues;
    UINT NodeMask;
};

typedef IDirect3D9* (WINAPI* Direct3DCreate9On12_t)(UINT, D3D9ON12_ARGS_LOCAL*, UINT);
} // namespace

// ---- Direct3DCreate9: the real interception point --------------------------------
// Implemented (not forwarded) so we can hold onto / hook the returned IDirect3D9
// interface (CreateDevice -> device vtable -> Present) once real hooking begins.
// A transparent pass-through: identical behavior to vanilla d3d9.dll.
//
// [Video] ForceD3D9On12 (issue #92, briefly forced this to call the real system
// d3d9.dll's own Direct3DCreate9On12 export instead) was REMOVED ENTIRELY
// 2026-08-29 (issue #105) -- already known unstable (a real, never-fully-
// root-caused black screen, not fixed by clearing NVIDIA's shader caches at the
// time), and confirmed to leave the system in a bad state that outlives
// disabling the flag, causing crashes in later sessions where it read false the
// whole time. See mod_config.h's own removal comment and known_issues.md
// issues #92/#105 for the full trail. `g_real_Direct3DCreate9On12`/
// `Direct3DCreate9On12_t` and friends stay resolved/declared above -- still
// needed for this proxy's own transparent FORWARD_STUB passthrough of that
// real export to OTHER callers, just no longer invoked by this project itself.
#if defined(_M_X64) || defined(_WIN64)
extern void InitRenderDocX64(); // renderdoc_capture_x64.cpp -- must run before the
                                 // real Direct3DCreate9 call below creates DXVK's
                                 // own VkInstance; see that file's own header
                                 // comment for the full timing rationale.
#endif

#if defined(_M_X64) || defined(_WIN64)
// ---- Loader interface (2026-12-08) -------------------------------------------------------------------------------
// Called by the loader (d3d9.dll, loader/src/loader_main.cpp). MW3NCP_On* are generic plugin events the loader raises
// on every plugin that exports them; NcpCore_* are specific to this core mod. Bump kNcpCoreInterfaceVersion when a
// signature here changes -- the loader refuses a core whose version it doesn't know, since an updated core can run
// one launch under the previous loader (see the loader's staged-update comment).
constexpr int kNcpCoreInterfaceVersion = 1;

extern "C" __declspec(dllexport) int NcpCore_InterfaceVersion()
{
    return kNcpCoreInterfaceVersion;
}

// The real d3d9 module the loader should forward every export to: DXVK when GraphicsApi=Vulkan is allowed (SP), else
// the system d3d9.dll. Called once, from the loader's DllMain, right after this DLL loads. nullptr = failed.
extern "C" __declspec(dllexport) HMODULE NcpCore_LoadRealD3D9()
{
    if (!g_realD3D9 && !LoadRealD3D9()) return nullptr;
    return g_realD3D9;
}

extern "C" __declspec(dllexport) const char* NcpCore_GetVersion()
{
    return kModVersionString;
}

extern "C" __declspec(dllexport) void NcpCore_Log(const char* msg)
{
    if (msg) Log(msg);
}

// Before the real Direct3DCreate9 runs (RenderDoc must attach before DXVK creates its VkInstance).
extern "C" __declspec(dllexport) void MW3NCP_OnBeforeDirect3DCreate9()
{
    Log("Direct3DCreate9 called");
    // 2026-09-26 REAL GAP FIX: this used to run unconditionally, meaning RenderDoc's own
    // Vulkan capture layer attached in-process for the WHOLE session the instant a player
    // had RenderDoc installed for any reason, whether F11 was ever pressed or not -- see
    // mod_config.h's own gpuCaptureEnabled comment for the full rationale. Now opt-in.
    if (g_modConfig.gpuCaptureEnabled) {
        InitRenderDocX64();
    }
}

// After the real Direct3DCreate9 returned a non-null IDirect3D9 (also raised for Direct3DCreate9Ex with isEx=1).
extern "C" __declspec(dllexport) void MW3NCP_OnDirect3DCreate9(void* d3d9, int isEx)
{
    if (!d3d9 || isEx) return; // MW3 only ever uses plain Direct3DCreate9; the Ex interface has a different vtable
    HookD3D9CreateDevice(d3d9);
}
#else
extern "C" __declspec(dllexport) IDirect3D9* WINAPI Direct3DCreate9(UINT SDKVersion)
{
    Log("Direct3DCreate9 called");
    if (!g_real_Direct3DCreate9) return nullptr;
    IDirect3D9* real = g_real_Direct3DCreate9(SDKVersion);
    if (real) {
        HookD3D9CreateDevice(real);
    }
    return real;
}
#endif

// ---- Pure tail-jump forwards for every other real d3d9.dll export ----------------
// __declspec(naked) is valid for x86 (this project always targets Win32 — see
// CLAUDE.md, both game binaries are confirmed x86). A bare `jmp` through the
// resolved pointer preserves the original caller's stack exactly as pushed, so the
// real function's own `ret N` returns directly to the ORIGINAL caller — this works
// regardless of the real export's exact argument count/calling convention, so we
// don't need to know or replicate their signatures.
// KNOWN, ACCEPTED LIMITATION (2026-07-17 pre-release review): no null-check on
// g_real_##name before the jmp -- if the real system d3d9.dll were ever missing one
// of these obscure exports (ResolveRealExports logs a warning but treats it as
// non-fatal, since MW3 2011 is not expected to call these directly) AND the game
// somehow called it anyway, this jumps through a null pointer and crashes. Not fixed
// because there isn't a clean way to: these are deliberately UNKNOWN-ARITY stdcall/
// cdecl exports (the entire point of the tail-jump approach is not needing to know
// each one's real signature) -- a "graceful" fallback can't safely `ret` without
// knowing how many bytes of the caller's stack to clean up, so a naive null-check
// would either need to know each function's real signature anyway (defeating the
// purpose) or risk corrupting the caller's stack on return, which is worse than the
// crash it would be guarding against. Real-world risk is low: these are all standard
// exports present on essentially any genuine Windows d3d9.dll. Direct3DCreate9 itself
// (the one export MW3 unconditionally needs) IS correctly guarded -- ResolveRealExports
// returns false and DllMain aborts entirely if that specific one is missing.
// x64 note (2026-09-03, issue #111): __declspec(naked) and inline __asm are both
// unsupported by MSVC's x64 compiler at all (hard compiler limitations -- not
// something to work around with a different macro, MSVC simply refuses both on this
// target). The x64 build gets the exact same tail-jump stubs from a real MASM file
// instead -- see forward_stubs_x64.asm (wired into the x64-only ItemGroup in
// proxy_d3d9.vcxproj), which references these same g_real_<name> globals via EXTERN.
// Keep this macro Win32-only rather than trying to make it portable; the two
// implementations are deliberately separate files, not a shared abstraction.
#if !defined(_M_X64) && !defined(_WIN64)
#define FORWARD_STUB(name) \
    extern "C" __declspec(dllexport) __declspec(naked) void WINAPI name() \
    { \
        __asm { jmp dword ptr [g_real_##name] } \
    }

FORWARD_STUB(D3DPERF_BeginEvent)
FORWARD_STUB(D3DPERF_EndEvent)
FORWARD_STUB(D3DPERF_GetStatus)
FORWARD_STUB(D3DPERF_QueryRepeatFrame)
FORWARD_STUB(D3DPERF_SetMarker)
FORWARD_STUB(D3DPERF_SetOptions)
FORWARD_STUB(D3DPERF_SetRegion)
FORWARD_STUB(DebugSetLevel)
FORWARD_STUB(DebugSetMute)
FORWARD_STUB(Direct3D9EnableMaximizedWindowedModeShim)
FORWARD_STUB(Direct3DCreate9Ex)
FORWARD_STUB(Direct3DCreate9On12)
FORWARD_STUB(Direct3DCreate9On12Ex)
FORWARD_STUB(Direct3DShaderValidatorCreate9)
FORWARD_STUB(PSGPError)
FORWARD_STUB(PSGPSampleTexture)

#undef FORWARD_STUB
#endif // !_M_X64 && !_WIN64

// Factored out (v0.0.3-x64) so DllMain's own real call site below and QueueMultiplayerModalPreview
// (the [Overlay] TestShowAllModals testing aid, called from d3d9_hook.cpp) show byte-identical
// text instead of risking two copies drifting apart. See DllMain's own call site for the full
// history/rationale comment on this text.
constexpr const char* kMultiplayerModalText =
    "\x03" "Multiplayer\n\n"
#if defined(_M_X64) || defined(_WIN64)
    // Only menu navigation is installed under iw5mp.exe (known_issues_x64.md issues #41 and #42).
    "\x01" "\xE2\x9A\xA0 On a controller only the menus work here for now. Moving, aiming and everything else in a "
    "match still needs keyboard and mouse.\n\n"
    "\x02" "\xE2\x9C\x94 The netcode security fixes protect this mode too.\n\n"
    "\x02" "\xE2\x9C\x94 Vulkan, render scale and the performance fixes work here.\n\n"
    "\x02" "\xE2\x9C\x94 Emotes, live events and DLSS are for Campaign, Special Ops and Survival.\n\n"
#else
    "\x01" "\xE2\x9A\xA0 No gameplay functionality yet -- controller input and "
    "menu navigation are not supported in Multiplayer. Use keyboard/mouse.\n\n"
#endif
    // Same wording as MW3NCP_VAC_RISK_NOTICE in d3d9_hook.cpp; keep the two in step.
    "\x01" "\xE2\x9A\xA0 Online play is subject to VAC. No user of this mod has ever "
    "reported a ban, but the risk exists: by using this mod you accept and "
    "acknowledge it.\n\n"
    "A / Enter / Click to continue:";

// UNSECURED MODE (2026-12-11): [Plugins] Enabled=1 lets third-party plugin DLLs run with full access to the game
// process and to this mod. Shown on every launch, in both executables, until dismissed. The watermark carries
// " - UNSECURED MODE" too (mod_config.cpp). The bundled netcode security plugin is not part of this: it loads either
// way and is first-party.
constexpr const char* kUnsecuredModeModalText =
    "\x03" "UNSECURED MODE\n\n"
    "\x01" "\xE2\x9A\xA0 Plugins from others are switched on. Every DLL in the plugins folder runs with full access to the "
    "game and to this mod. We do not check or support them. A plugin can read and change the game's memory, send input "
    "and see your settings.\n\n"
    "\x01" "\xE2\x9A\xA0 A plugin that touches the game's memory can put your Steam account at risk of a VAC ban, online or "
    "not. Only keep plugins you wrote yourself or trust completely.\n\n"
    "\x02" "\xE2\x9C\x94 NCP's own parts and signed add-ons do not need this. To switch it off: Options > NCP SETTINGS > "
    "General > Plugins from others, then restart the game.\n\n"
    "A / Enter / Click to continue:";

extern "C" void QueueUnsecuredModeModalPreview()
{
    ShowOverlayMessageUntilDismissed(kUnsecuredModeModalText, OverlayAnimStyle::Plain);
}

// TESTING AID (v0.0.3-x64, [Overlay] TestShowAllModals) -- previews the real Multiplayer modal
// from an SP session, without needing to actually launch iw5mp.exe.
extern "C" void QueueMultiplayerModalPreview()
{
    ShowOverlayMessageUntilDismissed(kMultiplayerModalText, OverlayAnimStyle::Plain);
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID lpReserved)
{
    switch (reason) {
    case DLL_PROCESS_ATTACH: {
        g_mainThreadId = GetCurrentThreadId(); // see g_mainThreadId's own comment above
        DisableThreadLibraryCalls(hModule);
        LogInit();
        if (SecondCopy::IsSecond()) { // a guest on this PC: a save of its own, or nothing at all
            const char* why = "The second copy is for Campaign, Special Ops and Survival (iw5sp.exe) only.";
            if (DetectGameExecutable() != GameExecutable::SP || !SecondCopy::BeginGuest(&why)) {
                Log(why);
                if (g_log) fflush(g_log);
                MessageBoxA(nullptr, why, "MW32011NCP: second copy", MB_OK | MB_ICONINFORMATION | MB_SETFOREGROUND);
                TerminateProcess(GetCurrentProcess(), 1);
            }
        }
        LoadModConfig(); // task #14 -- must run before InstallAnalogInputHooks reads g_modConfig
        // As early as possible, before the native engine gets a real chance to read
        // players2/config.cfg itself -- see native_config_backup.h's own comment for
        // the real crash-loop incident (a truncated config.cfg from an earlier crash
        // kept getting read back in, every launch) this closes automatically going
        // forward.
        BackupOrRestoreNativeConfigCfg();
        LoadOverlayFonts(hModule); // 2026-07-31 follow-up -- self-contained Isotherm
            // Sans (swapped from Barlow Condensed 2026-08-24), embedded in this DLL
            // rather than depending on a system install; logs its own success/failure,
            // never fatal to DLL init either way
        // 2026-09-15 -- real groundwork for Multiplayer, see game_exe_detect.h for
        // the full rationale. iw5sp.exe and iw5mp.exe share this same deployed
        // d3d9.dll, but every signature-scanned hook below was found and verified
        // against iw5sp.exe ONLY (CLAUDE.md S10.8: separate binaries, no address/
        // signature carries over). Detected BEFORE any hook installation runs so
        // the gate below can refuse to install a single SP-targeted hook when this
        // DLL is running under a binary those hooks were never verified against --
        // live-reported: MP loaded this DLL fine (XInput polling/plugin loading are
        // exe-agnostic, hence "controller connected" showing even under iw5mp.exe)
        // but crashed navigating menus, consistent with a signature spuriously
        // matching unrelated bytes in iw5mp.exe's own, differently-compiled code.
        //
        // MOVED EARLIER, 2026-09-23: originally ran after LoadRealD3D9()/
        // ResolveRealExports() -- now runs before both so LoadRealD3D9() can itself
        // consult GetDetectedGameExecutable() (the real GraphicsApi=Vulkan SP-only
        // gate, see LoadRealD3D9()'s own comment below). Pure GetModuleFileNameA
        // query, no dependency on d3d9 being loaded yet -- safe to move earlier.
        const GameExecutable detectedExe = DetectGameExecutable();
        {
            char buf[128];
            sprintf_s(buf, "Detected game executable: %s", GameExecutableName(detectedExe));
            Log(buf);
        }

#if !defined(_M_X64) && !defined(_WIN64)
        if (!LoadRealD3D9()) return FALSE;
        if (!ResolveRealExports()) return FALSE;
#endif // x64: the loader calls NcpCore_LoadRealD3D9 right after this DllMain returns

        // 2026-09-15, live-caught regression: MH_Initialize() was previously only
        // ever called from inside InstallAnalogInputHooksX64()/InstallAnalogInputHooks()
        // (SP only, as of the same-day MP-gating change above) or later, inside
        // d3d9_hook.cpp's own hooks (which don't run until Direct3DCreate9 is
        // called). Under iw5mp.exe, neither had run yet by the time LoadPlugins()
        // below loads the netcode-security plugin and it tries its own
        // MH_CreateHook calls -- a real, live-observed failure ("MH_CreateHook = 2",
        // MH_ERROR_NOT_INITIALIZED), confirmed via a real MP TDM session's own
        // proxy_d3d9.log: every one of that plugin's signatures resolved correctly,
        // but all three findings' hooks silently failed to install, meaning the
        // security fixes were NOT actually protecting that entire session despite
        // loading, initializing, and logging success up to that exact point.
        // Fixed at the root: MH_Initialize() is idempotent (every other call site
        // already relies on this -- see d3d9_hook.cpp's own comments) and now runs
        // here unconditionally, before ANY hook-installing code path (this SP/MP
        // branch, and LoadPlugins() below) can possibly run first.
        MH_Initialize();

        ExtractTextureCacheBuilderIfNeededX64(); // 2026-10-01 -- unconditional,
            // SP/MP-agnostic (just a file write, no engine interaction at all).
            // See that function's own header comment.

        if (detectedExe == GameExecutable::SP) {
            Log("proxy_d3d9 init OK — analog movement/look hooks installing.");
#if defined(_M_X64) || defined(_WIN64)
            LevelBuild::StartAuto(); // levels that installed add-ons bring a recipe for
            InstallAnalogInputHooksX64(); // 2026-09-03 x64 migration -- see
                // analog_input_hooks_x64.cpp. Currently a single diagnostic hook only
                // (issue #1, known_issues_x64.md) -- real gameplay hooks land here
                // incrementally as they're built, matching x86's own original pace.
            InstallWaitCoalescingHooksX64(); // 2026-09-16, see wait_coalescing_x64.cpp
                // -- signatures only ever verified against iw5sp.exe's own binary,
                // same SP-only gating as every other x64 hook here.
            InstallBinkSkipFixX64(); // before the first video plays
            RaiseZonePoolForModZonesX64(); // 2026-12-26, see iwd_read_cache_x64.cpp -- before Com_Init reserves the pool
            InstallIwdReadCacheHooksX64(); // 2026-09-16, see iwd_read_cache_x64.cpp --
                // same signature-verified-against-iw5sp.exe-only gating.
            InstallFindOrLoadAssetImageDiagHookX64(); // 2026-09-28, groundwork for the
                // runtime texture-upscale-cache feature (re_notes/x64_migration/
                // texture_upscale_cache_research.md) -- read-only, confirms x86's
                // FindOrLoadAsset x64 twin (FUN_1400a5a20) and the assetType==0xa
                // ("image") correlation live before any real upscale/cache logic is
                // built on that static-RE-only finding.
            InstallImageFileLoadDiagHookX64(); // 2026-09-28, same feature -- confirms
                // FUN_1401bae80's real name-pointer offset (param_1+0x20) live. Found
                // by tracing real callers back from the already-hooked CreateTexture
                // device call (see texture_upscale_cache_research.md's "LIVE-TESTED
                // SAME DAY" round) after FindOrLoadAsset alone was shown not to see
                // real in-level gameplay texture content.
            InstallLooseFileOpenDiagHookX64(); // 2026-09-28, empirical test of whether
                // a loose file override works for this feature -- see
                // texture_upscale_cache_research.md's "File-read callback traced" round.
            InstallImageScratchPoolWideningHookX64(); // 2026-09-29, real fix for the
                // native 26MB loose-image-scratch pool -- see its own comment
                // (analog_input_hooks_x64.cpp). Installed unconditionally (SP-only,
                // matching the rest of this feature's hooks) -- this is a real engine
                // limit that can bite even without the upscale-cache feature enabled,
                // if a player drops a large custom_assets override in.
            InstallReadBytesSubstitutionHookX64(); // 2026-09-28, the real substitution
                // mechanism's second hook -- see Hook_ImageFileLoadX64/
                // Hook_ReadBytesSubstitutionX64's own comments (analog_input_hooks_x64.cpp).
            ResolveAssetPoolGlobalsX64_Exported(); // 2026-09-29, level-load asset-pool
                // enumeration groundwork -- resolves the shared native asset table so
                // overlay_hud.cpp's own map-change detection can dump real stats from it.
            ResolveImageLoadTriggerX64_Exported(); // 2026-09-29, proactive level-load
                // texture preload -- resolves the real force-load trigger function.
                // Inert unless [Video] ProactiveLevelTexturePreload=1 (default OFF).
            InstallPendingImagePassHookX64(); // 2026-12-08, issue #25: heap-list
                // replacement for the zone-load image pass (its stack array holds
                // only 4449) plus the image-decode lock. Needs the trigger resolved
                // first (consistency check). Inert unless the pump or the pool
                // expansion is on.
            InstallEngineErrorLogX64();
            FixEngineSkinX64(); // before anybody is drawn: nothing runs this code yet
            RaiseEngineLimitsX64(); // before the renderer makes its buffers
            InstallMaterialPoolDiagHookX64();
            InstallImagePoolExpandHookX64(); // 2026-09-29, real 4448-image pool
                // expansion (replaces the removed ImagePoolOverflowFallback --
                // see known_issues_x64.md issue #13). Always installs; actual
                // expansion inert unless [Experimental] ImagePoolRealExpansion=1
                // (default OFF).
            InstallZoneIndexRaceFixX64(); // 2026-09-30, real fix for the confirmed
                // native data race on _DAT_140c7573c (the database/zone-streaming
                // thread's own unsynchronized zone-index writes racing the main
                // thread's asset-registration reads of the same global) -- see that
                // function's own header comment (analog_input_hooks_x64.cpp) for the
                // full decompiled evidence trail. Always installs, unconditional --
                // this fixes genuine native engine behavior present for every asset
                // type, not something gated behind an experimental toggle.
            InstallSuppressImproperQuitCheckX64(); // 2026-10-01, suppresses the real
                // native "did not exit properly, run in Safe Mode?" dialog (a CoD/IW-
                // engine feature since CoD4, not a Windows one) -- see that function's
                // own header comment (analog_input_hooks_x64.cpp) for the full
                // decompiled trail. Always installs, unconditional -- clicking Yes on
                // that dialog resets real settings via safemode.cfg, something this
                // project's own crash history this session made far more likely to
                // actually happen.
            TexturePrecacheOrchestrator::EnsurePrecacheStarted(); // revived 2026-12-10: fetches the textures
                // on the list that the level does not own, straight from main\*.iwd, paced (below-normal thread,
                // idle-priority tar, never during a level load, waits on the upscale backlog). It was disabled
                // 2026-10-01 while it ran Unlinker over zones, unthrottled, on top of a device recreation.
#else
            InstallAnalogInputHooks(); // task #5 -- see analog_input_hooks.cpp
#endif
        } else if (detectedExe == GameExecutable::MP) {
            Log("proxy_d3d9: iw5mp.exe detected — most gameplay hooks NOT installed yet "
                "(MP controller-pipeline port in progress, mp_port_plan.md). "
                "XInput polling and other exe-agnostic features still run normally.");
#if defined(_M_X64) || defined(_WIN64)
            // 2026-09-27, MP controller-pipeline port, step 4 (mp_port_plan.md) -- the
            // first real MP gameplay hook. Both real signatures it depends on
            // (GetTopmostActiveMenu, ForwardKeyToMenu) already match byte-for-byte in
            // iw5mp.exe with zero new work; only the UI-context anchor needed its own
            // disassembly-verified MP signature (see kUiContextAnchorSignatureMP's own
            // header comment, analog_input_hooks_x64.cpp). Exe-aware internally.
            InstallMenuNavigationHooksX64();
            // 2026-09-27, MP port, mp_port_plan.md step 2: both signatures already hit
            // identically in both exes with no SP-specific data dependency -- see each
            // function's own extern declaration comment above for the confirmation.
            InstallOcclusionLodScaleFixX64();
            InstallPauseBlurStepCapX64();
            InstallCrossExePerformanceHooksX64();
            // 2026-09-27, MP port, mp_port_plan.md step 3: both functions are now
            // exe-aware internally (real MP signatures found and verified via capstone
            // disassembly for backend/render Sleep(1) and the .iwd ReadFile call site --
            // see each new *SignatureMP constant's own header comment for the full
            // derivation). kRenderWait1Signature already hits identically in both exes;
            // kWorkerWaitSignature is ambiguous under MP (5 hits vs. SP's 2) and simply
            // fails to resolve there for now, a safe, graceful, documented gap.
            InstallWaitCoalescingHooksX64();
            InstallIwdReadCacheHooksX64();
            InstallConsoleFontInitSkipHooksX64();
            InstallProjectionMatrixDiagHookX64();
            // 2026-09-27, MP port, mp_port_plan.md step 7: the first real MP GAMEPLAY
            // hooks (not menu-nav or a performance fix) -- Sprint/Hold Breath/CrouchProne
            // auto-stand, movement, look, and Fire/ADS/Reload. HELD BACK from v0.0.3-x64
            // by direct instruction: movement is still confirmed broken live (jittery/
            // stepping) after three real fix attempts (local-client gating, a per-tick
            // dedup, then a direct-set rewrite) -- none resolved it, meaning the actual
            // root cause is still unknown, not just unpolished. Shipping a known-broken
            // MP gameplay control is worse than not shipping it at all. The code stays in
            // the repo (mp_port_plan.md's own newest status update has the full, honest
            // trail of what was tried and why each attempt didn't hold) for the next
            // session to pick back up with real diagnostics instead of another guess --
            // just not installed/active for this release. Uncomment once movement is
            // actually confirmed fixed live, not just build-verified.
            // InstallMpAnchorAndSprintHooksX64();
#endif
#if defined(_M_X64) || defined(_WIN64)
            // 2026-09-23, direct instruction ("time to make the graphics enhancements
            // available on mp so we have a few feats for this release") -- the first
            // real MP-enabled visual-enhancement-suite feature. InternalRenderScalePercent
            // is the one confirmed safe to enable here: its own signature was
            // independently re-verified against iw5mp.exe this session (1 clean match,
            // PatternScanMP.java) and its hook body has no dependency on any other
            // SP-only-resolved global, unlike motion blur/FSR (whose required in-level
            // safety-gate signature has ZERO matches under iw5mp.exe -- not safe to
            // enable yet, see known_issues_x64.md issue #4) or the forced-quality dvar
            // toggles (the x64 dvar write path they need, dvar_write_x64.cpp, is SP-only
            // until an MP main-thread drain point is traced -- known_issues_x64.md
            // issue #6). See
            // InstallRenderScaleHookX64()'s own header comment (analog_input_hooks_x64.cpp)
            // for the full scoping rationale.
            InstallRenderScaleHookX64();
#endif
            // 2026-09-15, direct instruction -- an on-screen warning through the same
            // notifier "controller connected" uses, not just a log line: a player
            // under iw5mp.exe has no other way to know why nothing responds when they
            // try to navigate a menu. ShowOverlayMessageUntilDismissed (not the
            // ordinary auto-expiring ShowOverlayMessage) so this can't be missed by
            // looking away for a few seconds, matches this project's own established
            // "real, safety-relevant warning" pattern (issue #92's ForceD3D9On12/
            // InternalRenderScalePercent vid_restart guard) -- draws as a centered,
            // blurred-panel modal (a genuinely different position from the ordinary
            // top-right toast) in warning-yellow text (overlay_hud.cpp's own
            // DrawWarningModal, updated the same day this call was added), and now
            // takes real priority: ShowOverlayMessage was changed the same day to
            // refuse to silently clobber an active dismiss-required warning like this
            // one (previously a routine toast racing this warning, e.g. the real
            // "MW32011NCP Started" toast d3d9_hook.cpp fires slightly later at
            // device-create time, would have silently replaced it).
            //
            // UPDATED 2026-09-16, direct instruction: the original text ("no
            // functionality working right now") stopped being accurate once the
            // security/ component's netcode-fix hooks (Findings 2/3/4) were
            // confirmed live-installing and firing under iw5mp.exe too (see
            // CLAUDE.md's 2026-09-15 "real groundwork for Multiplayer"/"two real
            // MP-specific regressions" entries -- the MH_Initialize() fix
            // specifically closed the gap where those hooks silently failed to
            // install here) -- gameplay hooks still aren't installed (this
            // whole branch), but the security protections genuinely are active,
            // so the message needs to say so rather than imply nothing runs at
            // all. Swaps in place again, no new code path, once MP gets real
            // partial gameplay functionality -- update ONLY the string literal
            // below when that day comes (per direct instruction, keep the
            // literal warning emoji out -- this pipeline renders text via GDI
            // DrawTextA against this project's own embedded non-emoji font,
            // which cannot reliably render a true Unicode glyph like U+26A0;
            // "[!]" is the reliable equivalent this exact text path is
            // guaranteed to render): SUPERSEDED 2026-09-22 by the welcome
            // modal's own colour-marker/leading-symbol markup (see
            // ShowWelcomeModalIfNewVersion, d3d9_hook.cpp), which successfully
            // renders both U+26A0 (warning) and U+2714 (check) via a dedicated
            // symbol font -- that "[!]" fallback note is now stale.
            //
            // 2026-09-23 -- restyled to match the SP-side welcome modal's own
            // format exactly: a heading marker (\x03), a warning-coloured
            // paragraph with the same real warning glyph for what's NOT there,
            // a positive-coloured paragraph with the same real checkmark for
            // what IS active, and the same "Enter / Space / Click to
            // continue:" close every dismiss-required modal in this project
            // now ends with, instead of one flat, uncoloured line.
            //
            // 2026-09-27 (v0.0.3-x64 release pass) -- x64 wording updated to what MP
            // really has now: controller MENU navigation (InstallMenuNavigationHooksX64,
            // above) works, in-game controller movement/look/buttons still do not
            // (no MP gameplay input hooks yet, mp_port_plan.md), and the MP performance
            // fixes installed above (blur-step caps, render-view skips, console-font
            // skip, wait coalescing, .iwd read cache, memory-detection fix) run here
            // alongside InternalRenderScalePercent. The Win32 build installs none of the
            // MP hooks above, so it keeps the original wording.
            // FUTURE (once MP has real in-game controller support -- swap the warning
            // paragraph in kMultiplayerModalText above for a pre-alpha-bugs-expected one,
            // nothing else needs to change).
            ShowOverlayMessageUntilDismissed(kMultiplayerModalText, OverlayAnimStyle::Plain);
        } else {
            Log("proxy_d3d9: WARNING — could not identify the loading executable as "
                "iw5sp.exe or iw5mp.exe. Refusing to install any gameplay hooks as a "
                "fail-safe (same policy as an unrecognized MP binary — see "
                "game_exe_detect.h). If this is a genuine iw5sp.exe/iw5mp.exe install, "
                "please report this with the exact file name proxy_d3d9.log shows.");
        }
        if (g_modConfig.pluginsEnabled) {
            Log("proxy_d3d9: UNSECURED MODE -- [Plugins] Enabled=1, third-party plugins will be loaded (no vetting)");
            if (!SecondCopy::IsSmall()) ShowOverlayMessageUntilDismissed(kUnsecuredModeModalText, OverlayAnimStyle::Plain);
        }
#if !defined(_M_X64) && !defined(_WIN64)
        LoadPlugins(); // 2026-08-25 -- see plugin_loader.h; no-op unless
            // g_modConfig.pluginsEnabled, and must run AFTER InstallAnalogInputHooks
            // so the host's own MinHook instance is already initialized
#endif // x64: the loader hosts the plugin API and loads plugins (loader/src/plugin_host.cpp)
        break;
    }
    case DLL_PROCESS_DETACH:
        // 2026-12-07: on process termination (lpReserved != NULL) every other
        // thread is already gone, possibly while holding a lock, and DllMain must
        // not call FreeLibrary (UnloadPlugins) -- Microsoft's DllMain rules. The
        // OS reclaims everything anyway, so only flush the log. Full cleanup
        // stays for an explicit FreeLibrary of this DLL.
        if (lpReserved) {
            Log("[detach-diag] process terminating -- skipping cleanup, flushing log");
            if (g_log) fflush(g_log);
            // After this returns, the C runtime would destroy this DLL's static objects. The texture upscaler's library
            // (ncnn) closes its Vulkan device there, long after the driver's own threads are gone, and crashed inside the
            // driver on every quit (dump of 2026-12-27: vkDestroyDevice from the exit table). The game has already shut
            // itself down and saved by now, so end here.
            SecondCopy::EndGuest();
            TerminateProcess(GetCurrentProcess(), 0);
            break;
        }
#if !defined(_M_X64) && !defined(_WIN64)
        UnloadPlugins();
#endif
        UnloadOverlayFonts(); // release the private font resource before this DLL's
            // own memory (where the embedded font data lives) goes away
        // issue #96 diagnostic, 2026-08-26: lpReserved distinguishes real process
        // termination (non-NULL -- process is genuinely exiting, all other threads
        // already destroyed, per Microsoft's own DllMain documentation) from an
        // explicit FreeLibrary call unloading just THIS DLL while the process keeps
        // running (NULL). Two clean, isolated live tests have now shown neither
        // Com_Error nor ExitProcess ever fires before this detach -- this is the
        // single most decisive remaining check: if lpReserved is NULL here, the
        // whole "the game crashed" framing may be wrong -- something is unloading
        // this proxy DLL specifically (matching a vid_restart-style renderer
        // teardown, per known_issues.md issue #96), and whatever the user sees as
        // "the game exiting" afterward happens in code this DLL is no longer
        // present to observe or log.
        {
            char buf[128];
            sprintf_s(buf, "[detach-diag] lpReserved=%p (%s)", lpReserved,
                lpReserved ? "PROCESS TERMINATING" : "explicit FreeLibrary -- this DLL specifically unloaded, process may still be running");
            Log(buf);
        }
        Log("proxy_d3d9 detach");
        if (g_log) fclose(g_log);
        break;
    }
    return TRUE;
}
