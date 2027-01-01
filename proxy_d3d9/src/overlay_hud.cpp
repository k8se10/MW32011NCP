// overlay_hud.cpp — see overlay_hud.h for the full rationale.
//
// REWRITTEN 2026-07-31 (same day as the first version): the original GDI-on-backbuffer
// approach (surface->GetDC, draw via TextOut, ReleaseDC) confirmed EndScene fires
// correctly, but GetDC itself failed with D3DERR_INVALIDCALL -- the classic signature
// of a multisampled (anti-aliased) backbuffer, which GDI-on-surface fundamentally
// cannot write to at all. Replaced with a real textured quad drawn through the normal
// 3D pipeline instead: normal draw calls resolve into MSAA render targets correctly
// (that's what MSAA render targets are for), unlike a raw GDI surface DC. Text is
// still rendered via GDI, but into an offscreen system-memory bitmap (never touching
// the device), then uploaded into a small D3D9 texture and drawn as an alpha-blended,
// pre-transformed (screen-space) quad -- the standard technique for D3D9 overlays that
// need to work regardless of the game's own AA/MSAA settings.
//
// Deliberately NOT including <d3d9.h> (same reasoning as d3d9_hook.cpp/dllmain.cpp
// throughout this project): every vtable slot used here is accessed via a raw index.
// These are stable, well-documented COM vtable layouts for IDirect3DDevice9/
// IDirect3DTexture9/IDirect3DSurface9, unchanged since D3D9 shipped -- hardcoding them
// is not the same risk class CLAUDE.md §5's "no hardcoded addresses" rule targets
// (that rule is about THIS GAME BINARY's own internal layout shifting between
// updates, not a fixed public COM interface Microsoft has never changed). The
// EndScene/GetBackBuffer/IUnknown::Release indices below were already empirically
// confirmed correct by the first version's live test (a wrong index would have
// crashed or returned garbage, not the exact, meaningful D3DERR_INVALIDCALL that
// came back) -- the new indices added this pass (CreateTexture, GetSurfaceLevel,
// LockRect/UnlockRect, SetTexture, SetFVF, Set/GetRenderState, SetTextureStageState,
// DrawPrimitiveUP) are the same well-documented layout but not yet live-verified.
//
// EndScene was flagged as "untried" in re_notes/known_issues.md issue #37/#47
// (Present is confirmed dead, almost certainly Steam Overlay silently taking that
// vtable slot) -- live-confirmed alive this session, unlike Present.

#include <windows.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <wincodec.h>
#include <shlwapi.h>
#include "../third_party/minhook/include/MinHook.h"
#include "mod_config.h"
#include "overlay_hud.h"
#include "com_hook.h"
#include "level_build_x64.h"
#include "short_messages.h"
#include "engine_glyphs_x64.h"
extern "C" void LogMaterialPoolSummaryOnMapChangeX64(); // analog_input_hooks_x64.cpp (x64 only)
#include "controller_input.h"
#include "vanilla_settings_table.h"
#include "asset_capture.h"
#include "texture_viewport_capture.h" // 2026-09-29, InstallSetTextureHook -- see its own header comment.
#include "native_settings_x64.h"
#include "texture_upscale_worker.h" // 2026-09-29, GetProgressSnapshot -- see DrawTextureCacheStatusBar.
#include "texture_precache_orchestrator.h" // IsWorking, same place
#include "vram_diag.h"
#include "frame_benchmark.h"
#if defined(_M_X64) || defined(_WIN64)
#include "frame_pacing_x64.h"
extern "C" void RtSceneFrameTickX64(void* d3d9Device); // rt_scene_x64.cpp (2026-12-09)
#include "rt_debug_x64.h" // 2026-12-09, ray tracing debug view
void StreamlineFrameTick(); // streamline_integration_x64.cpp, 2026-09-24 -- real
    // per-frame slGetNewFrameToken() call, the next unstarted step after
    // slSetVulkanInfo. Called from Hook_EndScene below, the one confirmed
    // exactly-once-per-real-frame hook point this project already uses for
    // every other per-frame diagnostic. No-ops (returns immediately) until
    // Streamline has actually registered a device via slSetVulkanInfo.
void RunDlssEvaluateAndCompositeX64(void* device); // streamline_evaluate_x64.cpp,
    // 2026-09-27 -- REPLACES the separate TagStreamlineOutputColorX64/
    // TagStreamlineMotionVectorsX64/EvaluateStreamlineDlssX64 call sites that used
    // to live here (all three, plus the real final composite step, now run
    // together from TriggerMotionBlurFromEngineHook instead -- see this file's
    // own comment there, and streamline_evaluate_x64.cpp's top-of-file comment,
    // for why that earlier per-viewport boundary is required rather than
    // Hook_EndScene). Still tags this frame's own token before evaluating, still
    // runs before StreamlineFrameTick() advances that token for the NEXT frame --
    // just from an earlier real per-frame trigger than before.
void ResetDlssCompositeFrameGuardX64(); // streamline_evaluate_x64.cpp, 2026-09-27 --
    // per-real-frame guard reset, same shape/reason as g_motionBlurRanThisFrame's
    // own reset below (FUN_14018def0 can fire more than once per real frame).
void RunDlssMainMenuWarmupOnceX64(void* device); // streamline_evaluate_x64.cpp, 2026-09-27 --
    // direct user-requested Option #1 experiment: a real, one-shot DLSS evaluate
    // attempt at the main menu, before any gameplay gate applies -- see its own
    // header comment for the full rationale. Mutually exclusive with
    // RunDlssEvaluateAndCompositeX64 (menu-active vs. in-level), safe to call every
    // frame from the same trigger since it no-ops immediately after its own
    // one-shot latch trips.
extern "C" bool IsStreamlineInitializedX64(); // streamline_integration_x64.cpp,
    // 2026-09-26 -- the single correct "is it safe/meaningful to do real
    // Streamline-adjacent work right now" gate (false unless StreamlineEnabled,
    // GraphicsApi==Vulkan, SP, and slInit() itself all succeeded). Declared
    // extern "C" and at true global scope (MSVC, unlike clang, refuses a
    // linkage-specification declaration inside a function body -- a real
    // C2598 caught via this exact mistake before it shipped) to correctly
    // bind to its real definition's linkage rather than this file's own
    // anonymous namespace silently declaring a second, disconnected entity.
void CaptureObjectMotionSnapshotX64(); // streamline_object_motion_x64.cpp, 2026-09-24 --
    // real per-object (DObj) transform capture, groundwork for real per-object
    // motion vectors (research doc section 2.6). SP-only, self-gated inside.
    // Not yet wired into the actual motion-vectors D3D9 texture -- this is the
    // capture/diagnostic step only.
void EnsureObjectMotionGlobalsResolvedX64(); // streamline_object_motion_x64.cpp,
    // 2026-09-24 -- the one-time signature scan for the above, called at
    // device-creation time (see InstallEndSceneHook's call site) instead of
    // lazily from the render loop, per that file's own "huge fps cost" fix.
void InstallDepthStencilHookX64(void* realDevice); // streamline_resources_x64.cpp,
    // 2026-09-24 -- real resource-tagging groundwork: hooks SetDepthStencilSurface
    // to capture and log the real Vulkan image behind whatever depth-stencil
    // surface the game itself binds (DXVK's own ID3D9VkInteropTexture interop).
    // Read-only, zero behavior change to the real call. Installed once from
    // InstallEndSceneHook below, same "one device for this game's lifetime" guard
    // every other x64 hook installer in this file uses. REVISED same day: an
    // earlier version polled GetDepthStencilSurface from Hook_EndScene instead,
    // which is AFTER the depth-stencil surface is typically unbound (real
    // D3DERR_NOTFOUND every time, live-confirmed) -- hooking the real bind call
    // is the fix.
#endif
#include "vanilla_settings_sync.h"
#include "real_settings.h"
#include "staged_settings.h"
#include "../resource.h"
#include "options_blur_ps.h" // compiled ps_2_0 bytecode -- see that file's own header for the real HLSL source and how it was compiled
#include "fullscreen_passthrough_ps.h" // Phase A visual-suite foundation -- see that file's own header comment
#include "fsr_rcas_ps.h"
#include "smaa_edge_ps.h"
#include "smaa_weights_ps.h"
#include "smaa_blend_ps.h"
#include "smaa_area_tex.h"
#include "smaa_search_tex.h"
#include "motion_blur_ps.h" // Phase E visual-suite -- see that file's own header comment
#include "rt_gi_composite_ps.h" // ray-traced coloured bounce light, see re_notes/shaders/rt_gi_composite.hlsl
#include "dust_volume_ps.h"  // Dome's depth-aware wind-blown dust, see re_notes/shaders/dust_volume.hlsl
#include "dvar_write_x64.h"
#include "mw3ncp_plugin_api.h"
#if defined(_M_X64)
extern "C" void* FindDvarX64_Exported(const char* name); // analog_input_hooks_x64.cpp
#endif // MW3NCP_ColorOverrideFn -- see this file's own g_pluginTextGlyphColorOverride comment

#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shlwapi.lib")

extern void LogFromController(const char* msg);
extern DWORD GetMainThreadId(); // dllmain.cpp -- see g_mainThreadId's own comment for the real-thread-ID diagnostic this feeds
#if defined(_M_X64) || defined(_WIN64)
extern int GetAndResetRenderViewSequenceX64(int* outIndices, int maxCount); // analog_input_hooks_x64.cpp
extern void FormatAndResetRenderLoopDiagX64(char* out, size_t outSize); // render_loop_diag_x64.cpp, issue #4
extern int GetAndResetRenderViewTransitionCountX64(); // analog_input_hooks_x64.cpp -- real pass-VALUE
extern void GpuSyncMarkX64(const char* label); // gpu_timing_probe_x64.cpp -- real, GPU-inclusive frame timing
extern "C" float GetDvarFloatX64_Exported(const char* name); // analog_input_hooks_x64.cpp -- real, signature-
    // scanned dvar reader (see that function's own comment). Used here (2026-09-26) to log the real native
    // `cl_paused` dvar alongside the render-view diagnostic -- this project has never had a reliable "the game
extern "C" const char* GetDvarStringX64_Exported(const char* name); // analog_input_hooks_x64.cpp -- same
    // pattern, for the real `coop_mapName` string dvar (2026-09-26, direct instruction: "lets add the map
    // detection via the map string"), so a log spanning multiple maps can be split/correlated automatically
    // instead of relying on a human noting timestamps.
extern "C" void LogAssetPoolImageStatsX64_Exported(); // analog_input_hooks_x64.cpp -- 2026-09-29, level-load
    // asset-pool enumeration groundwork; dumps real populated/image-slot counts from the shared native
    // 42000-slot asset table on every real map change (see that function's own header comment).
extern "C" void QueueLevelImagePreloadX64_Exported(); // analog_input_hooks_x64.cpp -- 2026-09-29, the real
    // "hijack" step; queues every not-yet-loaded image this level's asset table references. No-op unless
    // [Video] ProactiveLevelTexturePreload=1 (default OFF -- see that function's own header comment).
extern "C" void PumpLevelImagePreloadX64_Exported(); // analog_input_hooks_x64.cpp -- drains a few queued
    // entries per frame, called unconditionally every frame (cheap early-out when disabled/empty).
extern "C" void PumpLevelImageNameResolveX64_Exported(); // analog_input_hooks_x64.cpp -- 2026-09-29,
    // name-driven fetch: resolves a few known basemap/carried-over names per frame via the real
    // FindOrLoadAsset, feeding the SAME trigger queue PumpLevelImagePreloadX64 drains. This is the
    // real fix for "the list is supposed to negate this by telling our mod what to pull" -- driven by
    // our own known-name list, not by walking the current level's own (possibly-not-yet-populated)
    // native asset table.
    // is genuinely at its own in-game pause menu" signal (the existing `menuActive`/`IsMenuActiveX64_Exported`
    // flags are a blanket "some menu/UI is active" bit that also fires for the main menu and loading screens,
    // per this issue's own already-documented correction), which repeatedly forced guessing pause-vs-live state
    // from unrelated diagnostics this session (see known_issues_x64.md issue #4's self-dump-investigation
    // round). `cl_paused` was deliberately NOT read on x64 back on 2026-09-16 because `FindDvarX64Raw` was still
    // an unconfirmed hardcoded address at the time -- it has since been converted to a real signature scan
    // (2026-09-23's "Full hardcoded-address audit"), so this read is now safe.
    // transition count, 2026-09-26, added after finding FUN_1401dfd80's own
    // same-pass dedup early-out means raw fire count (below) is an upper
    // bound on real activation cost, not a direct measurement of it.
    // -- real per-frame render-view-activation SEQUENCE (not just a count),
    // 2026-09-25. The plain-count version of this diagnostic already
    // CONFIRMED the "2-4x round trips per frame" hypothesis quantitatively
    // (317 samples: 19.1 fires/frame @100+fps vs 78.4 @0-19fps, ~4.1x) --
    // this identifies WHICH specific view indices account for the extra
    // fires during the slow stretches.
// Local copy of analog_input_hooks_x64.cpp's own ToGhidraAddressX64 -- that
// one has internal (anonymous-namespace) linkage in its own file (this
// project's own already-documented linkage trap, CLAUDE.md's "checking is
// far cheaper than digging" note -- checked via a real LNK2019 here rather
// than assumed callable), so this is a small, deliberate local duplicate
// instead of restructuring that file. Same real math: module base (resolved
// once, cached) plus the binary's own preferred image base, 0x140000000.
static uintptr_t ToGhidraAddressLocalX64(void* runtimeAddr)
{
    static const uintptr_t s_moduleBase = reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr));
    constexpr uintptr_t kPreferredImageBase = 0x140000000ULL;
    if (s_moduleBase == 0 || runtimeAddr == nullptr) return 0;
    return kPreferredImageBase + (reinterpret_cast<uintptr_t>(runtimeAddr) - s_moduleBase);
}
#endif
// Phase E (motion blur) -- real per-frame view-angle deltas, defined in
// analog_input_hooks.cpp (see that file's own comment on these two globals,
// right above InjectControllerLookAngles).
extern float g_motionBlurYawDeltaDeg;
extern float g_motionBlurPitchDeltaDeg;
extern "C" HWND GetGameWindow(); // defined in d3d9_hook.cpp
extern "C" bool GetLastMouseMoveClientPos(int& outX, int& outY); // defined in d3d9_hook.cpp
extern "C" bool IsLeftMouseButtonHeld(); // defined in d3d9_hook.cpp
extern "C" bool SwallowMouseClicksActive(); // defined in d3d9_hook.cpp -- a dev plugin (dev_plugins/glyph_editor) is editing right now
// Full-scope Options expansion (2026-08-06, issue #66) -- real keybind rebind
// capture, see d3d9_hook.cpp's own header comment on this block for the full design.
extern "C" void StartKeybindCapture(); // defined in d3d9_hook.cpp
extern "C" void CancelKeybindCapture(); // defined in d3d9_hook.cpp
extern "C" bool PollCapturedKeyName(char* outBuf, int outBufSize); // defined in d3d9_hook.cpp
extern "C" bool IsMenuActive_Exported(); // defined in analog_input_hooks.cpp -- BUG-001 follow-up
// Live-reported 2026-08-01: calling this from the WndProc/SetTimer tick (~60Hz,
// asynchronous relative to rendering) caused a visible flicker -- the menu-hint slot
// pool is consumed and reset once per RENDERED frame (EndScene), and on any frame
// where the independent 60Hz timer tick didn't happen to fire first, nothing was
// requested that frame, so it blinked off. Moved to be called from here, in
// Hook_EndScene, so it runs on the EXACT SAME per-frame cadence as the consumption
// that follows it -- same reason the native corner hints (Back/Friends, requested
// from Hook_DrawGlyphText, which always runs before this frame's own EndScene)
// never had this problem to begin with.
extern "C" void __cdecl InjectSyntheticBackHintIfNeeded(); // defined in analog_input_hooks.cpp
// Highlighted-item A-glyph investigation (2026-08-01) -- a per-frame ordinal counter
// (how many plain, no-color-span menu-item text draws have fired so far this frame)
// needs resetting once per real frame, same reasoning as every other per-frame
// accumulator in this file -- called from here so it's on the same cadence as
// everything else that resets at the top of a new frame.
extern "C" void __cdecl ResetMenuListItemOrdinalForFrame(); // defined in analog_input_hooks.cpp
// Real controller-glyph icon asset name for a raw PhysicalInput under the
// CURRENTLY configured GlyphStyle (Xbox360/XboxModern/PlayStation) -- issue #66
// follow-up (2026-08-05, live-reported: "the lack of actual button glyphs is" the
// problem with the custom Options screen). Wraps a function with internal linkage
// (analog_input_hooks.cpp's own GlyphAssetName, TU-local); this is the exported form.
extern "C" const char* GetControllerGlyphAssetName(PhysicalInput input, GlyphStyle style); // defined in analog_input_hooks.cpp
// Real per-preset stick-axis routing source (Left/Right physical stick), for the
// Stick Layout drill-down screen's controller diagram (2026-08-05 restyle) -- wraps
// RouteStickAxes, which has internal linkage (analog_input_hooks.cpp's own anonymous
// namespace).
extern "C" void GetStickLayoutAxisSources(StickLayout layout, bool& moveXFromRight, bool& moveYFromRight,
                                            bool& lookXFromRight, bool& lookYFromRight); // defined in analog_input_hooks.cpp

// x64 visual-enhancement-suite gates (2026-09-12), defined in analog_input_hooks_x64.cpp
// -- see that file's own "Visual-enhancement suite x64 gating" section for the full
// discovery trail (InternalRenderScalePercent's FUN_1401bd1d0, clcState, and the
// in-level time-delta flag). Each returns false when its own signature hasn't
// resolved, matching this project's own fail-closed gating convention -- the callers
// below (RunFullScreenPostProcessIfEnabled/RunPreOverlayMotionBlurPassIfEnabled)
// treat a false return the same way they treat an unresolved x86 address: don't run
// the pass. Only ever called from the `#if defined(_M_X64) || defined(_WIN64)`
// branches below -- on Win32 these symbols don't exist (analog_input_hooks_x64.cpp
// isn't compiled into that configuration), so declaring them unconditionally here
// would be a link error on Win32 if anything outside those branches ever called them;
// nothing does.
#if defined(_M_X64) || defined(_WIN64)
extern "C" bool IsMenuActiveX64_Exported();
extern "C" bool TryGetClcStateX64(int* outValue);
extern "C" bool TryGetInLevelFlagX64(int* outValue);
extern "C" void GetMotionBlurDeltasX64(float* outYawDeg, float* outPitchDeg);
extern "C" void* RtGetDustExposureTextureX64(void* d3d9Device, float* origin3, float* invExtent3, float windX, float windY); // rt_scene_x64.cpp
extern "C" void InstallViewmodelHookX64();                             // viewmodel_mask_x64.cpp (2026-12-13)
extern "C" void RtReleaseViewmodelResourcesX64();
extern "C" void NcpPluginRaiseDeviceResetX64(void* device); // core_plugin_api_x64.cpp
extern "C" void NcpPluginRaiseScenePassX64(void* device, bool menuOpen);   // core_plugin_api_x64.cpp
extern "C" void MapDataFrameTickX64();                       // map_data_x64.cpp
extern "C" void PollDeviceRecoveryX64(void* device);                  // device_recovery_x64.cpp (2026-12-13)
extern "C" void InstallRtSunShadowHooksX64(void* realDevice);    // rt_sunshadow_x64.cpp (2026-12-12)
extern "C" void InstallRtDiagX64(void* realDevice);          // rt_diag_x64.cpp (dev-only, needs dump_shaders.txt)
extern "C" void RtDiagOnFrameEndX64();                       // rt_diag_x64.cpp
extern "C" bool GetDustSceneCameraX64(RtCameraX64* out);   // rt_ao_x64.cpp: main scene camera from this frame's SSAO pass
extern "C" void* RtGetGiTextureX64();
extern "C" void RtGetGiTextureSizeX64(int* w, int* h);                // rt_ao_x64.cpp: size of that texture
                        // rt_ao_x64.cpp: the coloured GI texture (null when off or stale)
extern "C" void* AcquireEngineFloatZTextureX64();           // rt_ao_x64.cpp: engine linear depth as a texture (AddRef'd)
// Custom mouse cursor overlay (2026-09-13 port), defined in analog_input_hooks_x64.cpp
// -- see that file's own "Custom mouse cursor overlay" section for the full discovery
// trail. Fails closed (false, outputs untouched) when either signature hasn't
// resolved -- DrawCustomCursorIfNeeded below treats that the same as x86's own
// __except handler: skip drawing rather than guess.
extern "C" bool TryGetCursorGateX64(int* outVisFlag, int* outUiState);
// Real x64 menu-stack-depth primitive (analog_input_hooks_x64.cpp, ported 2026-09-12
// alongside TryGetRealFocusedGroupAndIndexX64 -- already-exported, already used by
// analog_input_hooks.cpp's own TryGetStableFocusedGroupAndIndex x64 branch). See
// DrawCustomCursorIfNeeded's 2026-09-14 comment (main-menu cursor fix) for why this
// is now ALSO consulted here, alongside IsMenuActiveX64_Exported.
extern "C" int GetMenuStackDepthX64_Exported();
#endif

// Plugin text/glyph color override (2026-08-25, see mw3ncp_plugin_api.h and
// PLUGIN_API.md) -- a plain global at FILE scope (not inside the anonymous
// namespace below) so DrawGenericTexturedQuad (which IS inside it) can see it via
// ordinary enclosing-scope lookup, while SetPluginTextGlyphColorOverride below (the
// plugin-loader-facing setter, needs real external linkage) can still reach it too.
// nullptr = no override, the default -- every existing text/glyph draw is completely
// unaffected by this feature existing until a plugin actually registers one.
MW3NCP_ColorOverrideFn g_pluginTextGlyphColorOverride = nullptr;

// Called by plugin_loader.cpp's own MW3NCP_PluginAPI::SetTextGlyphColorOverride
// implementation -- see that file for the plugin-facing side of this contract.
extern "C" void SetPluginTextGlyphColorOverride(MW3NCP_ColorOverrideFn callback)
{
    g_pluginTextGlyphColorOverride = callback;
}

namespace {

// ---- Vtable indices (stable D3D9 COM layout, see file header comment) -------------
constexpr int kEndSceneVtableIndex = 42;          // IDirect3DDevice9::EndScene
constexpr int kResetVtableIndex = 16;             // IDirect3DDevice9::Reset
constexpr int kGetAvailableTextureMemoryVtableIndex = 4; // IDirect3DDevice9::GetAvailableTextureMemory --
    // 2026-09-23, real driver-reported VRAM headroom (bytes, rounded to the nearest MB per
    // MSDN), distinct from dllmain.cpp's own ResourceLogThreadProc resource-diag (which is
    // CPU-side process commit via K32GetProcessMemoryInfo, not GPU memory at all -- see
    // known_issues_x64.md issue #4's newest round for why this distinction matters).
constexpr int kCreateTextureVtableIndex = 23;     // IDirect3DDevice9::CreateTexture
constexpr int kSetTextureVtableIndex = 65;        // IDirect3DDevice9::SetTexture
constexpr int kSetFVFVtableIndex = 89;            // IDirect3DDevice9::SetFVF
constexpr int kGetFVFVtableIndex = 90;            // IDirect3DDevice9::GetFVF
constexpr int kSetRenderStateVtableIndex = 57;    // IDirect3DDevice9::SetRenderState
constexpr int kGetRenderStateVtableIndex = 58;    // IDirect3DDevice9::GetRenderState
constexpr int kSetTextureStageStateVtableIndex = 67; // IDirect3DDevice9::SetTextureStageState
constexpr int kSetViewportVtableIndex = 47;       // IDirect3DDevice9::SetViewport
constexpr int kGetViewportVtableIndex = 48;       // IDirect3DDevice9::GetViewport
constexpr int kGetTextureVtableIndex = 64;        // IDirect3DDevice9::GetTexture (immediately
    // before SetTexture=65 above, standard vtable ordering)
constexpr int kDrawPrimitiveUPVtableIndex = 83;   // IDirect3DDevice9::DrawPrimitiveUP
constexpr int kSetVertexShaderVtableIndex = 92;   // IDirect3DDevice9::SetVertexShader
constexpr int kGetVertexShaderVtableIndex = 93;   // IDirect3DDevice9::GetVertexShader
constexpr int kSetStreamSourceVtableIndex = 100;  // IDirect3DDevice9::SetStreamSource (issue #100 fix,
    // 2026-08-28 -- see DrawFullScreenPass's own header comment for why this matters)
constexpr int kGetStreamSourceVtableIndex = 101;  // IDirect3DDevice9::GetStreamSource
constexpr int kSetPixelShaderVtableIndex = 107;   // IDirect3DDevice9::SetPixelShader
constexpr int kGetPixelShaderVtableIndex = 108;   // IDirect3DDevice9::GetPixelShader
constexpr int kGetSurfaceLevelVtableIndex = 18;   // IDirect3DTexture9::GetSurfaceLevel
constexpr int kSurfaceGetDescVtableIndex = 12;    // IDirect3DSurface9::GetDesc (immediately
    // before LockRect/UnlockRect below in the real, already-confirmed-correct vtable
    // ordering -- IDirect3DResource9's own 11 methods (0-10) precede GetContainer=11)
constexpr int kSurfaceLockRectVtableIndex = 13;   // IDirect3DSurface9::LockRect
constexpr int kSurfaceUnlockRectVtableIndex = 14; // IDirect3DSurface9::UnlockRect
constexpr int kSurfaceReleaseVtableIndex = 2;     // IUnknown::Release
// 2026-08-05, issue #66 follow-up (live-reported: "add a background blur to the
// menus right side ... where the extra stuff shows up") -- confirmed against this
// file's own already-verified indices above (16/23/42/48/57/58/65/67/83/89/92/93/
// 107/108 all match the standard IDirect3DDevice9 vtable ordering), not guessed.
constexpr int kGetRenderTargetVtableIndex = 38;   // IDirect3DDevice9::GetRenderTarget
constexpr int kStretchRectVtableIndex = 34;       // IDirect3DDevice9::StretchRect
constexpr int kGetSamplerStateVtableIndex = 68;   // IDirect3DDevice9::GetSamplerState
constexpr int kSetSamplerStateVtableIndex = 69;   // IDirect3DDevice9::SetSamplerState
constexpr int kCreatePixelShaderVtableIndex = 106;      // IDirect3DDevice9::CreatePixelShader
constexpr int kSetPixelShaderConstantFVtableIndex = 109; // IDirect3DDevice9::SetPixelShaderConstantF
constexpr int kGetPixelShaderConstantFVtableIndex = 110; // IDirect3DDevice9::GetPixelShaderConstantF
constexpr int kGetDeviceCapsVtableIndex = 7;      // IDirect3DDevice9::GetDeviceCaps (after
    // TestCooperativeLevel=3/GetAvailableTextureMem=4/EvictManagedResources=5/
    // GetDirect3D=6, standard vtable ordering)

// ---- D3D9 public enum/flag values (fixed COM contract, not this game's own layout) -
constexpr DWORD kD3DFMT_A8R8G8B8 = 21;
constexpr DWORD kD3DPOOL_MANAGED = 1;
constexpr DWORD kD3DFVF_XYZRHW = 0x4;
constexpr DWORD kD3DFVF_DIFFUSE = 0x40;
constexpr DWORD kD3DFVF_TEX1 = 0x100;
constexpr DWORD kFVF = kD3DFVF_XYZRHW | kD3DFVF_DIFFUSE | kD3DFVF_TEX1;
constexpr DWORD kD3DRS_ZENABLE = 7;
constexpr DWORD kD3DRS_CULLMODE = 22;
constexpr DWORD kD3DRS_LIGHTING = 137;
constexpr DWORD kD3DRS_ALPHABLENDENABLE = 27;
constexpr DWORD kD3DRS_FOGENABLE = 28; // 2026-09-23, DrawFullScreenPass's own real fog-disable fix
constexpr DWORD kD3DRS_SRCBLEND = 19;
constexpr DWORD kD3DRS_DESTBLEND = 20;
constexpr DWORD kD3DBLEND_ONE = 2;
constexpr DWORD kD3DBLEND_SRCALPHA = 5;
constexpr DWORD kD3DBLEND_INVSRCALPHA = 6;
constexpr DWORD kD3DCULL_NONE = 1;
constexpr DWORD kD3DZB_FALSE = 0;
constexpr DWORD kD3DTSS_COLOROP = 1;
constexpr DWORD kD3DTSS_COLORARG1 = 2;
constexpr DWORD kD3DTSS_COLORARG2 = 3;
constexpr DWORD kD3DTSS_ALPHAOP = 4;
constexpr DWORD kD3DTSS_ALPHAARG1 = 5;
constexpr DWORD kD3DTSS_ALPHAARG2 = 6;
constexpr DWORD kD3DTOP_DISABLE = 1;
constexpr DWORD kD3DTOP_MODULATE = 4;
constexpr DWORD kD3DTA_DIFFUSE = 0;
constexpr DWORD kD3DTA_TEXTURE = 2;
constexpr DWORD kD3DPT_TRIANGLESTRIP = 5;
constexpr DWORD kD3DPOOL_DEFAULT = 0;
constexpr DWORD kD3DUSAGE_RENDERTARGET = 0x00000001;
// 2026-08-24: added for the glyph-icon jaggedness fix below (LoadGlyphIconTexture /
// DrawGenericTexturedQuad) -- both are standard, stable D3D9 SDK constants (D3DUSAGE_AUTOGENMIPMAP
// and the D3DSAMPLERSTATETYPE enum's MIPFILTER slot), not guessed vtable offsets, so safe to
// hardcode the same way kD3DUSAGE_RENDERTARGET/kD3DSAMP_MAGFILTER above already are.
constexpr DWORD kD3DUSAGE_AUTOGENMIPMAP = 0x00000400;
constexpr DWORD kD3DTEXF_NONE = 0;
constexpr DWORD kD3DTEXF_POINT = 1;
constexpr DWORD kD3DTEXF_LINEAR = 2;
constexpr DWORD kD3DSAMP_MAGFILTER = 5;
constexpr DWORD kD3DSAMP_MINFILTER = 6;
constexpr DWORD kD3DSAMP_MIPFILTER = 7;
constexpr DWORD kD3DSAMP_ADDRESSU = 1;
constexpr DWORD kD3DSAMP_ADDRESSV = 2;
constexpr DWORD kD3DTADDRESS_CLAMP = 3;
constexpr int kSetRenderTargetVtableIndex = 37; // IDirect3DDevice9::SetRenderTarget
constexpr int kClearVtableIndex = 43;           // IDirect3DDevice9::Clear
constexpr DWORD kD3DCLEAR_TARGET = 1;

typedef HRESULT(WINAPI* EndScene_t)(void* This);
typedef HRESULT(WINAPI* CreateTexture_t)(void* This, UINT Width, UINT Height, UINT Levels,
                                          DWORD Usage, DWORD Format, DWORD Pool,
                                          void** ppTexture, HANDLE* pSharedHandle);
typedef HRESULT(WINAPI* GetSurfaceLevel_t)(void* This, UINT Level, void** ppSurfaceLevel);
// Matches real D3DVIEWPORT9 layout exactly. Live-reported 2026-07-31: GetClientRect on
// the game's HWND is NOT reliable ground truth for "real screen pixels" -- this old
// engine's actual D3D9 backbuffer/render target can legitimately differ from the
// window's client area (render-resolution/supersampling settings, etc.), and our own
// quads (D3DFVF_XYZRHW, pre-transformed) draw directly into the REAL backbuffer's pixel
// space, not the window's. GetViewport reads that real space directly from the device
// itself -- the actual "edges of the screen" our own coordinate math needs to be
// proportional to, immune to any window/DPI-vs-backbuffer mismatch GetClientRect can't
// see.
struct D3DViewport9 { DWORD X, Y, Width, Height; float MinZ, MaxZ; };
typedef UINT(WINAPI* GetAvailableTextureMemory_t)(void* This); // real MSDN signature -- no
    // params beyond the implicit `this`, returns available VRAM in bytes rounded to nearest MB
typedef HRESULT(WINAPI* GetViewport_t)(void* This, D3DViewport9* pViewport);
typedef HRESULT(WINAPI* SetViewport_t)(void* This, const D3DViewport9* pViewport);
typedef HRESULT(WINAPI* GetTexture_t)(void* This, DWORD Stage, void** ppTexture);
struct LockedRect { INT Pitch; void* pBits; }; // matches real D3DLOCKED_RECT layout exactly
typedef HRESULT(WINAPI* SurfaceLockRect_t)(void* This, LockedRect* pLockedRect, const RECT* pRect, DWORD Flags);
typedef HRESULT(WINAPI* SurfaceUnlockRect_t)(void* This);
// Matches real D3DSURFACE_DESC layout exactly (Format/Type/Usage/Pool/MultiSampleType/
// MultiSampleQuality/Width/Height, all DWORD-sized fields, 32 bytes total) -- used by
// Phase A's DrawFullScreenPass to read the real, live backbuffer dimensions directly
// from the surface itself rather than a cached/assumed value.
struct SurfaceDesc { DWORD Format, Type, Usage, Pool, MultiSampleType, MultiSampleQuality, Width, Height; };
typedef HRESULT(WINAPI* SurfaceGetDesc_t)(void* This, SurfaceDesc* pDesc);
// Issue #100 fix (2026-08-28) -- see DrawFullScreenPass's own header comment.
// Matches the real IDirect3DDevice9::SetStreamSource/GetStreamSource signatures
// (pStreamData is an IDirect3DVertexBuffer9*, kept as void* like every other COM
// pointer in this file since d3d9.h is deliberately not included here).
typedef HRESULT(WINAPI* SetStreamSource_t)(void* This, UINT StreamNumber, void* pStreamData,
                                             UINT OffsetInBytes, UINT Stride);
typedef HRESULT(WINAPI* GetStreamSource_t)(void* This, UINT StreamNumber, void** ppStreamData,
                                             UINT* pOffsetInBytes, UINT* pStride);
// D3DVertexElement9/CreateVertexDeclaration_t/SetVertexDeclaration_t REMOVED
// 2026-08-28 -- a SetVertexDeclaration-based fix for issue #100 caused a
// real, repeatable crash. See DrawFullScreenPass's own header comment and
// known_issues.md issue #100 for the full story.

// Phase B, visual-suite plan -- local, minimal D3DCAPS9 declaration (same
// convention as dllmain.cpp's D3D9ON12_ARGS_LOCAL, avoids a full d3d9.h include)
// used ONLY to read PixelShaderVersion before trusting a ps_3_0 shader on the
// real device (fsr_rcas_ps.h needs ps_3_0 -- see that file's own header comment
// for why ps_2_0 doesn't fit). Every field up to and including PixelShaderVersion
// is declared by its real name/type, confirmed against the real d3d9caps.h field
// order (DeviceType through MaxVertexShaderConst are 51 consecutive 4-byte
// DWORD/UINT/float fields with no padding, verified via a direct fetch of the
// real header, not guessed) -- so this struct's layout is PROVABLY correct up to
// that point, not just "probably". `restOfRealStructPad` is deliberately
// oversized (real D3DCAPS9 is ~300 bytes total; this reserves 512 bytes after
// PixelShaderVersion) because the real GetDeviceCaps call writes the COMPLETE
// struct regardless of how much of it we declare -- undersizing this buffer would
// be a real stack overflow, not just a wrong read (the exact bug class already
// fixed once this session on Release(), see known_issues.md issue #93 -- this is
// the same "byte-layout must actually be provably correct, not assumed" standard
// applied preemptively here instead of found via a crash).
struct D3DCAPS9_MinimalLocal
{
    DWORD DeviceType;
    DWORD AdapterOrdinal;
    DWORD Caps;
    DWORD Caps2;
    DWORD Caps3;
    DWORD PresentationIntervals;
    DWORD CursorCaps;
    DWORD DevCaps;
    DWORD PrimitiveMiscCaps;
    DWORD RasterCaps;
    DWORD ZCmpCaps;
    DWORD SrcBlendCaps;
    DWORD DestBlendCaps;
    DWORD AlphaCmpCaps;
    DWORD ShadeCaps;
    DWORD TextureCaps;
    DWORD TextureFilterCaps;
    DWORD CubeTextureFilterCaps;
    DWORD VolumeTextureFilterCaps;
    DWORD TextureAddressCaps;
    DWORD VolumeTextureAddressCaps;
    DWORD LineCaps;
    DWORD MaxTextureWidth;
    DWORD MaxTextureHeight;
    DWORD MaxVolumeExtent;
    DWORD MaxTextureRepeat;
    DWORD MaxTextureAspectRatio;
    DWORD MaxAnisotropy;
    float MaxVertexW;
    float GuardBandLeft;
    float GuardBandTop;
    float GuardBandRight;
    float GuardBandBottom;
    float ExtentsAdjust;
    DWORD StencilCaps;
    DWORD FVFCaps;
    DWORD TextureOpCaps;
    DWORD MaxTextureBlendStages;
    DWORD MaxSimultaneousTextures;
    DWORD VertexProcessingCaps;
    DWORD MaxActiveLights;
    DWORD MaxUserClipPlanes;
    DWORD MaxVertexBlendMatrices;
    DWORD MaxVertexBlendMatrixIndex;
    float MaxPointSize;
    DWORD MaxPrimitiveCount;
    DWORD MaxVertexIndex;
    DWORD MaxStreams;
    DWORD MaxStreamStride;
    DWORD VertexShaderVersion;
    DWORD MaxVertexShaderConst;
    DWORD PixelShaderVersion; // <-- the one field this project actually reads
    BYTE  restOfRealStructPad[512];
};
typedef HRESULT(WINAPI* GetDeviceCaps_t)(void* This, D3DCAPS9_MinimalLocal* pCaps);

// D3DPS_VERSION(3,0) -- real macro: (0xFFFF0000|((Major)<<8)|(Minor)) = 0xFFFF0300.
constexpr DWORD kD3DPS_VERSION_3_0 = 0xFFFF0300;
typedef ULONG(WINAPI* Release_t)(void* This);
typedef HRESULT(WINAPI* SetTexture_t)(void* This, DWORD Stage, void* pTexture);
typedef HRESULT(WINAPI* SetFVF_t)(void* This, DWORD FVF);
typedef HRESULT(WINAPI* GetFVF_t)(void* This, DWORD* pFVF);
typedef HRESULT(WINAPI* SetRenderState_t)(void* This, DWORD State, DWORD Value);
typedef HRESULT(WINAPI* GetRenderState_t)(void* This, DWORD State, DWORD* pValue);
typedef HRESULT(WINAPI* SetTextureStageState_t)(void* This, DWORD Stage, DWORD Type, DWORD Value);
typedef HRESULT(WINAPI* DrawPrimitiveUP_t)(void* This, DWORD PrimitiveType, UINT PrimitiveCount,
                                            const void* pVertexStreamZeroData, UINT VertexStreamZeroStride);
typedef HRESULT(WINAPI* SetVertexShader_t)(void* This, void* pShader);
typedef HRESULT(WINAPI* GetVertexShader_t)(void* This, void** ppShader);
typedef HRESULT(WINAPI* SetPixelShader_t)(void* This, void* pShader);
typedef HRESULT(WINAPI* GetPixelShader_t)(void* This, void** ppShader);
typedef HRESULT(WINAPI* GetRenderTarget_t)(void* This, DWORD RenderTargetIndex, void** ppRenderTarget);
typedef HRESULT(WINAPI* StretchRect_t)(void* This, void* pSourceSurface, const RECT* pSourceRect,
                                         void* pDestSurface, const RECT* pDestRect, DWORD Filter);
typedef HRESULT(WINAPI* GetSamplerState_t)(void* This, DWORD Sampler, DWORD Type, DWORD* pValue);
typedef HRESULT(WINAPI* SetSamplerState_t)(void* This, DWORD Sampler, DWORD Type, DWORD Value);
typedef HRESULT(WINAPI* SetRenderTarget_t)(void* This, DWORD RenderTargetIndex, void* pRenderTarget);
typedef HRESULT(WINAPI* Clear_t)(void* This, DWORD Count, const void* pRects, DWORD Flags, DWORD Color, float Z, DWORD Stencil);
typedef HRESULT(WINAPI* CreatePixelShader_t)(void* This, const DWORD* pFunction, void** ppShader);
typedef HRESULT(WINAPI* SetPixelShaderConstantF_t)(void* This, UINT StartRegister, const float* pConstantData, UINT Vector4fCount);
typedef HRESULT(WINAPI* GetPixelShaderConstantF_t)(void* This, UINT StartRegister, float* pConstantData, UINT Vector4fCount);

struct ScreenVertex { float x, y, z, rhw; DWORD color; float u, v; };

constexpr int kTextureWidth = 512;
constexpr int kTextureHeight = 64;
// Left inset RenderMaskLuminance draws every text pass at, and every DrawOpt*/
// DrawOneGameplayHintSlot/DrawOneMenuHintSlot/MenuGfx_* crop site reads back from
// (see RenderMaskLuminance's own comment). Was a bare, independently-redeclared
// "8" at each of those call sites -- bumped to 11 (8 + the outline ring's own
// then-current +/-3px max offset) 2026-08-25 after a live screenshot showed the
// outline clipped along the left edge of the first glyph only: an outline pixel
// at offset -3 renders at x=5, but the old margin of 8 left zero slack, cropping
// exactly that sliver. One shared constant now, not five independently-editable
// copies, so a future outline-width change can't silently reintroduce this.
// Left at 11 even after the outline ring was reverted to +/-1px the same day
// (RenderTextToArgbBuffer's own comment) -- oversized for a 1px ring, but harmless;
// still exactly right if the ring ever widens again.
constexpr int kTextRenderMarginPx = 11;

EndScene_t g_origEndScene = nullptr;
DWORD g_endSceneFireCount = 0;

// 2026-08-08 (issue #70, round 4): the real D3D9 device, refreshed every frame at
// the top of Hook_EndScene -- see GetLastKnownRenderDevice()'s own comment
// (overlay_hud.h) for why hook-context code outside this file needs this instead of
// falling back to a no-device GetClientRect guess.
void* g_lastKnownRenderDevice = nullptr;

char g_overlayText[2048] = {}; // was 1024 (v0.0.3-x64: welcome modal gained the VAC notice), originally 160: the once-per-version welcome modal (d3d9_hook.cpp) carries a feature list
DWORD g_overlayStartMs = 0;
DWORD g_overlayDurationMs = 0;
OverlayAnimStyle g_overlayStyle = OverlayAnimStyle::Plain;
bool g_overlayActive = false;
// Issue #92, 2026-08-26 -- [Video] ForceD3D9On12/InternalRenderScalePercent's
// vid_restart guard needs a real "stays up until the player acknowledges it"
// message, not a timed toast that could fade before it's read -- this is a
// safety-relevant warning (the real incident it protects against corrupted a
// system-wide NVIDIA driver cache, not just this project's own state), so a
// player must not be able to miss it by looking away for a few seconds. When
// true, DrawOverlayMessage skips its normal duration-based auto-expire and
// instead waits for a real dismiss input (Enter/Space/left-click) each frame.
bool g_overlayRequiresDismiss = false;

// ---- Dismiss-required modal queue (v0.0.3-x64) ----------------------------------------------------------------------
// Before this, a second ShowOverlayMessageUntilDismissed call silently REPLACED the modal already on screen -- e.g. a
// config/DLSS error raised at device creation would wipe the once-per-version welcome modal raised at the same moment,
// and the player never saw one of them. Modals now queue: the next one appears when the current one is dismissed.
//
// Threads: modals are raised from DllMain (the MP notice, under the loader lock), the render thread (DLSS) and
// EndScene, and consumed in DrawOverlayMessage on the render thread. g_overlayLock guards the queue and every
// g_overlay* state transition. It is only ever held for plain memory work -- never across GDI/D3D calls -- because a
// DllMain caller waiting on it while the render thread sat inside GDI (which can take the loader lock itself) would
// deadlock. DrawOverlayMessage copies the text out under the lock and renders from the copy.
constexpr int kModalQueueCapacity = 8;
struct QueuedModal {
    char text[sizeof(g_overlayText)];
    OverlayAnimStyle style;
    int tag;          // 0 = ordinary modal (deduplicated by text); nonzero = tagged (ShowTaggedModal)
    unsigned flags;   // kModalFlag* (overlay_hud.h)
};
// Tagged-modal state (2026-12-08, update checker -- loader/src/update_checker.cpp). The active modal's tag/flags, and
// the last choice a tagged modal was closed with, for TakeTaggedModalChoice. All guarded by g_overlayLock.
int g_overlayModalTag = 0;
unsigned g_overlayModalFlags = 0;
int g_modalChoiceTag = 0;
int g_modalChoice = 0; // ModalChoice
SRWLOCK g_overlayLock = SRWLOCK_INIT;
QueuedModal g_modalQueue[kModalQueueCapacity] = {};
int g_modalQueueHead = 0;  // index of the oldest queued modal
int g_modalQueueCount = 0;
// A new modal can't be dismissed until every dismiss input has been seen released once, so holding A/Enter/Space/
// the mouse button through one dismissal can't also skip the next queued modal (or a modal that appears mid-press).
bool g_modalDismissArmed = false;
short_messages::Queue g_shortMessages; // those that wait for the one on screen, or for a notice to be answered

// Caller holds g_overlayLock. What was on screen is gone: the next short message, or nothing.
void NextShortMessageLocked()
{
    static short_messages::Item next; // (guarded by the lock; too big for a small stack)
    g_overlayRequiresDismiss = false;
    g_overlayActive = g_shortMessages.Take(next);
    if (!g_overlayActive) return;
    strncpy_s(g_overlayText, next.text, _TRUNCATE);
    g_overlayStartMs = GetTickCount();
    g_overlayDurationMs = next.ms;
    g_overlayStyle = static_cast<OverlayAnimStyle>(next.style);
}

// Caller holds g_overlayLock. Makes `text` the active dismiss-required modal.
void ActivateModalLocked(const char* text, OverlayAnimStyle style, int tag = 0, unsigned flags = 0)
{
    if (g_overlayActive && !g_overlayRequiresDismiss) { // a short message is being read: it goes on afterwards
        const DWORD shown = GetTickCount() - g_overlayStartMs;
        if (shown < short_messages::ReadingMs(g_overlayText, g_overlayDurationMs)) g_shortMessages.AddFirst(g_overlayText, g_overlayDurationMs, static_cast<int>(g_overlayStyle));
    }
    g_overlayModalTag = tag;
    g_overlayModalFlags = flags;
    strncpy_s(g_overlayText, text, _TRUNCATE);
    g_overlayStartMs = GetTickCount();
    g_overlayDurationMs = 0; // unused while g_overlayRequiresDismiss is true
    g_overlayStyle = style;
    g_overlayRequiresDismiss = true;
    g_overlayActive = true;
    g_modalDismissArmed = false;
}

// Caller holds g_overlayLock. True if `text` is the modal on screen or already waiting in the queue -- a condition
// re-detected on every device creation/reset (e.g. a DLSS error) must not stack up duplicate copies.
bool IsModalShownOrQueuedLocked(const char* text)
{
    if (g_overlayActive && g_overlayRequiresDismiss && g_overlayModalTag == 0 && strcmp(g_overlayText, text) == 0) return true;
    for (int i = 0; i < g_modalQueueCount; ++i) {
        const QueuedModal& q = g_modalQueue[(g_modalQueueHead + i) % kModalQueueCapacity];
        if (q.tag == 0 && strcmp(q.text, text) == 0) return true;
    }
    return false;
}

// Caller holds g_overlayLock. Queue index (0 = oldest) of the queued modal with this tag, or -1.
int FindQueuedTagLocked(int tag)
{
    for (int i = 0; i < g_modalQueueCount; ++i) {
        if (g_modalQueue[(g_modalQueueHead + i) % kModalQueueCapacity].tag == tag) return i;
    }
    return -1;
}

// Caller holds g_overlayLock. Removes queue entry `index` (0 = oldest), keeping the rest in order.
void RemoveQueuedAtLocked(int index)
{
    for (int i = index; i + 1 < g_modalQueueCount; ++i) {
        g_modalQueue[(g_modalQueueHead + i) % kModalQueueCapacity] =
            g_modalQueue[(g_modalQueueHead + i + 1) % kModalQueueCapacity];
    }
    --g_modalQueueCount;
}

// Caller holds g_overlayLock. Promotes the oldest queued modal to active; false if the queue was empty.
bool PopNextQueuedModalLocked()
{
    if (g_modalQueueCount == 0) return false;
    const QueuedModal& next = g_modalQueue[g_modalQueueHead];
    ActivateModalLocked(next.text, next.style, next.tag, next.flags);
    g_modalQueueHead = (g_modalQueueHead + 1) % kModalQueueCapacity;
    --g_modalQueueCount;
    return true;
}

void* g_textTexture = nullptr;       // IDirect3DTexture9*, created lazily, kept for the DLL's lifetime
char g_textureRenderedFor[160] = {};  // which message string the texture currently shows

// Issue #92, 2026-08-26 -- dedicated, separate text canvas for dismiss-required
// warnings, styled like the custom Options screen ("small 200-250px @1080p warning
// popup modal"), direct user spec. The existing kTextureWidth/kTextureHeight
// canvas (512x64, g_textTexture) is a small SINGLE-LINE notification-toast
// texture, hardcoded throughout RenderMaskLuminance/RenderTextToArgbBuffer (fixed
// static buffers sized to exactly that canvas, DT_SINGLELINE, no word-wrap) --
// genuinely unsuited to a multi-line paragraph warning, so this is a real,
// separate pipeline (own buffers, own texture, own render function) rather than
// resizing the shared one, to avoid any risk to that already-proven, heavily-used
// system. See DrawWarningModal (defined after DrawBlurredBackgroundRegion, whose
// blur-capture mechanism it reuses) for the actual panel/text/glyph composition.
constexpr int kWarningTextureWidth = 640;
constexpr int kWarningTextureHeight = 660; // was 540 (v0.0.3-x64 VAC notice), originally 160 (welcome modal feature list)
void* g_warningTextTexture = nullptr;
char g_warningTextureRenderedFor[2048] = {}; // must be >= g_overlayText: a shorter cache key made the modal re-render every frame (lag)

// Set once by LoadOverlayFonts (DllMain, DLL_PROCESS_ATTACH) -- needed here too so the
// glyph-icon loader below can FindResourceA against THIS DLL's own embedded resources
// (proxy_d3d9.rc) without threading the handle through every call site separately.
HMODULE g_selfModule = nullptr;

// ---- Controller-glyph icon overlay state (issue #48, 2026-07-31) -----------------
constexpr int kMaxCachedGlyphIcons = 64; // real asset count is 47; headroom, not exact
struct GlyphIconEntry { char assetName[32]; void* texture; int width; int height; };
GlyphIconEntry g_glyphIconCache[kMaxCachedGlyphIcons] = {};
int g_glyphIconCacheCount = 0;

// A single pending request, refreshed every frame the caller (Hook_DrawGlyphText)
// still wants it shown -- NOT a queue. This project's glyph work so far only ever
// resolves one hint at a time; multi-hint support (issue #48's own open question #4)
// would need a real per-hint list instead, deliberately not built ahead of need.
char g_pendingIconAssetName[32] = {};
float g_pendingIconX = 0.0f, g_pendingIconY = 0.0f, g_pendingIconW = 0.0f, g_pendingIconH = 0.0f;
bool g_pendingIconRequestedThisFrame = false;

// TEMPORARY debug scaffolding (2026-07-31, issue #48 position-tuning round) -- draws
// a small solid-red marker at the raw (param_2, param_3) point Hook_DrawGlyphText
// receives, with NO offset/scale applied, so a live screenshot can show exactly what
// that raw point anchors relative to the real text (top-left? baseline? center?) --
// the first live icon placement was visually "way off," and guessing a second
// correction blind risks another wasted round. Remove once the real anchor
// convention is confirmed and the icon math below is corrected to match.
void* g_debugMarkerTexture = nullptr; // a single 1x1 white pixel, tinted via diffuse
constexpr int kMaxDebugMarkerSlots = 4;
float g_pendingMarkerX[kMaxDebugMarkerSlots] = {};
float g_pendingMarkerY[kMaxDebugMarkerSlots] = {};
bool g_pendingMarkerRequestedThisFrame[kMaxDebugMarkerSlots] = {};
constexpr DWORD kDebugMarkerColors[kMaxDebugMarkerSlots] = {
    0xFFFF0000, // slot 0: red
    0xFF00FF00, // slot 1: green
    0xFFFFFF00, // slot 2: yellow
    0xFF00FFFF, // slot 3: cyan
};


// ---- Custom in-game hint overlay (2026-07-31 pivot, issue #48/#49) ----------------
//
// Replaces trying to overlay a glyph icon on top of the game's OWN pixel-exact text
// rendering (issue #48's original plan -- proved fiddly to line up precisely across
// different fonts/scales) with fully replacing the hint's on-screen text: the real
// draw call is suppressed entirely (Hook_DrawGlyphText skips forwarding to the real
// trampoline for calls this feature handles) and this project draws the WHOLE hint
// itself -- prefix text, the real controller-glyph icon, suffix text -- using its own
// embedded font and its own layout math. No pixel-perfect alignment against the
// game's own font metrics needed anymore, since there's no game-drawn text left to
// align against. Only used for real in-game hints (gated by font name, see
// IsGameplayHintFont in analog_input_hooks.cpp) -- NOT applied to main-menu UI hints
// (e.g. "Friends F"), which keep rendering natively.
// ---- Gameplay hint overlay -- NAMED, independent slots (2026-08-02, BUG-004) -------
//
// Was a single shared g_pendingHint* slot for every gameplay hint (interact/pickup/
// mantle/ready-up/reload), on the assumption (documented, and true at the time) that
// only one is ever on screen at once. Live Survival co-op testing disproved that --
// see GameplayHintSlotId's own comment in overlay_hud.h for the full story. Each
// named slot keeps its own render-cache state (own textures, own measured widths)
// exactly like MenuHintSlot below, so switching which hints are simultaneously live
// doesn't thrash a shared cache.
struct GameplayHintSlot {
    char prefixText[128] = {};
    char suffixText[128] = {};
    char assetName[32] = {};
    float x = 0.0f, y = 0.0f;
    bool centerOnScreen = false;
    bool flashIcon = false;
    bool requestedThisFrame = false;
    FontRole fontRole = FontRole::Default; // 2026-08-24 -- see RequestCustomHintOverlay's own comment
    void* prefixTexture = nullptr;
    void* suffixTexture = nullptr;
    char prefixRenderedFor[128] = {};
    char suffixRenderedFor[128] = {};
    int prefixLastFontHeight = 0;
    int suffixLastFontHeight = 0;
    int prefixMeasuredWidth = 0;
    int suffixMeasuredWidth = 0;
    // Optional separate line drawn above the main row (2026-08-02) -- see
    // RequestCustomHintOverlay's own topLineText comment (overlay_hud.h) for why this
    // exists (a real native hint turned out to be two logical lines in one draw call,
    // joined by an embedded '\n'). Empty string = no top line, nothing extra drawn.
    char topLineText[128] = {};
    void* topLineTexture = nullptr;
    char topLineRenderedFor[128] = {};
    int topLineLastFontHeight = 0;
    int topLineMeasuredWidth = 0;
};
GameplayHintSlot g_gameplayHintSlots[kGameplayHintSlotCount];

// ---- Menu-hint overlay -- MULTI-SLOT, unlike the single gameplay slot above --------
//
// Live-reported 2026-08-01: "Friends doesn't show on some screens" / "Friends stays
// on screen when it should say Back." Root cause: unlike a gameplay interact hint
// (confirmed, all session, to only ever have ONE on screen at a time), MW3's menu UI
// shows a persistent LEGEND BAR -- multiple hints (e.g. "Back" and "Friends") drawn
// SIMULTANEOUSLY, every frame, as separate Hook_DrawGlyphText calls. The gameplay
// hint's single g_pendingHint* slot above can only hold one request per frame --
// whichever menu hint's draw call happened to run last in a given frame silently won
// that one slot, and the other's native text was suppressed with nothing drawn in
// its place. This is a SEPARATE small pool of slots (own textures, own state) so
// menu hints don't fight over one slot; the gameplay path above is untouched.
// Bumped 4->6 (2026-08-03, issue #51): Survival's own map-select screen shows
// FOUR corner hints simultaneously (Leaderboards/Game Summary/Friends/Back) --
// confirmed live these alone fully exhaust the old limit of 4, silently
// dropping the manual-position list-highlight glyph's own RequestMenuHintOverlay
// call for that same frame (it simply arrived after the pool was already full).
// The glyph's OWN position was confirmed correct via diagnostic logging before
// this was found -- this was a slot-starvation bug, not a positioning bug.
// +2 headroom over the observed max (4) rather than the exact minimum, same
// margin philosophy as the original comment.
constexpr int kMaxMenuHintSlots = 6;
struct MenuHintSlot {
    char prefixText[128];
    char suffixText[128];
    char assetName[32];
    float x, y;
    void* prefixTexture;
    void* suffixTexture;
    char prefixRenderedFor[128];
    char suffixRenderedFor[128];
    int prefixLastFontHeight;
    int suffixLastFontHeight;
    int prefixMeasuredWidth;
    int suffixMeasuredWidth;
    DWORD color = 0xFFFFFFFF; // opaque white default -- see RequestMenuHintOverlay's own color param
    // isBackShortcut (2026-08-25, live-reported: "b back shows twice on the buy
    // station screens when you go 3 layers deep" -- see RequestMenuHintOverlay's own
    // comment for the full fix). Marks this slot as holding the ESC/Back-forward
    // corner hint specifically, so a NEW Back request this frame can find and
    // overwrite it by ROLE, not just by matching screen position -- position-only
    // matching (the existing kSamePositionToleragePx dedup) already fixed this exact
    // class of bug for Friends vs. the standard main-menu corner position, but
    // doesn't help when a covered screen's own Back hint and a popup's own Back hint
    // land at genuinely different real pixel positions (e.g. a Survival buy-station
    // popup using its own UI's corner convention, not the standard menu one).
    bool isBackShortcut = false;
    // Persistent slot ownership (2026-09-27, pause-menu Back glyph flicker). A hint keeps the SAME slot for as long
    // as it is requested or still fading out, instead of being re-appended at whatever index this frame's request
    // order gives it. The old append-per-frame pool keyed each slot's hold+fade state by INDEX, so any change in
    // request order (another hint appearing/disappearing, a native draw landing before or after the pause Back
    // request) moved the Back glyph to a different index whose fade state started again from alpha 0 -- a visible
    // flicker -- while its old index kept drawing a stale fading copy. inUse = owned by a live or fading hint;
    // requestedThisFrame = re-requested since the last visible pass (drives UpdateHintFade).
    bool inUse = false;
    bool requestedThisFrame = false;
};
MenuHintSlot g_menuHintSlots[kMaxMenuHintSlots] = {};

// In-game hint text renders noticeably larger than the toast notification's own 20px
// (live-reported 2026-07-31: default 20px read as too small next to a 34px icon,
// "text scaling is ass") -- its own constant, independent of kTextureHeight/the
// toast's own font size, so tuning one never affects the other.
constexpr int kHintFontHeightPx = 30;
constexpr float kHintIconSize = 42.0f; // sized to match kHintFontHeightPx, not the old flat 34px

// QTE prompts (issue #78, 2026-08-25 live-reported: "it works but now needs to be a
// LOT bigger", then, after the first pass still read as unchanged size on a live
// retest: "this should get its own slot this qte one should be legit about 2-300 px
// on 1080p") read as a real, deliberate large console-style QTE callout, not a small
// corner hint -- a totally different visual weight from every other gameplay hint.
// This is a DESTINATION-quad upscale applied only in DrawOneGameplayHintSlot
// (slotId == Qte), not a change to the actual rendered font height/kHintFontHeightPx
// or kTextureHeight (the 64px shared text-render atlas every hint's texture is
// rasterized into) -- rendering AT this multiplier's font height would clip
// vertically inside that fixed-size atlas. Upscaling the already-rendered texture at
// draw time avoids that entirely, at the cost of some softness at this multiplier, an
// acceptable tradeoff for a large, low-detail callout. kHintFontHeightPx (30px) is the
// real unscaled glyph height baked into that texture, so the visible on-screen text
// height is (roughly) kHintFontHeightPx * kQteHintScale -- 8.0x puts that at ~240px,
// inside the user's own explicitly requested 200-300px range. Tune this one constant
// to retune QTE prompt size (e.g. 250px target => 250/30 = ~8.3x).
constexpr float kQteHintScale = 8.0f;

// Extra pixels added on top of the measured text width before cropping a rendered
// segment's texture (see DrawOneGameplayHintSlot) -- RenderMaskLuminance always
// draws with an 8px left margin (see its own DrawTextA rect below) that
// GetTextExtentPoint32A's measurement doesn't include, and italic text's slant can
// extend a few pixels past its own nominal advance width. Without this, live testing
// 2026-07-31 showed the last character of a segment (e.g. the "s" in "Press")
// visibly clipped off. Generous rather than exact -- a little extra transparent
// canvas showing costs nothing, a clipped glyph is very visible.
constexpr int kHintTextWidthMarginPx = 20;

// FontRole is declared in overlay_hud.h (needed by analog_input_hooks.cpp's hint
// call sites too, not just this file) -- see its own comment there for the history.

// Resolves a FontRole to the actual family name CreateFontA should request. Each
// role has its own independently player-overridable config field (mod_config.h's
// overlayFontFamily / overlayFontFamilyCondensed) -- "remember we support custom
// fonts now too so we need to make it so there is a custom default font and a
// custom condensed font etc" -- an empty override falls back to that role's own
// bundled Isotherm Sans variant, never to the OTHER role's font/override.
const char* ResolveFontFamily(FontRole role)
{
    if (role == FontRole::Condensed) {
        return g_modConfig.overlayFontFamilyCondensed[0] ? g_modConfig.overlayFontFamilyCondensed : "Isotherm Sans";
    }
    return g_modConfig.overlayFontFamily;
}

// Small fixed-size cache for MeasureTextWidthPx (2026-08-25, live-reported: recurring
// stutter, "still has stutters but is less frequent, theres gotta be more" after four
// other real causes were fixed). Found by a systematic audit: this function's own
// sibling, EnsureLeftAlignedTextTexture (below), has a real cache that only re-renders
// on genuine text/font change -- this one had NO cache at all, paying a fresh
// GetDC/CreateFontA/GetTextExtentPoint32A/DeleteObject/ReleaseDC round-trip on EVERY
// call, and it's called unconditionally every frame from the real per-frame hint-draw
// hot path (DrawOneGameplayHintSlot/DrawOneMenuHintSlot's prefix/suffix/topline width,
// hit whenever any gameplay hint or menu corner hint is visible -- i.e. most of normal
// play) plus the Options screen's own text layout. Not disk I/O like the other four
// causes fixed this session (no AV-interception angle), and each individual call is
// normally sub-millisecond, but it's a real, uncapped, per-frame GDI cost with an
// obvious fix already proven correct by its own sibling function right below it.
// Small (48-entry) fixed array, linear-scan (call volume per frame is a handful, not
// thousands -- no need for a hash table), round-robin eviction when full. Cleared by
// InvalidateTextTextureCachesOnConfigChange (below) alongside every other text cache,
// since a FontFamily/FontFamilyCondensed/FontItalic change would otherwise leave stale
// widths measured against the OLD font.
struct MeasuredTextWidthEntry {
    char text[128] = {};
    bool italic = false;
    int fontHeightPx = 0;
    FontRole fontRole = FontRole::Default;
    int widthPx = 0;
    bool used = false;
};
constexpr int kMeasuredTextWidthCacheSize = 48;
MeasuredTextWidthEntry g_measuredTextWidthCache[kMeasuredTextWidthCacheSize];
int g_measuredTextWidthCacheNextEvict = 0;

void ClearMeasureTextWidthCache()
{
    for (auto& e : g_measuredTextWidthCache) e.used = false;
    g_measuredTextWidthCacheNextEvict = 0;
}

// Measures how wide `text` actually renders at the given font size -- needed so the
// prefix/icon/suffix pieces can be placed sequentially with no gap or overlap, since
// each is rendered into a fixed-size (kTextureWidth x kTextureHeight) canvas that's
// almost always wider than the actual text.
int MeasureTextWidthPx(const char* text, bool italic, int fontHeightPx, FontRole fontRole = FontRole::Default)
{
    for (auto& e : g_measuredTextWidthCache) {
        if (e.used && e.italic == italic && e.fontHeightPx == fontHeightPx && e.fontRole == fontRole &&
            strncmp(e.text, text, sizeof(e.text) - 1) == 0) {
            return e.widthPx;
        }
    }

    HDC screenDC = GetDC(nullptr);
    // ResolveFontFamily (2026-08-24) -- resolves fontRole to that role's own
    // independently player-overridable config field (default "Isotherm Sans UI"
    // for FontRole::Default, "Isotherm Sans" Condensed for FontRole::Condensed).
    // Must match RenderMaskLuminance's own CreateFontA call exactly, or measured
    // width and rendered width diverge. FW_SEMIBOLD (2026-08-24, live-reported: "we
    // need to make the text semibold") -- both bundled variants only register a
    // single weight each, so this relies on GDI's own synthetic emboldening (the
    // same mechanism already documented for FW_DONTCARE/nItalic's
    // synthesized-oblique fallback) rather than a second embedded semibold weight
    // per variant -- simpler than sourcing/bundling new font files, and applies
    // equally to a player's own FontFamily/FontFamilyCondensed override.
    HFONT font = CreateFontA(fontHeightPx, 0, 0, 0, FW_SEMIBOLD, italic ? TRUE : FALSE, FALSE, FALSE,
                              ANSI_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                              ANTIALIASED_QUALITY, DEFAULT_PITCH, ResolveFontFamily(fontRole));
    HFONT oldFont = static_cast<HFONT>(SelectObject(screenDC, font));
    SIZE sz = {};
    GetTextExtentPoint32A(screenDC, text, static_cast<int>(strlen(text)), &sz);
    SelectObject(screenDC, oldFont);
    DeleteObject(font);
    ReleaseDC(nullptr, screenDC);

    MeasuredTextWidthEntry& slot = g_measuredTextWidthCache[g_measuredTextWidthCacheNextEvict];
    g_measuredTextWidthCacheNextEvict = (g_measuredTextWidthCacheNextEvict + 1) % kMeasuredTextWidthCacheSize;
    strncpy_s(slot.text, text, _TRUNCATE);
    slot.italic = italic;
    slot.fontHeightPx = fontHeightPx;
    slot.fontRole = fontRole;
    slot.widthPx = sz.cx;
    slot.used = true;

    return sz.cx;
}

// Renders `text` into a fresh kTextureWidth x kTextureHeight top-down 32bpp memory
// bitmap (a plain GDI DC/DIB, never touches D3D9), drawing it once at each (dx,dy) in
// `offsets` in white on a black background, then extracts each pixel's own luminance
// (R=G=B, since ANTIALIASED_QUALITY -- grayscale AA -- avoids ClearType color
// fringing) into `outLuminance`. Used twice by RenderTextToArgbBuffer below: once
// with a 3x3 grid of +/-1px offsets to build the combined outline+fill coverage mask,
// and once with a single (0,0) offset to build the fill-only mask -- see that
// function's own comment for how the two masks combine into a real black-outlined,
// white-filled result.
bool RenderMaskLuminance(const char* text, const POINT* offsets, int offsetCount, bool italic, BYTE* outLuminance,
                          UINT alignFlag = DT_RIGHT, int fontHeightPx = 20, FontRole fontRole = FontRole::Default)
{
    BITMAPINFO bmi = {};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = kTextureWidth;
    bmi.bmiHeader.biHeight = -kTextureHeight; // negative = top-down DIB
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    HDC screenDC = GetDC(nullptr);
    HDC memDC = CreateCompatibleDC(screenDC);
    ReleaseDC(nullptr, screenDC);
    if (!memDC) return false;

    void* bits = nullptr;
    HBITMAP dib = CreateDIBSection(memDC, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!dib || !bits) {
        DeleteDC(memDC);
        return false;
    }

    HBITMAP oldBmp = static_cast<HBITMAP>(SelectObject(memDC, dib));
    RECT full = { 0, 0, kTextureWidth, kTextureHeight };
    FillRect(memDC, &full, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));

    // Bundled, self-contained fonts (2026-07-31 follow-up; swapped to Isotherm Sans
    // 2026-08-24, then split into two selectable variants the same day -- see
    // resource.h's own comment for the full history) -- LoadOverlayFonts (DllMain)
    // already registered both variants' .ttf files embedded in this DLL as PRIVATE,
    // in-process-only fonts via AddFontMemResourceEx, so neither depends on being
    // installed system-wide. Family name requested here is ResolveFontFamily(fontRole)
    // -- fontRole picks which of the two independently player-overridable config
    // fields applies (FontFamily / FontFamilyCondensed, mod_config.h), each falling
    // back to its own bundled variant if unset. Must match MeasureTextWidthPx's own
    // CreateFontA call exactly, or measured/rendered width diverge. FW_SEMIBOLD
    // (2026-08-24, live-reported: "we need to make the text semibold") -- each
    // bundled variant only registers a single weight, so this relies on GDI's own
    // synthetic emboldening rather than a second embedded semibold weight file per
    // variant. If LoadOverlayFonts ever failed (logged at startup), or the resolved
    // name doesn't resolve to anything installed, GDI falls back to a default
    // system font here exactly as before this change -- same graceful degradation.
    HFONT font = CreateFontA(fontHeightPx, 0, 0, 0, FW_SEMIBOLD, italic ? TRUE : FALSE, FALSE, FALSE,
                              ANSI_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                              ANTIALIASED_QUALITY, DEFAULT_PITCH, ResolveFontFamily(fontRole));
    HFONT oldFont = static_cast<HFONT>(SelectObject(memDC, font));
    SetBkMode(memDC, TRANSPARENT);
    SetTextColor(memDC, RGB(255, 255, 255));

    for (int i = 0; i < offsetCount; ++i) {
        // Left inset is kTextRenderMarginPx (overlay_hud.h) everywhere, not a bare
        // "8" -- every DrawOpt*/DrawOneGameplayHintSlot/DrawOneMenuHintSlot crop
        // site below reads from exactly this same offset, so it must leave enough
        // slack for the widest outline offset (currently +/-3px) or the outline
        // ring gets clipped at the crop boundary. FIXED 2026-08-25 (live-reported,
        // screenshot showing the outline cut off on one side of the FIRST glyph
        // only): margin was still the old hardcoded 8 even after the outline ring
        // widened to +/-3px twice on 2026-08-24 -- an outline pixel at offset -3
        // renders at x=5, but every crop below started sampling at x=8 with no
        // slack, silently cutting exactly that 3px sliver off the left edge of
        // whatever glyph happens to be first (nothing to its left to hide the cut,
        // unlike interior glyphs whose neighbors' own fill covers the same span).
        RECT textRect = { kTextRenderMarginPx + offsets[i].x, offsets[i].y,
                           kTextureWidth - kTextRenderMarginPx + offsets[i].x, kTextureHeight + offsets[i].y };
        DrawTextA(memDC, text, -1, &textRect, alignFlag | DT_SINGLELINE | DT_NOCLIP | DT_VCENTER);
    }

    SelectObject(memDC, oldFont);
    DeleteObject(font);

    const DWORD* src = static_cast<const DWORD*>(bits);
    for (int i = 0; i < kTextureWidth * kTextureHeight; ++i) {
        outLuminance[i] = static_cast<BYTE>(src[i] & 0xFF); // R=G=B already (grayscale AA on black)
    }

    SelectObject(memDC, oldBmp);
    DeleteObject(dib);
    DeleteDC(memDC);
    return true;
}

// Composites a real black-outlined, white-filled result from two GDI luminance
// passes. The naive single-pass "alpha = luminance" trick this project used before
// only works for plain white-on-transparent text -- a black outline pixel would have
// luminance 0, indistinguishable from "background", making it invisible. Instead:
// render an OUTLINE mask (text drawn across a small grid of offsets, covering the
// true glyph shape plus a ring around it) and a separate FILL mask (text drawn once,
// centered, no offset). Final alpha = outline mask (the union of fill + outline, so
// both are visible); final color = white scaled by the FILL mask's own value (0 in
// outline-only regions = solid black, ramping to full white deep inside the glyph) --
// this naturally anti-aliases the black-to-white transition at the fill's real edge
// using the fill mask's own coverage value, with no extra blending step needed.
//
// Ring width history: 1px (original) -> widened to 2px, then 3px, both 2026-08-24
// (live-reported "we need...a clearer outline" then "the outline is slightly too
// thin" after the first widen -- a 1px ring read as too thin/soft against busy
// backgrounds at the smaller HUD hint font sizes). REVERTED to 1px 2026-08-25 after
// a live screenshot showed the 3px ring reading as "sticker-like"/too heavy once
// combined with FW_SEMIBOLD (added the same day, 2026-08-24) -- the heavier glyph
// weight now carries most of the visual authority the thicker ring was originally
// compensating for, so the two widenings and the semibold switch were overshooting
// together rather than each needing to be as strong as they were in isolation.
// kTextRenderMarginPx (11, sized for the old 3px max offset) is deliberately left
// unchanged -- still safely oversized for a 1px ring, no clipping risk either way.
// PENDING live confirmation (needs an in-game screenshot at 1px, same standard as
// every other visual-tuning change in this project -- see kTextRenderMarginPx's own
// "FIXED 2026-08-25" entry for the clipping bug this ring width interacts with).
bool RenderTextToArgbBuffer(const char* text, DWORD* outPixels, UINT alignFlag = DT_RIGHT, int fontHeightPx = 20,
                              FontRole fontRole = FontRole::Default)
{
    static BYTE outlineMask[kTextureWidth * kTextureHeight];
    static BYTE fillMask[kTextureWidth * kTextureHeight];

    const bool italic = g_modConfig.overlayFontItalic;

    const POINT kOutlineOffsets[9] = {
        { -1, -1 }, { 0, -1 }, { 1, -1 },
        { -1, 0 },  { 0, 0 },  { 1, 0 },
        { -1, 1 },  { 0, 1 },  { 1, 1 },
    };
    if (!RenderMaskLuminance(text, kOutlineOffsets, 9, italic, outlineMask, alignFlag, fontHeightPx, fontRole)) return false;

    const POINT kFillOffset[1] = { { 0, 0 } };
    if (!RenderMaskLuminance(text, kFillOffset, 1, italic, fillMask, alignFlag, fontHeightPx, fontRole)) return false;

    for (int i = 0; i < kTextureWidth * kTextureHeight; ++i) {
        DWORD alpha = outlineMask[i];
        DWORD whiteness = fillMask[i];
        outPixels[i] = (alpha << 24) | (whiteness << 16) | (whiteness << 8) | whiteness;
    }
    return true;
}

// Creates g_textTexture on first use, and re-renders it whenever the message text
// actually changes (not every frame -- GDI + Lock/Unlock is real work, only worth
// doing when there's something new to show).
void EnsureTextTexture(void* device)
{
    if (g_textTexture && strcmp(g_textureRenderedFor, g_overlayText) == 0) return;

    if (!g_textTexture) {
        void** deviceVtbl = *reinterpret_cast<void***>(device);
        auto createTexture = reinterpret_cast<CreateTexture_t>(deviceVtbl[kCreateTextureVtableIndex]);
        HRESULT hr = createTexture(device, kTextureWidth, kTextureHeight, 1, 0,
                                    kD3DFMT_A8R8G8B8, kD3DPOOL_MANAGED, &g_textTexture, nullptr);
        if (FAILED(hr) || !g_textTexture) {
            static bool loggedOnce = false;
            if (!loggedOnce) {
                loggedOnce = true;
                char buf[128];
                sprintf_s(buf, "[overlay-hud] CreateTexture failed: hr=0x%08lX", hr);
                LogFromController(buf);
            }
            g_textTexture = nullptr;
            return;
        }
    }

    void** texVtbl = *reinterpret_cast<void***>(g_textTexture);
    auto getSurfaceLevel = reinterpret_cast<GetSurfaceLevel_t>(texVtbl[kGetSurfaceLevelVtableIndex]);
    void* surface = nullptr;
    if (FAILED(getSurfaceLevel(g_textTexture, 0, &surface)) || !surface) {
        static bool loggedOnce = false;
        if (!loggedOnce) {
            loggedOnce = true;
            LogFromController("[overlay-hud] Texture GetSurfaceLevel failed");
        }
        return;
    }

    void** surfaceVtbl = *reinterpret_cast<void***>(surface);
    auto lockRect = reinterpret_cast<SurfaceLockRect_t>(surfaceVtbl[kSurfaceLockRectVtableIndex]);
    auto unlockRect = reinterpret_cast<SurfaceUnlockRect_t>(surfaceVtbl[kSurfaceUnlockRectVtableIndex]);
    auto releaseSurface = reinterpret_cast<Release_t>(surfaceVtbl[kSurfaceReleaseVtableIndex]);

    LockedRect locked = {};
    if (SUCCEEDED(lockRect(surface, &locked, nullptr, 0)) && locked.pBits) {
        static DWORD pixels[kTextureWidth * kTextureHeight];
        if (RenderTextToArgbBuffer(g_overlayText, pixels)) {
            for (int y = 0; y < kTextureHeight; ++y) {
                memcpy(static_cast<BYTE*>(locked.pBits) + y * locked.Pitch,
                       pixels + y * kTextureWidth, kTextureWidth * sizeof(DWORD));
            }
            strncpy_s(g_textureRenderedFor, g_overlayText, _TRUNCATE);
        }
        unlockRect(surface);
    } else {
        static bool loggedOnce = false;
        if (!loggedOnce) {
            loggedOnce = true;
            LogFromController("[overlay-hud] Texture surface LockRect failed");
        }
    }
    releaseSurface(surface);
}

// Generic version of EnsureTextTexture above, parameterized by which texture/cache-
// string to (re)use instead of always the toast's own g_textTexture/g_overlayText --
// used for the custom in-game hint overlay's prefix/suffix text segments, which need
// two independent textures shown side-by-side around a glyph icon. Always renders
// LEFT-aligned (DT_LEFT) since these segments are composed left-to-right, unlike the
// toast's own right-anchored text. empty string is valid input (renders nothing,
// still creates/keeps the texture) so a hint with no prefix or no suffix text doesn't
// need special-casing by the caller.
bool EnsureLeftAlignedTextTexture(void* device, void*& texture, char* renderedForBuf, size_t renderedForBufSize,
                                   const char* text, int& lastFontHeightPx, int fontHeightPx,
                                   FontRole fontRole = FontRole::Default)
{
    // Live-reported 2026-07-31: resolution scaling means fontHeightPx can change
    // between calls with the SAME text (e.g. the user resizes the window) -- the
    // cache must invalidate on a scale change too, not just a text change, or a
    // stale texture rendered at the old resolution's font size would stick around.
    // fontRole folded into the same cache key (2026-08-24, *2 +0/1) rather than a
    // new struct field per cache slot -- so a slot switching roles with coincidentally
    // identical text still re-renders instead of showing the wrong role's texture.
    int cacheKey = fontHeightPx * 2 + (fontRole == FontRole::Condensed ? 1 : 0);
    if (texture && lastFontHeightPx == cacheKey && strncmp(renderedForBuf, text, renderedForBufSize - 1) == 0) return true;

    if (!texture) {
        void** deviceVtbl = *reinterpret_cast<void***>(device);
        auto createTexture = reinterpret_cast<CreateTexture_t>(deviceVtbl[kCreateTextureVtableIndex]);
        HRESULT hr = createTexture(device, kTextureWidth, kTextureHeight, 1, 0,
                                    kD3DFMT_A8R8G8B8, kD3DPOOL_MANAGED, &texture, nullptr);
        if (FAILED(hr) || !texture) {
            texture = nullptr;
            return false;
        }
    }

    void** texVtbl = *reinterpret_cast<void***>(texture);
    auto getSurfaceLevel = reinterpret_cast<GetSurfaceLevel_t>(texVtbl[kGetSurfaceLevelVtableIndex]);
    void* surface = nullptr;
    if (FAILED(getSurfaceLevel(texture, 0, &surface)) || !surface) return false;

    void** surfaceVtbl = *reinterpret_cast<void***>(surface);
    auto lockRect = reinterpret_cast<SurfaceLockRect_t>(surfaceVtbl[kSurfaceLockRectVtableIndex]);
    auto unlockRect = reinterpret_cast<SurfaceUnlockRect_t>(surfaceVtbl[kSurfaceUnlockRectVtableIndex]);
    auto releaseSurface = reinterpret_cast<Release_t>(surfaceVtbl[kSurfaceReleaseVtableIndex]);

    bool ok = false;
    LockedRect locked = {};
    if (SUCCEEDED(lockRect(surface, &locked, nullptr, 0)) && locked.pBits) {
        static DWORD pixels[kTextureWidth * kTextureHeight];
        if (RenderTextToArgbBuffer(text, pixels, DT_LEFT, fontHeightPx, fontRole)) {
            for (int y = 0; y < kTextureHeight; ++y) {
                memcpy(static_cast<BYTE*>(locked.pBits) + y * locked.Pitch,
                       pixels + y * kTextureWidth, kTextureWidth * sizeof(DWORD));
            }
            strncpy_s(renderedForBuf, renderedForBufSize, text, _TRUNCATE);
            lastFontHeightPx = cacheKey;
            ok = true;
        }
        unlockRect(surface);
    }
    releaseSurface(surface);
    return ok;
}

// Vertex diffuse color(s) for the base quad, per animation style -- these modulate
// against the (white-alpha) text texture via D3DTOP_MODULATE, so setting a colored
// diffuse tints the whole glyph shape directly, no texture changes needed. Returns a
// separate top/bottom color so D3D9 can interpolate a vertical gradient across the
// quad -- a single flat color (the original Gold implementation) modulated onto
// already-white text just reproduces that exact color with zero shading, reading as
// plain flat yellow rather than anything metallic (live-reported 2026-07-31: "just
// looked yellow"). A real gold/metal look needs a light-to-dark gradient; Rainbow and
// Sweep don't need one (a flat color / no base-color change respectively), so they
// return the same value for both. WaW-style homages (re_notes/known_issues.md issue
// #37's real documented hidden dev clan-tag codes): Gold = "GOLD"; Rainbow = "RAIN"
// (smooth hue cycle). Sweep's own flourish is a second, separately-drawn additive
// pass in DrawTexturedQuad, not a base-color change.
void ComputeQuadColors(DWORD elapsedMs, DWORD& outTopColor, DWORD& outBottomColor)
{
    switch (g_overlayStyle) {
        case OverlayAnimStyle::Gold:
            outTopColor = 0xFFFFEDA8;    // light warm-gold highlight
            outBottomColor = 0xFFC8860A; // richer amber/bronze shadow
            return;
        case OverlayAnimStyle::Rainbow: {
            float hue = fmodf(static_cast<float>(elapsedMs) / 2400.0f, 1.0f) * 6.0f; // ~2.4s per cycle
            int seg = static_cast<int>(hue);
            float frac = hue - static_cast<float>(seg);
            BYTE r, g, b;
            switch (seg) {
                case 0:  r = 255; g = static_cast<BYTE>(frac * 255.0f); b = 0; break;
                case 1:  r = static_cast<BYTE>((1.0f - frac) * 255.0f); g = 255; b = 0; break;
                case 2:  r = 0; g = 255; b = static_cast<BYTE>(frac * 255.0f); break;
                case 3:  r = 0; g = static_cast<BYTE>((1.0f - frac) * 255.0f); b = 255; break;
                case 4:  r = static_cast<BYTE>(frac * 255.0f); g = 0; b = 255; break;
                default: r = 255; g = 0; b = static_cast<BYTE>((1.0f - frac) * 255.0f); break;
            }
            outTopColor = outBottomColor = 0xFF000000 | (static_cast<DWORD>(r) << 16) | (static_cast<DWORD>(g) << 8) | b;
            return;
        }
        case OverlayAnimStyle::Sweep:
        case OverlayAnimStyle::Plain:
        default:
            outTopColor = outBottomColor = 0xFFFFFFFF;
            return;
    }
}

// Draws g_textTexture as an alpha-blended, pre-transformed (screen-space) quad,
// top-right anchored. Unlike GDI-on-backbuffer, a normal textured draw call resolves
// into a multisampled render target correctly -- this is the whole reason this
// version works where the GetDC-based one didn't. Saves/restores every render state
// touched (defensive, matches this project's "hook callbacks must be safe" standard)
// even though EndScene runs after the game's own draw calls for the frame are
// already done, so state pollution risk here is low but not worth leaving to chance.
void DrawTexturedQuad(void* device, DWORD elapsedMs)
{
    void** deviceVtbl = *reinterpret_cast<void***>(device);
    auto setTexture = reinterpret_cast<SetTexture_t>(deviceVtbl[kSetTextureVtableIndex]);
    auto setFVF = reinterpret_cast<SetFVF_t>(deviceVtbl[kSetFVFVtableIndex]);
    auto setRenderState = reinterpret_cast<SetRenderState_t>(deviceVtbl[kSetRenderStateVtableIndex]);
    auto getRenderState = reinterpret_cast<GetRenderState_t>(deviceVtbl[kGetRenderStateVtableIndex]);
    auto setTss = reinterpret_cast<SetTextureStageState_t>(deviceVtbl[kSetTextureStageStateVtableIndex]);
    auto drawPrimitiveUP = reinterpret_cast<DrawPrimitiveUP_t>(deviceVtbl[kDrawPrimitiveUPVtableIndex]);
    auto setVertexShader = reinterpret_cast<SetVertexShader_t>(deviceVtbl[kSetVertexShaderVtableIndex]);
    auto getVertexShader = reinterpret_cast<GetVertexShader_t>(deviceVtbl[kGetVertexShaderVtableIndex]);
    auto setPixelShader = reinterpret_cast<SetPixelShader_t>(deviceVtbl[kSetPixelShaderVtableIndex]);
    auto getPixelShader = reinterpret_cast<GetPixelShader_t>(deviceVtbl[kGetPixelShaderVtableIndex]);

    DWORD oldZEnable = 0, oldLighting = 0, oldAlphaBlend = 0, oldSrcBlend = 0, oldDestBlend = 0, oldCull = 0;
    getRenderState(device, kD3DRS_ZENABLE, &oldZEnable);
    getRenderState(device, kD3DRS_LIGHTING, &oldLighting);
    getRenderState(device, kD3DRS_ALPHABLENDENABLE, &oldAlphaBlend);
    getRenderState(device, kD3DRS_SRCBLEND, &oldSrcBlend);
    getRenderState(device, kD3DRS_DESTBLEND, &oldDestBlend);
    getRenderState(device, kD3DRS_CULLMODE, &oldCull);

    // CRITICAL fix (2026-07-31 live report): the intro logo/waveform bumper video
    // corrupted visibly where our quad drew, while normal menu/gameplay was fine.
    // Root cause: DrawPrimitiveUP with an FVF only uses the FIXED-FUNCTION pipeline
    // if NO vertex/pixel shader is currently bound on the device -- it does NOT
    // override an already-bound programmable shader. Ordinary gameplay/menu HUD
    // compositing happens to leave no shader bound by the time EndScene fires, so
    // this went unnoticed there; the intro bumper almost certainly uses a real
    // shader for its VFX, and our fixed-function vertex data was being fed through
    // THAT leftover shader, producing exactly this kind of warped/duplicated
    // corruption. Explicitly null both shaders before drawing, restore the game's
    // real ones after -- Get*Shader AddRefs its out-param, so the saved pointer
    // must be Released after being restored via Set*Shader (which re-AddRefs it
    // for the device's own internal reference) to avoid leaking a reference every
    // single frame the overlay is visible.
    void* oldVertexShader = nullptr;
    void* oldPixelShader = nullptr;
    getVertexShader(device, &oldVertexShader);
    getPixelShader(device, &oldPixelShader);
    setVertexShader(device, nullptr);
    setPixelShader(device, nullptr);

    setRenderState(device, kD3DRS_ZENABLE, kD3DZB_FALSE);
    setRenderState(device, kD3DRS_LIGHTING, FALSE);
    setRenderState(device, kD3DRS_ALPHABLENDENABLE, TRUE);
    setRenderState(device, kD3DRS_SRCBLEND, kD3DBLEND_SRCALPHA);
    setRenderState(device, kD3DRS_DESTBLEND, kD3DBLEND_INVSRCALPHA);
    setRenderState(device, kD3DRS_CULLMODE, kD3DCULL_NONE);

    setTss(device, 0, kD3DTSS_COLOROP, kD3DTOP_MODULATE);
    setTss(device, 0, kD3DTSS_COLORARG1, kD3DTA_TEXTURE);
    setTss(device, 0, kD3DTSS_COLORARG2, kD3DTA_DIFFUSE);
    setTss(device, 0, kD3DTSS_ALPHAOP, kD3DTOP_MODULATE);
    setTss(device, 0, kD3DTSS_ALPHAARG1, kD3DTA_TEXTURE);
    setTss(device, 0, kD3DTSS_ALPHAARG2, kD3DTA_DIFFUSE);
    setTss(device, 1, kD3DTSS_COLOROP, kD3DTOP_DISABLE);

    setTexture(device, 0, g_textTexture);
    setFVF(device, kFVF);

    int width = 1920;
    HWND hwnd = GetGameWindow();
    RECT clientRect;
    if (hwnd && GetClientRect(hwnd, &clientRect)) {
        width = clientRect.right - clientRect.left;
    }

    float right = static_cast<float>(width) - 12.0f;
    // Live-reported 2026-07-31 (QoL): Steam's own overlay notification indicator
    // (friend messages, achievements, etc.) occupies the very top-right corner and was
    // rendering UNDER this toast at the original 12px offset. Pushed down to clear it.
    float top = 48.0f;
    float texW = static_cast<float>(kTextureWidth);
    float texH = static_cast<float>(kTextureHeight);
    DWORD topColor, bottomColor;
    ComputeQuadColors(elapsedMs, topColor, bottomColor);

    // Standard D3D9 pretransformed-vertex half-pixel offset correction. Top/bottom
    // vertices get their own color so D3D9 interpolates a real vertical gradient
    // across the quad (Gold's light-to-dark metallic look) -- styles with no
    // gradient just pass the same value for both.
    ScreenVertex verts[4] = {
        { right - texW - 0.5f, top - 0.5f,        0.0f, 1.0f, topColor,    0.0f, 0.0f },
        { right - 0.5f,        top - 0.5f,        0.0f, 1.0f, topColor,    1.0f, 0.0f },
        { right - texW - 0.5f, top + texH - 0.5f, 0.0f, 1.0f, bottomColor, 0.0f, 1.0f },
        { right - 0.5f,        top + texH - 0.5f, 0.0f, 1.0f, bottomColor, 1.0f, 1.0f },
    };

    HRESULT hrDraw = drawPrimitiveUP(device, kD3DPT_TRIANGLESTRIP, 2, verts, sizeof(ScreenVertex));

    // WaW "CYLN" homage: a silvery highlight sweeps left-to-right through the tag,
    // repeating for the notification's whole duration. Reuses the SAME text texture
    // (no separate asset) with a narrow, scrolling U sub-range.
    //
    // FIXED (2026-07-31 live report: "looks off, usually a silver sweep across the
    // text" -- it was rendering as a hard-edged rectangular bar, not a glint masked
    // to the letters). Root cause: SRCBLEND=ONE ignores the texture's alpha channel
    // entirely, so the glint painted the full strip at full intensity everywhere,
    // including the "transparent" background between/around letters (additive
    // blending with SRCBLEND=ONE doesn't care what's already there -- alpha never
    // entered the equation at all). Fixed by using SRCBLEND=SRCALPHA instead: the
    // texture stage state below already outputs (textureAlpha * diffuseAlpha) as
    // this pass's alpha, so with an opaque (alpha=255) glint vertex color, the
    // source contribution is scaled by the TEXTURE's own real per-pixel alpha --
    // strong exactly where a letter's opaque interior is, fading out at anti-aliased
    // edges, and genuinely zero over background. DESTBLEND stays ONE (additive, only
    // ever brightens, never darkens). Color changed from pure white to a cooler,
    // slightly dimmer silver tone -- pure white additive light reads as a blown-out
    // flash, whereas a moderate cool-grey reads as an actual silver sheen once it's
    // additively brightening already-white text.
    if (g_overlayStyle == OverlayAnimStyle::Sweep) {
        constexpr float kSweepPeriodMs = 1400.0f;
        constexpr float kSweepWidthU = 0.12f;
        float t = fmodf(static_cast<float>(elapsedMs), kSweepPeriodMs) / kSweepPeriodMs;
        float uStart = t * (1.0f + kSweepWidthU) - kSweepWidthU; // slides just-off-left to just-off-right
        float uEnd = uStart + kSweepWidthU;
        float uStartClamped = uStart < 0.0f ? 0.0f : uStart;
        float uEndClamped = uEnd > 1.0f ? 1.0f : uEnd;
        if (uEndClamped > uStartClamped) {
            setRenderState(device, kD3DRS_SRCBLEND, kD3DBLEND_SRCALPHA);
            setRenderState(device, kD3DRS_DESTBLEND, kD3DBLEND_ONE);

            float xStart = right - texW + uStartClamped * texW;
            float xEnd = right - texW + uEndClamped * texW;
            const DWORD glint = 0xFFC8C8E6; // silver: alpha=200, cool light grey (200,200,230)
            ScreenVertex sweepVerts[4] = {
                { xStart - 0.5f, top - 0.5f,        0.0f, 1.0f, glint, uStartClamped, 0.0f },
                { xEnd - 0.5f,   top - 0.5f,        0.0f, 1.0f, glint, uEndClamped,   0.0f },
                { xStart - 0.5f, top + texH - 0.5f, 0.0f, 1.0f, glint, uStartClamped, 1.0f },
                { xEnd - 0.5f,   top + texH - 0.5f, 0.0f, 1.0f, glint, uEndClamped,   1.0f },
            };
            drawPrimitiveUP(device, kD3DPT_TRIANGLESTRIP, 2, sweepVerts, sizeof(ScreenVertex));

            setRenderState(device, kD3DRS_SRCBLEND, kD3DBLEND_SRCALPHA);
            setRenderState(device, kD3DRS_DESTBLEND, kD3DBLEND_INVSRCALPHA);
        }
    }

    setTexture(device, 0, nullptr);
    setRenderState(device, kD3DRS_ZENABLE, oldZEnable);
    setRenderState(device, kD3DRS_LIGHTING, oldLighting);
    setRenderState(device, kD3DRS_ALPHABLENDENABLE, oldAlphaBlend);
    setRenderState(device, kD3DRS_SRCBLEND, oldSrcBlend);
    setRenderState(device, kD3DRS_DESTBLEND, oldDestBlend);
    setRenderState(device, kD3DRS_CULLMODE, oldCull);

    // Restore the game's real shaders (Set*Shader re-AddRefs for the device's own
    // internal reference), then release OUR extra reference from the Get*Shader
    // calls above -- any COM interface's Release lives at vtable index 2
    // (IUnknown's own layout, universal across every interface), so the surface
    // Release_t typedef is reused here rather than duplicating it for shaders.
    setVertexShader(device, oldVertexShader);
    setPixelShader(device, oldPixelShader);
    if (oldVertexShader) {
        void** vtbl = *reinterpret_cast<void***>(oldVertexShader);
        reinterpret_cast<Release_t>(vtbl[kSurfaceReleaseVtableIndex])(oldVertexShader);
    }
    if (oldPixelShader) {
        void** vtbl = *reinterpret_cast<void***>(oldPixelShader);
        reinterpret_cast<Release_t>(vtbl[kSurfaceReleaseVtableIndex])(oldPixelShader);
    }

    static bool loggedDrawResult = false;
    if (!loggedDrawResult) {
        loggedDrawResult = true;
        char buf[128];
        sprintf_s(buf, "[overlay-hud] DrawPrimitiveUP hr=0x%08lX (textured quad path)", hrDraw);
        LogFromController(buf);
    }
}

// Defined after DrawBlurredBackgroundRegion, whose blur-capture mechanism it
// reuses -- see that function's own header comment for the full design.
void DrawWarningModal(void* device, const char* text);
} // namespace
extern "C" void NcpSetPluginUiCaptureX64(int on); // d3d9_hook.cpp
namespace {

void DrawOverlayMessage(void* device)
{
    if (!g_overlayActive) return; // unlocked fast path -- a stale read only delays the message by one frame

    // Dismiss input is polled BEFORE taking g_overlayLock (see the lock's comment: nothing but plain memory work runs
    // under it), and only while a dismiss-required modal is up, matching the original per-frame cost.
    bool dismissPressed = false;
    bool cancelPressed = false;
    bool inFront = true;
    if (g_overlayRequiresDismiss) {
        // Real dismiss input, checked every frame this message is up. This is a
        // CONTROLLER project first -- the original pass here only checked keyboard/
        // mouse, a real miss caught live ("why enter space/click.. its a CONTROLLER
        // PROJECT"). Enter/Space cover keyboard, IsLeftMouseButtonHeld() (already
        // exposed by d3d9_hook.cpp, real WM_LBUTTONDOWN-tracked state, not a fresh
        // GetAsyncKeyState poll) covers mouse, and Controller_GetRawButtonsAndTriggers'
        // real XINPUT_GAMEPAD_A bit (0x1000, this project's own established "A =
        // confirm" convention, matching e.g. the pause-menu/glyph-editor confirm
        // actions elsewhere in this codebase) covers controller -- checked regardless
        // of return value's "connected" flag being false, since a disconnected
        // controller's buttons field is already guaranteed zeroed by that function.
        // Deliberately not gated to "menu active" or any other state -- this warning
        // can legitimately fire while the player is mid-menu-navigation.
        unsigned short xiButtons = 0;
        unsigned char xiLeftTrigger = 0, xiRightTrigger = 0;
        Controller_GetRawButtonsAndTriggers(xiButtons, xiLeftTrigger, xiRightTrigger);
        constexpr unsigned short kXInputGamepadA = 0x1000;
        dismissPressed = (GetAsyncKeyState(VK_RETURN) & 0x8000) != 0
            || (GetAsyncKeyState(VK_SPACE) & 0x8000) != 0
            || IsLeftMouseButtonHeld()
            || (xiButtons & kXInputGamepadA) != 0;
        // Cancel input (Esc / controller B), only acted on for a modal raised with kModalFlagCancelable, but always
        // read so holding it through a dismissal can't skip the next modal (see g_modalDismissArmed).
        constexpr unsigned short kXInputGamepadB = 0x2000;
        cancelPressed = (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0 || (xiButtons & kXInputGamepadB) != 0;

        // Those are read whatever window is in front. Somebody who types, clicks or plays something else on another screen
        // must not answer a notice of the game (2026-12-30: a level build was called off that way). And whoever comes back
        // to the game with a click or a key held down has to let go of it first.
        DWORD frontProcess = 0;
        const HWND front = GetForegroundWindow();
        if (front) GetWindowThreadProcessId(front, &frontProcess);
        if (front && frontProcess != GetCurrentProcessId()) {
            dismissPressed = cancelPressed = false;
            inFront = false;
        }
    }

    // Render-thread-only snapshot of the active modal's text, so drawing never reads g_overlayText while another
    // thread may be raising a modal.
    static char s_modalTextSnapshot[sizeof(g_overlayText)];
    bool drawModal = false, hold = false;
    DWORD elapsed = 0;
    AcquireSRWLockExclusive(&g_overlayLock);
    if (!g_overlayActive) {
        ReleaseSRWLockExclusive(&g_overlayLock);
        return;
    }
    elapsed = GetTickCount() - g_overlayStartMs;
    if (g_overlayRequiresDismiss) {
        const bool busy = (g_overlayModalFlags & kModalFlagBusy) != 0;
        const bool cancelable = (g_overlayModalFlags & kModalFlagCancelable) != 0;
        if (!inFront) {
            g_modalDismissArmed = false;
        } else if (!dismissPressed && !cancelPressed) {
            g_modalDismissArmed = true;
        } else if (g_modalDismissArmed && elapsed > 200 && ((!busy && dismissPressed) || (cancelable && cancelPressed))) {
            // Armed (every dismiss input released at least once since this modal appeared) plus the original 200ms
            // guard, so the SAME press that raised the warning (e.g. clicking Apply) can't also instantly dismiss it.
            // The next queued modal, if any, takes over; otherwise the overlay closes. A busy modal (kModalFlagBusy)
            // ignores input; its owner closes or updates it. A tagged modal records which way it was closed.
            if (g_overlayModalTag != 0) {
                g_modalChoiceTag = g_overlayModalTag;
                g_modalChoice = dismissPressed && !busy ? static_cast<int>(ModalChoice::Confirm) : static_cast<int>(ModalChoice::Cancel);
            }
            g_overlayModalTag = 0;
            g_overlayModalFlags = 0;
            if (!PopNextQueuedModalLocked()) NextShortMessageLocked();
            ReleaseSRWLockExclusive(&g_overlayLock);
            return;
        }
        strcpy_s(s_modalTextSnapshot, g_overlayText);
        drawModal = true;
        hold = (g_overlayModalFlags & kModalFlagHold) != 0;
    } else if (elapsed >= g_overlayDurationMs || (g_shortMessages.Count() && elapsed >= short_messages::ReadingMs(g_overlayText, g_overlayDurationMs))) {
        NextShortMessageLocked(); // drawn from the next picture on
        ReleaseSRWLockExclusive(&g_overlayLock);
        return;
    }
    ReleaseSRWLockExclusive(&g_overlayLock);

    if (drawModal) {
        if (hold) NcpSetPluginUiCaptureX64(1); // renewed with every picture; it lapses by itself within a second
        DrawWarningModal(device, s_modalTextSnapshot);
        return;
    }

    EnsureTextTexture(device);
    if (!g_textTexture) return;
    DrawTexturedQuad(device, elapsed);
}

// Decodes a PNG already sitting in memory (an embedded RCDATA resource -- see
// proxy_d3d9.rc) into a top-down 32bpp BGRA buffer via WIC, matching D3DFMT_A8R8G8B8's
// real in-memory byte order exactly (GUID_WICPixelFormat32bppBGRA -- B,G,R,A per pixel
// in a little-endian DWORD -- needs no channel-swizzling before upload). WIC is a
// built-in Windows component (wincodec.h/windowscodecs.lib) -- no new third-party
// dependency, consistent with this project's "MinHook is the only vendored library"
// stance. CoInitializeEx is safe to call even if some other component already
// initialized COM on this thread (idempotent per MSDN, returns S_FALSE not an error).
bool DecodePngFromMemory(const void* data, DWORD size, DWORD*& outPixels, UINT& outWidth, UINT& outHeight)
{
    outPixels = nullptr;
    outWidth = outHeight = 0;
    HRESULT coHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    bool needCoUninit = SUCCEEDED(coHr) && coHr != S_FALSE;

    IWICImagingFactory* factory = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                    IID_PPV_ARGS(&factory));
    IStream* stream = nullptr;
    IWICBitmapDecoder* decoder = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICFormatConverter* converter = nullptr;
    bool ok = false;

    if (SUCCEEDED(hr)) {
        stream = SHCreateMemStream(static_cast<const BYTE*>(data), size);
        if (stream) {
            hr = factory->CreateDecoderFromStream(stream, nullptr, WICDecodeMetadataCacheOnLoad, &decoder);
        } else {
            hr = E_OUTOFMEMORY;
        }
    }
    if (SUCCEEDED(hr)) hr = decoder->GetFrame(0, &frame);
    if (SUCCEEDED(hr)) hr = factory->CreateFormatConverter(&converter);
    if (SUCCEEDED(hr)) {
        hr = converter->Initialize(frame, GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone,
                                     nullptr, 0.0, WICBitmapPaletteTypeCustom);
    }
    UINT w = 0, h = 0;
    if (SUCCEEDED(hr)) hr = converter->GetSize(&w, &h);
    if (SUCCEEDED(hr) && w > 0 && h > 0) {
        DWORD* pixels = new DWORD[static_cast<size_t>(w) * h];
        hr = converter->CopyPixels(nullptr, w * 4, w * h * 4, reinterpret_cast<BYTE*>(pixels));
        if (SUCCEEDED(hr)) {
            outPixels = pixels;
            outWidth = w;
            outHeight = h;
            ok = true;
        } else {
            delete[] pixels;
        }
    }

    if (converter) converter->Release();
    if (frame) frame->Release();
    if (decoder) decoder->Release();
    if (stream) stream->Release();
    if (factory) factory->Release();
    if (needCoUninit) CoUninitialize();
    return ok;
}

// Loads one glyph icon (by its real assets/button_glyphs/ name, no extension -- e.g.
// "xbox360_x") from this DLL's own embedded resources into a real D3D9 texture, via
// the same CreateTexture/GetSurfaceLevel/LockRect upload pattern EnsureTextTexture
// above already uses for the toast-notification text texture. Returns false (leaving
// outTexture untouched) if the resource doesn't exist or WIC decoding fails -- never
// crashes or substitutes a placeholder; the caller (RequestGlyphIconOverlay's cache
// lookup) just won't draw anything for an asset name that didn't load.
bool LoadGlyphIconTexture(void* device, const char* assetName, void*& outTexture, int& outWidth, int& outHeight)
{
    if (!g_selfModule) return false;
    HRSRC res = FindResourceA(g_selfModule, assetName, RT_RCDATA);
    if (!res) {
        char buf[128];
        sprintf_s(buf, "[overlay-glyph-icon] FindResourceA failed for \"%.31s\" -- GetLastError=%lu",
            assetName, GetLastError());
        LogFromController(buf);
        return false;
    }
    HGLOBAL loaded = LoadResource(g_selfModule, res);
    void* data = loaded ? LockResource(loaded) : nullptr;
    DWORD size = SizeofResource(g_selfModule, res);
    if (!data || size == 0) return false;

    DWORD* pixels = nullptr;
    UINT w = 0, h = 0;
    if (!DecodePngFromMemory(data, size, pixels, w, h)) {
        char buf[128];
        sprintf_s(buf, "[overlay-glyph-icon] WIC decode failed for \"%.31s\"", assetName);
        LogFromController(buf);
        return false;
    }

    // Premultiply alpha into RGB, 2026-08-25 (live-reported: "any very faint 1-2px
    // white ring from cutting removed entirely") -- see DrawGenericTexturedQuad's own
    // premultipliedAlpha comment for the full root cause. Every icon this project loads
    // goes through this one function, so premultiplying here covers all of them
    // uniformly (glyph icons, the custom cursor, controller diagram images) with no
    // per-asset special-casing. Pixels are BGRA (DecodePngFromMemory's own comment) --
    // channel order doesn't matter here since RGB is scaled uniformly regardless of
    // which byte is which; only the alpha byte (bits 24-31) needs to stay unscaled.
    // Safe on fully-opaque pixels (alpha=255 -> scale factor 1.0, no change) and a
    // no-op on fully-transparent ones (RGB already becomes 0, which is the actual
    // point -- nothing left for blending or mip averaging to bleed in).
    for (UINT i = 0; i < w * h; ++i) {
        DWORD px = pixels[i];
        BYTE a = static_cast<BYTE>((px >> 24) & 0xFF);
        BYTE b = static_cast<BYTE>((px >> 16) & 0xFF);
        BYTE g = static_cast<BYTE>((px >> 8) & 0xFF);
        BYTE r = static_cast<BYTE>(px & 0xFF);
        b = static_cast<BYTE>((static_cast<UINT>(b) * a + 127) / 255);
        g = static_cast<BYTE>((static_cast<UINT>(g) * a + 127) / 255);
        r = static_cast<BYTE>((static_cast<UINT>(r) * a + 127) / 255);
        pixels[i] = (static_cast<DWORD>(a) << 24) | (static_cast<DWORD>(b) << 16) |
                    (static_cast<DWORD>(g) << 8) | static_cast<DWORD>(r);
    }

    void** deviceVtbl = *reinterpret_cast<void***>(device);
    auto createTexture = reinterpret_cast<CreateTexture_t>(deviceVtbl[kCreateTextureVtableIndex]);
    void* texture = nullptr;
    // Jaggedness fix, 2026-08-24: Levels=1/Usage=0 (previous values) created a texture with no mip
    // chain at all -- fine at native size, but every glyph icon in this file is drawn scaled down
    // from its source PNG (see DrawOneGameplayHintSlot's own kHintIconSize comment above), and
    // minifying a single-level texture aliases badly on fine detail like these icons' letterforms
    // and circular edges. Levels=0 + D3DUSAGE_AUTOGENMIPMAP asks the driver to allocate a full mip
    // chain and regenerate it automatically whenever the base level (uploaded below via LockRect)
    // changes -- no extra vtable call needed, unlike a manual GenerateMipSubLevels() would require.
    // D3DUSAGE_AUTOGENMIPMAP is supported for D3DPOOL_MANAGED (only D3DPOOL_SYSTEMMEM is excluded),
    // so the pool argument doesn't need to change. See DrawGenericTexturedQuad's own sampler-filter
    // fix below -- creating the mip chain alone isn't sufficient; the sampler has to be told to use
    // it (D3DSAMP_MIPFILTER), which nothing in this file was doing before this same pass.
    HRESULT hr = createTexture(device, w, h, 0, kD3DUSAGE_AUTOGENMIPMAP, kD3DFMT_A8R8G8B8, kD3DPOOL_MANAGED, &texture, nullptr);
    if (FAILED(hr) || !texture) {
        char buf[128];
        sprintf_s(buf, "[overlay-glyph-icon] CreateTexture failed for \"%.31s\": hr=0x%08lX", assetName, hr);
        LogFromController(buf);
        delete[] pixels;
        return false;
    }

    void** texVtbl = *reinterpret_cast<void***>(texture);
    auto getSurfaceLevel = reinterpret_cast<GetSurfaceLevel_t>(texVtbl[kGetSurfaceLevelVtableIndex]);
    void* surface = nullptr;
    bool uploaded = false;
    if (SUCCEEDED(getSurfaceLevel(texture, 0, &surface)) && surface) {
        void** surfaceVtbl = *reinterpret_cast<void***>(surface);
        auto lockRect = reinterpret_cast<SurfaceLockRect_t>(surfaceVtbl[kSurfaceLockRectVtableIndex]);
        auto unlockRect = reinterpret_cast<SurfaceUnlockRect_t>(surfaceVtbl[kSurfaceUnlockRectVtableIndex]);
        auto releaseSurface = reinterpret_cast<Release_t>(surfaceVtbl[kSurfaceReleaseVtableIndex]);
        LockedRect locked = {};
        if (SUCCEEDED(lockRect(surface, &locked, nullptr, 0)) && locked.pBits) {
            for (UINT y = 0; y < h; ++y) {
                memcpy(static_cast<BYTE*>(locked.pBits) + y * locked.Pitch,
                       pixels + static_cast<size_t>(y) * w, static_cast<size_t>(w) * sizeof(DWORD));
            }
            unlockRect(surface);
            uploaded = true;
        }
        releaseSurface(surface);
    }
    delete[] pixels;

    if (!uploaded) {
        void** vtbl = *reinterpret_cast<void***>(texture);
        reinterpret_cast<Release_t>(vtbl[kSurfaceReleaseVtableIndex])(texture);
        return false;
    }

    outTexture = texture;
    outWidth = static_cast<int>(w);
    outHeight = static_cast<int>(h);
    return true;
}

// Cache lookup (linear scan -- kMaxCachedGlyphIcons is 64, this runs at most a few
// times per second while a hint is on screen, not a hot path). Loads and caches on
// first request for a given assetName; every later request for the same name is free.
bool GetOrLoadGlyphIconTexture(void* device, const char* assetName, void*& outTexture, int& outWidth, int& outHeight)
{
    for (int i = 0; i < g_glyphIconCacheCount; ++i) {
        if (strcmp(g_glyphIconCache[i].assetName, assetName) == 0) {
            if (!g_glyphIconCache[i].texture) return false; // cached failure, don't retry every frame
            outTexture = g_glyphIconCache[i].texture;
            outWidth = g_glyphIconCache[i].width;
            outHeight = g_glyphIconCache[i].height;
            return true;
        }
    }
    if (g_glyphIconCacheCount >= kMaxCachedGlyphIcons) return false; // shouldn't happen, real asset count is 47

    void* texture = nullptr;
    int w = 0, h = 0;
    bool loaded = LoadGlyphIconTexture(device, assetName, texture, w, h);
    GlyphIconEntry& entry = g_glyphIconCache[g_glyphIconCacheCount++];
    strncpy_s(entry.assetName, assetName, _TRUNCATE);
    entry.texture = loaded ? texture : nullptr; // cache the failure too, see the early-out above
    entry.width = w;
    entry.height = h;
    if (!loaded) return false;
    outTexture = texture;
    outWidth = w;
    outHeight = h;
    return true;
}

// The plain pixels of one embedded icon, for the engine-drawn icons (engine_glyphs_x64.cpp), which blend by plain alpha
// and so cannot use the premultiplied textures above. The caller delete[]s them.
extern "C" bool DecodeGlyphIconPixelsX64(const char* assetName, DWORD** outPixels, UINT* outWidth, UINT* outHeight)
{
    if (!g_selfModule || !assetName) return false;
    HRSRC res = FindResourceA(g_selfModule, assetName, RT_RCDATA);
    HGLOBAL loaded = res ? LoadResource(g_selfModule, res) : nullptr;
    void* data = loaded ? LockResource(loaded) : nullptr;
    if (!data) return false;
    return DecodePngFromMemory(data, SizeofResource(g_selfModule, res), *outPixels, *outWidth, *outHeight);
}

namespace {
BOOL CALLBACK EnumGlyphIconResourceProc(HMODULE /*hModule*/, LPCSTR /*lpType*/, LPSTR lpName, LONG_PTR lParam)
{
    // Numeric-ID RCDATA entries are the two embedded fonts (resource.h's
    // IDR_FONT_ISOTHERMSANS/_ITALIC) -- every real icon/diagram/cursor asset is
    // registered under a bareword STRING name instead (see proxy_d3d9.rc's own
    // comment on why), so this is a reliable, self-maintaining way to tell them
    // apart without a second hardcoded asset-name list to keep in sync with the .rc.
    if (IS_INTRESOURCE(lpName)) return TRUE;
    void* device = reinterpret_cast<void*>(lParam);
    void* texture = nullptr;
    int w = 0, h = 0;
    GetOrLoadGlyphIconTexture(device, lpName, texture, w, h); // populates g_glyphIconCache; failures are logged and cached there too
    return TRUE;
}
} // namespace

// Loads every embedded controller-glyph/cursor/controller-diagram RCDATA asset into
// g_glyphIconCache right away, instead of leaving each one to lazily load itself the
// first time it happens to be requested during actual gameplay.
//
// Added 2026-08-24, live-reported stutter regression: the mip-chain/AUTOGENMIPMAP
// jaggedness fix above (LoadGlyphIconTexture) makes each icon's FIRST CreateTexture
// noticeably more expensive -- the driver now has to generate a full mip chain, not
// just upload one level -- so leaving that cost to trigger lazily (e.g. the moment a
// specific interact prompt happens to appear for the first time mid-match) reads as a
// real, felt in-game stutter. Same fix shape as shader precompilation in modern
// engines avoiding shader-compilation stutter: pay the one-time cost up front, at
// device-creation time (see InstallEndSceneHook's call site), not on first real use.
void PrewarmGlyphIconTextures(void* device)
{
    if (!g_selfModule || !device) return;
    EnumResourceNamesA(g_selfModule, RT_RCDATA, EnumGlyphIconResourceProc, reinterpret_cast<LONG_PTR>(device));
    char buf[96];
    sprintf_s(buf, "[overlay-glyph-icon] prewarm complete: %d icon texture(s) cached", g_glyphIconCacheCount);
    LogFromController(buf);
}

// Draws an arbitrary texture as a plain, white-modulated, alpha-blended screen-space
// quad at (x, y, w, h) -- the same safe render-state save/restore and shader-null/
// restore pattern DrawTexturedQuad above uses (see that function's own comment for
// why the shader handling is necessary), generalized to take a texture and rect
// instead of always drawing the fixed toast texture at its fixed top-right position.
// premultipliedAlpha (2026-08-25, live-reported: "any very faint 1-2px white ring from
// cutting removed entirely" -- the controller-glyph icon PNGs' own cutout edges weren't
// cropped tight enough, leaving a thin ring of semi-transparent boundary pixels that
// still carry the original (light/white) background color underneath -- confirmed by
// the user: "its clearly from when it was cut out they were cut well but im guessing
// not tight enough to avoid clippage." Standard non-premultiplied SRCALPHA/INVSRCALPHA
// blending draws those pixels' stored RGB weighted by their (low but nonzero) alpha
// regardless of what that RGB actually is -- a semi-transparent edge texel storing
// near-white RGB (leftover cutout background) blends in a visible pale fringe no
// cropping tightness fix alone can fully avoid, and D3D9's automatic mipmap generation
// (AUTOGENMIPMAP, added 2026-08-24 for icon jaggedness) makes it worse by box-averaging
// that same near-white RGB into every mip level regardless of alpha weight, visible
// whenever an icon is drawn scaled down. Fixed by premultiplying icon pixel data by its
// own alpha at load time (LoadGlyphIconTexture) -- a texel's stored RGB becomes 0 as its
// alpha approaches 0, so neither blending nor mip averaging can bleed background color in
// any more -- paired with this flag, which switches SRCBLEND from SRCALPHA to ONE (the
// correct compositing equation for already-premultiplied source data; DESTBLEND stays
// INVSRCALPHA either way). Defaults false -- every other draw through this shared
// function (solid white quads, the text-outline compositing in RenderTextToArgbBuffer,
// real .menu-asset DDS textures via MenuGfx_DrawTexturedQuad) stores genuinely straight
// alpha and would render wrong (over-darkened) if premultiplied blending were forced on
// them -- only call sites drawing a texture loaded through LoadGlyphIconTexture should
// ever pass true.
// isTextOrGlyph (2026-08-25, see mw3ncp_plugin_api.h's own SetTextGlyphColorOverride
// comment): when true AND a plugin has registered a color-override callback, `color`
// is passed through that callback before drawing -- the "text and glyphs" surface the
// bundled RGB Text example plugin uses. Default false, and every call site that
// draws solid UI chrome (white bars/panels), the custom cursor, or a real .menu DDS
// asset deliberately leaves this false -- this is specifically a cosmetic override
// for text/glyph draws, not a general rendering hook.
// True on the VISIBLE presentation pass: the current render target has the same size as the swap-chain back buffer.
// EndScene also fires for the offscreen passes (the blur/tint targets are 2048x2048 -- see the alternating
// "[overlay-hud][res-scale] real screen size=2048x2048" log lines). Drawing hints on those passes used a different
// resolution scale each time, so every hint's text texture was re-rasterised at a different font height on alternate
// EndScenes (heavy, and it showed as flicker). Hint drawing and request-consumption now happen only on the visible
// pass; requests made during offscreen passes simply wait for it. Fails open after 30 consecutive non-matching
// EndScenes so a size mismatch can never hide the overlay permanently.
static bool g_scenePassIsFinal = false; // this EndScene holds the finished picture (IsPluginFramePass, asked once per scene)
bool IsVisiblePresentationPass(void* device)
{
    typedef HRESULT(WINAPI* GetBackBuffer_t)(void* This, UINT iSwapChain, UINT iBackBuffer, DWORD Type, void** ppBackBuffer);
    static int s_consecutiveMismatch = 0;
    void** deviceVtbl = *reinterpret_cast<void***>(device);
    auto getRenderTarget = reinterpret_cast<GetRenderTarget_t>(deviceVtbl[kGetRenderTargetVtableIndex]);
    auto getBackBuffer = reinterpret_cast<GetBackBuffer_t>(deviceVtbl[18]);
    void* rt = nullptr;
    void* bb = nullptr;
    bool same = true; // fail open when the queries fail
    if (SUCCEEDED(getRenderTarget(device, 0, &rt)) && rt && SUCCEEDED(getBackBuffer(device, 0, 0, 0, &bb)) && bb) {
        SurfaceDesc rd{}, bd{};
        void** rv = *reinterpret_cast<void***>(rt);
        void** bv = *reinterpret_cast<void***>(bb);
        if (SUCCEEDED(reinterpret_cast<SurfaceGetDesc_t>(rv[kSurfaceGetDescVtableIndex])(rt, &rd)) &&
            SUCCEEDED(reinterpret_cast<SurfaceGetDesc_t>(bv[kSurfaceGetDescVtableIndex])(bb, &bd))) {
            same = (rd.Width == bd.Width && rd.Height == bd.Height);
        }
    }
    if (rt) reinterpret_cast<Release_t>((*reinterpret_cast<void***>(rt))[kSurfaceReleaseVtableIndex])(rt);
    if (bb) reinterpret_cast<Release_t>((*reinterpret_cast<void***>(bb))[kSurfaceReleaseVtableIndex])(bb);
    if (same) { s_consecutiveMismatch = 0; return true; }
#if defined(_M_X64) || defined(_WIN64)
    // Without render scale the whole picture is drawn smaller than the screen and enlarged afterwards: then it is that one.
    if (g_scenePassIsFinal) return true;
#endif
    return ++s_consecutiveMismatch >= 30;
}

// ---- Mod-wide hold + fade for hint glyphs and their text (2026-09-22, user design) -------------------------------
// The native draws that trigger our overlay hints are intermittent (extra passes, menu animations), which showed as
// flicker. Once a hint stops being detected it is held fully visible for kHintHoldMs, then faded out over kHintFadeMs;
// a hint that appears fades in over kHintFadeMs. A hint that is detected repeatedly therefore looks solid. Applied to
// every hint drawn through DrawGenericTexturedQuad(isTextOrGlyph=true) via g_hintFadeAlphaMul.
constexpr DWORD kHintHoldMs = 100;
constexpr DWORD kHintFadeMs = 50;
float g_hintFadeAlphaMul = 1.0f;
struct HintFadeState {
    DWORD lastSeenMs = 0;
    DWORD shownSinceMs = 0;
    bool visible = false;
};
// Returns the alpha (0..1) this hint should draw with this frame; 0 = do not draw.
float UpdateHintFade(HintFadeState& s, bool requestedNow, DWORD now)
{
    if (requestedNow) {
        if (!s.visible || (now - s.lastSeenMs) > kHintHoldMs + kHintFadeMs) s.shownSinceMs = now;
        s.visible = true;
        s.lastSeenMs = now;
    } else if (!s.visible) {
        return 0.0f;
    }
    const DWORD sinceSeen = now - s.lastSeenMs;
    if (sinceSeen > kHintHoldMs + kHintFadeMs) { s.visible = false; return 0.0f; }
    float outA = (sinceSeen <= kHintHoldMs) ? 1.0f : 1.0f - static_cast<float>(sinceSeen - kHintHoldMs) / static_cast<float>(kHintFadeMs);
    float inA = static_cast<float>(now - s.shownSinceMs + 8) / static_cast<float>(kHintFadeMs);
    if (inA > 1.0f) inA = 1.0f;
    if (outA < 0.0f) outA = 0.0f;
    return outA < inA ? outA : inA;
}
// Hold + fade state for each g_menuHintSlots entry, same index. Reset whenever a slot is (re)assigned to a new hint in
// RequestMenuHintOverlay, so a newly shown hint always fades in from its own start rather than inheriting another's.
HintFadeState g_menuHintFade[kMaxMenuHintSlots];

void DrawGenericTexturedQuad(void* device, void* texture, float x, float y, float w, float h, DWORD color = 0xFFFFFFFF,
                              float u0 = 0.0f, float v0 = 0.0f, float u1 = 1.0f, float v1 = 1.0f,
                              bool premultipliedAlpha = false, bool isTextOrGlyph = false)
{
    if (isTextOrGlyph && g_pluginTextGlyphColorOverride) {
        color = static_cast<DWORD>(g_pluginTextGlyphColorOverride(static_cast<unsigned long>(color)));
    }
    if (isTextOrGlyph && g_hintFadeAlphaMul < 1.0f) {
        const float m = g_hintFadeAlphaMul < 0.0f ? 0.0f : g_hintFadeAlphaMul;
        DWORD a = static_cast<DWORD>(static_cast<float>((color >> 24) & 0xFF) * m);
        if (premultipliedAlpha) {
            const DWORD r = static_cast<DWORD>(static_cast<float>((color >> 16) & 0xFF) * m);
            const DWORD g = static_cast<DWORD>(static_cast<float>((color >> 8) & 0xFF) * m);
            const DWORD b = static_cast<DWORD>(static_cast<float>(color & 0xFF) * m);
            color = (a << 24) | (r << 16) | (g << 8) | b;
        } else {
            color = (a << 24) | (color & 0x00FFFFFFu);
        }
    }
    void** deviceVtbl = *reinterpret_cast<void***>(device);
    auto setTexture = reinterpret_cast<SetTexture_t>(deviceVtbl[kSetTextureVtableIndex]);
    auto setFVF = reinterpret_cast<SetFVF_t>(deviceVtbl[kSetFVFVtableIndex]);
    auto setRenderState = reinterpret_cast<SetRenderState_t>(deviceVtbl[kSetRenderStateVtableIndex]);
    auto getRenderState = reinterpret_cast<GetRenderState_t>(deviceVtbl[kGetRenderStateVtableIndex]);
    auto setTss = reinterpret_cast<SetTextureStageState_t>(deviceVtbl[kSetTextureStageStateVtableIndex]);
    auto drawPrimitiveUP = reinterpret_cast<DrawPrimitiveUP_t>(deviceVtbl[kDrawPrimitiveUPVtableIndex]);
    auto setVertexShader = reinterpret_cast<SetVertexShader_t>(deviceVtbl[kSetVertexShaderVtableIndex]);
    auto getVertexShader = reinterpret_cast<GetVertexShader_t>(deviceVtbl[kGetVertexShaderVtableIndex]);
    auto setPixelShader = reinterpret_cast<SetPixelShader_t>(deviceVtbl[kSetPixelShaderVtableIndex]);
    auto getPixelShader = reinterpret_cast<GetPixelShader_t>(deviceVtbl[kGetPixelShaderVtableIndex]);
    auto getSamplerState = reinterpret_cast<GetSamplerState_t>(deviceVtbl[kGetSamplerStateVtableIndex]);
    auto setSamplerState = reinterpret_cast<SetSamplerState_t>(deviceVtbl[kSetSamplerStateVtableIndex]);

    DWORD oldZEnable = 0, oldLighting = 0, oldAlphaBlend = 0, oldSrcBlend = 0, oldDestBlend = 0, oldCull = 0;
    getRenderState(device, kD3DRS_ZENABLE, &oldZEnable);
    getRenderState(device, kD3DRS_LIGHTING, &oldLighting);
    getRenderState(device, kD3DRS_ALPHABLENDENABLE, &oldAlphaBlend);
    getRenderState(device, kD3DRS_SRCBLEND, &oldSrcBlend);
    getRenderState(device, kD3DRS_DESTBLEND, &oldDestBlend);
    getRenderState(device, kD3DRS_CULLMODE, &oldCull);

    // Jaggedness fix, 2026-08-24: this function never touched sampler filtering at all, so every
    // draw through it (glyph icons, hint text, everything else routed here) inherited whatever
    // state happened to be left over from elsewhere -- D3D9's real default is POINT (blocky
    // nearest-neighbor) for MAG/MIN and NONE for MIP, a much bigger jaggedness cause than the
    // missing mip chain fixed in LoadGlyphIconTexture above; scaling a texture down under POINT
    // sampling aliases hard on fine detail. Save/restore around the draw, same convention this
    // file's own blur code (further down) already uses for the identical reason ("later draws this
    // same frame... aren't left filtering differently") -- LINEAR is safe and always preferable to
    // POINT for this file's actual use (2D UI overlay quads, never intentionally pixel-art style).
    DWORD oldMagFilter = kD3DTEXF_POINT, oldMinFilter = kD3DTEXF_POINT, oldMipFilter = 0;
    getSamplerState(device, 0, kD3DSAMP_MAGFILTER, &oldMagFilter);
    getSamplerState(device, 0, kD3DSAMP_MINFILTER, &oldMinFilter);
    getSamplerState(device, 0, kD3DSAMP_MIPFILTER, &oldMipFilter);
    setSamplerState(device, 0, kD3DSAMP_MAGFILTER, kD3DTEXF_LINEAR);
    setSamplerState(device, 0, kD3DSAMP_MINFILTER, kD3DTEXF_LINEAR);
    setSamplerState(device, 0, kD3DSAMP_MIPFILTER, kD3DTEXF_LINEAR);

    void* oldVertexShader = nullptr;
    void* oldPixelShader = nullptr;
    getVertexShader(device, &oldVertexShader);
    getPixelShader(device, &oldPixelShader);
    setVertexShader(device, nullptr);
    setPixelShader(device, nullptr);

    setRenderState(device, kD3DRS_ZENABLE, kD3DZB_FALSE);
    setRenderState(device, kD3DRS_LIGHTING, FALSE);
    setRenderState(device, kD3DRS_ALPHABLENDENABLE, TRUE);
    setRenderState(device, kD3DRS_SRCBLEND, premultipliedAlpha ? kD3DBLEND_ONE : kD3DBLEND_SRCALPHA);
    setRenderState(device, kD3DRS_DESTBLEND, kD3DBLEND_INVSRCALPHA);
    setRenderState(device, kD3DRS_CULLMODE, kD3DCULL_NONE);

    setTss(device, 0, kD3DTSS_COLOROP, kD3DTOP_MODULATE);
    setTss(device, 0, kD3DTSS_COLORARG1, kD3DTA_TEXTURE);
    setTss(device, 0, kD3DTSS_COLORARG2, kD3DTA_DIFFUSE);
    setTss(device, 0, kD3DTSS_ALPHAOP, kD3DTOP_MODULATE);
    setTss(device, 0, kD3DTSS_ALPHAARG1, kD3DTA_TEXTURE);
    setTss(device, 0, kD3DTSS_ALPHAARG2, kD3DTA_DIFFUSE);
    setTss(device, 1, kD3DTSS_COLOROP, kD3DTOP_DISABLE);

    setTexture(device, 0, texture);
    setFVF(device, kFVF);

    ScreenVertex verts[4] = {
        { x - 0.5f,     y - 0.5f,     0.0f, 1.0f, color, u0, v0 },
        { x + w - 0.5f, y - 0.5f,     0.0f, 1.0f, color, u1, v0 },
        { x - 0.5f,     y + h - 0.5f, 0.0f, 1.0f, color, u0, v1 },
        { x + w - 0.5f, y + h - 0.5f, 0.0f, 1.0f, color, u1, v1 },
    };
    drawPrimitiveUP(device, kD3DPT_TRIANGLESTRIP, 2, verts, sizeof(ScreenVertex));
    setTexture(device, 0, nullptr);
    setRenderState(device, kD3DRS_ZENABLE, oldZEnable);
    setRenderState(device, kD3DRS_LIGHTING, oldLighting);
    setRenderState(device, kD3DRS_ALPHABLENDENABLE, oldAlphaBlend);
    setRenderState(device, kD3DRS_SRCBLEND, oldSrcBlend);
    setRenderState(device, kD3DRS_DESTBLEND, oldDestBlend);
    setRenderState(device, kD3DRS_CULLMODE, oldCull);
    setSamplerState(device, 0, kD3DSAMP_MAGFILTER, oldMagFilter);
    setSamplerState(device, 0, kD3DSAMP_MINFILTER, oldMinFilter);
    setSamplerState(device, 0, kD3DSAMP_MIPFILTER, oldMipFilter);

    setVertexShader(device, oldVertexShader);
    setPixelShader(device, oldPixelShader);
    if (oldVertexShader) {
        void** vtbl = *reinterpret_cast<void***>(oldVertexShader);
        reinterpret_cast<Release_t>(vtbl[kSurfaceReleaseVtableIndex])(oldVertexShader);
    }
    if (oldPixelShader) {
        void** vtbl = *reinterpret_cast<void***>(oldPixelShader);
        reinterpret_cast<Release_t>(vtbl[kSurfaceReleaseVtableIndex])(oldPixelShader);
    }
}

// Near-duplicate of DrawGenericTexturedQuad above, with independent LEFT/RIGHT vertex
// colors instead of one uniform color -- issue #66 restyle (2026-08-05), for the real
// console's own horizontal gradient highlight bar behind the focused row (bright near
// the panel's left edge, fading out toward the right). Deliberately a separate
// function rather than a refactor of the proven, heavily-used DrawGenericTexturedQuad
// (same "don't risk a shared refactor" reasoning as this file's other near-duplicate
// draw functions, e.g. DrawOneGameplayHintSlot/DrawOneMenuHintSlot's own comment).
void DrawGradientQuad(void* device, void* texture, float x, float y, float w, float h,
                        DWORD colorLeft, DWORD colorRight)
{
    void** deviceVtbl = *reinterpret_cast<void***>(device);
    auto setTexture = reinterpret_cast<SetTexture_t>(deviceVtbl[kSetTextureVtableIndex]);
    auto setFVF = reinterpret_cast<SetFVF_t>(deviceVtbl[kSetFVFVtableIndex]);
    auto setRenderState = reinterpret_cast<SetRenderState_t>(deviceVtbl[kSetRenderStateVtableIndex]);
    auto getRenderState = reinterpret_cast<GetRenderState_t>(deviceVtbl[kGetRenderStateVtableIndex]);
    auto setTss = reinterpret_cast<SetTextureStageState_t>(deviceVtbl[kSetTextureStageStateVtableIndex]);
    auto drawPrimitiveUP = reinterpret_cast<DrawPrimitiveUP_t>(deviceVtbl[kDrawPrimitiveUPVtableIndex]);
    auto setVertexShader = reinterpret_cast<SetVertexShader_t>(deviceVtbl[kSetVertexShaderVtableIndex]);
    auto getVertexShader = reinterpret_cast<GetVertexShader_t>(deviceVtbl[kGetVertexShaderVtableIndex]);
    auto setPixelShader = reinterpret_cast<SetPixelShader_t>(deviceVtbl[kSetPixelShaderVtableIndex]);
    auto getPixelShader = reinterpret_cast<GetPixelShader_t>(deviceVtbl[kGetPixelShaderVtableIndex]);

    DWORD oldZEnable = 0, oldLighting = 0, oldAlphaBlend = 0, oldSrcBlend = 0, oldDestBlend = 0, oldCull = 0;
    getRenderState(device, kD3DRS_ZENABLE, &oldZEnable);
    getRenderState(device, kD3DRS_LIGHTING, &oldLighting);
    getRenderState(device, kD3DRS_ALPHABLENDENABLE, &oldAlphaBlend);
    getRenderState(device, kD3DRS_SRCBLEND, &oldSrcBlend);
    getRenderState(device, kD3DRS_DESTBLEND, &oldDestBlend);
    getRenderState(device, kD3DRS_CULLMODE, &oldCull);

    void* oldVertexShader = nullptr;
    void* oldPixelShader = nullptr;
    getVertexShader(device, &oldVertexShader);
    getPixelShader(device, &oldPixelShader);
    setVertexShader(device, nullptr);
    setPixelShader(device, nullptr);

    setRenderState(device, kD3DRS_ZENABLE, kD3DZB_FALSE);
    setRenderState(device, kD3DRS_LIGHTING, FALSE);
    setRenderState(device, kD3DRS_ALPHABLENDENABLE, TRUE);
    setRenderState(device, kD3DRS_SRCBLEND, kD3DBLEND_SRCALPHA);
    setRenderState(device, kD3DRS_DESTBLEND, kD3DBLEND_INVSRCALPHA);
    setRenderState(device, kD3DRS_CULLMODE, kD3DCULL_NONE);

    setTss(device, 0, kD3DTSS_COLOROP, kD3DTOP_MODULATE);
    setTss(device, 0, kD3DTSS_COLORARG1, kD3DTA_TEXTURE);
    setTss(device, 0, kD3DTSS_COLORARG2, kD3DTA_DIFFUSE);
    setTss(device, 0, kD3DTSS_ALPHAOP, kD3DTOP_MODULATE);
    setTss(device, 0, kD3DTSS_ALPHAARG1, kD3DTA_TEXTURE);
    setTss(device, 0, kD3DTSS_ALPHAARG2, kD3DTA_DIFFUSE);
    setTss(device, 1, kD3DTSS_COLOROP, kD3DTOP_DISABLE);

    setTexture(device, 0, texture);
    setFVF(device, kFVF);

    ScreenVertex verts[4] = {
        { x - 0.5f,     y - 0.5f,     0.0f, 1.0f, colorLeft,  0.0f, 0.0f },
        { x + w - 0.5f, y - 0.5f,     0.0f, 1.0f, colorRight, 1.0f, 0.0f },
        { x - 0.5f,     y + h - 0.5f, 0.0f, 1.0f, colorLeft,  0.0f, 1.0f },
        { x + w - 0.5f, y + h - 0.5f, 0.0f, 1.0f, colorRight, 1.0f, 1.0f },
    };
    drawPrimitiveUP(device, kD3DPT_TRIANGLESTRIP, 2, verts, sizeof(ScreenVertex));

    setTexture(device, 0, nullptr);
    setRenderState(device, kD3DRS_ZENABLE, oldZEnable);
    setRenderState(device, kD3DRS_LIGHTING, oldLighting);
    setRenderState(device, kD3DRS_ALPHABLENDENABLE, oldAlphaBlend);
    setRenderState(device, kD3DRS_SRCBLEND, oldSrcBlend);
    setRenderState(device, kD3DRS_DESTBLEND, oldDestBlend);
    setRenderState(device, kD3DRS_CULLMODE, oldCull);

    setVertexShader(device, oldVertexShader);
    setPixelShader(device, oldPixelShader);
    if (oldVertexShader) {
        void** vtbl = *reinterpret_cast<void***>(oldVertexShader);
        reinterpret_cast<Release_t>(vtbl[kSurfaceReleaseVtableIndex])(oldVertexShader);
    }
    if (oldPixelShader) {
        void** vtbl = *reinterpret_cast<void***>(oldPixelShader);
        reinterpret_cast<Release_t>(vtbl[kSurfaceReleaseVtableIndex])(oldPixelShader);
    }
}

// Consumes the pending icon request (if any was made since the last EndScene) and
// draws it -- clears the "requested this frame" flag unconditionally afterward so a
// hint that stops resolving stops showing its icon within one frame, with no separate
// teardown call needed from the caller's side.
void DrawGlyphIconIfRequested(void* device)
{
    if (!g_pendingIconRequestedThisFrame) return;
    g_pendingIconRequestedThisFrame = false; // consume regardless of outcome below

    void* texture = nullptr;
    int texW = 0, texH = 0;
    if (!GetOrLoadGlyphIconTexture(device, g_pendingIconAssetName, texture, texW, texH)) return;
    DrawGenericTexturedQuad(device, texture, g_pendingIconX, g_pendingIconY, g_pendingIconW, g_pendingIconH,
                              0xFFFFFFFF, 0.0f, 0.0f, 1.0f, 1.0f, /*premultipliedAlpha=*/true, /*isTextOrGlyph=*/true);
}

// Gameplay hint position editor (2026-08-24 rewrite, live-reported: "we should use
// the glyph editor but make it detect gameplay so we can use it on the text and
// glyphs there too" -- then, after a first single-nudge attempt, "no placeholder,
// you need to do it like we did the menu glyphs and text, also this better support
// text moving too") -- mirrors DrawAndEditDiagramAnchors/the menu glyph editor's own
// icon+text split exactly: TWO independently-draggable handles per hint, not one
// combined nudge. Deliberately works ONLY on whatever hint is REALLY showing this
// frame (this whole struct/function is only ever consulted from inside
// DrawOneGameplayHintSlot, itself only called for a slot with requestedThisFrame
// true) -- no synthesized placeholder, same "edit the real thing" principle the menu
// editor already follows for real menu items. Keyed by (slotId, fontRole) since a
// slot's own visual position legitimately differs between font roles (e.g.
// Interact's Condensed-role throwback/turret text vs its Default-role buy/pickup
// text are different widths and may want different placement).
namespace {
struct GameplayHintEditNudge {
    bool used = false;
    GameplayHintSlotId slotId = GameplayHintSlotId::Interact;
    FontRole fontRole = FontRole::Default;
    float textNudgeX = 0.0f, textNudgeY = 0.0f; // moves prefix+icon+suffix+topLine together (the row anchor)
    float iconNudgeX = 0.0f, iconNudgeY = 0.0f; // ADDITIONAL, independent fine-adjustment for the icon only
};
// 2026-08-25 (live-reported bug: "the mantle drag doesnt work"): was 8, sized for the
// pre-Mantle "3 slots x 2 roles = 6 real combos, some headroom" world. Mantle got its
// own GameplayHintSlotId the same day (see this file's own Mantle-slot-separation
// history), making it 4 slots x 2 roles = 8 real combos -- exactly at capacity, zero
// headroom. FindOrCreateGameplayHintEditNudge returns nullptr once the table is full;
// if Interact/ReadyUp/Reload happened to claim all 8 combos first in a given session
// (e.g. Interact used with both FontRoles), Mantle's own request silently got nullptr
// back, and the drag-handle code below skips entirely on a null editNudge -- no crash,
// just a Mantle handle that never appears/responds. Bumped to 16 -- real headroom this
// time, not a repeat of the same "sized exactly to the current combo count" mistake.
constexpr int kGameplayHintEditNudgeMax = 16;
GameplayHintEditNudge g_gameplayHintEditNudges[kGameplayHintEditNudgeMax];

// Per-(slotId, fontRole) snapshot of the handle's own current (base + nudge) position, refreshed every frame
// that slot draws -- Core API v5's GetGameplayHintDrawPosition reads this so dev_plugins/glyph_editor can
// hit-test/drag against the exact same position DrawOneGameplayHintSlot just drew at, without the core mod
// itself doing any mouse/hit-test work anymore (see CacheGameplayHintTextHandleX64/IconHandleX64 below).
struct GameplayHintHandleSnapshot {
    bool textValid = false, iconValid = false;
    float textX = 0.0f, textY = 0.0f, iconX = 0.0f, iconY = 0.0f;
};
GameplayHintHandleSnapshot g_gameplayHintHandleSnapshots[kGameplayHintSlotCount][2]; // [slotId][fontRole]

GameplayHintEditNudge* FindOrCreateGameplayHintEditNudge(GameplayHintSlotId slotId, FontRole fontRole)
{
    for (auto& n : g_gameplayHintEditNudges) {
        if (n.used && n.slotId == slotId && n.fontRole == fontRole) return &n;
    }
    for (auto& n : g_gameplayHintEditNudges) {
        if (!n.used) {
            n.used = true;
            n.slotId = slotId;
            n.fontRole = fontRole;
            // Real, F3-exported, live-calibrated default (2026-08-25) -- baked in
            // here so it applies every session without needing the F2 editor
            // re-run each launch. Confirmed live via the exported value:
            // "Interact + Default: textNudge=(-0.5f, -3.0f) iconNudge=(0.0f, 0.0f)".
            // iconNudge intentionally left at its zero default -- the icon's own
            // base position is derived from cursorX AFTER textNudge is applied
            // (see DrawOneGameplayHintSlot's own comment), so it automatically
            // follows the text to the correct final spot with no separate icon
            // offset needed for this calibration.
            if (slotId == GameplayHintSlotId::Interact && fontRole == FontRole::Default) {
                n.textNudgeX = -0.5f;
                n.textNudgeY = -3.0f;
            }
            // Mantle's own F3-exported calibration (2026-08-25, captured right after
            // the drag-handle fix -- see known_issues.md issue #81) -- confirmed live
            // via the exported value: "Mantle + Default: textNudge=(-35.0f, 1.0f)
            // iconNudge=(0.0f, 0.0f)". Same "iconNudge left at zero" reasoning as
            // Interact above -- the icon follows textNudge automatically.
            if (slotId == GameplayHintSlotId::Mantle && fontRole == FontRole::Default) {
                n.textNudgeX = -35.0f;
                n.textNudgeY = 1.0f;
            }
            return &n;
        }
    }
    return nullptr; // table full -- shouldn't happen at 8 real combos / 16 slots
}
} // namespace

} // namespace -- closes the FILE-WIDE anonymous namespace opened near the top of
                  // this file (line 97) too, not just the small one just above --
                  // AppendGameplayHintEditExport needs real external linkage
                  // (analog_input_hooks.cpp calls it), which a function defined
                  // inside ANY anonymous namespace, nested or not, can never have.
                  // Reopened again right after this function ends, below.

// Core API v5 (2026-12-15) -- the dev_plugins/glyph_editor plugin's own surface onto the gameplay-hint nudge
// system, now that the F2/F3 drag editor itself has moved out. Slot/role are plain strings (matching
// GameplayHintSlotId/FontRole's own established export naming, not the enum's numeric value, since that's an
// internal implementation detail this API shouldn't expose as if it were stable). All extern "C", external
// linkage, same "close/reopen the file-wide anonymous namespace" technique this file already documents and uses
// elsewhere for a cross-file call (AppendGameplayHintEditExport used to need it for the identical reason).

bool ParseGameplayHintSlotName(const char* name, GameplayHintSlotId& out)
{
    if (!name) return false;
    if (_stricmp(name, "Interact") == 0) { out = GameplayHintSlotId::Interact; return true; }
    if (_stricmp(name, "ReadyUp") == 0) { out = GameplayHintSlotId::ReadyUp; return true; }
    if (_stricmp(name, "Reload") == 0) { out = GameplayHintSlotId::Reload; return true; }
    if (_stricmp(name, "Mantle") == 0) { out = GameplayHintSlotId::Mantle; return true; }
    if (_stricmp(name, "Qte") == 0) { out = GameplayHintSlotId::Qte; return true; }
    return false;
}
FontRole ParseFontRoleName(const char* name)
{
    return (name && _stricmp(name, "Condensed") == 0) ? FontRole::Condensed : FontRole::Default;
}

extern "C" void CacheGameplayHintTextHandleX64(GameplayHintSlotId slotId, FontRole fontRole, float x, float y)
{
    auto& snap = g_gameplayHintHandleSnapshots[static_cast<int>(slotId)][fontRole == FontRole::Condensed ? 1 : 0];
    snap.textValid = true;
    snap.textX = x;
    snap.textY = y;
}
extern "C" void CacheGameplayHintIconHandleX64(GameplayHintSlotId slotId, FontRole fontRole, float x, float y)
{
    auto& snap = g_gameplayHintHandleSnapshots[static_cast<int>(slotId)][fontRole == FontRole::Condensed ? 1 : 0];
    snap.iconValid = true;
    snap.iconX = x;
    snap.iconY = y;
}

extern "C" int GetGameplayHintDrawPositionX64_Exported(const char* slotName, const char* roleName, float* outTextX,
                                                          float* outTextY, float* outIconX, float* outIconY)
{
    GameplayHintSlotId slotId;
    if (!ParseGameplayHintSlotName(slotName, slotId) || !outTextX || !outTextY || !outIconX || !outIconY) return 0;
    const auto& snap = g_gameplayHintHandleSnapshots[static_cast<int>(slotId)]
                                                      [ParseFontRoleName(roleName) == FontRole::Condensed ? 1 : 0];
    if (!snap.textValid && !snap.iconValid) return 0;
    *outTextX = snap.textX; *outTextY = snap.textY; *outIconX = snap.iconX; *outIconY = snap.iconY;
    return 1;
}
extern "C" int GetGameplayHintNudgeX64_Exported(const char* slotName, const char* roleName, float* outTextNudgeX,
                                                   float* outTextNudgeY, float* outIconNudgeX, float* outIconNudgeY)
{
    GameplayHintSlotId slotId;
    if (!ParseGameplayHintSlotName(slotName, slotId) || !outTextNudgeX || !outTextNudgeY || !outIconNudgeX ||
        !outIconNudgeY)
        return 0;
    GameplayHintEditNudge* n = FindOrCreateGameplayHintEditNudge(slotId, ParseFontRoleName(roleName));
    if (!n) return 0;
    *outTextNudgeX = n->textNudgeX; *outTextNudgeY = n->textNudgeY;
    *outIconNudgeX = n->iconNudgeX; *outIconNudgeY = n->iconNudgeY;
    return 1;
}
extern "C" void SetGameplayHintNudgeX64_Exported(const char* slotName, const char* roleName, float textNudgeX,
                                                    float textNudgeY, float iconNudgeX, float iconNudgeY)
{
    GameplayHintSlotId slotId;
    if (!ParseGameplayHintSlotName(slotName, slotId)) return;
    GameplayHintEditNudge* n = FindOrCreateGameplayHintEditNudge(slotId, ParseFontRoleName(roleName));
    if (!n) return;
    n->textNudgeX = textNudgeX; n->textNudgeY = textNudgeY;
    n->iconNudgeX = iconNudgeX; n->iconNudgeY = iconNudgeY;
}

namespace { // reopens the same file-wide anonymous namespace closed just above --
            // everything from here back to its real close (this file's own line
            // 4020, unchanged by this edit) stays internal-linkage exactly as before.

// Draws prefix-text + real controller-glyph icon + suffix-text sequentially at
// (slot.x, slot.y), all self-rendered (see the big comment above GameplayHintSlot) --
// consumed once per frame like the plain icon overlay above, must be re-requested
// every frame to keep showing. Deliberately a near-duplicate of DrawOneMenuHintSlot's
// layout math further down, same reasoning as that function's own comment: this path
// is proven/live-tested and a shared refactor isn't worth the risk right now.
void DrawOneGameplayHintSlot(void* device, GameplayHintSlot& slot, GameplayHintSlotId slotId, float scaleX, float scaleY)
{
    // Live-reported 2026-07-31 (second round, 1440p): still wrong even after the first
    // scale-factor pass. Per explicit direction: "let's not make res a factor except
    // for size scaling, and just do things proportional to the edges + centre of the
    // screen." Every position/size value fed into this function (g_pendingHintX/Y,
    // kIconGap, kHintIconSize, etc.) is authored against a fixed 1920x1080 reference --
    // scaleX/scaleY convert that reference fraction directly against the REAL current
    // screen size, so "698 out of 1080" always lands at the same fraction of the real
    // screen's height regardless of resolution (proportional to the edges), and every
    // SIZE constant grows/shrinks by the same fraction. GetResolutionScale itself was
    // also switched from the window's GetClientRect (unreliable -- this old engine's
    // real backbuffer isn't guaranteed to match the window's client area) to the
    // device's actual GetViewport (ground truth for the pixel space our own quads draw
    // into) -- see its own comment in overlay_hud.h for why that switch mattered.
    // Live-reported 2026-08-08 (640x480/800x600): "gameplay hints other than Reload
    // broken... majorly malformed." Root cause: POSITION (x*scaleX, y*scaleY) was
    // already correct -- per-axis scaling against each axis's own real edge is a
    // pure proportional position, exactly matching this function's own "proportional
    // to the edges" philosophy above. The bug was using that SAME per-axis pair for
    // SIZE (w*scaleX, h*scaleY) -- a fixed-aspect glyph icon PNG gets visibly
    // stretched/squished whenever scaleX != scaleY (any non-16:9 resolution), which
    // reads as "malformed," not just "in the wrong spot." Reload (the one hint using
    // centerOnScreen=true, a width-ratio rather than a fixed design-space X) stayed
    // positioned correctly even with the same icon distortion -- consistent with
    // this being a SIZE bug. Fixed: size now uses ONE uniform value for both w and h
    // (see GetUniformSizeScale's own header comment), position unchanged.
    float uniformScale = scaleX < scaleY ? scaleX : scaleY;
    // QTE prompts (issue #78) draw through this same slot system but at a much larger
    // DESTINATION size -- see kQteHintScale's own comment (why this scales the drawn
    // quads, not the rendered font height/atlas). Every design-space size below (icon,
    // gap, drawn text width/height, layout-advance amounts) is scaled by this factor;
    // measured/UV widths that index into the actual rendered texture stay unscaled.
    float hintScale = (slotId == GameplayHintSlotId::Qte) ? kQteHintScale : 1.0f;
    // isTextOrGlyph defaults true here (not exposed as a caller-choosable param) --
    // every draw that goes through THIS lambda, in this function, is either hint
    // text or a hint icon; nothing else is ever drawn through it. See
    // DrawGenericTexturedQuad's own isTextOrGlyph comment for the full contract.
    auto drawScaledQuad = [&](void* texture, float x, float y, float w, float h, DWORD color,
                               float u0 = 0.0f, float v0 = 0.0f, float u1 = 1.0f, float v1 = 1.0f,
                               bool premultipliedAlpha = false) {
        DrawGenericTexturedQuad(device, texture, x * scaleX, y * scaleY, w * uniformScale, h * uniformScale, color, u0, v0, u1, v1, premultipliedAlpha, /*isTextOrGlyph=*/true);
    };

    if (!EnsureLeftAlignedTextTexture(device, slot.prefixTexture, slot.prefixRenderedFor,
                                       sizeof(slot.prefixRenderedFor), slot.prefixText,
                                       slot.prefixLastFontHeight, kHintFontHeightPx, slot.fontRole)) return;
    slot.prefixMeasuredWidth = MeasureTextWidthPx(slot.prefixText, g_modConfig.overlayFontItalic, kHintFontHeightPx, slot.fontRole);

    if (!EnsureLeftAlignedTextTexture(device, slot.suffixTexture, slot.suffixRenderedFor,
                                       sizeof(slot.suffixRenderedFor), slot.suffixText,
                                       slot.suffixLastFontHeight, kHintFontHeightPx, slot.fontRole)) return;
    slot.suffixMeasuredWidth = MeasureTextWidthPx(slot.suffixText, g_modConfig.overlayFontItalic, kHintFontHeightPx, slot.fontRole);

    void* iconTexture = nullptr;
    int iconTexW = 0, iconTexH = 0;
    bool haveIcon = GetOrLoadGlyphIconTexture(device, slot.assetName, iconTexture, iconTexW, iconTexH);
    // Live-reported 2026-07-31: RB/R1 (a real 94x54 wide rectangle, unlike X/A's
    // roughly-square ~70x70/70x71 source art) looked squished -- forcing every icon
    // into the same fixed square box distorted its real aspect ratio. Height stays
    // fixed at kHintIconSize (consistent visual weight against the text regardless of
    // which icon); width is derived from the source PNG's own real dimensions
    // (iconTexW/iconTexH, already read by GetOrLoadGlyphIconTexture) so wide icons
    // stay wide instead of being squeezed into a square.
    float iconDrawWidth = kHintIconSize * hintScale;
    float iconDrawHeight = kHintIconSize * hintScale;
    if (haveIcon && iconTexH > 0) {
        iconDrawWidth = iconDrawHeight * (static_cast<float>(iconTexW) / static_cast<float>(iconTexH));
    }

    // Live-reported 2026-07-31: the space between the icon and the following text
    // read as "massive" -- pixel-measured against a real screenshot (buy-station
    // hint): icon's own visible right edge to the real text's visible left edge was
    // ~26px for a ~36px-wide icon, clearly disproportionate. Two contributing causes,
    // both fixed here: (1) RenderMaskLuminance always draws with an 8px left margin
    // (fine for the toast's own right-aligned use, where it sits on the far side from
    // the visible edge that matters) -- for these LEFT-aligned segments it added dead
    // space directly where the icon meets text. kHintTextRenderLeftMarginPx lets the
    // UV sample SKIP that known-empty leading margin instead of shifting the
    // destination quad, so the visible glyph starts right at the quad's own left edge.
    // (2) kIconGap itself was more generous (8px) than actually needed once (1) is
    // fixed -- reduced to a tighter, still-readable gap.
    float iconGap = 3.0f * hintScale; // was a fixed constexpr kIconGap -- now scales with hintScale
    constexpr int kHintTextRenderLeftMarginPx = kTextRenderMarginPx; // matches RenderMaskLuminance's own left inset
    // Pixel-measured 2026-07-31 (round 6, against the real static " Model 1887" HUD
    // text via direct screenshot pixel scanning): g_pendingHintY is the caller's
    // intended VERTICAL CENTER of the line (matching the same real HUD element's own
    // measured center), not the top of the drawn box -- text quads below derive their
    // top from this center by subtracting half the canvas height, same convention the
    // icon already used. The drawn quad's own height is kTextureHeight * hintScale (see
    // the drawScaledQuad calls below), so the half-height subtracted here must match.
    float iconVerticalCenter = slot.y;
    float textQuadTop = slot.y - static_cast<float>(kTextureHeight) * hintScale * 0.5f;

    // Live-tested 2026-07-31: the plain measured width clipped the last character of
    // a segment (e.g. the "s" in "Press") -- RenderMaskLuminance always draws with an
    // 8px left margin GetTextExtentPoint32A's measurement doesn't include, and italic
    // slant can extend a little past its own nominal advance width. kHintTextWidthMarginPx
    // pads the DRAWN width (not the cursor advance -- see cursorX below, which still
    // uses the plain measured width so the next piece isn't pushed too far right) so
    // the crop includes the real trailing pixels.
    int prefixDrawWidth = slot.prefixMeasuredWidth > 0 ? slot.prefixMeasuredWidth + kHintTextWidthMarginPx : 0;
    int suffixDrawWidth = slot.suffixMeasuredWidth > 0 ? slot.suffixMeasuredWidth + kHintTextWidthMarginPx : 0;

    float cursorX = slot.x;
    if (slot.centerOnScreen) {
        // Live-reported 2026-07-31: several hints (pickup/swap, and now buy-station
        // too) read better horizontally CENTERED on screen than left-anchored at the
        // game's own real x. Uses the total real (unpadded) content width -- prefix +
        // gap + icon + gap + suffix -- not the padded draw widths. Content width is
        // computed in DESIGN-space pixels (same as everything else here); the real
        // screen width is real pixels, so it's converted to design-space (divided by
        // scaleX) before centering against it -- otherwise this would silently mix
        // the two spaces and mis-center on any non-1080p resolution.
        float totalContentWidth = static_cast<float>(slot.prefixMeasuredWidth) * hintScale + iconGap
            + (haveIcon ? iconDrawWidth + iconGap : 0.0f)
            + static_cast<float>(slot.suffixMeasuredWidth) * hintScale;
        // Uses the SAME real-screen-size source as scaleX/scaleY above (GetViewport,
        // not a separate GetClientRect call) -- two different sources for "real screen
        // width" disagreeing with each other would silently break centering on its own.
        int screenWidthPx = 1920, screenHeightPxUnused = 1080;
        GetRealScreenSize(device, screenWidthPx, screenHeightPxUnused);
        float screenWidthDesign = static_cast<float>(screenWidthPx) / scaleX;
        cursorX = (screenWidthDesign - totalContentWidth) * 0.5f;
    }
    // Gameplay hint position editor (2026-08-24) -- see AppendGameplayHintEditExport's
    // own big comment above for the full design. baseCursorX/baseIconVerticalCenter
    // are the UN-NUDGED positions computed above (real native/centered layout);
    // editNudge holds this (slotId, fontRole)'s persistent drag offset. Hit-test/drag
    // for the TEXT handle happens here, against wherever it's CURRENTLY sitting
    // (base + the nudge from any earlier frame/drag) -- same "drag from where it
    // visually is" convention the menu editor and diagram editor both already use.
    // The ICON handle's own hit-test/drag happens later, right where the icon
    // actually draws, since ITS current position also depends on the (separate)
    // iconNudge applied there.
    float baseCursorX = cursorX;
    float baseIconVerticalCenter = iconVerticalCenter;
    GameplayHintEditNudge* editNudge = FindOrCreateGameplayHintEditNudge(slotId, slot.fontRole);
    // The actual F2/F3 drag editor moved to dev_plugins/glyph_editor (2026-12-15) -- this function keeps
    // computing and applying editNudge's real textNudge/iconNudge (shipped calibration data, not dev-only) and
    // now just caches the handle's current (base + nudge) position for CacheGameplayHintTextHandleX64 below, so
    // the plugin can hit-test/drag against it and write a new nudge back through Core API's SetGameplayHintNudge.
    if (editNudge) {
        CacheGameplayHintTextHandleX64(slotId, slot.fontRole, baseCursorX + editNudge->textNudgeX,
                                         baseIconVerticalCenter + editNudge->textNudgeY);
    }
    float textNudgeX = editNudge ? editNudge->textNudgeX : 0.0f;
    float textNudgeY = editNudge ? editNudge->textNudgeY : 0.0f;
    cursorX += textNudgeX;
    textQuadTop += textNudgeY;
    iconVerticalCenter += textNudgeY;

    float lineStartX = cursorX; // captured before prefix/icon/suffix advance it -- see the optional top line below

    // Live-reported 2026-07-31: still mis-positioned at 1440p even with scaleX/scaleY
    // wired through -- logged once per distinct (assetName, design cursorX/Y, scale)
    // combination so a live repro's proxy_d3d9.log can be compared directly against a
    // pixel-measured screenshot, instead of guessing at another fix blind.
    //
    // BUG FOUND AND FIXED 2026-09-22, live perf investigation ("lags a shit ton...
    // taking actual player damage"): this dedup used ONE shared static key across
    // EVERY hint slot (Mantle/Interact/Pickup/ReadyUp/Reload/...), unconditionally,
    // no toggle gating it at all. This is the EXACT bug class already found and
    // fixed once on the -x86 line (legacy known_issues.md: `HudGlyphPositionLogging`'s
    // own single-last-value dedup produced 423,063 log lines in one combat session,
    // directly explaining a live report worded almost identically to this one --
    // "stutter when we get shot or are approaching enemies", since combat is exactly
    // when multiple distinct HUD/hint elements churn fastest, and a dedup keyed to
    // only the SINGLE most recent value re-fires on every slot switch instead of
    // actually deduplicating anything). Fixed the same way x86's own fix did: a real
    // per-slot seen-set (indexed by slotId, matching this file's own existing
    // per-slot array convention, e.g. s_gpFade in DrawGameplayHintSlotsIfRequested)
    // instead of one key shared across every distinct hint family.
    {
        static char s_lastLoggedKeyPerSlot[kGameplayHintSlotCount][96] = {};
        char* lastLoggedKey = s_lastLoggedKeyPerSlot[static_cast<int>(slotId)];
        // 2026-09-13 safety hardening: theoretical worst-case %f width for a pathological
        // float magnitude exceeds this buffer's old size -- practically these are always
        // sane screen/design-space coordinates, never attacker/game-text-controlled, but
        // sized generously above the true worst case anyway per this project's own
        // established convention (cheap insurance, not a response to an observed crash
        // here specifically).
        char key[160];
        sprintf_s(key, "%s|%.1f|%.1f|%.4f|%.4f", slot.assetName, cursorX, slot.y, scaleX, scaleY);
        if (strncmp(lastLoggedKey, key, 96 - 1) != 0) {
            strncpy_s(lastLoggedKey, 96, key, _TRUNCATE);
            // 2026-09-13 safety hardening: same rationale as the `key` buffer above --
            // padded above the theoretical worst case for six %f substitutions, cheap
            // insurance rather than a response to an observed crash here specifically.
            char buf[320];
            sprintf_s(buf, "[overlay-hud][res-scale] hint asset=%s designCursorX=%.1f designHintY=%.1f "
                             "scaleX=%.4f scaleY=%.4f -> screenX=%.1f screenY=%.1f",
                       slot.assetName, cursorX, slot.y, scaleX, scaleY,
                       cursorX * scaleX, slot.y * scaleY);
            LogFromController(buf);
        }
    }

    if (prefixDrawWidth > 0) {
        float prefixU0 = static_cast<float>(kHintTextRenderLeftMarginPx) / static_cast<float>(kTextureWidth);
        float prefixU1 = static_cast<float>(kHintTextRenderLeftMarginPx + prefixDrawWidth) / static_cast<float>(kTextureWidth);
        drawScaledQuad(slot.prefixTexture, cursorX, textQuadTop,
            static_cast<float>(prefixDrawWidth) * hintScale, static_cast<float>(kTextureHeight) * hintScale,
            0xFFFFFFFF, prefixU0, 0.0f, prefixU1, 1.0f);
        cursorX += static_cast<float>(slot.prefixMeasuredWidth) * hintScale + iconGap;
    }

    if (haveIcon) {
        DWORD iconColor = 0xFFFFFFFF;
        if (slot.flashIcon) {
            // Console-style Reload prompt (live-reported 2026-07-31, corrected same
            // day: "it is a pulsing fade" -- not a hard on/off blink): smooth sine-
            // wave alpha pulse, surrounding text stays solid regardless.
            constexpr float kPulsePeriodMs = 1200.0f;
            constexpr BYTE kPulseMinAlpha = 60;
            float phase = fmodf(static_cast<float>(GetTickCount()), kPulsePeriodMs) / kPulsePeriodMs;
            float wave = (sinf(phase * 6.2831853f) + 1.0f) * 0.5f; // 0..1
            BYTE alpha = static_cast<BYTE>(kPulseMinAlpha + wave * (255 - kPulseMinAlpha));
            iconColor = (static_cast<DWORD>(alpha) << 24) | 0x00FFFFFF;
        }
        // ICON handle -- independent of the TEXT handle above, own hit-test/drag,
        // ADDITIONAL offset on top of the icon's own normal (text-flow-derived) base
        // position. Base position here already includes cursorX's own textNudge (via
        // the addition above), so iconNudge is purely the icon's own fine adjustment
        // relative to wherever the text row currently sits -- moving TEXT carries the
        // icon along with it (same row), moving ICON only moves the icon.
        float iconNudgeX = editNudge ? editNudge->iconNudgeX : 0.0f;
        float iconNudgeY = editNudge ? editNudge->iconNudgeY : 0.0f;
        float iconBaseX = cursorX;
        float iconBaseY = iconVerticalCenter;
        if (editNudge) {
            CacheGameplayHintIconHandleX64(slotId, slot.fontRole, iconBaseX + iconNudgeX + iconDrawWidth * 0.5f,
                                             iconBaseY + iconNudgeY);
        }
        drawScaledQuad(iconTexture, iconBaseX + iconNudgeX, iconBaseY + iconNudgeY - iconDrawHeight * 0.5f,
            iconDrawWidth, iconDrawHeight, iconColor, 0.0f, 0.0f, 1.0f, 1.0f, /*premultipliedAlpha=*/true);
        cursorX += iconDrawWidth + iconGap; // unaffected by iconNudge -- suffix flow stays stable regardless
    }

    if (suffixDrawWidth > 0) {
        float suffixU0 = static_cast<float>(kHintTextRenderLeftMarginPx) / static_cast<float>(kTextureWidth);
        float suffixU1 = static_cast<float>(kHintTextRenderLeftMarginPx + suffixDrawWidth) / static_cast<float>(kTextureWidth);
        drawScaledQuad(slot.suffixTexture, cursorX, textQuadTop,
            static_cast<float>(suffixDrawWidth) * hintScale, static_cast<float>(kTextureHeight) * hintScale,
            0xFFFFFFFF, suffixU0, 0.0f, suffixU1, 1.0f);
    }

    // Optional top line (2026-08-02) -- see the struct field's own comment. Drawn
    // last so a failure to build its texture never blocks the main line above, and
    // left-aligned at the SAME horizontal start the main line used (whether that
    // came from raw slot.x or the centered position computed above), directly one
    // line-height above it.
    if (slot.topLineText[0] != '\0' &&
        EnsureLeftAlignedTextTexture(device, slot.topLineTexture, slot.topLineRenderedFor,
                                       sizeof(slot.topLineRenderedFor), slot.topLineText,
                                       slot.topLineLastFontHeight, kHintFontHeightPx, slot.fontRole)) {
        slot.topLineMeasuredWidth = MeasureTextWidthPx(slot.topLineText, g_modConfig.overlayFontItalic, kHintFontHeightPx, slot.fontRole);
        int topLineDrawWidth = slot.topLineMeasuredWidth > 0 ? slot.topLineMeasuredWidth + kHintTextWidthMarginPx : 0;
        if (topLineDrawWidth > 0) {
            float topU0 = static_cast<float>(kHintTextRenderLeftMarginPx) / static_cast<float>(kTextureWidth);
            float topU1 = static_cast<float>(kHintTextRenderLeftMarginPx + topLineDrawWidth) / static_cast<float>(kTextureWidth);
            drawScaledQuad(slot.topLineTexture, lineStartX, textQuadTop - static_cast<float>(kTextureHeight) * hintScale,
                static_cast<float>(topLineDrawWidth) * hintScale, static_cast<float>(kTextureHeight) * hintScale,
                0xFFFFFFFF, topU0, 0.0f, topU1, 1.0f);
        }
    }
}

// Consumes and draws every gameplay hint slot requested THIS FRAME (2026-08-02,
// BUG-004), applying the ONE deliberate, named suppression this project actually
// wants: hide the Reload reminder specifically while a real interact hint
// (pickup/swap/buy-station/mantle) is also showing this frame, since that
// combination is redundant clutter -- this replaces the old single-slot system's
// "was an interact hint active in the last 100ms" wall-clock heuristic, itself the
// source of the report's "Reload occasionally fails to display" note, with an exact
// same-frame check that can't race. Every OTHER combination of slots coexists by
// default -- this is NOT a "pick one winner" priority scheme, it's independent-by-
// default with one explicit, named exception, per the user's own direction.
// CORRECTED 2026-08-25: ReadyUp was originally included in this same suppression
// too -- live-reported as a regression ("reload prompt never shows" while the
// ready-up hint is up) and explicitly narrowed to Interact-only; ReadyUp+Reload
// now coexist, matching the user's own direct correction.
#if defined(_M_X64)
extern "C" bool GetReadyUpPromptGlyphX64(char* assetOut, size_t assetOutSize);
extern "C" void GetReadyUpTopLineX64(char* out, size_t outSize);
extern "C" bool GetReadyUpHintTextX64(char* prefixOut, size_t prefixSize, char* suffixOut, size_t suffixSize);
extern "C" bool GetPausedBackHintX64(float* x, float* y, char* prefix, size_t prefixSize, char* suffix, size_t suffixSize,
                                    char* asset, size_t assetSize);
extern "C" LONG ConsumeBackNativeDrawCountX64();
extern "C" bool ShouldDrawGlyphOverlay_Exported();
extern "C" bool GetReadyUpHintTextX64(char* prefixOut, size_t prefixSize, char* suffixOut, size_t suffixSize);
#endif

void DrawGameplayHintSlotsIfRequested(void* device)
{
#if defined(_M_X64)
    // 2026-09-19: Survival ready-up prompt glyph, driven by a read-only hudelem scan
    // (analog_input_hooks_x64.cpp GetReadyUpPromptGlyphX64) -- true exactly while the
    // native "Press F5 to ready up: NN" hudelem is up. GLYPH ONLY (empty text): the
    // native text stays as-is because the client-side draw of script hudelems is not
    // mapped (ui_text_flow_map.md). Requested every render frame (slots are consumed
    // per frame). Default position is a starting point (design space, 1920x1080; the
    // x86 native prompt sat near (1322, 329)) -- calibrate with the F2/F3 hint editor.
    {
        char readyAsset[32] = {};
        if (GetReadyUpPromptGlyphX64(readyAsset, sizeof(readyAsset))) {
            // Full replacement: the hudelem draw hook suppresses the native text and supplies ours.
            char pre[16] = "", suf[128] = "";
            GetReadyUpHintTextX64(pre, sizeof(pre), suf, sizeof(suf));
            char top[96] = "";
            GetReadyUpTopLineX64(top, sizeof(top));
            RequestCustomHintOverlay(1285.0f, 329.0f, pre, suf, readyAsset, /*centerOnScreen=*/false,
                                     /*flashIcon=*/false, GameplayHintSlotId::ReadyUp, top);
        }
    }
#endif
    // Visible pass only (see IsVisiblePresentationPass): pending requests stay set until then.
    if (!IsVisiblePresentationPass(device)) return;
    // Hold + fade persistence (see UpdateHintFade): requests are consumed here, and each slot keeps drawing through short
    // detection gaps instead of flickering.
    static HintFadeState s_gpFade[kGameplayHintSlotCount];
    float gpAlpha[kGameplayHintSlotCount] = {};
    bool anyRequested = false;
    {
        const DWORD gpNow = GetTickCount();
        for (int i = 0; i < kGameplayHintSlotCount; ++i) {
            GameplayHintSlot& s = g_gameplayHintSlots[i];
            const bool req = s.requestedThisFrame;
            s.requestedThisFrame = false; // consume
            gpAlpha[i] = UpdateHintFade(s_gpFade[i], req, gpNow);
            if (gpAlpha[i] > 0.0f) anyRequested = true;
        }
    }
    if (!anyRequested) return;

    // BUG FOUND 2026-08-25, live-reported: "find out why you havent been getting
    // my f3 exports." F3 export existed ONLY inside EditGlyphPositionsForFrame
    // (analog_input_hooks.cpp), the MENU-ITEM editor's own per-frame function --
    // that function is only ever called while a real menu item is focused, which
    // never happens during actual gameplay. The gameplay-hint drag handles built
    // here (DrawOneGameplayHintSlot's TEXT/ICON hit-test) worked fine and LOOKED
    // complete, but F3 was never polled anywhere reachable while a gameplay hint
    // was actually on screen -- the export half of the feature was silently dead
    // for this entire code path since the day it was built. Polled once per
    // frame here (not inside DrawOneGameplayHintSlot itself, which runs per-slot
    // and would fire the export 2-3x on one keypress) so it fires whenever ANY
    // gameplay hint is visible to edit, matching the menu-editor's own "F3 while
    // something's actually focused/visible" convention.
    float scaleX = 1.0f, scaleY = 1.0f;
    GetResolutionScale(device, scaleX, scaleY);

    // FIXED 2026-08-25, live-reported regression: "when the press y to ready up is
    // on screen the reload prompt never shows" -- ReadyUp was WRONGLY included in
    // this suppression alongside Interact. Direct correction: "they should work
    // cleanly in conjunction with readyup[;] the ones that shouldnt and currently
    // correctly dont show together is the interact and reload at the same time."
    // Only Interact+Reload/Mantle should mutually suppress (redundant clutter,
    // e.g. a pickup prompt already covers the same "you can act here" idea
    // Reload/Mantle give); ReadyUp is an unrelated concept (waiting to start the
    // next wave) and coexists freely with everything.
    //
    // Mantle EXTENDED into this same suppression rule 2026-08-25, same pass that
    // gave it its own slot (see GameplayHintSlotId's own comment) -- direct
    // instruction: "mantle is the thing that must not show up dual like reload
    // when interact prompt [shows]." Before the slot split, mantle sharing
    // Interact's own slot ACCIDENTALLY already suppressed Reload whenever mantle
    // showed (since the code couldn't tell them apart) -- this makes that
    // relationship explicit and correct instead of an accidental side effect,
    // and additionally makes Mantle itself suppress the same way Reload does
    // when Interact is showing.
    bool interactShowing = gpAlpha[static_cast<int>(GameplayHintSlotId::Interact)] > 0.0f;

    for (int i = 0; i < kGameplayHintSlotCount; ++i) {
        GameplayHintSlot& slot = g_gameplayHintSlots[i];
        if (gpAlpha[i] <= 0.0f) continue;
        GameplayHintSlotId thisSlotId = static_cast<GameplayHintSlotId>(i);
        if ((thisSlotId == GameplayHintSlotId::Reload || thisSlotId == GameplayHintSlotId::Mantle) && interactShowing) {
            continue; // the one named suppression rule -- see this function's own comment
        }
        g_hintFadeAlphaMul = gpAlpha[i];
        DrawOneGameplayHintSlot(device, slot, thisSlotId, scaleX, scaleY);
        g_hintFadeAlphaMul = 1.0f;
    }
}

// Draws ONE menu-hint slot (2026-08-01, see the big comment above g_menuHintSlots).
// Deliberately a near-duplicate of DrawCustomHintIfRequested's own per-hint layout
// math (icon aspect ratio, gap/margin handling) rather than a shared refactor -- the
// gameplay hint path above is proven and live-tested across many rounds this
// session; duplicating a page of layout code here is a smaller, lower-risk change
// than reshaping that already-working function to also serve N slots. Menu hints
// never center on screen or pulse (no Reload-style prompt exists in menu UI), so
// this omits both of those branches entirely -- always left-anchored at (x, y).
void DrawOneMenuHintSlot(void* device, MenuHintSlot& slot, float scaleX, float scaleY)
{
    // See DrawOneGameplayHintSlot's own comment (same fix, same file, added the same
    // day) -- live-reported "all corner hints majorly malformed" at 640x480/800x600
    // was a SIZE bug (a fixed-aspect glyph icon stretched by independent per-axis
    // scaleX/scaleY), not a position bug; position (x*scaleX, y*scaleY) was already
    // a correct proportional placement and is unchanged here.
    float uniformScale = scaleX < scaleY ? scaleX : scaleY;
    // isTextOrGlyph defaults true here (not exposed as a caller-choosable param) --
    // every draw that goes through THIS lambda, in this function, is either hint
    // text or a hint icon; nothing else is ever drawn through it. See
    // DrawGenericTexturedQuad's own isTextOrGlyph comment for the full contract.
    auto drawScaledQuad = [&](void* texture, float x, float y, float w, float h, DWORD color,
                               float u0 = 0.0f, float v0 = 0.0f, float u1 = 1.0f, float v1 = 1.0f,
                               bool premultipliedAlpha = false) {
        DrawGenericTexturedQuad(device, texture, x * scaleX, y * scaleY, w * uniformScale, h * uniformScale, color, u0, v0, u1, v1, premultipliedAlpha, /*isTextOrGlyph=*/true);
    };

    if (!EnsureLeftAlignedTextTexture(device, slot.prefixTexture, slot.prefixRenderedFor,
                                       sizeof(slot.prefixRenderedFor), slot.prefixText,
                                       slot.prefixLastFontHeight, kHintFontHeightPx)) return;
    slot.prefixMeasuredWidth = MeasureTextWidthPx(slot.prefixText, g_modConfig.overlayFontItalic, kHintFontHeightPx);

    if (!EnsureLeftAlignedTextTexture(device, slot.suffixTexture, slot.suffixRenderedFor,
                                       sizeof(slot.suffixRenderedFor), slot.suffixText,
                                       slot.suffixLastFontHeight, kHintFontHeightPx)) return;
    slot.suffixMeasuredWidth = MeasureTextWidthPx(slot.suffixText, g_modConfig.overlayFontItalic, kHintFontHeightPx);

    void* iconTexture = nullptr;
    int iconTexW = 0, iconTexH = 0;
    bool haveIcon = GetOrLoadGlyphIconTexture(device, slot.assetName, iconTexture, iconTexW, iconTexH);
    float iconDrawWidth = kHintIconSize;
    float iconDrawHeight = kHintIconSize;
    if (haveIcon && iconTexH > 0) {
        iconDrawWidth = kHintIconSize * (static_cast<float>(iconTexW) / static_cast<float>(iconTexH));
    }

    constexpr float kIconGap = 3.0f;
    constexpr int kHintTextRenderLeftMarginPx = kTextRenderMarginPx;
    float iconVerticalCenter = slot.y;
    float textQuadTop = slot.y - static_cast<float>(kTextureHeight) * 0.5f;

    int prefixDrawWidth = slot.prefixMeasuredWidth > 0 ? slot.prefixMeasuredWidth + kHintTextWidthMarginPx : 0;
    int suffixDrawWidth = slot.suffixMeasuredWidth > 0 ? slot.suffixMeasuredWidth + kHintTextWidthMarginPx : 0;

    float cursorX = slot.x;
    if (prefixDrawWidth > 0) {
        float prefixU0 = static_cast<float>(kHintTextRenderLeftMarginPx) / static_cast<float>(kTextureWidth);
        float prefixU1 = static_cast<float>(kHintTextRenderLeftMarginPx + prefixDrawWidth) / static_cast<float>(kTextureWidth);
        drawScaledQuad(slot.prefixTexture, cursorX, textQuadTop,
            static_cast<float>(prefixDrawWidth), static_cast<float>(kTextureHeight),
            slot.color, prefixU0, 0.0f, prefixU1, 1.0f);
        cursorX += static_cast<float>(slot.prefixMeasuredWidth) + kIconGap;
    }

    if (haveIcon) {
        // Icon stays plain white regardless of slot.color -- it's a real
        // button-glyph/photographic asset, not plain text, so arbitrarily
        // tinting it (e.g. green/red for a status readout) would look wrong.
        // slot.color only ever affects the prefix/suffix TEXT quads.
        drawScaledQuad(iconTexture, cursorX, iconVerticalCenter - iconDrawHeight * 0.5f,
            iconDrawWidth, iconDrawHeight, 0xFFFFFFFF, 0.0f, 0.0f, 1.0f, 1.0f, /*premultipliedAlpha=*/true);
        cursorX += iconDrawWidth + kIconGap;
    }

    if (suffixDrawWidth > 0) {
        float suffixU0 = static_cast<float>(kHintTextRenderLeftMarginPx) / static_cast<float>(kTextureWidth);
        float suffixU1 = static_cast<float>(kHintTextRenderLeftMarginPx + suffixDrawWidth) / static_cast<float>(kTextureWidth);
        drawScaledQuad(slot.suffixTexture, cursorX, textQuadTop,
            static_cast<float>(suffixDrawWidth), static_cast<float>(kTextureHeight),
            slot.color, suffixU0, 0.0f, suffixU1, 1.0f);
    }
}

// True when the device's CURRENT render target is the real swap-chain back buffer. The pause menu renders its
// blur/tint through offscreen 2048x2048 targets and EndScene fires for those passes too (see the alternating
// "[overlay-hud][res-scale] real screen size=2048x2048" lines); consuming the per-frame menu-hint requests on
// one of THOSE EndScenes drew the glyph into an offscreen target and left nothing for the visible pass, which
// showed up as the Back glyph flickering on the pause menu (2026-09-21).
bool IsRenderingToBackBuffer(void* device)
{
    typedef HRESULT(WINAPI* GetBackBuffer_t)(void* This, UINT iSwapChain, UINT iBackBuffer, DWORD Type, void** ppBackBuffer);
    void** deviceVtbl = *reinterpret_cast<void***>(device);
    auto getRenderTarget = reinterpret_cast<GetRenderTarget_t>(deviceVtbl[kGetRenderTargetVtableIndex]);
    auto getBackBuffer = reinterpret_cast<GetBackBuffer_t>(deviceVtbl[18]);
    void* rt = nullptr;
    void* bb = nullptr;
    bool same = true; // fail open: if either query fails, behave as before
    if (SUCCEEDED(getRenderTarget(device, 0, &rt)) && rt && SUCCEEDED(getBackBuffer(device, 0, 0, 0, &bb)) && bb) {
        same = (rt == bb);
    }
    if (rt) reinterpret_cast<Release_t>((*reinterpret_cast<void***>(rt))[kSurfaceReleaseVtableIndex])(rt);
    if (bb) reinterpret_cast<Release_t>((*reinterpret_cast<void***>(bb))[kSurfaceReleaseVtableIndex])(bb);
    return same;
}

#if defined(_M_X64) || defined(_WIN64)
// Whether plugins get their frame callback on this EndScene: the pass that holds the finished picture.
// That is the back buffer when render scale is on. Without it the engine never draws more than 1280x720: it draws the
// whole frame, menus included, into a target of that size and enlarges it afterwards, so no scene ever ends on the back
// buffer of a larger screen. Until v0.0.8 plugins were then never called at all (the emote wheel, live events).
// So once no scene has ended on the back buffer for a while, the largest target with the screen's own proportions counts.
// The blur and tint targets are square (2048x2048) or smaller.
bool IsPluginFramePass(void* device)
{
    static int s_elsewhere = 0;          // scenes that ended somewhere else, since the last one on the back buffer
    static UINT s_largest = 0, s_next = 0; // the widest such target of the last stretch, and of the one going on
    static int s_stretch = 0;
    if (IsRenderingToBackBuffer(device)) { s_elsewhere = 0; s_largest = s_next = 0; s_stretch = 0; return true; }

    typedef HRESULT(WINAPI* GetBackBuffer_t)(void* This, UINT iSwapChain, UINT iBackBuffer, DWORD Type, void** ppBackBuffer);
    void** deviceVtbl = *reinterpret_cast<void***>(device);
    void* rt = nullptr;
    void* bb = nullptr;
    SurfaceDesc rd{}, bd{};
    const auto describe = [](void* surface, SurfaceDesc& out) {
        return SUCCEEDED(reinterpret_cast<SurfaceGetDesc_t>((*reinterpret_cast<void***>(surface))[kSurfaceGetDescVtableIndex])(surface, &out));
    };
    bool known = SUCCEEDED(reinterpret_cast<GetRenderTarget_t>(deviceVtbl[kGetRenderTargetVtableIndex])(device, 0, &rt)) && rt && describe(rt, rd);
    known = SUCCEEDED(reinterpret_cast<GetBackBuffer_t>(deviceVtbl[18])(device, 0, 0, 0, &bb)) && bb && describe(bb, bd) && known;
    if (rt) reinterpret_cast<Release_t>((*reinterpret_cast<void***>(rt))[kSurfaceReleaseVtableIndex])(rt);
    if (bb) reinterpret_cast<Release_t>((*reinterpret_cast<void***>(bb))[kSurfaceReleaseVtableIndex])(bb);
    if (!known || !rd.Height || !bd.Height) return false;

    const float target = static_cast<float>(rd.Width) / static_cast<float>(rd.Height), screen = static_cast<float>(bd.Width) / static_cast<float>(bd.Height);
    const bool shaped = target > screen * 0.97f && target < screen * 1.03f;
    if (shaped && rd.Width > s_next) s_next = rd.Width;
    if (++s_stretch >= 60) { s_largest = s_next; s_next = 0; s_stretch = 0; }
    if (++s_elsewhere < 60) return false;
    // Nothing of the screen's proportions either: every scene is as good as another. Plugins are never left out altogether.
    const bool ours = s_largest ? shaped && rd.Width >= s_largest : true;
    static UINT s_told = 0;
    if (ours && s_told != rd.Width) {
        s_told = rd.Width;
        char b[160];
        sprintf_s(b, "[plugin-api] the game draws at its own %lux%lu for a %lux%lu screen: plugins are called there", rd.Width, rd.Height, bd.Width, bd.Height);
        LogFromController(b);
    }
    return ours;
}
#endif

// Consumes and draws every menu-hint slot accumulated so far THIS FRAME (see the big
// comment above g_menuHintSlots for why menu hints need N slots, unlike the single
// gameplay slot), then resets the count to 0 -- same "must be re-requested every
// frame to keep showing" convention as the gameplay hint, just per-slot instead of
// a single flag, so a screen with fewer menu hints than last frame doesn't redraw
// stale ones.
void DrawMenuHintsIfRequested(void* device)
{
    // Visible pass only (see IsVisiblePresentationPass): requests wait for it, nothing is consumed or drawn on the
    // offscreen blur/tint EndScenes.
    static int s_traceSkippedPasses = 0;
    if (!IsVisiblePresentationPass(device)) { ++s_traceSkippedPasses; return; }
#if defined(_M_X64) || defined(_WIN64)
    // Pause-menu Back glyph: drawn from the last known-good position every rendered frame while paused, NOT from
    // whether the native Back text happened to draw this frame (that draw runs on offscreen blur passes as well and
    // was the flicker). A native request this frame simply overwrites the same role slot.
    {
        float backX = 0.0f, backY = 0.0f;
        char backPrefix[128] = {}, backSuffix[128] = {}, backAsset[32] = {};
        if (GetPausedBackHintX64(&backX, &backY, backPrefix, sizeof(backPrefix), backSuffix, sizeof(backSuffix),
                                 backAsset, sizeof(backAsset)))
            RequestMenuHintOverlay(backX, backY, backPrefix, backSuffix, backAsset, 0xFFFFFFFFu, /*isBackShortcut=*/true);
    }
#endif
    // Hold + fade persistence per owned slot (see UpdateHintFade and MenuHintSlot::inUse). A slot that was not
    // re-requested since the last visible pass is re-drawn from its own last contents while held or fading, then
    // released once fully faded out.
    int count = 0;
    float menuAlpha[kMaxMenuHintSlots] = {};
    bool anyMenuHint = false;
    const DWORD nowTick = GetTickCount();
    for (int i = 0; i < kMaxMenuHintSlots; ++i) {
        MenuHintSlot& slot = g_menuHintSlots[i];
        if (!slot.inUse) continue;
        if (slot.requestedThisFrame) ++count;
        menuAlpha[i] = UpdateHintFade(g_menuHintFade[i], slot.requestedThisFrame, nowTick);
        slot.requestedThisFrame = false;
        if (menuAlpha[i] > 0.0f) anyMenuHint = true;
        else slot.inUse = false; // fully faded out -- free for the next new hint
    }
#if defined(_M_X64) || defined(_WIN64)
    // Per-visible-frame trace of the menu-hint pipeline (dev only: [Experimental] UnboundedDevLog). Answers, for a
    // flickering hint: was it requested this frame, how many native Back draws happened, how many offscreen passes were
    // skipped, and what alpha each pool slot ended up with.
    {
        static int s_traceLines = 0;
        static DWORD s_traceLastTick = 0;
        const LONG nativeBack = ConsumeBackNativeDrawCountX64();
        if (g_modConfig.unboundedDevLog && s_traceLines < 700 && (anyMenuHint || count > 0 || nativeBack > 0)) {
            char tl[420];
            int w = sprintf_s(tl, "[menuhint-trace] dt=%lums req=%d nativeBack=%ld skippedPasses=%d ov=%d", nowTick - s_traceLastTick, count,
                              nativeBack, s_traceSkippedPasses, ShouldDrawGlyphOverlay_Exported() ? 1 : 0);
            for (int i = 0; i < kMaxMenuHintSlots && w > 0 && w < 340; ++i) {
                if (menuAlpha[i] <= 0.0f) continue;
                w += sprintf_s(tl + w, sizeof(tl) - w, " | s%d a=%.2f %s(%.0f,%.0f)\"%.6s\"", i, menuAlpha[i],
                               g_menuHintSlots[i].isBackShortcut ? "BACK" : "hint", g_menuHintSlots[i].x, g_menuHintSlots[i].y,
                               g_menuHintSlots[i].prefixText);
            }
            LogFromController(tl);
            ++s_traceLines;
        }
        s_traceLastTick = nowTick;
        s_traceSkippedPasses = 0;
    }
#endif
    if (!anyMenuHint) return;
    float scaleX = 1.0f, scaleY = 1.0f;
    GetResolutionScale(device, scaleX, scaleY);
    for (int i = 0; i < kMaxMenuHintSlots; ++i) {
        if (menuAlpha[i] <= 0.0f) continue;
        g_hintFadeAlphaMul = menuAlpha[i];
        DrawOneMenuHintSlot(device, g_menuHintSlots[i], scaleX, scaleY);
        g_hintFadeAlphaMul = 1.0f;
    }
}

// TEMPORARY debug scaffolding -- see the big comment above g_debugMarkerTexture.
bool EnsureDebugMarkerTexture(void* device)
{
    if (g_debugMarkerTexture) return true;
    void** deviceVtbl = *reinterpret_cast<void***>(device);
    auto createTexture = reinterpret_cast<CreateTexture_t>(deviceVtbl[kCreateTextureVtableIndex]);
    HRESULT hr = createTexture(device, 1, 1, 1, 0, kD3DFMT_A8R8G8B8, kD3DPOOL_MANAGED, &g_debugMarkerTexture, nullptr);
    if (FAILED(hr) || !g_debugMarkerTexture) return false;

    void** texVtbl = *reinterpret_cast<void***>(g_debugMarkerTexture);
    auto getSurfaceLevel = reinterpret_cast<GetSurfaceLevel_t>(texVtbl[kGetSurfaceLevelVtableIndex]);
    void* surface = nullptr;
    if (FAILED(getSurfaceLevel(g_debugMarkerTexture, 0, &surface)) || !surface) return false;
    void** surfaceVtbl = *reinterpret_cast<void***>(surface);
    auto lockRect = reinterpret_cast<SurfaceLockRect_t>(surfaceVtbl[kSurfaceLockRectVtableIndex]);
    auto unlockRect = reinterpret_cast<SurfaceUnlockRect_t>(surfaceVtbl[kSurfaceUnlockRectVtableIndex]);
    auto releaseSurface = reinterpret_cast<Release_t>(surfaceVtbl[kSurfaceReleaseVtableIndex]);
    LockedRect locked = {};
    if (SUCCEEDED(lockRect(surface, &locked, nullptr, 0)) && locked.pBits) {
        *static_cast<DWORD*>(locked.pBits) = 0xFFFFFFFF; // opaque white, tinted via diffuse at draw time
        unlockRect(surface);
    }
    releaseSurface(surface);
    return true;
}

void DrawDebugMarkerIfRequested(void* device)
{
    bool anyRequested = false;
    for (int i = 0; i < kMaxDebugMarkerSlots; ++i) if (g_pendingMarkerRequestedThisFrame[i]) anyRequested = true;
    if (!anyRequested) return;
    if (!EnsureDebugMarkerTexture(device)) return;
    // A small filled square CENTERED on each requested point, one distinct color per
    // slot (see kDebugMarkerColors) so multiple position hypotheses can be visually
    // compared against the real text in a single screenshot.
    constexpr float kMarkerSize = 8.0f;
    for (int i = 0; i < kMaxDebugMarkerSlots; ++i) {
        if (!g_pendingMarkerRequestedThisFrame[i]) continue;
        g_pendingMarkerRequestedThisFrame[i] = false;
        DrawGenericTexturedQuad(device, g_debugMarkerTexture,
            g_pendingMarkerX[i] - kMarkerSize * 0.5f, g_pendingMarkerY[i] - kMarkerSize * 0.5f,
            kMarkerSize, kMarkerSize, kDebugMarkerColors[i]);
    }
}

// ---- Custom mouse cursor (2026-08-01, user-requested) -----------------------------
//
// This project's own overlay draws happen at end-of-frame, after the real game has
// already drawn everything for the frame -- including its own native software cursor
// (this engine, like every PC CoD title, draws its own cursor sprite rather than
// using a real Windows hardware cursor). That means the native cursor was rendering
// UNDER this project's own glyph icons/hints instead of on top, wherever they
// overlapped. Fix: suppress the native cursor's own draw call (see Hook_004d48f0 in
// analog_input_hooks.cpp, a return-address-gated hook on the shared quad-draw
// primitive the native cursor happens to share with 30 other unrelated UI draw
// call sites) and redraw our own cursor art here instead, as the LAST thing drawn
// each frame, guaranteeing correct z-order over everything else this project draws.
//
// Visibility gated on the same real globals the native cursor code itself reads
// (re_notes/iw5sp.md, confirmed via decompile of FUN_00478540): DAT_01c00474
// (visibility flag), DAT_01c0ad14 (current UI/menu state -- cursor hidden for
// states 0/6/10, matching the native switch). Does NOT replicate the native code's
// own case-3 "accept invite" sub-check (a narrow, low-frequency edge case) --
// worst case there is a redundant cursor draw during that one specific flow, not a
// missing one.
//
// POSITION, by contrast, does NOT use the internal DAT_01c00468/DAT_01c0046c
// globals -- live-reported 2026-08-01: the drawn cursor landed nowhere near the
// real one (which was clearly hovering the Special Ops tile, confirmed by that
// tile being highlighted, while the drawn icon rendered up near the logo).
// Whatever coordinate space those two globals are actually in, it is NOT the same
// 1920x1080 design space this project's own glyph draws use. A follow-up attempt
// using GetCursorPos+ScreenToClient (already in real client pixels, no coordinate-
// space guessing) ALSO landed wrong -- live-reported to grow increasingly off the
// further from the top-left corner, the classic symptom of a DPI-awareness-context
// mismatch between this DLL and the host process (GetCursorPos silently returns
// virtualized/scaled coordinates for a DPI-unaware caller vs. real physical pixels
// for a DPI-aware one). Fixed by sidestepping the whole question: read the exact
// same WM_MOUSEMOVE client-coordinate values the game's own WndProc already
// receives and uses for its own hit-testing (GetLastMouseMoveClientPos,
// d3d9_hook.cpp) -- guaranteed to agree with whatever the game itself considers
// "the mouse is here," since it's literally the same message data.
// ---- Custom in-game options overlay (2026-08-04) ----------------------------------
//
// See overlay_hud.h's own comment for the overall design (extend the real OPTIONS_LIST
// menu with one purely-drawn extra row, since native menu content injection is
// confirmed unsafe for real content outside the engine's own controlled load context --
// issue #23). Everything below lives in this file because it needs the same low-level
// D3D9 text/quad drawing primitives (EnsureLeftAlignedTextTexture, MeasureTextWidthPx,
// DrawGenericTexturedQuad) already defined above in this same anonymous namespace, and
// runs off the same EndScene hook.
//
// Visual direction (explicit user request, 2026-08-04): faithful to the real console
// Options screen's structure (a flat list of settings, current value shown per row, no
// tabs) -- NOT a from-scratch redesign -- with modern polish (this project's own crisp
// embedded font, smooth highlight bar, real-resolution-aware sizing) rather than a
// literal 1:1 recreation of the console's exact 2011 art.
//
// Scope, deliberately narrow for v1: only settings this mod actually owns and can make
// DO something (Sensitivity H/V, Invert Look, Vibration Enable, Stick Layout, Button
// Layout). The real console screen also lists Game Volume/Brightness/Subtitles/Color
// Blind Assist/Horizontal+Vertical Margin -- those aren't controller-specific and this
// project doesn't implement any of them, so including them as inert rows would violate
// this project's own "no placeholder settings" standard (CLAUDE.md 5). Left out
// entirely rather than faked.

enum class OptRowKind { FloatValue, BoolToggle, StickLayoutEnum, ButtonLayoutEnum, CustomBindsEntry };

// 5 selectable Button Layout entries now (2026-08-06, issue #66): the 4 real presets
// plus Custom (matches ButtonLayout's own enum, which has Custom as its 5th value).
// Stick Layout stays at its own real 4 -- no custom stick-axis routing exists yet.
constexpr int kButtonLayoutOptionCount = 5;

struct OptRow {
    const char* label;
    OptRowKind kind;
    float* floatPtr;   // FloatValue only
    float floatStep;
    float floatMin;
    float floatMax;
    bool* boolPtr;      // BoolToggle only
    const char* description = ""; // real-console-style one-line footer description
                                    // (2026-08-05 restyle), shown for whichever row
                                    // is currently focused
};

OptRow g_optRows[] = {
    { "Sensitivity Horizontal", OptRowKind::FloatValue, &g_modConfig.lookDegreesPerSecondHorizontal, 10.0f, 50.0f, 500.0f, nullptr, "Adjust your horizontal look sensitivity." },
    { "Sensitivity Vertical",   OptRowKind::FloatValue, &g_modConfig.lookDegreesPerSecondVertical,   10.0f, 50.0f, 500.0f, nullptr, "Adjust your vertical look sensitivity." },
    { "Invert Look",            OptRowKind::BoolToggle,  nullptr, 0.0f, 0.0f, 0.0f, &g_modConfig.invertLook, "Invert the vertical look axis." },
    { "Vibration",              OptRowKind::BoolToggle,  nullptr, 0.0f, 0.0f, 0.0f, &g_modConfig.vibrationEnabled, "Enable or disable controller vibration." },
    { "Stick Layout",           OptRowKind::StickLayoutEnum,  nullptr, 0.0f, 0.0f, 0.0f, nullptr, "Choose your stick layout." },
    { "Button Layout",          OptRowKind::ButtonLayoutEnum, nullptr, 0.0f, 0.0f, 0.0f, nullptr, "Choose your button layout." },
    // 2026-08-06: moved here from its own standalone top-level tab ("and furthermore
    // ... the custom binds section should be a subsection of the controller section
    // for cleanliness") -- a drill-down launcher row, same UI convention as Stick/
    // Button Layout just above, but opens the full 12-row Binds editor instead of a
    // compact 4/5-option list.
    { "Custom Binds",           OptRowKind::CustomBindsEntry, nullptr, 0.0f, 0.0f, 0.0f, nullptr, "Assign custom keyboard, mouse, or controller bindings." },
};
constexpr int kOptRowCount = sizeof(g_optRows) / sizeof(g_optRows[0]);

// ---- State (2026-08-04) ----
// No more "reachable but not yet open" chip state (g_optExtraRowReachable/Selected,
// removed same day as added -- see overlay_hud.h's own header comment): the menu is
// now either open or not, invoked directly from the real pause menu's own "Options"
// button rather than a row appended to a real list.
bool g_optMenuOpen = false;
int g_optSelectedRow = 0;
// Stick/Button Layout drill-down (2026-08-05 restyle) -- selecting either row on the
// Controller tab opens a real sub-screen (own option list + controller diagram)
// instead of cycling the enum inline via Left/Right, matching the real console's own
// Stick Layout/Button Layout sub-screens. g_optSelectedRow (which row on the main
// list) stays unchanged/untouched while drilldown is open, since it's what tells the
// draw code which of the two rows (and therefore which enum/diagram) is active.
bool g_optDrilldownOpen = false;
int g_optDrilldownSelectedRow = 0;

// Custom Binds drill-down (2026-08-06: moved off its own standalone top-level tab
// into a subsection of Controller, "for cleanliness") -- same "own sub-screen"
// pattern as g_optDrilldownOpen above, but launched from a single CustomBindsEntry
// row instead of an enum-cycling row, and shows the full 12-row Binds list rather
// than a compact 4/5-option list + diagram. g_optBindsDrilldownReturnRow remembers
// which Controller row to reselect on Back, since g_optSelectedRow itself is reused
// as the Binds list's own selection index while this is open.
bool g_optBindsDrilldownOpen = false;
int g_optBindsDrilldownReturnRow = 0;

// Full-scope Options expansion (2026-08-06, issue #66) -- real keybind rebind
// capture state. Selecting a Keybind-kind row arms StartKeybindCapture() (d3d9_hook.cpp)
// and sets this true; every tick while true, CustomOptionsMenu_TickInput polls for a
// completed capture instead of its normal Up/Down/Left/Right/Select handling.
// g_optRebindCaptureVanillaIndex remembers WHICH kVanillaSettings row is being
// rebound (captured once at the moment capture starts, since g_optSelectedRow could
// theoretically change if this ever became reachable from more than one place).
bool g_optRebindCaptureActive = false;
int g_optRebindCaptureVanillaIndex = -1;

// Full-scope Options expansion (2026-08-06, issue #66 task #31, redone 2026-08-06
// live-reported: "we need a proper popup apply settings yes/no like the og") -- true
// while the real "Apply Settings?" prompt is showing (backed out of the menu with at
// least one pending staged Video/Audio/Advanced Video change). See
// CustomOptionsMenu_TickInput's own big comment on this block for the full flow.
//
// Confirmed real structure straight from the real menu file itself
// (zone_dump/ui/all_restart_popmenu.menu): NOT a bare "A=Yes/B=No" button mapping --
// it's a real 2-item NAVIGABLE list, matching every other list in this project's own
// Options screen (Up/Down moves focus, A confirms whichever is highlighted). Item 0
// is "@MENU_YES" ("Yes"), item 1 is "@MENU_NO" ("No") -- and the real menu's own
// onOpen sets initial focus to item 1 (No), a genuine safety-conscious default
// (applying/restarting requires an explicit extra Up + confirm, not a single
// accidental button press) that this project's own version replicates exactly.
bool g_optApplyConfirmActive = false;
int g_optApplyConfirmSelectedRow = 1; // 0 = Yes, 1 = No -- matches the real menu's own default focus

struct TextTexCache { void* texture = nullptr; char renderedFor[128] = {}; int lastFontHeightPx = 0; };
// Sized to kUnifiedTabRowCacheSize (16, matching g_tabVanillaIndices' own capacity),
// not kOptRowCount -- shared across every tab (Controller's 6 rows and, once a tab
// switch happens, a vanilla tab's rows) since only one tab's rows are ever drawn in
// a given frame. A stale cache slot from a previously-shown tab harmlessly
// re-renders the moment its text differs from what's cached (EnsureLeftAlignedTextTexture's
// own renderedFor comparison already handles this correctly).
constexpr int kUnifiedTabRowCacheSize = 16;
TextTexCache g_optRowLabelCache[kUnifiedTabRowCacheSize];
TextTexCache g_optRowValueCache[kUnifiedTabRowCacheSize];
// Full-scope expansion (2026-08-06, issue #66) bumped kUnifiedTabCount 3->9 (all 7
// real vanilla tabs plus this mod's own Controller/Binds tabs) -- this MUST stay >=
// kUnifiedTabCount or DrawCustomOptionsMenuIfOpen's tab-bar loop overflows it.
TextTexCache g_tabBarCache[12]; // sized above kUnifiedTabCount (9 today) for future tabs
TextTexCache g_optTitleCache;
// Real-console-style per-row description line, bottom of the panel (2026-08-05
// restyle, replaces the old full-width footer legend).
TextTexCache g_optDescCache;
// Row-list scroll hints (2026-08-06: tabs with more rows than fit on-screen,
// e.g. Movement's 16, now scroll -- these two small labels are the only visual
// cue that there's more above/below the currently visible window).
TextTexCache g_optScrollUpHintCache;
TextTexCache g_optScrollDownHintCache;
// Bottom-right corner "Back" hint (2026-08-05 restyle) -- replaces the old
// full-width footer bar (LB/RB TABS / LEFT-RIGHT ADJUST / A TOGGLE / B CLOSE / OR
// CLICK); the real console screen shows only this, nothing else.
TextTexCache g_optCornerBackCache;
// Full-scope Options expansion (2026-08-06, issue #66 tasks #29/#31) -- rebind-
// capture/apply-confirm overlay text caches.
TextTexCache g_optRebindPromptTitleCache;
TextTexCache g_optRebindPromptSubtitleCache;
TextTexCache g_optApplyPromptTitleCache;
TextTexCache g_optApplyYesCache;
TextTexCache g_optApplyNoCache;
// Shared label-texture pool for the Stick/Button Layout drill-down diagram
// (2026-08-05) -- sized to the larger of the two diagrams' label counts (Button
// Layout: 10 ButtonMap-driven labels + 1 static D-pad label = 11), same "shared
// across whichever one is currently drawn" reasoning as g_optRowLabelCache.
TextTexCache g_diagLabelCache[16];
// Separate cache pool for the harness-only anchor editor's own handle labels
// ("LS"/"A"/etc, 2026-08-05) -- deliberately NOT sharing g_diagLabelCache: that pool's
// slots are indexed 0..N by draw order and already hold the normal diagram labels
// ("MOVE FORWARD" etc) at those same indices, so reusing them here would make both
// ping-pong between two different strings and re-render every single frame instead
// of caching, while edit mode is active.
TextTexCache g_diagEditHandleLabelCache[16];
void* g_optWhiteTexture = nullptr; // 1x1 white texture for solid-fill background panels

bool EnsureWhiteTexture(void* device)
{
    if (g_optWhiteTexture) return true;
    void** deviceVtbl = *reinterpret_cast<void***>(device);
    auto createTexture = reinterpret_cast<CreateTexture_t>(deviceVtbl[kCreateTextureVtableIndex]);
    HRESULT hr = createTexture(device, 1, 1, 1, 0, kD3DFMT_A8R8G8B8, kD3DPOOL_MANAGED, &g_optWhiteTexture, nullptr);
    if (FAILED(hr) || !g_optWhiteTexture) { g_optWhiteTexture = nullptr; return false; }

    void** texVtbl = *reinterpret_cast<void***>(g_optWhiteTexture);
    auto getSurfaceLevel = reinterpret_cast<GetSurfaceLevel_t>(texVtbl[kGetSurfaceLevelVtableIndex]);
    void* surface = nullptr;
    if (FAILED(getSurfaceLevel(g_optWhiteTexture, 0, &surface)) || !surface) return false;
    void** surfaceVtbl = *reinterpret_cast<void***>(surface);
    auto lockRect = reinterpret_cast<SurfaceLockRect_t>(surfaceVtbl[kSurfaceLockRectVtableIndex]);
    auto unlockRect = reinterpret_cast<SurfaceUnlockRect_t>(surfaceVtbl[kSurfaceUnlockRectVtableIndex]);
    auto releaseSurface = reinterpret_cast<Release_t>(surfaceVtbl[kSurfaceReleaseVtableIndex]);
    LockedRect locked = {};
    if (SUCCEEDED(lockRect(surface, &locked, nullptr, 0)) && locked.pBits) {
        *reinterpret_cast<DWORD*>(locked.pBits) = 0xFFFFFFFFu;
        unlockRect(surface);
    }
    releaseSurface(surface);
    return true;
}

// ---- Right-side background blur (2026-08-05, issue #66 follow-up: "we should add
// a background blur to the menus right side specifically where the extra stuff
// shows up like the controller layout etc") ----------------------------------------
//
// The real console reference screenshots dim/blur the live paused game view behind
// the panel; this project's own PC build was confirmed (live screenshot) to apply
// NO such blur automatically, unlike the console -- the real game view shows through
// this project's own draw-over-top architecture completely sharp, which the same
// live screenshot also showed clashing badly with overlay text (a real gameplay HUD
// element, "MISSION OBJECTIVES," sat directly behind/through an overlay label).
//
// FIRST implementation (2026-08-05) was a shader-free "poor man's blur" -- StretchRect
// downsample into a small render target, then draw it back upscaled with LINEAR
// filtering. That shipped build called GetSurfaceLevel through the DEVICE's own
// vtable, but GetSurfaceLevel is an IDirect3DTexture9 method, not an IDirect3DDevice9
// one -- device-vtable index 18 is actually GetBackBuffer (4 args), so this was really
// invoking GetBackBuffer with GetSurfaceLevel's 2-argument signature, a stack-
// corrupting wrong-function call under __stdcall that crashed the game on every menu
// open (live-reported: "now opening the menu crashes the game"). Per explicit
// direction ("just make a shader for it properly no hacks"), REPLACED the same day
// with a real compiled ps_2_0 pixel shader (re_notes/shaders/options_blur.hlsl, a
// 9-tap weighted blur, compiled offline via fxc.exe and embedded as bytecode in
// options_blur_ps.h -- no D3DX/runtime shader compiler linked, matching this
// project's standing "no extra runtime dependencies" policy). StretchRect is still
// used for the initial downsample (still the cheapest way to get a small capture
// texture), but the actual smoothing is now the real shader's job, and the
// GetSurfaceLevel bug is fixed by fetching it through the TEXTURE's own vtable.
//
// MUST be D3DPOOL_DEFAULT (real D3D9 requirement for anything usable as a render
// target) -- unlike every other texture this file caches (all D3DPOOL_MANAGED, which
// the runtime keeps a system-memory backup of and silently recovers across a device
// Reset/recreate), a DEFAULT-pool resource is genuinely INVALIDATED by Reset and
// must be explicitly released beforehand -- added to ReleaseAllCachedTextures for
// exactly this reason (see that function's own comment).
void* g_optBlurTexture = nullptr;
constexpr int kBlurTextureW = 160, kBlurTextureH = 128; // small on purpose -- the whole point is a strong downsample

bool EnsureBlurTexture(void* device)
{
    if (g_optBlurTexture) return true;
    void** deviceVtbl = *reinterpret_cast<void***>(device);
    auto createTexture = reinterpret_cast<CreateTexture_t>(deviceVtbl[kCreateTextureVtableIndex]);
    HRESULT hr = createTexture(device, kBlurTextureW, kBlurTextureH, 1, kD3DUSAGE_RENDERTARGET,
                                 kD3DFMT_A8R8G8B8, kD3DPOOL_DEFAULT, &g_optBlurTexture, nullptr);
    if (FAILED(hr) || !g_optBlurTexture) { g_optBlurTexture = nullptr; return false; }
    return true;
}

// Real compiled ps_2_0 shader (options_blur_ps.h). Unlike g_optBlurTexture, a shader
// object is not D3DPOOL-based and is NOT invalidated by Reset() (only textures/
// surfaces/buffers in D3DPOOL_DEFAULT need explicit release-before-Reset handling in
// real D3D9) -- deliberately NOT added to ReleaseAllCachedTextures for that reason;
// created once and lives for the process.
void* g_optBlurPixelShader = nullptr;

bool EnsureBlurShader(void* device)
{
    if (g_optBlurPixelShader) return true;
    void** deviceVtbl = *reinterpret_cast<void***>(device);
    auto createPixelShader = reinterpret_cast<CreatePixelShader_t>(deviceVtbl[kCreatePixelShaderVtableIndex]);
    HRESULT hr = createPixelShader(device, reinterpret_cast<const DWORD*>(g_optionsBlurPixelShaderBytecode), &g_optBlurPixelShader);
    if (FAILED(hr) || !g_optBlurPixelShader) { g_optBlurPixelShader = nullptr; return false; }
    return true;
}

// Downsamples the real backbuffer's (regionX, regionY, regionW, regionH) rect
// (design-space, same convention as every other position in this file) into the
// small blur texture, runs the real 9-tap blur shader over it, then draws the result
// back stretched over the same rect. Must be called BEFORE anything else this frame
// draws INTO that same screen region (the panel/diagram/labels), so they render sharp
// on top of the blur, not blurred themselves.
void DrawBlurredBackgroundRegion(void* device, float regionX, float regionY, float regionW, float regionH,
                                    float scaleX, float scaleY)
{
    if (!EnsureBlurTexture(device) || !EnsureBlurShader(device)) return;
    void** deviceVtbl = *reinterpret_cast<void***>(device);
    auto getRenderTarget = reinterpret_cast<GetRenderTarget_t>(deviceVtbl[kGetRenderTargetVtableIndex]);
    auto stretchRect = reinterpret_cast<StretchRect_t>(deviceVtbl[kStretchRectVtableIndex]);
    auto getSamplerState = reinterpret_cast<GetSamplerState_t>(deviceVtbl[kGetSamplerStateVtableIndex]);
    auto setSamplerState = reinterpret_cast<SetSamplerState_t>(deviceVtbl[kSetSamplerStateVtableIndex]);
    auto setPixelShader = reinterpret_cast<SetPixelShader_t>(deviceVtbl[kSetPixelShaderVtableIndex]);
    auto getPixelShader = reinterpret_cast<GetPixelShader_t>(deviceVtbl[kGetPixelShaderVtableIndex]);
    auto setPixelShaderConstantF = reinterpret_cast<SetPixelShaderConstantF_t>(deviceVtbl[kSetPixelShaderConstantFVtableIndex]);
    auto setTexture = reinterpret_cast<SetTexture_t>(deviceVtbl[kSetTextureVtableIndex]);
    auto setFVF = reinterpret_cast<SetFVF_t>(deviceVtbl[kSetFVFVtableIndex]);
    auto setRenderState = reinterpret_cast<SetRenderState_t>(deviceVtbl[kSetRenderStateVtableIndex]);
    auto getRenderState = reinterpret_cast<GetRenderState_t>(deviceVtbl[kGetRenderStateVtableIndex]);
    auto drawPrimitiveUP = reinterpret_cast<DrawPrimitiveUP_t>(deviceVtbl[kDrawPrimitiveUPVtableIndex]);

    void* backSurface = nullptr;
    // GetRenderTarget(0) IS the real backbuffer surface currently being built this
    // frame -- we're hooked at the very top of EndScene, so at this point it already
    // holds the complete, sharp, just-rendered game frame (this engine's own 3D
    // rendering for the frame is long done by the time EndScene is even called);
    // nothing about our own draw calls has touched it yet.
    if (FAILED(getRenderTarget(device, 0, &backSurface)) || !backSurface) return;

    // GetSurfaceLevel is an IDirect3DTexture9 method, NOT an IDirect3DDevice9 one --
    // MUST be fetched through the TEXTURE's own vtable, not deviceVtbl. This is the
    // exact bug that crashed the game (see this function's own header comment) --
    // deviceVtbl[kGetSurfaceLevelVtableIndex] was really calling the DEVICE's index-18
    // method (GetBackBuffer, 4 args) with a 2-arg call, corrupting the stack.
    void** blurTexVtbl = *reinterpret_cast<void***>(g_optBlurTexture);
    auto getSurfaceLevel = reinterpret_cast<GetSurfaceLevel_t>(blurTexVtbl[kGetSurfaceLevelVtableIndex]);

    void* blurSurface = nullptr;
    if (FAILED(getSurfaceLevel(g_optBlurTexture, 0, &blurSurface)) || !blurSurface) {
        reinterpret_cast<Release_t>((*reinterpret_cast<void***>(backSurface))[kSurfaceReleaseVtableIndex])(backSurface);
        return;
    }

    RECT srcRect = {
        static_cast<LONG>(regionX * scaleX), static_cast<LONG>(regionY * scaleY),
        static_cast<LONG>((regionX + regionW) * scaleX), static_cast<LONG>((regionY + regionH) * scaleY)
    };
    stretchRect(device, backSurface, &srcRect, blurSurface, nullptr, kD3DTEXF_LINEAR);

    // GetRenderTarget/GetSurfaceLevel both AddRef -- release our own references once
    // the blit is done (the texture itself, and therefore its pixel data, is
    // unaffected -- this only releases the temporary surface interface pointers).
    reinterpret_cast<Release_t>((*reinterpret_cast<void***>(backSurface))[kSurfaceReleaseVtableIndex])(backSurface);
    reinterpret_cast<Release_t>((*reinterpret_cast<void***>(blurSurface))[kSurfaceReleaseVtableIndex])(blurSurface);

    // LINEAR sampler filtering (default is POINT) so the shader's own taps sample
    // smoothly rather than off blocky texels -- save/restore around this draw so
    // later draws this same frame (glyph icons, hint text, all via
    // DrawGenericTexturedQuad) aren't left filtering differently.
    DWORD oldMagFilter = kD3DTEXF_POINT, oldMinFilter = kD3DTEXF_POINT;
    getSamplerState(device, 0, kD3DSAMP_MAGFILTER, &oldMagFilter);
    getSamplerState(device, 0, kD3DSAMP_MINFILTER, &oldMinFilter);
    setSamplerState(device, 0, kD3DSAMP_MAGFILTER, kD3DTEXF_LINEAR);
    setSamplerState(device, 0, kD3DSAMP_MINFILTER, kD3DTEXF_LINEAR);

    DWORD oldZEnable = 0, oldLighting = 0, oldAlphaBlend = 0, oldCull = 0;
    getRenderState(device, kD3DRS_ZENABLE, &oldZEnable);
    getRenderState(device, kD3DRS_LIGHTING, &oldLighting);
    getRenderState(device, kD3DRS_ALPHABLENDENABLE, &oldAlphaBlend);
    getRenderState(device, kD3DRS_CULLMODE, &oldCull);

    void* oldPixelShader = nullptr;
    getPixelShader(device, &oldPixelShader);
    setPixelShader(device, g_optBlurPixelShader);

    // texelSize register c0, matches options_blur.hlsl's own `float4 texelSize :
    // register(c0)` -- .xy is (1/captureWidth, 1/captureHeight), what the shader's
    // 9 taps offset by.
    const float texelSize[4] = {
        1.0f / static_cast<float>(kBlurTextureW), 1.0f / static_cast<float>(kBlurTextureH), 0.0f, 0.0f
    };
    setPixelShaderConstantF(device, 0, texelSize, 1);

    // Thin, dedicated draw here rather than reusing DrawGenericTexturedQuad, which
    // unconditionally forces SetPixelShader(device, nullptr) for its own fixed-
    // function draw -- this quad specifically needs the real shader left bound.
    // Fixed-function texture-stage state doesn't apply once a real pixel shader is
    // set (the shader fully owns color output), so none of that needs touching here.
    setRenderState(device, kD3DRS_ZENABLE, kD3DZB_FALSE);
    setRenderState(device, kD3DRS_LIGHTING, FALSE);
    setRenderState(device, kD3DRS_ALPHABLENDENABLE, FALSE);
    setRenderState(device, kD3DRS_CULLMODE, kD3DCULL_NONE);

    setTexture(device, 0, g_optBlurTexture);
    setFVF(device, kFVF);

    float dx = regionX * scaleX;
    float dy = regionY * scaleY;
    float dw = regionW * scaleX;
    float dh = regionH * scaleY;
    ScreenVertex verts[4] = {
        { dx - 0.5f,      dy - 0.5f,      0.0f, 1.0f, 0xFFFFFFFFu, 0.0f, 0.0f },
        { dx + dw - 0.5f, dy - 0.5f,      0.0f, 1.0f, 0xFFFFFFFFu, 1.0f, 0.0f },
        { dx - 0.5f,      dy + dh - 0.5f, 0.0f, 1.0f, 0xFFFFFFFFu, 0.0f, 1.0f },
        { dx + dw - 0.5f, dy + dh - 0.5f, 0.0f, 1.0f, 0xFFFFFFFFu, 1.0f, 1.0f },
    };
    drawPrimitiveUP(device, kD3DPT_TRIANGLESTRIP, 2, verts, sizeof(ScreenVertex));

    setTexture(device, 0, nullptr);
    setRenderState(device, kD3DRS_ZENABLE, oldZEnable);
    setRenderState(device, kD3DRS_LIGHTING, oldLighting);
    setRenderState(device, kD3DRS_ALPHABLENDENABLE, oldAlphaBlend);
    setRenderState(device, kD3DRS_CULLMODE, oldCull);

    setPixelShader(device, oldPixelShader);
    if (oldPixelShader) {
        void** vtbl = *reinterpret_cast<void***>(oldPixelShader);
        reinterpret_cast<Release_t>(vtbl[kSurfaceReleaseVtableIndex])(oldPixelShader);
    }

    setSamplerState(device, 0, kD3DSAMP_MAGFILTER, oldMagFilter);
    setSamplerState(device, 0, kD3DSAMP_MINFILTER, oldMinFilter);
}

// Issue #92, 2026-08-26 -- real, word-wrapped, multi-line text render for
// DrawWarningModal's own dedicated canvas (kWarningTextureWidth/Height). Same
// two-pass outline+fill compositing technique as RenderTextToArgbBuffer/
// RenderMaskLuminance (see that function's own comment for why), deliberately
// NOT sharing those functions' static buffers/DT_SINGLELINE behavior -- this is
// a genuinely separate, larger, wrapped-text canvas, not a resize of the
// existing single-line notification-toast pipeline.
// Modal text markup (2026-09-22): a paragraph (text between '\n') may start with one marker character selecting its
// colour class -- 0x01 = warning, 0x02 = positive, 0x03 = heading, none = normal -- and may then start with ONE leading
// symbol/emoji (a code point >= U+2190, e.g. a warning sign or check mark) drawn in a symbol font in a left gutter.
// Text is UTF-8; the modal renders it as UTF-16 (DrawTextW).
constexpr int kWarningClassCount = 4;
struct WarningClassColor { BYTE r, g, b; };
constexpr WarningClassColor kWarningClassColors[kWarningClassCount] = {
    { 255, 212, 0 },   // 0 normal (the original modal yellow)
    { 255, 96, 64 },   // 1 warning
    { 140, 255, 150 }, // 2 positive
    { 255, 255, 255 }, // 3 heading
};

// classFilter: -1 = every paragraph (outline pass), otherwise only paragraphs of that colour class are drawn (layout is
// identical in every pass because skipped paragraphs still advance the cursor by their measured height).
bool RenderWarningTextMask(const char* text, const POINT* offsets, int offsetCount, BYTE* outLuminance, int fontHeightPx,
                           int classFilter)
{
    BITMAPINFO bmi = {};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = kWarningTextureWidth;
    bmi.bmiHeader.biHeight = -kWarningTextureHeight;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    HDC screenDC = GetDC(nullptr);
    HDC memDC = CreateCompatibleDC(screenDC);
    ReleaseDC(nullptr, screenDC);
    if (!memDC) return false;

    void* bits = nullptr;
    HBITMAP dib = CreateDIBSection(memDC, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!dib || !bits) {
        DeleteDC(memDC);
        return false;
    }

    HBITMAP oldBmp = static_cast<HBITMAP>(SelectObject(memDC, dib));
    RECT full = { 0, 0, kWarningTextureWidth, kWarningTextureHeight };
    FillRect(memDC, &full, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));

    HFONT font = CreateFontA(fontHeightPx, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                              ANSI_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                              ANTIALIASED_QUALITY, DEFAULT_PITCH, ResolveFontFamily(FontRole::Default));
    // Symbol/emoji font for the leading-symbol gutter (monochrome outlines under GDI; falls back to Segoe UI Symbol).
    HFONT iconFont = CreateFontW(fontHeightPx, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                  DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                  ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Segoe UI Emoji");
    HFONT oldFont = static_cast<HFONT>(SelectObject(memDC, font));
    SetBkMode(memDC, TRANSPARENT);
    SetTextColor(memDC, RGB(255, 255, 255));

    int wideLen = MultiByteToWideChar(CP_UTF8, 0, text, -1, nullptr, 0);
    static wchar_t wide[2048];
    if (wideLen <= 0 || wideLen > 2048) wideLen = 0;
    if (wideLen > 0) MultiByteToWideChar(CP_UTF8, 0, text, -1, wide, wideLen);
    TEXTMETRICW tm = {};
    GetTextMetricsW(memDC, &tm);
    const int lineHeight = tm.tmHeight > 0 ? tm.tmHeight : fontHeightPx;

    constexpr int kWarningTextMarginPx = 24;
    constexpr int kIconGutterPx = 34;
    for (int i = 0; i < offsetCount && wideLen > 0; ++i) {
        int y = kWarningTextMarginPx + offsets[i].y;
        const wchar_t* p = wide;
        while (true) {
            const wchar_t* eol = p;
            while (*eol && *eol != L'\n') ++eol;
            const wchar_t* q = p;
            int cls = 0;
            if (*q >= 1 && *q <= 3) { cls = static_cast<int>(*q); ++q; }
            // optional leading symbol (BMP >= U+2190, or a surrogate pair for non-BMP emoji)
            const wchar_t* iconStart = nullptr;
            int iconLen = 0;
            if (q < eol && (*q >= 0x2190 || (*q >= 0xD800 && *q <= 0xDBFF))) {
                iconStart = q;
                iconLen = (*q >= 0xD800 && *q <= 0xDBFF && q + 1 < eol) ? 2 : 1;
                q += iconLen;
                while (q < eol && *q == L' ') ++q;
            }
            const int textLen = static_cast<int>(eol - q);
            const int textLeft = kWarningTextMarginPx + (iconLen ? kIconGutterPx : 0) + offsets[i].x;
            int h = lineHeight;
            if (textLen > 0) {
                RECT calc = { textLeft, y, kWarningTextureWidth - kWarningTextMarginPx + offsets[i].x, y + 4000 };
                DrawTextW(memDC, q, textLen, &calc, DT_CALCRECT | DT_CENTER | DT_WORDBREAK);
                h = calc.bottom - calc.top;
                if (h < lineHeight) h = lineHeight;
                if (classFilter < 0 || classFilter == cls) {
                    RECT textRect = { textLeft, y, kWarningTextureWidth - kWarningTextMarginPx + offsets[i].x, y + h };
                    DrawTextW(memDC, q, textLen, &textRect, DT_CENTER | DT_WORDBREAK | DT_NOCLIP | DT_TOP);
                }
            }
            if (iconLen && (classFilter < 0 || classFilter == cls)) {
                SelectObject(memDC, iconFont);
                RECT iconRect = { kWarningTextMarginPx + offsets[i].x, y, kWarningTextMarginPx + kIconGutterPx + offsets[i].x, y + h };
                DrawTextW(memDC, iconStart, iconLen, &iconRect, DT_LEFT | DT_NOCLIP | DT_TOP);
                SelectObject(memDC, font);
            }
            y += h;
            if (!*eol) break;
            p = eol + 1;
        }
    }

    SelectObject(memDC, oldFont);
    DeleteObject(font);
    DeleteObject(iconFont);

    const DWORD* src = static_cast<const DWORD*>(bits);
    for (int i = 0; i < kWarningTextureWidth * kWarningTextureHeight; ++i) {
        outLuminance[i] = static_cast<BYTE>(src[i] & 0xFF);
    }

    SelectObject(memDC, oldBmp);
    DeleteObject(dib);
    DeleteDC(memDC);
    return true;
}

bool RenderWarningTextToArgbBuffer(const char* text, DWORD* outPixels)
{
    static BYTE outlineMask[kWarningTextureWidth * kWarningTextureHeight];
    static BYTE fillMask[kWarningClassCount][kWarningTextureWidth * kWarningTextureHeight];

    const POINT kOutlineOffsets[9] = {
        { -1, -1 }, { 0, -1 }, { 1, -1 },
        { -1, 0 },  { 0, 0 },  { 1, 0 },
        { -1, 1 },  { 0, 1 },  { 1, 1 },
    };
    constexpr int kWarningFontHeightPx = 22;
    if (!RenderWarningTextMask(text, kOutlineOffsets, 9, outlineMask, kWarningFontHeightPx, -1)) return false;

    const POINT kFillOffset[1] = { { 0, 0 } };
    for (int c = 0; c < kWarningClassCount; ++c) {
        if (!RenderWarningTextMask(text, kFillOffset, 1, fillMask[c], kWarningFontHeightPx, c)) return false;
    }

    for (int i = 0; i < kWarningTextureWidth * kWarningTextureHeight; ++i) {
        DWORD alpha = outlineMask[i];
        unsigned r = 0, g = 0, b = 0;
        for (int c = 0; c < kWarningClassCount; ++c) {
            const unsigned f = fillMask[c][i];
            r += f * kWarningClassColors[c].r / 255;
            g += f * kWarningClassColors[c].g / 255;
            b += f * kWarningClassColors[c].b / 255;
        }
        if (r > 255) r = 255;
        if (g > 255) g = 255;
        if (b > 255) b = 255;
        outPixels[i] = (alpha << 24) | (r << 16) | (g << 8) | b;
    }
    return true;
}

void EnsureWarningTextTexture(void* device, const char* text)
{
    if (g_warningTextTexture && strcmp(g_warningTextureRenderedFor, text) == 0) return;

    if (!g_warningTextTexture) {
        void** deviceVtbl = *reinterpret_cast<void***>(device);
        auto createTexture = reinterpret_cast<CreateTexture_t>(deviceVtbl[kCreateTextureVtableIndex]);
        HRESULT hr = createTexture(device, kWarningTextureWidth, kWarningTextureHeight, 1, 0,
                                    kD3DFMT_A8R8G8B8, kD3DPOOL_MANAGED, &g_warningTextTexture, nullptr);
        if (FAILED(hr) || !g_warningTextTexture) {
            g_warningTextTexture = nullptr;
            return;
        }
    }

    void** texVtbl = *reinterpret_cast<void***>(g_warningTextTexture);
    auto getSurfaceLevel = reinterpret_cast<GetSurfaceLevel_t>(texVtbl[kGetSurfaceLevelVtableIndex]);
    void* surface = nullptr;
    if (FAILED(getSurfaceLevel(g_warningTextTexture, 0, &surface)) || !surface) return;

    void** surfaceVtbl = *reinterpret_cast<void***>(surface);
    auto lockRect = reinterpret_cast<SurfaceLockRect_t>(surfaceVtbl[kSurfaceLockRectVtableIndex]);
    auto unlockRect = reinterpret_cast<SurfaceUnlockRect_t>(surfaceVtbl[kSurfaceUnlockRectVtableIndex]);
    auto releaseSurface = reinterpret_cast<Release_t>(surfaceVtbl[kSurfaceReleaseVtableIndex]);

    LockedRect locked = {};
    if (SUCCEEDED(lockRect(surface, &locked, nullptr, 0)) && locked.pBits) {
        static DWORD pixels[kWarningTextureWidth * kWarningTextureHeight];
        if (RenderWarningTextToArgbBuffer(text, pixels)) {
            for (int y = 0; y < kWarningTextureHeight; ++y) {
                memcpy(static_cast<BYTE*>(locked.pBits) + y * locked.Pitch,
                       pixels + y * kWarningTextureWidth, kWarningTextureWidth * sizeof(DWORD));
            }
            strncpy_s(g_warningTextureRenderedFor, text, _TRUNCATE);
        }
        unlockRect(surface);
    }
    releaseSurface(surface);
}

// Issue #92, 2026-08-26 -- the actual dismiss-required warning modal: a real,
// styled ("like our menu"), ~225px-tall (@1080p design space) blurred panel,
// direct spec. Reuses DrawBlurredBackgroundRegion (this project's existing
// Options-screen blur mechanism) for the panel background, the new
// kWarningTextureWidth/Height canvas for the wrapped explanation text, and the
// real controller A-glyph (GetControllerGlyphAssetName/GetOrLoadGlyphIconTexture,
// this project's own established glyph system -- direct correction: "glyph too")
// as a decorative accent rather than precisely inline with the word "A" in the
// text (real per-glyph text-layout measurement is a much larger undertaking than
// this warning's own scope justifies -- the icon is clearly present and legible,
// just not pixel-locked to one specific word).
void DrawWarningModal(void* device, const char* text)
{
    float scaleX = 1.0f, scaleY = 1.0f;
    GetResolutionScale(device, scaleX, scaleY);

    // 1080p design-space panel rect -- 640x225 satisfies the "200-250px @1080p"
    // spec (225 tall), centered on screen both axes, same design-space convention
    // (ConvertRealScreenPosToDesignSpace's own 1920x1080 basis) as every other
    // element in this codebase.
    constexpr float kPanelW = 640.0f;
    constexpr float kPanelH = 720.0f; // was 600 (v0.0.3-x64 VAC notice), originally 225 -- keep >= kWarningTextureHeight + 12 (text top) + 44 (A glyph row)
    const float panelX = (1920.0f - kPanelW) * 0.5f;
    const float panelY = (1080.0f - kPanelH) * 0.5f;

    DrawBlurredBackgroundRegion(device, panelX, panelY, kPanelW, kPanelH, scaleX, scaleY);

    EnsureWarningTextTexture(device, text); // DrawOverlayMessage's locked snapshot, never g_overlayText directly
    if (g_warningTextTexture) {
        // Text canvas centered in the upper 2/3 of the panel, leaving room below
        // for the glyph icon.
        float textDrawW = static_cast<float>(kWarningTextureWidth);
        float textDrawH = static_cast<float>(kWarningTextureHeight);
        float textX = panelX + (kPanelW - textDrawW) * 0.5f;
        float textY = panelY + 12.0f;
        // 2026-09-15 -- real warning-yellow tint (was hardcoded white), applied the
        // same proven way OverlayAnimStyle::Gold already tints the ordinary toast's
        // own white-fill/black-outline text texture (ComputeQuadColors' own comment):
        // the outline stays black (near-zero RGB, unaffected by any tint multiply),
        // only the white FILL becomes this color. Every message shown through this
        // modal is by definition a real, must-see warning (ShowOverlayMessageUntilDismissed's
        // own stated purpose) -- distinct, bright, unambiguous yellow (not the same
        // warm-gold tone as OverlayAnimStyle::Gold's celebratory "MW32011NCP Started"
        // homage, a different thing entirely) rather than a per-message color choice
        // this single current use doesn't yet need.
        constexpr DWORD kWarningTextTint = 0xFFFFFFFFu; // colours are baked per paragraph class in RenderWarningTextToArgbBuffer
        DrawGenericTexturedQuad(device, g_warningTextTexture, textX * scaleX, textY * scaleY,
                                  textDrawW * scaleX, textDrawH * scaleY,
                                  kWarningTextTint, 0.0f, 0.0f, 1.0f, 1.0f, /*premultipliedAlpha=*/true, /*isTextOrGlyph=*/true);
    }

    // Real A-button glyph, this project's own established resolver/loader/draw
    // primitives (GetControllerGlyphAssetName/GetOrLoadGlyphIconTexture/
    // DrawGenericTexturedQuad) -- same three-call pattern already used for the
    // Options screen's own row-confirm A-glyph.
    const char* aAsset = GetControllerGlyphAssetName(PhysicalInput::A, g_modConfig.glyphStyle);
    if (aAsset && aAsset[0]) {
        void* iconTex = nullptr; int iconW = 0, iconH = 0;
        if (GetOrLoadGlyphIconTexture(device, aAsset, iconTex, iconW, iconH) && iconH > 0) {
            float iconHpx = 28.0f;
            float iconWpx = iconHpx * (static_cast<float>(iconW) / static_cast<float>(iconH));
            float iconX = panelX + (kPanelW - iconWpx) * 0.5f;
            float iconY = panelY + kPanelH - iconHpx - 16.0f;
            DrawGenericTexturedQuad(device, iconTex, iconX * scaleX, iconY * scaleY,
                                      iconWpx * scaleX, iconHpx * scaleY,
                                      0xFFFFFFFFu, 0.0f, 0.0f, 1.0f, 1.0f, /*premultipliedAlpha=*/true, /*isTextOrGlyph=*/true);
        }
    }
}

// ---- Phase A: full-screen post-process pipeline foundation (visual-suite plan,
// C:\Users\kyesa\.claude\plans\twinkly-tickling-gem.md) --------------------------
//
// New, genuinely missing plumbing: a way to capture the fully-rendered frame
// (this project's own overlay draws included -- this runs at the very end of
// Hook_EndScene, after every other draw call above), render it into an offscreen
// texture, run an arbitrary pixel shader pass over it, and present the result.
// DrawBlurredBackgroundRegion's existing pattern only captures a small SUB-REGION
// for a downsampled blur -- this is a genuinely different, full-resolution
// capture, reusing the same real GetRenderTarget/StretchRect technique at 1:1
// scale instead of a downsample.
//
// D3DPOOL_DEFAULT (matches g_optBlurTexture's own reasoning -- a real render
// target, invalidated by Reset, must be explicitly released beforehand; added to
// ReleaseAllCachedTextures for exactly this reason, see that function's own
// comment). Sized dynamically to the REAL current backbuffer dimensions (read
// live from the backbuffer surface's own GetDesc, not a cached/assumed value),
// recreated only when that size actually changes -- correctly handles this
// project's own InternalRenderScalePercent feature and any real window resize.
void* g_fullscreenCaptureTexture = nullptr;
int g_fullscreenCaptureTexW = 0;
int g_fullscreenCaptureTexH = 0;

bool EnsureFullscreenCaptureTexture(void* device, int width, int height)
{
    if (g_fullscreenCaptureTexture && g_fullscreenCaptureTexW == width && g_fullscreenCaptureTexH == height) {
        return true;
    }
    // Diagnostic (2026-08-26, live-reported "crashes after ~30s") confirmed
    // this recreates exactly once, at startup, never again during play --
    // g_fullscreenCaptureTexture (shared between Phase B's RCAS and Phase E's
    // motion blur, called from two different points in the frame) is NOT
    // thrashing. Diagnostic logging removed once that was confirmed.
    //
    // 2026-09-23 -- RE-ADDED, read-only, damage-triggered-lag investigation.
    // That 2026-08-26 finding predates today's confirmed backbuffer-size
    // instability (GetViewport observed oscillating between native and the
    // InternalRenderScalePercent-scaled size within the same tight window --
    // see known_issues_x64.md's newest round) and predates the user's own
    // live isolation (101% render scale = barely noticeable lag, 300% =
    // severe -- cost scales with the target's real pixel area, exactly what
    // a genuine CreateTexture/Release thrash at THIS size would cost). If
    // this texture is now recreating repeatedly (not once at startup) while
    // FsrSharpenEnabled/MotionBlurEnabled are both on (confirmed live config
    // this session), that's the real mechanism; if it still only fires once,
    // this specific theory is cleanly ruled out too.
    {
        static int s_recreateCount = 0;
        ++s_recreateCount;
        char buf[220];
        sprintf_s(buf, "[fs-capture-tex-diag] recreate #%d: %dx%d -> %dx%d (prior tex %s)",
                   s_recreateCount, g_fullscreenCaptureTexW, g_fullscreenCaptureTexH, width, height,
                   g_fullscreenCaptureTexture ? "existed" : "null");
        LogFromController(buf);
    }
    if (g_fullscreenCaptureTexture) {
        void** vtbl = *reinterpret_cast<void***>(g_fullscreenCaptureTexture);
        reinterpret_cast<Release_t>(vtbl[kSurfaceReleaseVtableIndex])(g_fullscreenCaptureTexture);
        g_fullscreenCaptureTexture = nullptr;
    }
    g_fullscreenCaptureTexW = 0;
    g_fullscreenCaptureTexH = 0;
    if (width <= 0 || height <= 0) return false;

    void** deviceVtbl = *reinterpret_cast<void***>(device);
    auto createTexture = reinterpret_cast<CreateTexture_t>(deviceVtbl[kCreateTextureVtableIndex]);
    HRESULT hr = createTexture(device, width, height, 1, kD3DUSAGE_RENDERTARGET,
                                 kD3DFMT_A8R8G8B8, kD3DPOOL_DEFAULT, &g_fullscreenCaptureTexture, nullptr);
    if (FAILED(hr) || !g_fullscreenCaptureTexture) {
        g_fullscreenCaptureTexture = nullptr;
        return false;
    }
    g_fullscreenCaptureTexW = width;
    g_fullscreenCaptureTexH = height;
    return true;
}

// REMOVED 2026-08-28 -- a SetVertexDeclaration-based fix for issue #100
// (this comment's own former home, EnsureScreenVertexDeclaration/
// g_screenVertexDeclaration) caused a real, repeatable crash (Event
// Viewer: iw5sp.exe / d3d9.dll, 0xc0000005, confirmed via the deployed
// DLL's own timestamp to recur on the build that ALSO had the
// dangling-pointer-after-Reset theory's fix applied, ruling that out as
// the explanation). Fully removed rather than left half-fixed -- see
// DrawFullScreenPass's own header comment and known_issues.md issue #100
// for the current state of this investigation.

// Phase A's own no-op validation shader -- see fullscreen_passthrough_ps.h's own
// header comment. A real effect (RCAS/FXAA/motion blur) reuses this exact same
// Ensure*/DrawFullScreenPass infrastructure with its own compiled shader instead
// of this one, once this pass's own plumbing is confirmed stable.
void* g_fullscreenPassthroughPixelShader = nullptr;

bool EnsureFullscreenPassthroughShader(void* device)
{
    if (g_fullscreenPassthroughPixelShader) return true;
    void** deviceVtbl = *reinterpret_cast<void***>(device);
    auto createPixelShader = reinterpret_cast<CreatePixelShader_t>(deviceVtbl[kCreatePixelShaderVtableIndex]);
    HRESULT hr = createPixelShader(device, reinterpret_cast<const DWORD*>(g_fullscreenPassthroughPixelShaderBytecode),
                                     &g_fullscreenPassthroughPixelShader);
    if (FAILED(hr) || !g_fullscreenPassthroughPixelShader) {
        g_fullscreenPassthroughPixelShader = nullptr;
        return false;
    }
    return true;
}

// Phase B -- called right after SetPixelShader, before the draw call, so each
// real effect can bind its own pixel shader constants (RCAS needs texelSize +
// sharpness; a future FXAA/motion-blur pass would set its own the same way).
// texelW/texelH are 1/capturedFrameWidth and 1/capturedFrameHeight -- the exact
// dimensions DrawFullScreenPass already resolved to g_fullscreenCaptureTexture,
// correct for every effect since they all sample that same texture.
using FullScreenShaderSetupFn = void(*)(void* device, float texelW, float texelH);

// Generic, reusable full-screen post-process pass: captures the current real
// backbuffer into g_fullscreenCaptureTexture, then draws it back over the full
// backbuffer through the given pixel shader. Every full-screen effect (Phase A's
// own passthrough, Phase B's RCAS, a future FXAA/motion-blur pass) calls this
// SAME function with its own shader and an optional constant-setup callback.
//
// FIXED 2026-08-27 (issue #96 follow-up, motion-blur-on-HUD investigation):
// this function's own save/restore contract was genuinely incomplete --
// sampler state, render state, and pixel shader were all correctly saved and
// restored, but the VIEWPORT was never touched at all (no save, no restore),
// and texture stage 0 was force-set to nullptr at the end instead of restored
// to whatever was actually bound before this function ran. A full-screen
// post-process pass has no business assuming it can leave the device in any
// state other than exactly how it found it -- the engine's own subsequent
// draws (compositing the next viewport/exclusion-zone sub-rect, or drawing
// native HUD elements) commonly assume state persists from their own last
// draw call rather than re-setting everything themselves, a completely
// normal D3D9 pattern. Leaving the viewport untouched and texture stage 0
// nulled instead of restored is a real, concrete way this function could
// have been corrupting what the engine expected to still be set, independent
// of which specific hook fires it or how many times per frame.
// Issue #100 (2026-08-28) -- REAL ROOT CAUSE FOUND AND FIXED, via a 9-round
// live isolation-test bisection (full trail: known_issues.md issue #100).
// Live-reported: motion blur broke the native "you are hurt, get to cover"
// low-health warning (progressive red-screen vignette + text) -- isolated
// purely to motion blur, not FSR (which calls this same function, just from
// a different point in the frame -- see below). Each round temporarily
// skipped one specific piece of this function's own save/set/restore
// sequence and had the user re-test live; ruled out, in order: the engine
// hook's mere existence, the backbuffer capture (StretchRect), the real
// `drawPrimitiveUP` draw command itself, the pixel shader bind, the forced
// full-screen viewport, and all four render states (ZENABLE/LIGHTING/
// ALPHABLENDENABLE/CULLMODE) -- before landing on `SetFVF`: calling it AT
// ALL from this function, even restored to the exact original value
// immediately afterward, broke the native warning. Splitting further
// confirmed FVF specifically (not the texture0 bind) -- and specifically
// that NEITHER our own `SetFVF(kFVF)` NOR the restoring `SetFVF(oldFVF)`
// call could happen, in either direction, for the native warning to work.
// Most likely mechanism (not independently confirmed): the native renderer
// tracks its own "last bound FVF" state separately from the real D3D9
// device value (a common redundant-state-avoidance optimization), and this
// function's own `SetFVF` call desyncs that cache in a way a plain restore
// can't fix, even though the device itself ends up holding the correct
// value again.
//
// Real fix, part 1 (SetVertexDeclaration) -- TRIED AND REVERTED 2026-08-28.
// `SetVertexDeclaration` looked like the clean answer (a genuinely separate
// D3D9 state slot from FVF, letting this function describe ScreenVertex's
// own layout for its draw without ever calling SetFVF) -- but it caused a
// real, repeatable crash the moment it shipped (Event Viewer: iw5sp.exe /
// d3d9.dll, access violation 0xc0000005, same exact fault offset on two
// separate runs). The first theory -- a missing `ReleaseAllCachedTextures`
// entry for the new cached declaration, leaving a dangling COM pointer
// after a device Reset -- was fixed and STILL crashed identically on the
// next run (confirmed via the deployed DLL's own build timestamp that the
// fix really was loaded), ruling that out as the explanation. Rather than
// keep guessing live against a real crash, `SetVertexDeclaration` was
// fully removed. Real fix, part 2: this function now calls neither `SetFVF`
// nor `SetVertexDeclaration` at all, in either direction -- reproducing
// the exact isolation-test stage (stage 9 of the original 9-round
// bisection) already LIVE-CONFIRMED both to fix the native warning and to
// never crash. Our own quad draws using whatever vertex format is already
// ambient at this point in the frame -- occasionally visually wrong for
// this pass specifically (a "pixelated" look already reported, right at
// the moment of an unarmored hit or on level entry) but proven safe. A
// real, correct way to also fix that cosmetic gap without reintroducing a
// crash is unstarted follow-up work, not attempted again this pass. See
// known_issues.md issue #100 for the complete trail.
//
// FSR/RCAS never hit this bug in the first place, not because it's
// immune to the same root cause, but because its own call to this same
// function runs from `Hook_EndScene`'s tail, strictly after all native UI
// dispatching for the frame is already done -- there's nothing left
// downstream that frame for a desynced FVF cache to affect. Motion blur's
// own hook point (`Hook_693ff0`, `analog_input_hooks.cpp`) fires BEFORE
// that native dispatch runs, which is why it was the one exposing this.
//
// FIXED 2026-08-27 (issue #96 follow-up, motion-blur-on-HUD investigation):
// this function's own save/restore contract was genuinely incomplete --
// sampler state, render state, and pixel shader were all correctly saved and
// restored, but the VIEWPORT was never touched at all (no save, no restore),
// and texture stage 0 was force-set to nullptr at the end instead of restored
// to whatever was actually bound before this function ran. A full-screen
// post-process pass has no business assuming it can leave the device in any
// state other than exactly how it found it -- the engine's own subsequent
// draws (compositing the next viewport/exclusion-zone sub-rect, or drawing
// native HUD elements) commonly assume state persists from their own last
// draw call rather than re-setting everything themselves, a completely
// normal D3D9 pattern.
// Set by the caller for passes that need bilinear taps (motion blur); everything else stays point-sampled.
bool g_fullScreenPassLinear = false;
// SMAA multi-stage support (2026-09-21). Set by RunSmaa around individual DrawFullScreenPass calls, reset after.
void* g_fsInputTex = nullptr;      // if set: caller already captured the scene; bind this as s0, skip the capture
void* g_fsTargetSurf = nullptr;    // if set: render into this surface instead of the current render target
void* g_fsTex1 = nullptr;          // bound at s1 when set
void* g_fsTex2 = nullptr;          // bound at s2 when set
DWORD g_fsFilter1 = 2, g_fsFilter2 = 1; // s1/s2 min/mag filters (2=linear, 1=point)
bool g_fsClearTarget = false;      // clear g_fsTargetSurf to 0 before drawing
bool g_fsCaptureOnly = false;      // only capture the scene into g_fullscreenCaptureTexture, then return

void DrawFullScreenPass(void* device, void* pixelShader, FullScreenShaderSetupFn onShaderBound = nullptr)
{
    if (!pixelShader) return;
    void** deviceVtbl = *reinterpret_cast<void***>(device);
    auto getRenderTarget = reinterpret_cast<GetRenderTarget_t>(deviceVtbl[kGetRenderTargetVtableIndex]);
    auto stretchRect = reinterpret_cast<StretchRect_t>(deviceVtbl[kStretchRectVtableIndex]);
    auto getSamplerState = reinterpret_cast<GetSamplerState_t>(deviceVtbl[kGetSamplerStateVtableIndex]);
    auto setSamplerState = reinterpret_cast<SetSamplerState_t>(deviceVtbl[kSetSamplerStateVtableIndex]);
    auto getViewport = reinterpret_cast<GetViewport_t>(deviceVtbl[kGetViewportVtableIndex]);
    auto setViewport = reinterpret_cast<SetViewport_t>(deviceVtbl[kSetViewportVtableIndex]);
    auto getTexture = reinterpret_cast<GetTexture_t>(deviceVtbl[kGetTextureVtableIndex]);
    auto setPixelShader = reinterpret_cast<SetPixelShader_t>(deviceVtbl[kSetPixelShaderVtableIndex]);
    auto getPixelShader = reinterpret_cast<GetPixelShader_t>(deviceVtbl[kGetPixelShaderVtableIndex]);
    auto setTexture = reinterpret_cast<SetTexture_t>(deviceVtbl[kSetTextureVtableIndex]);
    auto setRenderState = reinterpret_cast<SetRenderState_t>(deviceVtbl[kSetRenderStateVtableIndex]);
    auto getRenderState = reinterpret_cast<GetRenderState_t>(deviceVtbl[kGetRenderStateVtableIndex]);
    auto drawPrimitiveUP = reinterpret_cast<DrawPrimitiveUP_t>(deviceVtbl[kDrawPrimitiveUPVtableIndex]);
    auto setStreamSource = reinterpret_cast<SetStreamSource_t>(deviceVtbl[kSetStreamSourceVtableIndex]);
    auto getStreamSource = reinterpret_cast<GetStreamSource_t>(deviceVtbl[kGetStreamSourceVtableIndex]);

    void* backSurface = nullptr;
    // GetRenderTarget(0) IS the real backbuffer surface, already fully rendered
    // (this project's own game logic AND this project's own overlay draws are
    // both long done by the time this runs -- called from the very end of
    // Hook_EndScene, per that function's own call site).
    if (FAILED(getRenderTarget(device, 0, &backSurface)) || !backSurface) return;

    void** backSurfaceVtbl = *reinterpret_cast<void***>(backSurface);
    auto getDesc = reinterpret_cast<SurfaceGetDesc_t>(backSurfaceVtbl[kSurfaceGetDescVtableIndex]);
    SurfaceDesc desc{};
    if (FAILED(getDesc(backSurface, &desc)) || desc.Width == 0 || desc.Height == 0) {
        reinterpret_cast<Release_t>(backSurfaceVtbl[kSurfaceReleaseVtableIndex])(backSurface);
        return;
    }

    if (g_fsInputTex) {
        reinterpret_cast<Release_t>(backSurfaceVtbl[kSurfaceReleaseVtableIndex])(backSurface);
    } else {
    if (!EnsureFullscreenCaptureTexture(device, static_cast<int>(desc.Width), static_cast<int>(desc.Height))) {
        reinterpret_cast<Release_t>(backSurfaceVtbl[kSurfaceReleaseVtableIndex])(backSurface);
        return;
    }

    void** captureTexVtbl = *reinterpret_cast<void***>(g_fullscreenCaptureTexture);
    auto getSurfaceLevel = reinterpret_cast<GetSurfaceLevel_t>(captureTexVtbl[kGetSurfaceLevelVtableIndex]);
    void* captureSurface = nullptr;
    if (FAILED(getSurfaceLevel(g_fullscreenCaptureTexture, 0, &captureSurface)) || !captureSurface) {
        reinterpret_cast<Release_t>(backSurfaceVtbl[kSurfaceReleaseVtableIndex])(backSurface);
        return;
    }

    // Same size, 1:1 copy -- POINT/NONE filtering both legal here, the backbuffer is
    // NOT multisampled on this system (live-diagnosed 2026-08-26, issue #93:
    // MultiSampleType=0 in a real GetDesc dump -- the earlier "MSAA resolve requires
    // D3DTEXF_NONE" theory was wrong and NOT the actual crash cause, kept as NONE
    // anyway since it's still the correct choice for a non-stretching copy).
    stretchRect(device, backSurface, nullptr, captureSurface, nullptr, kD3DTEXF_NONE);

    // CRASH FIX (2026-08-26, issue #93): live diagnostic logging (bracketing every
    // call in this function, see known_issues.md issue #93 for the full trail)
    // isolated the real access violation to exactly this pair of Release() calls --
    // specifically the SECOND one. `captureSurface` is an IDirect3DSurface9* (from
    // GetSurfaceLevel), but was being released through `captureTexVtbl` -- the
    // TEXTURE's (g_fullscreenCaptureTexture's) own vtable, not the SURFACE's own.
    // Release() sits at the same IUnknown slot (2) on every D3D9 COM interface, but
    // the actual compiled function body differs per real implementing class (a
    // texture's Release() and a surface's Release() manage different internal
    // layouts) -- calling the TEXTURE's Release() implementation with a SURFACE
    // pointer as `this` is genuine type confusion, corrupting whatever the texture's
    // Release() expected to find at that memory location. Exactly the same bug
    // CLASS this file's own DrawBlurredBackgroundRegion header comment already
    // documents (GetSurfaceLevel fetched via the wrong vtable) -- this is a second,
    // independent instance of it, on Release() instead of GetSurfaceLevel. Fixed by
    // fetching the surface's OWN vtable fresh, exactly like DrawBlurredBackgroundRegion's
    // own blurSurface release already does two functions above this one.
    void** captureSurfaceVtbl = *reinterpret_cast<void***>(captureSurface);
    reinterpret_cast<Release_t>(backSurfaceVtbl[kSurfaceReleaseVtableIndex])(backSurface);
    reinterpret_cast<Release_t>(captureSurfaceVtbl[kSurfaceReleaseVtableIndex])(captureSurface);
    }
    if (g_fsCaptureOnly) return;

    DWORD oldMagFilter = kD3DTEXF_POINT, oldMinFilter = kD3DTEXF_POINT;
    getSamplerState(device, 0, kD3DSAMP_MAGFILTER, &oldMagFilter);
    getSamplerState(device, 0, kD3DSAMP_MINFILTER, &oldMinFilter);
    setSamplerState(device, 0, kD3DSAMP_MAGFILTER, g_fullScreenPassLinear ? kD3DTEXF_LINEAR : kD3DTEXF_POINT);
    setSamplerState(device, 0, kD3DSAMP_MINFILTER, g_fullScreenPassLinear ? kD3DTEXF_LINEAR : kD3DTEXF_POINT);

    DWORD oldZEnable = 0, oldLighting = 0, oldAlphaBlend = 0, oldCull = 0, oldFogEnable = 0;
    getRenderState(device, kD3DRS_ZENABLE, &oldZEnable);
    getRenderState(device, kD3DRS_LIGHTING, &oldLighting);
    getRenderState(device, kD3DRS_ALPHABLENDENABLE, &oldAlphaBlend);
    getRenderState(device, kD3DRS_CULLMODE, &oldCull);
    // 2026-09-23, real DXVK-source-grounded hypothesis for "motion blur runs but
    // produces no visible effect under GraphicsApi=Vulkan": this function never
    // saved/restored/disabled D3DRS_FOGENABLE, unlike the four states above.
    // DXVK's own fog-update code (d3d9_device.cpp UpdateFog) has a direct comment
    // flagging our exact vertex shape as an edge case: "PositionT also implies W
    // fog, some D3D6 jank apparently relies on that" -- our quad is XYZRHW
    // (PositionT) with rhw=1.0 on every vertex, a genuinely degenerate input for
    // that W-fog computation. If fog happens to be ambient-enabled from the
    // game's own last draw when this pass fires, D3D9's real fixed-function
    // output-merger semantics apply fog AFTER our pixel shader runs, on top of
    // its output -- if the degenerate W-fog factor computes as "fully fogged,"
    // our blur result would be overwritten by the fog blend, looking like
    // nothing happened rather than an obvious glitch. Disabling fog here matches
    // this function's own existing pattern exactly (save/force-off/restore,
    // same as ZENABLE/LIGHTING/ALPHABLENDENABLE) -- a full-screen post-process
    // pass has no business being affected by ambient fog state regardless of
    // whether this specific hypothesis is the actual cause. Not yet
    // independently confirmed live.
    getRenderState(device, kD3DRS_FOGENABLE, &oldFogEnable);
    setRenderState(device, kD3DRS_FOGENABLE, FALSE);

    // FIXED 2026-08-27 (see this function's own header comment) -- the viewport
    // was never saved/restored at all before. Explicitly forced to full-screen
    // for our own draw (our pre-transformed quad's screen-space coordinates
    // assume the WHOLE backbuffer, but the real, currently-active viewport
    // could be narrowed to a single sub-rect at the exact moment this fires --
    // e.g. mid-exclusion-zone-composite -- which would otherwise clip/
    // constrain our full-screen draw to that sub-region), then restored to
    // whatever was actually there before, exactly like every other state
    // this function touches.
    D3DViewport9 oldViewport{};
    bool haveOldViewport = SUCCEEDED(getViewport(device, &oldViewport));
    D3DViewport9 fullScreenViewport{ 0, 0, desc.Width, desc.Height, 0.0f, 1.0f };
    setViewport(device, &fullScreenViewport);

    // FIXED 2026-08-27 -- texture stage 0 was previously force-set to nullptr
    // at the end of this function instead of restored to whatever was
    // actually bound before. GetTexture AddRefs on success (real D3D9 COM
    // semantics) -- released after the real restore call below, matching this
    // file's own established GetPixelShader/Release pairing immediately below.
    void* oldTexture0 = nullptr;
    getTexture(device, 0, &oldTexture0);

    // Issue #100 fix (2026-08-28) -- see the restore call below, right after
    // drawPrimitiveUP, for the full story. GetStreamSource AddRefs the
    // returned vertex buffer on success (real D3D9 COM semantics), released
    // after the restore, same pairing already used for oldTexture0/
    // oldPixelShader elsewhere in this function.
    void* oldStreamBuffer = nullptr;
    UINT oldStreamOffset = 0, oldStreamStride = 0;
    getStreamSource(device, 0, &oldStreamBuffer, &oldStreamOffset, &oldStreamStride);

    // Issue #29 (2026-12-09): this pass (and its shader-bound callback) overwrites pixel shader constants c0..c12
    // and used to leave them that way. The engine tracks which constants it has already uploaded and skips
    // re-uploading unchanged ones, so a draw that relied on the old values rendered with ours until the engine
    // next changed them: a momentary wrong-looking frame, on whichever surface happened to be hit. Save the first
    // 16 constant registers here and put them back after the draw.
    float savedPsConsts[16 * 4] = {};
    const bool haveSavedPsConsts = SUCCEEDED(reinterpret_cast<GetPixelShaderConstantF_t>(deviceVtbl[kGetPixelShaderConstantFVtableIndex])(device, 0, savedPsConsts, 16));

    void* oldPixelShader = nullptr;
    getPixelShader(device, &oldPixelShader);
    setPixelShader(device, pixelShader);
    if (onShaderBound) onShaderBound(device, 1.0f / static_cast<float>(desc.Width), 1.0f / static_cast<float>(desc.Height));

    setRenderState(device, kD3DRS_ZENABLE, kD3DZB_FALSE);
    setRenderState(device, kD3DRS_LIGHTING, FALSE);
    setRenderState(device, kD3DRS_ALPHABLENDENABLE, FALSE); // full opaque overwrite -- this
        // pass replaces the ENTIRE frame, not a blended overlay element
    setRenderState(device, kD3DRS_CULLMODE, kD3DCULL_NONE);

    // SMAA multi-stage state (2026-09-21): render-target switch, extra input textures at s1/s2, CLAMP addressing,
    // all saved here and restored right after the draw so the device is left exactly as found.
    const bool smaaMode = g_fsInputTex || g_fsTex1 || g_fsTex2 || g_fsTargetSurf;
    void* smaaOldRT = nullptr;
    void* smaaOldTex1 = nullptr;
    void* smaaOldTex2 = nullptr;
    DWORD smaaOldAddr[3][2] = {};
    DWORD smaaOldFilt[3][2] = {};
    if (smaaMode) {
        auto setRenderTarget = reinterpret_cast<SetRenderTarget_t>(deviceVtbl[kSetRenderTargetVtableIndex]);
        auto clearFn = reinterpret_cast<Clear_t>(deviceVtbl[kClearVtableIndex]);
        for (DWORD s = 0; s < 3; ++s) {
            getSamplerState(device, s, kD3DSAMP_ADDRESSU, &smaaOldAddr[s][0]);
            getSamplerState(device, s, kD3DSAMP_ADDRESSV, &smaaOldAddr[s][1]);
            getSamplerState(device, s, kD3DSAMP_MAGFILTER, &smaaOldFilt[s][0]);
            getSamplerState(device, s, kD3DSAMP_MINFILTER, &smaaOldFilt[s][1]);
            setSamplerState(device, s, kD3DSAMP_ADDRESSU, kD3DTADDRESS_CLAMP);
            setSamplerState(device, s, kD3DSAMP_ADDRESSV, kD3DTADDRESS_CLAMP);
        }
        getTexture(device, 1, &smaaOldTex1);
        getTexture(device, 2, &smaaOldTex2);
        if (g_fsTex1) {
            setTexture(device, 1, g_fsTex1);
            setSamplerState(device, 1, kD3DSAMP_MAGFILTER, g_fsFilter1);
            setSamplerState(device, 1, kD3DSAMP_MINFILTER, g_fsFilter1);
        }
        if (g_fsTex2) {
            setTexture(device, 2, g_fsTex2);
            setSamplerState(device, 2, kD3DSAMP_MAGFILTER, g_fsFilter2);
            setSamplerState(device, 2, kD3DSAMP_MINFILTER, g_fsFilter2);
        }
        if (g_fsTargetSurf) {
            getRenderTarget(device, 0, &smaaOldRT);
            setRenderTarget(device, 0, g_fsTargetSurf);
            if (g_fsClearTarget) clearFn(device, 0, nullptr, kD3DCLEAR_TARGET, 0, 1.0f, 0);
        }
    }

    setTexture(device, 0, g_fsInputTex ? g_fsInputTex : g_fullscreenCaptureTexture);
    // REVERTED 2026-08-28 -- SetVertexDeclaration caused a real, repeatable
    // crash (Event Viewer: iw5sp.exe / d3d9.dll, 0xc0000005, same exact
    // fault offset both times -- confirmed via the deployed DLL's own
    // timestamp that the SECOND crash was already running the
    // ReleaseAllCachedTextures fix, ruling out the dangling-pointer-after-
    // Reset theory as the explanation). Deliberately NOT calling SetFVF
    // *or* SetVertexDeclaration at all here -- reproduces stage 9 of the
    // original isolation test exactly, the one combination LIVE-CONFIRMED
    // both to fix the native low-health warning AND to never crash. Our
    // own quad draws using whatever vertex format is already ambient at
    // this exact point in the frame -- occasionally visually wrong for
    // OUR OWN pass specifically (a "pixelated" look, already reported and
    // understood, right at the moment of an unarmored hit or on level
    // entry) but never unsafe. Fixing that cosmetic gap without
    // reintroducing a crash is real, unstarted follow-up work -- not
    // attempted again this pass given the crash risk just confirmed live.
    // See known_issues.md issue #100 for the complete trail.
    //
    // x64 SetFVF EXPERIMENT, TRIED AND REVERTED 2026-09-23: the native
    // warning issue #100's own SetFVF finding protects no longer exists on
    // x64 at all (independently confirmed, known_issues_x64.md 2026-09-14 --
    // renaming this mod's own DLL out of the install directory entirely
    // still shows the warning missing, a genuine Activision x64-port
    // regression). On that basis, SetFVF(kFVF) was re-added on x64 only as a
    // real candidate fix for "motion blur runs but produces no visible
    // effect under GraphicsApi=Vulkan" (a real, plausible hypothesis: DXVK's
    // own from-scratch vertex-state tracking resolving "ambient" FVF
    // differently than a native driver). Live-tested same session: NO
    // CHANGE -- blur still invisible. Direct instruction reverting it: "dont
    // fix what aint broken, setfvf could create unknown issues down the
    // line" -- correct call, since this added a real (if same-file-
    // precedented) state-mutation risk for zero confirmed benefit once the
    // hypothesis was live-disproven. x64 now matches x86 exactly again: no
    // SetFVF/SetVertexDeclaration call at all. The real missing-blur cause
    // is still open -- see the diagnostic logging added the same investigation
    // (EnsureMotionBlurShader's CreatePixelShader-failure log, and the
    // first-DrawFullScreenPass-reached log) for what's confirmed so far:
    // the pass genuinely runs, shader creation succeeds, only the visible
    // result is missing -- points at the actual capture/composite/sample
    // step as the next real suspect, not this function's vertex-format state.

    float w = static_cast<float>(desc.Width);
    float h = static_cast<float>(desc.Height);
    ScreenVertex verts[4] = {
        { -0.5f,      -0.5f,      0.0f, 1.0f, 0xFFFFFFFFu, 0.0f, 0.0f },
        { w - 0.5f,   -0.5f,      0.0f, 1.0f, 0xFFFFFFFFu, 1.0f, 0.0f },
        { -0.5f,      h - 0.5f,   0.0f, 1.0f, 0xFFFFFFFFu, 0.0f, 1.0f },
        { w - 0.5f,   h - 0.5f,   0.0f, 1.0f, 0xFFFFFFFFu, 1.0f, 1.0f },
    };
    drawPrimitiveUP(device, kD3DPT_TRIANGLESTRIP, 2, verts, sizeof(ScreenVertex));

    if (smaaMode) {
        auto setRenderTarget = reinterpret_cast<SetRenderTarget_t>(deviceVtbl[kSetRenderTargetVtableIndex]);
        if (g_fsTargetSurf && smaaOldRT) {
            setRenderTarget(device, 0, smaaOldRT);
        }
        if (smaaOldRT) reinterpret_cast<Release_t>((*reinterpret_cast<void***>(smaaOldRT))[kSurfaceReleaseVtableIndex])(smaaOldRT);
        setTexture(device, 1, smaaOldTex1);
        if (smaaOldTex1) reinterpret_cast<Release_t>((*reinterpret_cast<void***>(smaaOldTex1))[kSurfaceReleaseVtableIndex])(smaaOldTex1);
        setTexture(device, 2, smaaOldTex2);
        if (smaaOldTex2) reinterpret_cast<Release_t>((*reinterpret_cast<void***>(smaaOldTex2))[kSurfaceReleaseVtableIndex])(smaaOldTex2);
        for (DWORD s = 0; s < 3; ++s) {
            setSamplerState(device, s, kD3DSAMP_ADDRESSU, smaaOldAddr[s][0]);
            setSamplerState(device, s, kD3DSAMP_ADDRESSV, smaaOldAddr[s][1]);
            if (s != 0) { // stage 0's filters are restored by the function's own existing epilogue
                setSamplerState(device, s, kD3DSAMP_MAGFILTER, smaaOldFilt[s][0]);
                setSamplerState(device, s, kD3DSAMP_MINFILTER, smaaOldFilt[s][1]);
            }
        }
    }

    // FIXED 2026-08-28 (issue #100) -- DrawPrimitiveUP leaves the device's
    // stream-0 vertex buffer binding in an OFFICIALLY UNDEFINED state (real,
    // documented D3D9 behavior -- Microsoft's own docs: stream 0 must be
    // explicitly reset before any subsequent DrawPrimitive-family call).
    // This was never restored here before. Motion blur's own hook point
    // (Hook_693ff0, analog_input_hooks.cpp) fires BEFORE the native queued
    // 2D/HUD-element dispatch runs each frame (only actually queued on
    // frames where there's real UI to draw -- e.g. the damage-taken
    // red-screen vignette and related HUD elements) -- so whatever native UI
    // draws that dispatch issues right afterward inherited this undefined
    // stream-0 state and could render wrong or not at all. FSR/RCAS never
    // hit this because its own call to this same function runs from
    // Hook_EndScene's tail, strictly after all native UI dispatching for the
    // frame is already done -- matches the live-diagnosed, live-isolated
    // symptom exactly (UI dropping out AND the native damage vignette
    // specifically missing, both confirmed isolated to motion blur only,
    // both independent of MotionBlurCenterFalloff). See known_issues.md
    // issue #100 for the full trail. NOT YET independently re-confirmed
    // live as the actual fix -- built and deployed same session.
    setStreamSource(device, 0, oldStreamBuffer, oldStreamOffset, oldStreamStride);
    if (oldStreamBuffer) {
        void** vtbl = *reinterpret_cast<void***>(oldStreamBuffer);
        reinterpret_cast<Release_t>(vtbl[kSurfaceReleaseVtableIndex])(oldStreamBuffer);
    }

    // FIXED 2026-08-27 -- restores the ACTUAL previous texture (was: force-set
    // to nullptr, discarding whatever the engine had bound), same "leave the
    // device exactly as found" standard as everything else in this function.
    setTexture(device, 0, oldTexture0);
    if (oldTexture0) {
        void** vtbl = *reinterpret_cast<void***>(oldTexture0);
        reinterpret_cast<Release_t>(vtbl[kSurfaceReleaseVtableIndex])(oldTexture0);
    }
    // REVERTED 2026-08-28 -- no SetVertexDeclaration/SetFVF restore needed;
    // neither was ever called above. See the call site's own comment (including
    // the 2026-09-23 x64 SetFVF experiment, tried and reverted the same session).

    if (haveOldViewport) setViewport(device, &oldViewport);

    setRenderState(device, kD3DRS_ZENABLE, oldZEnable);
    setRenderState(device, kD3DRS_LIGHTING, oldLighting);
    setRenderState(device, kD3DRS_ALPHABLENDENABLE, oldAlphaBlend);
    setRenderState(device, kD3DRS_CULLMODE, oldCull);
    setRenderState(device, kD3DRS_FOGENABLE, oldFogEnable);

    setPixelShader(device, oldPixelShader);
    if (oldPixelShader) {
        void** vtbl = *reinterpret_cast<void***>(oldPixelShader);
        reinterpret_cast<Release_t>(vtbl[kSurfaceReleaseVtableIndex])(oldPixelShader);
    }
    if (haveSavedPsConsts)
        reinterpret_cast<SetPixelShaderConstantF_t>(deviceVtbl[kSetPixelShaderConstantFVtableIndex])(device, 0, savedPsConsts, 16);

    setSamplerState(device, 0, kD3DSAMP_MAGFILTER, oldMagFilter);
    setSamplerState(device, 0, kD3DSAMP_MINFILTER, oldMinFilter);
}

// Phase B -- FSR 1.0 RCAS. See fsr_rcas.hlsl (re_notes/shaders/) for the full
// port-fidelity notes and citation, fsr_rcas_ps.h for why this needs ps_3_0 (not
// this project's usual ps_2_0 -- RCAS's real math doesn't fit ps_2_0's 64
// arithmetic-instruction cap).
void* g_fsrRcasPixelShader = nullptr;
bool g_fsrRcasDeviceCapsChecked = false;
bool g_fsrRcasDeviceSupportsPS3 = false;

bool EnsureRcasShader(void* device)
{
    if (g_fsrRcasPixelShader) return true;
    void** deviceVtbl = *reinterpret_cast<void***>(device);

    // Checked once per device (per the plan's own "check real device pixel-
    // shader-version caps before committing to which" requirement) -- refuses
    // gracefully (no sharpening, not a crash) on hardware below SM3 rather than
    // assuming this project's own real dev hardware (RTX 2080 Ti, native SM3+
    // for well over a decade) is universal.
    if (!g_fsrRcasDeviceCapsChecked) {
        g_fsrRcasDeviceCapsChecked = true;
        auto getDeviceCaps = reinterpret_cast<GetDeviceCaps_t>(deviceVtbl[kGetDeviceCapsVtableIndex]);
        D3DCAPS9_MinimalLocal caps{};
        if (SUCCEEDED(getDeviceCaps(device, &caps)) && caps.PixelShaderVersion >= kD3DPS_VERSION_3_0) {
            g_fsrRcasDeviceSupportsPS3 = true;
        } else {
            LogFromController("[fsr-rcas] device does not report ps_3_0 support -- FsrSharpenEnabled will have no effect");
        }
    }
    if (!g_fsrRcasDeviceSupportsPS3) return false;

    auto createPixelShader = reinterpret_cast<CreatePixelShader_t>(deviceVtbl[kCreatePixelShaderVtableIndex]);
    HRESULT hr = createPixelShader(device, reinterpret_cast<const DWORD*>(g_fsrRcasPixelShaderBytecode), &g_fsrRcasPixelShader);
    if (FAILED(hr) || !g_fsrRcasPixelShader) {
        g_fsrRcasPixelShader = nullptr;
        return false;
    }
    return true;
}

// DrawFullScreenPass's onShaderBound callback for RCAS -- c0=texelSize (matches
// fsr_rcas.hlsl's `float4 texelSize : register(c0)`), c1.x=sharpness (matches
// `float4 sharpness : register(c1)`, this project's own FsrSharpenStrength
// clamped 0..1 by LoadModConfig, passed straight through as RCAS's real con.x).
void RcasShaderSetupCallback(void* device, float texelW, float texelH)
{
    void** deviceVtbl = *reinterpret_cast<void***>(device);
    auto setPixelShaderConstantF = reinterpret_cast<SetPixelShaderConstantF_t>(deviceVtbl[kSetPixelShaderConstantFVtableIndex]);
    const float texelSize[4] = { texelW, texelH, 0.0f, 0.0f };
    setPixelShaderConstantF(device, 0, texelSize, 1);
    const float sharpness[4] = { g_modConfig.fsrSharpenStrength, 0.0f, 0.0f, 0.0f };
    setPixelShaderConstantF(device, 1, sharpness, 1);
}

// ---- SMAA 1x (2026-09-21) -- see re_notes/shaders/smaa_passes.hlsl and LICENSE for credit ----
// Three passes on the captured scene, run pre-overlay so the HUD/menus are never touched:
//   1) luma edge detection      (scene copy -> edgesTex)
//   2) blend-weight calculation (edgesTex + area/search lookups -> blendTex)
//   3) neighborhood blending    (scene copy + blendTex -> the real render target)
void* g_smaaEdgesTex = nullptr;
void* g_smaaBlendTex = nullptr;
void* g_smaaAreaTex = nullptr;
void* g_smaaSearchTex = nullptr;
int g_smaaTexW = 0, g_smaaTexH = 0;
void* g_smaaEdgePS = nullptr;
void* g_smaaWeightsPS = nullptr;
void* g_smaaBlendPS = nullptr;
bool g_smaaFailed = false; // latched: any creation failure disables SMAA until the next device Reset

void ReleaseComObject(void*& obj)
{
    if (obj) {
        reinterpret_cast<Release_t>((*reinterpret_cast<void***>(obj))[kSurfaceReleaseVtableIndex])(obj);
        obj = nullptr;
    }
}

void ReleaseSmaaResources()
{
    ReleaseComObject(g_smaaEdgesTex);
    ReleaseComObject(g_smaaBlendTex);
    ReleaseComObject(g_smaaAreaTex);
    ReleaseComObject(g_smaaSearchTex);
    ReleaseComObject(g_smaaEdgePS);
    ReleaseComObject(g_smaaWeightsPS);
    ReleaseComObject(g_smaaBlendPS);
    g_smaaTexW = g_smaaTexH = 0;
    g_smaaFailed = false;
}

// Creates a managed A8R8G8B8 lookup texture and fills it via fill(x, y) -> DWORD ARGB.
template <typename FillFn>
void* CreateSmaaLookupTexture(void* device, int w, int h, FillFn fill)
{
    void** deviceVtbl = *reinterpret_cast<void***>(device);
    auto createTexture = reinterpret_cast<CreateTexture_t>(deviceVtbl[kCreateTextureVtableIndex]);
    void* tex = nullptr;
    if (FAILED(createTexture(device, w, h, 1, 0, kD3DFMT_A8R8G8B8, kD3DPOOL_MANAGED, &tex, nullptr)) || !tex) return nullptr;
    void** texVtbl = *reinterpret_cast<void***>(tex);
    auto getSurfaceLevel = reinterpret_cast<GetSurfaceLevel_t>(texVtbl[kGetSurfaceLevelVtableIndex]);
    void* surf = nullptr;
    if (FAILED(getSurfaceLevel(tex, 0, &surf)) || !surf) {
        ReleaseComObject(tex);
        return nullptr;
    }
    void** surfVtbl = *reinterpret_cast<void***>(surf);
    auto lockRect = reinterpret_cast<SurfaceLockRect_t>(surfVtbl[kSurfaceLockRectVtableIndex]);
    auto unlockRect = reinterpret_cast<SurfaceUnlockRect_t>(surfVtbl[kSurfaceUnlockRectVtableIndex]);
    LockedRect lr{};
    if (FAILED(lockRect(surf, &lr, nullptr, 0)) || !lr.pBits) {
        ReleaseComObject(surf);
        ReleaseComObject(tex);
        return nullptr;
    }
    for (int y = 0; y < h; ++y) {
        DWORD* row = reinterpret_cast<DWORD*>(static_cast<unsigned char*>(lr.pBits) + static_cast<size_t>(y) * lr.Pitch);
        for (int x = 0; x < w; ++x) row[x] = fill(x, y);
    }
    unlockRect(surf);
    ReleaseComObject(surf);
    return tex;
}

void* CreateSmaaRenderTargetTex(void* device, int w, int h)
{
    void** deviceVtbl = *reinterpret_cast<void***>(device);
    auto createTexture = reinterpret_cast<CreateTexture_t>(deviceVtbl[kCreateTextureVtableIndex]);
    void* tex = nullptr;
    if (FAILED(createTexture(device, w, h, 1, kD3DUSAGE_RENDERTARGET, kD3DFMT_A8R8G8B8, kD3DPOOL_DEFAULT, &tex, nullptr))) return nullptr;
    return tex;
}

bool EnsureSmaaResources(void* device, int w, int h)
{
    if (g_smaaFailed) return false;
    void** deviceVtbl = *reinterpret_cast<void***>(device);
    if (!g_smaaEdgePS) {
        // Same ps_3_0 device-caps gate as RCAS (EnsureRcasShader performs the one-time check).
        if (!g_fsrRcasDeviceCapsChecked) EnsureRcasShader(device);
        if (!g_fsrRcasDeviceSupportsPS3) { g_smaaFailed = true; return false; }
        auto createPS = reinterpret_cast<CreatePixelShader_t>(deviceVtbl[kCreatePixelShaderVtableIndex]);
        if (FAILED(createPS(device, reinterpret_cast<const DWORD*>(g_smaaEdgePixelShaderBytecode), &g_smaaEdgePS)) ||
            FAILED(createPS(device, reinterpret_cast<const DWORD*>(g_smaaWeightsPixelShaderBytecode), &g_smaaWeightsPS)) ||
            FAILED(createPS(device, reinterpret_cast<const DWORD*>(g_smaaBlendPixelShaderBytecode), &g_smaaBlendPS))) {
            LogFromController("[smaa] pixel shader creation failed -- SMAA disabled");
            ReleaseSmaaResources();
            g_smaaFailed = true;
            return false;
        }
    }
    if (!g_smaaAreaTex) {
        g_smaaAreaTex = CreateSmaaLookupTexture(device, AREATEX_WIDTH, AREATEX_HEIGHT, [](int x, int y) -> DWORD {
            const unsigned char* p = &areaTexBytes[static_cast<size_t>(y) * AREATEX_PITCH + static_cast<size_t>(x) * 2];
            return 0xFF000000u | (static_cast<DWORD>(p[0]) << 16) | (static_cast<DWORD>(p[1]) << 8); // R,G = the two area channels
        });
        g_smaaSearchTex = CreateSmaaLookupTexture(device, SEARCHTEX_WIDTH, SEARCHTEX_HEIGHT, [](int x, int y) -> DWORD {
            const unsigned char v = searchTexBytes[static_cast<size_t>(y) * SEARCHTEX_PITCH + static_cast<size_t>(x)];
            return 0xFF000000u | (static_cast<DWORD>(v) << 16); // R = search value
        });
        if (!g_smaaAreaTex || !g_smaaSearchTex) {
            LogFromController("[smaa] lookup texture creation failed -- SMAA disabled");
            ReleaseSmaaResources();
            g_smaaFailed = true;
            return false;
        }
    }
    if (!g_smaaEdgesTex || !g_smaaBlendTex || g_smaaTexW != w || g_smaaTexH != h) {
        ReleaseComObject(g_smaaEdgesTex);
        ReleaseComObject(g_smaaBlendTex);
        g_smaaEdgesTex = CreateSmaaRenderTargetTex(device, w, h);
        g_smaaBlendTex = CreateSmaaRenderTargetTex(device, w, h);
        g_smaaTexW = w;
        g_smaaTexH = h;
        if (!g_smaaEdgesTex || !g_smaaBlendTex) {
            LogFromController("[smaa] render target creation failed -- SMAA disabled");
            ReleaseSmaaResources();
            g_smaaFailed = true;
            return false;
        }
        char b[96];
        sprintf_s(b, "[smaa] resources ready at %dx%d", w, h);
        LogFromController(b);
    }
    return true;
}

// All SMAA shaders read c0 = (1/w, 1/h, w, h).
void SmaaShaderSetupCallback(void* device, float texelW, float texelH)
{
    void** deviceVtbl = *reinterpret_cast<void***>(device);
    auto setPixelShaderConstantF = reinterpret_cast<SetPixelShaderConstantF_t>(deviceVtbl[kSetPixelShaderConstantFVtableIndex]);
    const float metrics[4] = { texelW, texelH, 1.0f / texelW, 1.0f / texelH };
    setPixelShaderConstantF(device, 0, metrics, 1);
}

void* SmaaSurfaceOf(void* tex)
{
    void** texVtbl = *reinterpret_cast<void***>(tex);
    auto getSurfaceLevel = reinterpret_cast<GetSurfaceLevel_t>(texVtbl[kGetSurfaceLevelVtableIndex]);
    void* surf = nullptr;
    if (FAILED(getSurfaceLevel(tex, 0, &surf))) return nullptr;
    return surf;
}

// Returns true if SMAA ran (all three passes, or the requested debug view).
bool RunSmaa(void* device)
{
    if (g_smaaFailed) return false;
    void** deviceVtbl = *reinterpret_cast<void***>(device);
    auto getRenderTarget = reinterpret_cast<GetRenderTarget_t>(deviceVtbl[kGetRenderTargetVtableIndex]);
    void* rt = nullptr;
    if (FAILED(getRenderTarget(device, 0, &rt)) || !rt) return false;
    void** rtVtbl = *reinterpret_cast<void***>(rt);
    SurfaceDesc desc{};
    const HRESULT dr = reinterpret_cast<SurfaceGetDesc_t>(rtVtbl[kSurfaceGetDescVtableIndex])(rt, &desc);
    ReleaseComObject(rt);
    if (FAILED(dr) || desc.Width == 0 || desc.Height == 0) return false;
    if (!EnsureSmaaResources(device, static_cast<int>(desc.Width), static_cast<int>(desc.Height))) return false;

    void* edgesSurf = SmaaSurfaceOf(g_smaaEdgesTex);
    void* blendSurf = SmaaSurfaceOf(g_smaaBlendTex);
    if (!edgesSurf || !blendSurf) {
        ReleaseComObject(edgesSurf);
        ReleaseComObject(blendSurf);
        return false;
    }

    // Capture the scene once (no draw): every stage below reads this copy.
    g_fsCaptureOnly = true;
    DrawFullScreenPass(device, g_smaaEdgePS, SmaaShaderSetupCallback);
    g_fsCaptureOnly = false;
    if (!g_fullscreenCaptureTexture) {
        ReleaseComObject(edgesSurf);
        ReleaseComObject(blendSurf);
        return false;
    }

    const int debugView = g_modConfig.smaaDebugView;

    // View 3: plumbing test -- redraw the captured scene through the passthrough shader only (no SMAA math).
    // If this already looks softer than SmaaEnabled=0, the capture/redraw path is the problem, not the passes.
    if (debugView == 3) {
        g_fsInputTex = g_fullscreenCaptureTexture;
        g_fullScreenPassLinear = false;
        if (EnsureFullscreenPassthroughShader(device)) DrawFullScreenPass(device, g_fullscreenPassthroughPixelShader);
        g_fsInputTex = nullptr;
        ReleaseComObject(edgesSurf);
        ReleaseComObject(blendSurf);
        return true;
    }

    // Pass 1 -- edges.
    g_fsInputTex = g_fullscreenCaptureTexture;
    g_fsTargetSurf = edgesSurf;
    g_fsClearTarget = true;
    g_fullScreenPassLinear = false;
    DrawFullScreenPass(device, g_smaaEdgePS, SmaaShaderSetupCallback);

    // Pass 2 -- blend weights.
    g_fsInputTex = g_smaaEdgesTex;
    g_fsTargetSurf = blendSurf;
    g_fsClearTarget = true;
    g_fsTex1 = g_smaaAreaTex;
    g_fsTex2 = g_smaaSearchTex;
    g_fsFilter1 = kD3DTEXF_LINEAR;
    g_fsFilter2 = kD3DTEXF_POINT;
    g_fullScreenPassLinear = true;
    DrawFullScreenPass(device, g_smaaWeightsPS, SmaaShaderSetupCallback);

    // Pass 3 -- neighborhood blend (or a debug view) onto the real render target.
    g_fsTargetSurf = nullptr;
    g_fsClearTarget = false;
    g_fsTex2 = nullptr;
    g_fullScreenPassLinear = true;
    if (debugView == 1 || debugView == 2) {
        g_fsInputTex = (debugView == 1) ? g_smaaEdgesTex : g_smaaBlendTex;
        g_fsTex1 = nullptr;
        if (EnsureFullscreenPassthroughShader(device)) DrawFullScreenPass(device, g_fullscreenPassthroughPixelShader);
    } else {
        g_fsInputTex = g_fullscreenCaptureTexture;
        g_fsTex1 = g_smaaBlendTex;
        g_fsFilter1 = kD3DTEXF_POINT;
        DrawFullScreenPass(device, g_smaaBlendPS, SmaaShaderSetupCallback);
    }

    g_fsInputTex = nullptr;
    g_fsTargetSurf = nullptr;
    g_fsTex1 = nullptr;
    g_fsTex2 = nullptr;
    g_fsClearTarget = false;
    g_fullScreenPassLinear = false;
    ReleaseComObject(edgesSurf);
    ReleaseComObject(blendSurf);
    return true;
}

// Phase E -- camera-only (view-angle-delta-based) directional motion blur. See
// motion_blur.hlsl (re_notes/shaders/) for the full design rationale. Plain
// ps_2_0, no device-caps check needed (unlike RCAS) -- this simple 8-tap
// average fits comfortably within ps_2_0's own instruction budget.
void* g_motionBlurPixelShader = nullptr;

bool EnsureMotionBlurShader(void* device)
{
    if (g_motionBlurPixelShader) return true;
    void** deviceVtbl = *reinterpret_cast<void***>(device);
    auto createPixelShader = reinterpret_cast<CreatePixelShader_t>(deviceVtbl[kCreatePixelShaderVtableIndex]);
    HRESULT hr = createPixelShader(device, reinterpret_cast<const DWORD*>(g_motionBlurPixelShaderBytecode), &g_motionBlurPixelShader);
    if (FAILED(hr) || !g_motionBlurPixelShader) {
        g_motionBlurPixelShader = nullptr;
        // 2026-09-23: this failure path was previously completely silent -- a real
        // gap surfaced by the first GraphicsApi=Vulkan live test reporting "motion
        // blur not visible, upscale worked fine." This function short-circuits to
        // the g_motionBlurPixelShader-already-set branch on every later call, so
        // this can only ever log once per session regardless of how many frames
        // retry it -- tells a future session directly from proxy_d3d9.log whether
        // shader creation itself is failing under a given backend (DXVK included)
        // rather than needing to guess between that and this pass's own gates.
        char buf[128];
        sprintf_s(buf, "[motion-blur] EnsureMotionBlurShader: CreatePixelShader FAILED, hr=0x%08lX", hr);
        LogFromController(buf);
        return false;
    }
    return true;
}

// DrawFullScreenPass's onShaderBound callback for motion blur -- c0=blurVec
// (matches motion_blur.hlsl's `float4 blurVec : register(c0)`), computed here
// (host-side, not in the shader -- the shader itself stays generic) from this
// project's own real per-frame yaw/pitch deltas (analog_input_hooks.cpp).
// texelW/texelH (this pass's captured-frame texel size) aren't needed here --
// blurVec is already expressed directly in UV units, no texel-count conversion
// needed, unlike RCAS's neighborhood taps.
void MotionBlurShaderSetupCallback(void* device, float /*texelW*/, float /*texelH*/)
{
    // Empirical degrees-of-real-per-frame-rotation -> UV-extent scale, times
    // this project's own FsrSharpenStrength-style tunable
    // (MotionBlurStrength) -- genuinely needs live tuning per the plan's own
    // explicit warning ("plan for genuine live tuning rounds, not a one-shot
    // 'looks right first try' expectation"), adjustable via mw3ncp_config.ini's
    // own hot-reload without a rebuild.
    constexpr float kDegreesToUvScale = 0.01f;
    constexpr float kMaxBlurExtent = 0.06f; // hard safety clamp -- caps how far
        // a single very fast turn or a frame-time hitch can smear, regardless
        // of MotionBlurStrength, so this can never look like a broken/runaway
        // effect even at an aggressive strength setting.

    float scale = kDegreesToUvScale * g_modConfig.motionBlurStrength;
#if defined(_M_X64) || defined(_WIN64)
    // x64: g_motionBlurYawDeltaDeg/g_motionBlurPitchDeltaDeg (analog_input_hooks.cpp)
    // are never written on this platform -- that file's own InjectControllerLookAngles,
    // the only writer, is entirely #if !defined(_M_X64)-guarded. x64's own equivalent
    // per-frame deltas are set by Hook_MovementTick (analog_input_hooks_x64.cpp) into
    // its own g_motionBlurYawDeltaDegX64/g_motionBlurPitchDeltaDegX64, fetched here via
    // GetMotionBlurDeltasX64 (same "extern C escapes the anonymous namespace" pattern
    // this project already uses for every other cross-TU x64 accessor).
    float yawDeg = 0.0f, pitchDeg = 0.0f;
    GetMotionBlurDeltasX64(&yawDeg, &pitchDeg);
    float blurX = yawDeg * scale;
    float blurY = pitchDeg * scale;
#else
    float blurX = g_motionBlurYawDeltaDeg * scale;
    float blurY = g_motionBlurPitchDeltaDeg * scale;
#endif
    if (blurX > kMaxBlurExtent) blurX = kMaxBlurExtent;
    if (blurX < -kMaxBlurExtent) blurX = -kMaxBlurExtent;
    if (blurY > kMaxBlurExtent) blurY = kMaxBlurExtent;
    if (blurY < -kMaxBlurExtent) blurY = -kMaxBlurExtent;

    void** deviceVtbl = *reinterpret_cast<void***>(device);
    auto setPixelShaderConstantF = reinterpret_cast<SetPixelShaderConstantF_t>(deviceVtbl[kSetPixelShaderConstantFVtableIndex]);
    const float blurVec[4] = { blurX, blurY, 0.0f, 0.0f };
    setPixelShaderConstantF(device, 0, blurVec, 1);

    // c1.x = radial falloff strength -- see motion_blur.hlsl's own header
    // comment. Passed straight through, already clamped 0..1 by LoadModConfig.
    const float radialParams[4] = { g_modConfig.motionBlurCenterFalloff, 0.0f, 0.0f, 0.0f };
    setPixelShaderConstantF(device, 1, radialParams, 1);
}

// Phase E's own entry point. ROUND 2 FIX (2026-08-26, issue #95 follow-up,
// live-reported "im sure we could fit it under the native ui" after Round 1
// only excluded this project's OWN overlay): Round 1 called this from the top
// of Hook_EndScene -- correct relative to this project's own overlay (which
// draws later, in Hook_EndScene proper), but Hook_EndScene itself fires only
// after the ENTIRE frame, including the game's own native HUD, is already
// rendered -- so native HUD (crosshair, ammo, health, minimap, killfeed) was
// still getting blurred. Fixed via real, verified static RE (Ghidra, fresh
// decompile + raw disassembly, not guessed): traced the real
// R_RENDERTARGET_RESOLVED_SCENE scene-composite chain, found a real per-frame
// viewport-mode flag at DAT_02802f60+0x1760 that every native 2D HUD/UI draw
// call toggles to "full-screen" around itself, and from there found
// FUN_00497210 -- the real per-viewport scene-finish orchestrator (composites
// the resolved scene, applies the engine's own real post-effects, then draws a
// couple of specific overlay textures) -- confirmed via raw disassembly to be
// a plain, all-stack-args __cdecl function (no risky mixed register/stack
// convention). This call now runs from Hook_FUN_00497210
// (analog_input_hooks.cpp), a POST-hook on that real engine function -- AFTER
// the real scene composite, BEFORE the engine's own native HUD/UI drawing
// (which happens via a separate call chain, FUN_004f39e0/FUN_004f7b40, found
// during this same investigation but not hooked directly -- their calling
// convention is a genuinely riskier mixed register/stack shape not worth
// hooking when the composite-function boundary achieves the same real
// exclusion more safely). This project's own overlay (drawn later still,
// inside Hook_EndScene) was already excluded by Round 1's ordering and stays
// excluded now too -- this hook point is strictly EARLIER than Hook_EndScene,
// not a replacement for that ordering.
//
// ROUND 4 FIX (2026-08-26, real crash investigation, not guessed): the
// original comment here claimed FUN_00497210 runs "once per frame" -- WRONG,
// caught via live crash investigation (memdiff livedump snapshots showed no
// memory-pressure signature at all, redirecting the search toward this
// project's own newest code instead of the native engine). FUN_00497210's
// real caller is FUN_00508970, a RECURSIVE rectangle-splitting function that
// carves the viewport into sub-rectangles around exclusion zones (real
// splitscreen/picture-in-picture support) and calls FUN_00497210 SEPARATELY
// for each resulting piece -- its base case (empty exclude list) calls it
// exactly once, but any active exclusion (a PIP element, killcam, etc.) makes
// it fire MULTIPLE TIMES in the same real frame. Each extra fire meant a
// second/third/etc. full capture-and-redraw against a backbuffer that was
// still mid-composite between sub-rectangle draws -- a real, intermittent
// (only when an exclusion zone is actually active) state-corruption risk,
// not present every frame, which is exactly why this crash never reproduced
// consistently. Fixed with a per-real-frame guard (g_motionBlurRanThisFrame,
// reset once at the top of Hook_EndScene -- guaranteed to fire exactly once
// per real frame, always AFTER this frame's FUN_00497210 call(s) already
// happened) so this pass runs at most once per frame regardless of how many
// times the engine hook itself fires.
// ---- Dome depth-aware dust pass (2026-12-09, [Video] ModernizeSandstormFx) ----------------------
// Replaces Dome's sprite sandstorm (whose huge billboards cut visible lines through geometry) with a
// volumetric, wind-driven dust field drawn as one full-screen pass over the finished scene, stopping
// at the engine's depth buffer. Defaults below; dust_tune.txt next to the game exe overrides any of
// them and is re-read when saved, so it can be tuned live. Keys: density, strength, color=r,g,b,
// coat (max wall-drift opacity, 0 = off), coattime (seconds to build up), coatscale/coatheight (units), coatdiag (slant), eye (eye height above ground),
// grain (flying specks, 0 = off), grainsize, graindensity (0..1), sharp (wisp edge softness, smaller = harder edges),
// shelter (0..1, dust that leaks into sheltered air, 0 = none), speed, scale, stretch, surge (strength of the dust surges), surgelen (units between them), surgespeed (front speed / wind speed), wind=x,y, maxdist, ambient, invalid (depths at or above this get no dust), depthdist=0/1, debug=0/1/2, off=1.
void* g_dustPixelShader = nullptr;
struct DustTune {
    float density = 0.0013f, strength = 0.65f, color[3] = { 0.80f, 0.66f, 0.46f };
    float speed = 2600.0f, scale = 1.0f / 300.0f, stretch = 7.0f, wind[2] = { 1.0f, 0.25f };
    bool windSet = false, colorSet = false;
    float maxDist = 3500.0f, ambient = 0.55f, invalid = 12000.0f, surge = 1.0f, surgeLen = 2500.0f, surgeSpeed = 0.7f,
        grain = 1.0f, grainSize = 1.0f, grainThreshold = 0.88f, sharp = 0.07f,
        shelterLeak = 0.0f, coat = 0.8f, poolRadius = 260.0f, coatTime = 120.0f, coatScale = 1.0f / 110.0f, coatHeight = 110.0f, coatDiag = 0.6f, eye = 60.0f; int depthIsDist = 0, debug = 0, off = 0;
};
DustTune g_dustTune;
ULONGLONG g_dustTuneStamp = ~0ULL;
DWORD g_dustTuneCheckTick = 0;

void ReloadDustTune()
{
    g_dustTune = DustTune();
    FILE* f = nullptr;
    if (fopen_s(&f, "dust_tune.txt", "r") == 0 && f) {
        char line[160];
        while (fgets(line, sizeof(line), f)) {
            char* eq = strchr(line, '=');
            if (!eq || line[0] == '#') continue;
            *eq = 0; const char* k = line; const char* v = eq + 1;
            DustTune& t = g_dustTune;
            if (!strcmp(k, "density")) t.density = static_cast<float>(atof(v));
            else if (!strcmp(k, "strength")) t.strength = static_cast<float>(atof(v));
            else if (!strcmp(k, "color")) t.colorSet = sscanf_s(v, "%f,%f,%f", &t.color[0], &t.color[1], &t.color[2]) == 3;
            else if (!strcmp(k, "speed")) t.speed = static_cast<float>(atof(v));
            else if (!strcmp(k, "scale")) { float s = static_cast<float>(atof(v)); if (s > 1.0f) t.scale = 1.0f / s; else if (s > 0.0f) t.scale = s; }
            else if (!strcmp(k, "stretch")) t.stretch = static_cast<float>(atof(v));
            else if (!strcmp(k, "wind")) t.windSet = sscanf_s(v, "%f,%f", &t.wind[0], &t.wind[1]) == 2;
            else if (!strcmp(k, "maxdist")) t.maxDist = static_cast<float>(atof(v));
            else if (!strcmp(k, "ambient")) t.ambient = static_cast<float>(atof(v));
            else if (!strcmp(k, "invalid")) t.invalid = static_cast<float>(atof(v));
            else if (!strcmp(k, "grain")) t.grain = static_cast<float>(atof(v));
            else if (!strcmp(k, "grainsize")) t.grainSize = static_cast<float>(atof(v));
            else if (!strcmp(k, "graindensity")) { float d = static_cast<float>(atof(v)); t.grainThreshold = 1.0f - (d < 0.0f ? 0.0f : d > 1.0f ? 1.0f : d); }
            else if (!strcmp(k, "sharp")) t.sharp = static_cast<float>(atof(v));
            else if (!strcmp(k, "shelter")) t.shelterLeak = static_cast<float>(atof(v));
            else if (!strcmp(k, "coat")) t.coat = static_cast<float>(atof(v));
            else if (!strcmp(k, "poolradius")) t.poolRadius = static_cast<float>(atof(v));
            else if (!strcmp(k, "coattime")) t.coatTime = static_cast<float>(atof(v));
            else if (!strcmp(k, "coatscale")) { float q = static_cast<float>(atof(v)); if (q > 1.0f) t.coatScale = 1.0f / q; }
            else if (!strcmp(k, "coatheight")) t.coatHeight = static_cast<float>(atof(v));
            else if (!strcmp(k, "coatdiag")) t.coatDiag = static_cast<float>(atof(v));
            else if (!strcmp(k, "eye")) t.eye = static_cast<float>(atof(v));
            else if (!strcmp(k, "surge")) t.surge = static_cast<float>(atof(v));
            else if (!strcmp(k, "surgelen")) t.surgeLen = static_cast<float>(atof(v));
            else if (!strcmp(k, "surgespeed")) t.surgeSpeed = static_cast<float>(atof(v));
            else if (!strcmp(k, "depthdist")) t.depthIsDist = atoi(v);
            else if (!strcmp(k, "debug")) t.debug = atoi(v);
            else if (!strcmp(k, "off")) t.off = atoi(v);
        }
        fclose(f);
    }
    char b[480];
    sprintf_s(b, "[dust] settings: grain %.2f size %.2f presence %.2f sharp %.3f, density %.5f strength %.2f color %.2f,%.2f,%.2f speed %.0f scale 1/%.0f stretch %.1f wind %.2f,%.2f maxdist %.0f ambient %.2f depthdist %d debug %d off %d.",
        g_dustTune.grain, g_dustTune.grainSize, 1.0f - g_dustTune.grainThreshold, g_dustTune.sharp,
        g_dustTune.density, g_dustTune.strength, g_dustTune.color[0], g_dustTune.color[1], g_dustTune.color[2], g_dustTune.speed,
        1.0f / g_dustTune.scale, g_dustTune.stretch, g_dustTune.wind[0], g_dustTune.wind[1], g_dustTune.maxDist,
        g_dustTune.ambient, g_dustTune.depthIsDist, g_dustTune.debug, g_dustTune.off);
    LogFromController(b);
}

void MaybeReloadDustTune()
{
    const DWORD now = GetTickCount();
    if (g_dustTuneStamp != ~0ULL && now - g_dustTuneCheckTick < 500) return;
    g_dustTuneCheckTick = now;
    WIN32_FILE_ATTRIBUTE_DATA d{};
    ULONGLONG w = 0;
    if (GetFileAttributesExA("dust_tune.txt", GetFileExInfoStandard, &d))
        w = (static_cast<ULONGLONG>(d.ftLastWriteTime.dwHighDateTime) << 32) | d.ftLastWriteTime.dwLowDateTime;
    if (w != g_dustTuneStamp) { g_dustTuneStamp = w; ReloadDustTune(); }
}

// Per-map dust profiles: which maps get the dust pass, which native effects it replaces, and the map's wind
// and colour. Dome is built in; dust_maps.txt adds more, one profile per "map=" line, e.g.
//   map=dome fx=weather/sand_storm_mp_dome wind=1,0.25 color=0.8,0.66,0.46
// (map= matches part of the level name, each fx= part of an effect name, wind and color are optional).
struct DustProfile {
    char map[40]; char fx[4][72]; int fxCount = 0;
    float wind[2] = { 0, 0 }; bool hasWind = false;
    float color[3] = { 0, 0, 0 }; bool hasColor = false;
};
constexpr int kMaxDustProfiles = 16;
DustProfile g_dustProfiles[kMaxDustProfiles];
int g_dustProfileCount = 0;
const DustProfile* g_dustActiveProfile = nullptr;
INIT_ONCE g_dustProfilesOnce = INIT_ONCE_STATIC_INIT;

BOOL CALLBACK LoadDustProfilesOnce(PINIT_ONCE, PVOID, PVOID*)
{
    DustProfile& d = g_dustProfiles[g_dustProfileCount++];
    strcpy_s(d.map, "dome");
    strcpy_s(d.fx[0], "weather/sand_storm_mp_dome");
    d.fxCount = 1;
    d.wind[0] = 1.0f; d.wind[1] = 0.25f; d.hasWind = true;
    FILE* f = nullptr;
    if (fopen_s(&f, "dust_maps.txt", "r") == 0 && f) {
        char line[300];
        DustProfile* cur = nullptr;
        while (fgets(line, sizeof(line), f)) {
            if (line[0] == '#') continue;
            char* ctx = nullptr;
            for (char* tok = strtok_s(line, " \t\r\n", &ctx); tok; tok = strtok_s(nullptr, " \t\r\n", &ctx)) {
                char* eq = strchr(tok, '=');
                if (!eq) continue;
                *eq = 0; const char* k = tok; const char* v = eq + 1;
                if (!strcmp(k, "map")) {
                    if (g_dustProfileCount >= kMaxDustProfiles) { cur = nullptr; continue; }
                    cur = &g_dustProfiles[g_dustProfileCount++];
                    *cur = DustProfile();
                    strncpy_s(cur->map, v, _TRUNCATE);
                    for (char* c = cur->map; *c; ++c) *c = static_cast<char>(tolower(static_cast<unsigned char>(*c)));
                } else if (!cur) {
                    continue;
                } else if (!strcmp(k, "fx") && cur->fxCount < 4) {
                    strncpy_s(cur->fx[cur->fxCount++], v, _TRUNCATE);
                } else if (!strcmp(k, "wind")) {
                    cur->hasWind = sscanf_s(v, "%f,%f", &cur->wind[0], &cur->wind[1]) == 2;
                } else if (!strcmp(k, "color")) {
                    cur->hasColor = sscanf_s(v, "%f,%f,%f", &cur->color[0], &cur->color[1], &cur->color[2]) == 3;
                }
            }
        }
        fclose(f);
    }
    char b[160];
    sprintf_s(b, "[dust] %d map profile(s) loaded (dome built in, more from dust_maps.txt).", g_dustProfileCount);
    LogFromController(b);
    return TRUE;
}

void EnsureDustProfiles() { InitOnceExecuteOnce(&g_dustProfilesOnce, LoadDustProfilesOnce, nullptr, nullptr); }

// Sets g_dustActiveProfile for the current level; true when the level has a profile.
bool UpdateDustProfileForMap()
{
    static bool s_has = false;
    static int s_frames = 1000000;
    if (++s_frames < 90) return s_has;       // the dvar lookup is a table walk: refresh every ~1.5 s
    s_frames = 0;
    EnsureDustProfiles();
    const char* a = GetDvarStringX64_Exported("coop_mapName");
    const char* b = GetDvarStringX64_Exported("mapname");
    g_dustActiveProfile = nullptr;
    for (int i = 0; i < g_dustProfileCount && !g_dustActiveProfile; ++i)
        if ((a && strstr(a, g_dustProfiles[i].map)) || (b && strstr(b, g_dustProfiles[i].map))) g_dustActiveProfile = &g_dustProfiles[i];
    s_has = g_dustActiveProfile != nullptr;
    return s_has;
}

bool EnsureDustShader(void* device)
{
    if (g_dustPixelShader) return true;
    static bool s_failed = false;
    if (s_failed) return false;
    void** deviceVtbl = *reinterpret_cast<void***>(device);
    auto createPixelShader = reinterpret_cast<CreatePixelShader_t>(deviceVtbl[kCreatePixelShaderVtableIndex]);
    HRESULT hr = createPixelShader(device, reinterpret_cast<const DWORD*>(g_dustVolumePixelShaderBytecode), &g_dustPixelShader);
    if (FAILED(hr) || !g_dustPixelShader) {
        g_dustPixelShader = nullptr; s_failed = true;
        char b[120]; sprintf_s(b, "[dust] CreatePixelShader FAILED, hr=0x%08lX -- dust pass off this session.", hr);
        LogFromController(b);
        return false;
    }
    LogFromController("[dust] dust shader created.");
    return true;
}

RtCameraX64 g_dustPassCam = {};
float g_dustGridOrg[4] = { 0, 0, 0, 0 }, g_dustGridInv[4] = { 0, 0, 0, 0 };

void DustShaderSetupCallback(void* device, float, float)
{
    void** deviceVtbl = *reinterpret_cast<void***>(device);
    auto setC = reinterpret_cast<SetPixelShaderConstantF_t>(deviceVtbl[kSetPixelShaderConstantFVtableIndex]);
    const DustTune& t = g_dustTune;
    const RtCameraX64& c = g_dustPassCam;
    const float time = static_cast<float>(GetTickCount64() % 3600000ULL) * 0.001f;
    const DustProfile* prof = g_dustActiveProfile;
    const float* windXY = (!t.windSet && prof && prof->hasWind) ? prof->wind : t.wind;
    const float* colRGB = (!t.colorSet && prof && prof->hasColor) ? prof->color : t.color;
    float wl = sqrtf(windXY[0] * windXY[0] + windXY[1] * windXY[1]);
    if (wl < 1e-4f) wl = 1.0f;
    const float c0[4] = { c.origin[0], c.origin[1], c.origin[2], time };
    const float c1[4] = { c.right[0] * c.tanX, c.right[1] * c.tanX, c.right[2] * c.tanX, t.density };
    const float c2[4] = { c.up[0] * c.tanY, c.up[1] * c.tanY, c.up[2] * c.tanY, t.maxDist };
    const float c3[4] = { c.fwd[0], c.fwd[1], c.fwd[2], t.scale };
    const float c4[4] = { windXY[0] / wl, windXY[1] / wl, t.speed, t.stretch > 0.1f ? t.stretch : 0.1f };
    const float c5[4] = { colRGB[0], colRGB[1], colRGB[2], t.strength };
    const float c6[4] = { t.ambient, static_cast<float>(t.depthIsDist), static_cast<float>(t.debug), t.invalid };
    setC(device, 0, c0, 1); setC(device, 1, c1, 1); setC(device, 2, c2, 1); setC(device, 3, c3, 1);
    const float c7[4] = { t.surge, t.surgeLen > 100.0f ? t.surgeLen : 100.0f, t.surgeSpeed, 0.0f };
    // Wall drift build-up: ramps from 0 to 1 over coattime seconds of continuous dust-pass time; a gap of more
    // than 5 s (level load, leaving the map) starts it again from nothing.
    static ULONGLONG s_coatStart = 0, s_coatLast = 0;
    const ULONGLONG nowMs = GetTickCount64();
    if (nowMs - s_coatLast > 5000) s_coatStart = nowMs;
    s_coatLast = nowMs;
    float ramp = static_cast<float>(nowMs - s_coatStart) / (1000.0f * (t.coatTime > 1.0f ? t.coatTime : 1.0f));
    if (ramp > 1.0f) ramp = 1.0f;
    const float c8[4] = { ramp, t.coat, t.coatScale, c.origin[2] - t.eye };
    const float c9[4] = { t.coatHeight > 10.0f ? t.coatHeight : 10.0f, t.coatDiag, t.poolRadius > 20.0f ? t.poolRadius : 20.0f, 0.0f };
    setC(device, 4, c4, 1); setC(device, 5, c5, 1); setC(device, 6, c6, 1); setC(device, 7, c7, 1);
    const float c10[4] = { t.grain, t.grainSize > 0.1f ? t.grainSize : 0.1f, t.grainThreshold, t.sharp > 0.005f ? t.sharp : 0.005f };
    setC(device, 8, c8, 1); setC(device, 9, c9, 1); setC(device, 10, c10, 1);
    g_dustGridInv[3] = t.shelterLeak;
    setC(device, 11, g_dustGridOrg, 1); setC(device, 12, g_dustGridInv, 1);
}

// True if the pass ran. Gated: option on, Dome, fresh scene camera, fresh engine depth, shader ok.
bool RunDustPassIfWanted(void* device)
{
    if (!g_modConfig.modernizeSandstormFx) return false;
    MaybeReloadDustTune();
    if (g_dustTune.off || !UpdateDustProfileForMap()) return false;
    if (!GetDustSceneCameraX64(&g_dustPassCam)) return false;
    if (!EnsureDustShader(device)) return false;
    void* depthTex = AcquireEngineFloatZTextureX64();
    if (!depthTex) return false;
    static bool s_logged = false;
    if (!s_logged) { s_logged = true; LogFromController("[dust] first dust pass drawn this session (camera, depth and shader all ready)."); }
    g_fsTex1 = depthTex;
    // 2026-12-10: LINEAR, not POINT. Above 100% render scale the engine's float-Z is larger than the screen
    // (3840x2160 vs 2560x1440 at 150%); point sampling skips depth rows, and the dust is integrated up to that
    // depth, so each skipped row stepped the dust density and drew thin lines across flat ground.
    g_fsFilter1 = kD3DTEXF_LINEAR;
    float shelterWind[2] = { g_dustTune.wind[0], g_dustTune.wind[1] };
    if (!g_dustTune.windSet && g_dustActiveProfile && g_dustActiveProfile->hasWind) { shelterWind[0] = g_dustActiveProfile->wind[0]; shelterWind[1] = g_dustActiveProfile->wind[1]; }
    void* shelter = RtGetDustExposureTextureX64(device, g_dustGridOrg, g_dustGridInv, shelterWind[0], shelterWind[1]);
    g_dustGridOrg[3] = shelter ? 1.0f : 0.0f;
    if (shelter) { g_fsTex2 = shelter; g_fsFilter2 = kD3DTEXF_LINEAR; }
    g_fullScreenPassLinear = false;
    DrawFullScreenPass(device, g_dustPixelShader, DustShaderSetupCallback);
    g_fsTex1 = nullptr;
    g_fsFilter1 = kD3DTEXF_POINT;
    if (shelter) { g_fsTex2 = nullptr; g_fsFilter2 = kD3DTEXF_POINT; }
    reinterpret_cast<Release_t>((*reinterpret_cast<void***>(depthTex))[kSurfaceReleaseVtableIndex])(depthTex);
    return true;
}

bool g_motionBlurRanThisFrame = false;
bool g_pluginSceneRanThisFrame = false;

// Plugin scene passes: after the 3D scene, before the HUD, only in a level. While a menu is open only those that
// asked for it (Core API 11, SetScenePassInMenus): things that belong to the world must not vanish with the pause menu.
void RunPluginScenePassIfPlaying(void* device)
{
    if (g_pluginSceneRanThisFrame) return;
    const bool menuOpen = IsMenuActiveX64_Exported();
    int inLevel = 0, clcState = 0;
    if (!TryGetInLevelFlagX64(&inLevel) || inLevel <= 0) return;
    if (!TryGetClcStateX64(&clcState) || clcState == 0) return;
    g_pluginSceneRanThisFrame = true;
    NcpPluginRaiseScenePassX64(device, menuOpen);
}
bool g_rtGiRanThisFrame = false;

// ---- Ray-traced coloured GI composite (2026-12-09) ---------------------------------------------------
// Adds the bounce light traced in rt_ao_x64.cpp to the lit scene. Runs BEFORE the DLSS composite so DLAA's
// temporal filtering also smooths its noise (the dust and motion blur passes run after it).
void* g_rtGiPixelShader = nullptr;
float g_rtGiStrength = 1.0f, g_rtAoStrength = 0.0f;
float g_rtGiTexelSize[2] = { 0.0f, 0.0f };  // 1 / GI texture size
bool g_rtGiHaveDepth = false;               // the engine depth image is bound at s2 for the depth-aware upsample

bool EnsureRtGiShader(void* device)
{
    if (g_rtGiPixelShader) return true;
    static bool s_failed = false;
    if (s_failed) return false;
    void** deviceVtbl = *reinterpret_cast<void***>(device);
    auto createPixelShader = reinterpret_cast<CreatePixelShader_t>(deviceVtbl[kCreatePixelShaderVtableIndex]);
    HRESULT hr = createPixelShader(device, reinterpret_cast<const DWORD*>(g_rtGiCompositePixelShaderBytecode), &g_rtGiPixelShader);
    if (FAILED(hr) || !g_rtGiPixelShader) {
        g_rtGiPixelShader = nullptr; s_failed = true;
        char b[120]; sprintf_s(b, "[rt-gi] CreatePixelShader FAILED, hr=0x%08lX -- coloured GI composite off this session.", hr);
        LogFromController(b);
        return false;
    }
    LogFromController("[rt-gi] composite shader created.");
    return true;
}

void RtGiShaderSetupCallback(void* device, float, float)
{
    void** deviceVtbl = *reinterpret_cast<void***>(device);
    auto setC = reinterpret_cast<SetPixelShaderConstantF_t>(deviceVtbl[kSetPixelShaderConstantFVtableIndex]);
    const float c0[4] = { g_rtGiStrength, g_rtAoStrength, 0.0f, 0.0f };
    setC(device, 0, c0, 1);
    const float c1[4] = { g_rtGiTexelSize[0], g_rtGiTexelSize[1], g_rtGiHaveDepth ? 1.0f : 0.0f, 0.0f };
    setC(device, 1, c1, 1);
}

// True if the pass ran: strength set, a fresh GI texture from this/last frame's trace, shader ok.
bool RunRtGiCompositeIfWanted(void* device)
{
    const bool aoComp = g_modConfig.rayTracingAOComposite && g_modConfig.rayTracingAOStrength > 0;
    if ((g_modConfig.rayTracingGIStrength <= 0 && !aoComp) || !g_modConfig.rayTracingEnabled) return false;
    void* giTex = RtGetGiTextureX64();
    if (!giTex) return false;
    if (!EnsureRtGiShader(device)) return false;
    static bool s_logged = false;
    if (!s_logged) { s_logged = true; LogFromController("[rt-gi] first coloured GI composite drawn this session."); }
    g_rtGiStrength = static_cast<float>(g_modConfig.rayTracingGIStrength) * 0.01f;
    g_rtAoStrength = aoComp ? static_cast<float>(g_modConfig.rayTracingAOStrength) * 0.01f : 0.0f;
    g_fsTex1 = giTex;
    g_fsFilter1 = kD3DTEXF_LINEAR;
    // Depth-aware upsample: the engine's linear depth at s2 (LINEAR, as the dust pass samples it, since above 100%
    // render scale it is larger than the screen) and the GI texture's own texel size. Without a depth image the
    // shader falls back to the old plain bilinear sample.
    int giW = 0, giH = 0;
    RtGetGiTextureSizeX64(&giW, &giH);
    void* depthTex = (giW > 0 && giH > 0 && g_modConfig.rayTracingDepthAwareUpsample) ? AcquireEngineFloatZTextureX64() : nullptr;
    g_rtGiHaveDepth = depthTex != nullptr;
    g_rtGiTexelSize[0] = giW > 0 ? 1.0f / static_cast<float>(giW) : 0.0f;
    g_rtGiTexelSize[1] = giH > 0 ? 1.0f / static_cast<float>(giH) : 0.0f;
    if (depthTex) { g_fsTex2 = depthTex; g_fsFilter2 = kD3DTEXF_LINEAR; }
    g_fullScreenPassLinear = false;
    DrawFullScreenPass(device, g_rtGiPixelShader, RtGiShaderSetupCallback);
    g_fsTex1 = nullptr;
    g_fsFilter1 = kD3DTEXF_POINT;
    if (depthTex) {
        g_fsTex2 = nullptr; g_fsFilter2 = kD3DTEXF_POINT;
        reinterpret_cast<Release_t>((*reinterpret_cast<void***>(depthTex))[kSurfaceReleaseVtableIndex])(depthTex);
    }
    // Logged on every change (capped), not once: the first frames run before the engine's depth image exists, and a
    // one-shot line made a working depth-aware composite look like it was off.
    static int s_depthModeState = -1, s_depthModeLogs = 0;
    const int depthModeNow = g_rtGiHaveDepth ? 1 : 0;
    if (depthModeNow != s_depthModeState && s_depthModeLogs < 8) {
        s_depthModeState = depthModeNow;
        ++s_depthModeLogs;
        char b[140];
        sprintf_s(b, "[rt-gi] composite upsample: %s (GI texture %dx%d).", g_rtGiHaveDepth ? "depth-aware" :
            (g_modConfig.rayTracingDepthAwareUpsample ? "plain bilinear (depth image not available yet)" : "plain bilinear (switched off)"), giW, giH);
        LogFromController(b);
    }
    return true;
}

bool g_rtGiMidFrameEverRan = false; // the composite has run at the main view's end at least once this session

// The pre-DLSS half of the per-frame pass trigger: same menu/level/clcState gates as the post passes.
void RunPreDlssRtGiPassIfEnabled(void* device)
{
    // Once the composite works at the main view's end (before the first-person weapon view), the end-of-frame copy
    // must not run on a frame where that failed: it draws over the weapon with the world's occlusion behind it.
    if (g_rtGiMidFrameEverRan) return;
    if ((g_modConfig.rayTracingGIStrength <= 0 && !(g_modConfig.rayTracingAOComposite && g_modConfig.rayTracingAOStrength > 0)) ||
        g_rtGiRanThisFrame) return;
#if defined(_M_X64) || defined(_WIN64)
    if (IsMenuActiveX64_Exported()) return;
    int inLevel = 0;
    if (!TryGetInLevelFlagX64(&inLevel) || inLevel <= 0) return;
    int clcState = 0;
    if (!TryGetClcStateX64(&clcState) || clcState == 0) return;
#endif
    if (RunRtGiCompositeIfWanted(device)) g_rtGiRanThisFrame = true;
}

// rt_ao_x64.cpp composited the AO/GI onto the scene image at the main view's AO step (before the weapon), so the
// end-of-frame draw must not run: not this frame, and not on a later frame where that step was skipped.
extern "C" void RtGiMarkCompositedX64()
{
    g_rtGiRanThisFrame = true;
    g_rtGiMidFrameEverRan = true;
}

// Scene-only passes (run BEFORE the HUD/menus/our overlay are drawn, so AA never touches UI text):
// SMAA first, then motion blur. (An FXAA pass was tried 2026-09-21 and removed -- it blurred the whole frame.)
bool RunPreOverlayScenePasses(void* device)
{
    bool any = false;
    // Live report (2026-09-21): stacking both full-screen passes in one frame produced ghosting/double images.
    // While the camera is moving the blur already hides aliasing, so SMAA only runs when blur is idle
    // (or off) -- never two chained passes at once.
    bool blurActiveNow = false;
#if defined(_M_X64) || defined(_WIN64)
    if (g_modConfig.motionBlurEnabled) {
        float yawDeg = 0.0f, pitchDeg = 0.0f;
        GetMotionBlurDeltasX64(&yawDeg, &pitchDeg);
        blurActiveNow = (fabsf(yawDeg) + fabsf(pitchDeg)) * g_modConfig.motionBlurStrength > 0.05f;
    }
#endif
    // SMAA is PARKED (2026-09-21) -- commented out; see known_issues_x64.md issue #2. Re-enable by restoring:
    //   if (g_modConfig.smaaEnabled && !g_smaaFailed) {
    //       if (!blurActiveNow && RunSmaa(device)) any = true;
    //   }
    (void)blurActiveNow;
    if (RunDustPassIfWanted(device)) any = true;
    if (g_modConfig.motionBlurEnabled && EnsureMotionBlurShader(device)) {
        // 2026-09-23: one-time ("logged exactly once per session, not per-frame
        // spam) confirmation that this pass's own gates all passed AND the shader
        // exists AND DrawFullScreenPass was actually reached -- added alongside
        // EnsureMotionBlurShader's own new failure log for the same live-test
        // investigation ("motion blur not visible, upscale worked fine" under
        // GraphicsApi=Vulkan). Together the two logs distinguish "the gate/shader
        // never got this far" from "it ran every time but produced no visible
        // effect" -- the latter would point at the actual capture/composite/blend
        // step inside DrawFullScreenPass as the real DXVK-specific suspect, not
        // this pass's own gating logic (which is pure native-engine-state reads,
        // unrelated to which D3D9 backend is active).
        static bool s_loggedFirstRun = false;
        if (!s_loggedFirstRun) {
            s_loggedFirstRun = true;
            LogFromController("[motion-blur] First DrawFullScreenPass call this session -- "
                "gates passed, shader exists, pass is actually running.");
        }
        g_fullScreenPassLinear = true;
        DrawFullScreenPass(device, g_motionBlurPixelShader, MotionBlurShaderSetupCallback);
        g_fullScreenPassLinear = false;
        any = true;
    }
    return any;
}

void RunPreOverlayMotionBlurPassIfEnabled(void* device)
{
    if (!g_modConfig.motionBlurEnabled && !g_modConfig.modernizeSandstormFx) return; // (SMAA parked -- was: && !g_modConfig.smaaEnabled)

#if defined(_M_X64) || defined(_WIN64)
    // x64 gating (2026-09-12) -- real gates now wired, replacing the prior
    // unconditional return. Mirrors the x86 gate sequence below exactly (menu-
    // active, then VisualFxClcStateTestValue OR the normal in-level>0 + clcState!=0
    // pair) using analog_input_hooks_x64.cpp's own resolved equivalents
    // (g_menuActiveGateFlag via IsMenuActiveX64_Exported, g_inLevelFlag via
    // TryGetInLevelFlagX64, and clcState -- derived from g_menuActiveGateFlag+8 --
    // via TryGetClcStateX64). Fail-closed: any gate that can't be confirmed (signature
    // didn't resolve) blocks the pass, same posture x86 has for an unresolved address.
    // See analog_input_hooks_x64.cpp's own "Visual-enhancement suite x64 gating"
    // section for the full discovery trail behind these three gates -- do NOT ship
    // with fewer than x86's own three (issue #96/#97 proved menu-active alone isn't
    // enough; issue #103/#104 proved the same for FSR's identical gate class).
    if (g_modConfig.visualFxClcStateTestValue >= 0) {
        int clcState = 0;
        if (!TryGetClcStateX64(&clcState) || clcState != g_modConfig.visualFxClcStateTestValue) return;
        if (g_motionBlurRanThisFrame) return;
        if (!RunPreOverlayScenePasses(device)) return;
        g_motionBlurRanThisFrame = true;
        return;
    }
    if (IsMenuActiveX64_Exported()) return;
    int inLevel = 0;
    if (!TryGetInLevelFlagX64(&inLevel) || inLevel <= 0) return;
    int clcState = 0;
    if (!TryGetClcStateX64(&clcState) || clcState == 0) return; // 0 = confirmed menu/disconnected
#else
    // [Experimental] VisualFxClcStateTestValue (2026-08-28, issue #99/#100) --
    // direct user methodology: test each real clcState value exclusively, one
    // at a time, instead of guessing which one means "gameplay". When active
    // (>= 0), this REPLACES every other gate below entirely -- motion blur is
    // conditionally OFF always, ungated only for this one exact clcState value
    // -- a clean, uncontaminated test signal for whether this single value
    // alone correctly distinguishes gameplay from menu/loading/cutscene,
    // rather than layering a guess on top of the existing gates where a wrong
    // guess could hide behind them. -1 (default) = disabled, falls through to
    // the normal gates unchanged.
    if (g_modConfig.visualFxClcStateTestValue >= 0) {
        constexpr uintptr_t kClcStateAddrForTest = 0x00B36218;
        if (*reinterpret_cast<volatile int*>(kClcStateAddrForTest) !=
            g_modConfig.visualFxClcStateTestValue) {
            return;
        }
        if (g_motionBlurRanThisFrame) return;
        if (!RunPreOverlayScenePasses(device)) return;
        g_motionBlurRanThisFrame = true;
        return;
    }

    // FIXED 2026-08-27 (issue #96, FUN_00693ff0 hook follow-up) -- live-reported
    // "breaks in menu": FUN_00693ff0 fires for menu viewport composites too, not
    // just real gameplay ones, so this pass was capturing/blurring menu UI. Same
    // real "menu active" gate this project's own pause-menu logic already uses
    // (IsMenuActive_Exported, analog_input_hooks.cpp) -- motion blur has no
    // business running while a menu is up regardless of which engine hook
    // triggers it.
    if (IsMenuActive_Exported()) return;
    // REVERTED 2026-08-28 -- the clcState==4 allow-list gate tried here (issue
    // #99/#100) was live-tested and FAILED: "loading/cutscenes are still
    // affected after a further test and motion blur is now absent in gameplay
    // despite being enabled." Direct user confirmation: "100% the 0/1/2/3/4
    // state 4 is not gameplay." The 42-snapshot memdiff capture that produced
    // this mapping sampled too sparsely (5s auto-interval + a few F9 presses)
    // to actually validate what clcState reads on a PER-FRAME basis at the
    // moment this hook fires -- a real reasoning gap: correlation across a
    // handful of snapshot timestamps was treated as causally established
    // without ever confirming clcState is consulted anywhere along this
    // hook's own real call path (FUN_0042c2f0 -> FUN_00694650 ->
    // FUN_00693ff0), which it may not be at all. See known_issues.md issue
    // #99/#100 for the full trail -- clcState's real mapping to
    // menu/loading/gameplay states is NOT settled, don't reuse it here again
    // without a genuine per-frame live diagnostic (not sparse snapshots)
    // confirming it first.
    //
    // Reverted to the original 2026-08-27 fix: kInLevelFlagAddr (0x00A98ACC)
    // read as a proxy "in level" boolean. This is a raw per-frame TIME DELTA
    // (now - lastFrameTime, clamped to 200ms), not a real level-state flag --
    // but it's the version that was actually confirmed live-working for the
    // menu case (loading/cutscene bleed was never independently confirmed
    // fixed by it either way), so it's the safer known-quantity to stand on
    // while a real replacement is found properly.
    constexpr uintptr_t kInLevelFlagAddrForBlurGate = 0x00A98ACC;
    if (*reinterpret_cast<volatile int*>(kInLevelFlagAddrForBlurGate) <= 0) return;
    // ADDED 2026-08-28 (issue #104) -- same defensive addition as
    // RunFullScreenPostProcessIfEnabled's own, for the same reason: an
    // extra, independent check using the one clcState value this project
    // has already confirmed with high confidence (0 = menu/disconnected),
    // on top of the existing (raw time-delta) in-level heuristic. Not
    // specifically implicated in issue #104's own crash (isolation testing
    // pointed at FSR, not motion blur), added here defensively since both
    // functions share the exact same DrawFullScreenPass capture-and-redraw
    // risk class.
    constexpr uintptr_t kClcStateAddrForBlurMenuCheck = 0x00B36218;
    if (*reinterpret_cast<volatile int*>(kClcStateAddrForBlurMenuCheck) == 0) return;
#endif
    if (g_motionBlurRanThisFrame) return; // already ran once this real frame --
        // FUN_00497210 (this pass's real trigger) can fire more than once per
        // frame when a splitscreen/PIP exclusion zone is active, see this
        // function's own header comment
    if (!RunPreOverlayScenePasses(device)) return;
    g_motionBlurRanThisFrame = true;
}

// `extern "C"` deliberately -- this sits inside the file's own anonymous
// namespace textually, but MSVC gives an `extern "C"` function genuine
// external (C) linkage regardless (the same established, build-verified
// pattern this file already uses for InjectControllerLookAngles-style
// functions -- see analog_input_hooks.cpp's own linkage lesson, CLAUDE.md's
// "Checking is far cheaper than digging"). Lets Hook_FUN_00497210
// (analog_input_hooks.cpp) trigger the pass above without needing its own
// device pointer -- this early in the frame, GetLastKnownRenderDevice() still
// holds the correct, live device from the previous frame's EndScene (the
// device object itself persists across frames, only recreated on a real
// Reset/device-loss, so this is safe).
extern "C" void TriggerMotionBlurFromEngineHook()
{
    void* device = GetLastKnownRenderDevice();
    if (!device) return;
#if !(defined(_M_X64) || defined(_WIN64))
    RunPreOverlayMotionBlurPassIfEnabled(device);
#endif
    // 2026-09-27: DLSS's own real final-composite step shares this exact same
    // real per-viewport boundary (FUN_14018def0 on x64) -- see
    // RunDlssEvaluateAndCompositeX64's own header comment (streamline_evaluate_x64.cpp)
    // for why this timing (before HUD/UI drawing) is required, not Hook_EndScene.
    // Independently gated/guarded inside -- a no-op unless StreamlineEnabled=1 and
    // this frame's own real gameplay gates (menu/in-level/clcState) all pass.
    // Both declared only under #if defined(_M_X64)/_WIN64 above (streamline_evaluate_x64.cpp is
    // an x64-only translation unit, not part of the Win32/MP build) -- this call site was missing
    // the matching guard, which broke the Win32 build entirely (C3861: identifier not found) as
    // soon as it landed. Fixed alongside the [Overlay] TestShowAllModals feature, found while
    // build-verifying it against Win32.
#if defined(_M_X64) || defined(_WIN64)
    // Ray tracing debug view (2026-12-09): remember this frame's 3D camera for the EndScene-time
    // trace. No-op unless [Video] RayTracingDebugView is on.
    RtDebugCaptureCameraX64();
    RunPreDlssRtGiPassIfEnabled(device);
    RunDlssEvaluateAndCompositeX64(device);
    RunPluginScenePassIfPlaying(device); // before motion blur, so world effects blur with the scene
    // 2026-12-09: the dust and motion blur passes run AFTER the DLSS composite, on the upscaled image. DLSS
    // replaces the scene target with its own output, so a pass drawn before it was overwritten (the dust
    // disappeared the moment DLAA started working) and DLSS would also have treated the effect as scene detail.
    RunPreOverlayMotionBlurPassIfEnabled(device);
    // 2026-09-27: the main-menu warm-up experiment (Option #1) shares the same real
    // per-viewport boundary -- mutually exclusive with the call above (menu-active vs.
    // in-level), and independently one-shot-latched inside, so calling it every frame
    // here is safe and costs nothing once it's fired (or been skipped) once.
    RunDlssMainMenuWarmupOnceX64(device);
#endif
}

// Phase A/B's shared entry point, called from the very end of Hook_EndScene
// (AFTER this project's own overlay draws -- see RunPreOverlayMotionBlurPassIfEnabled
// above for why motion blur no longer shares this call site). RCAS deliberately
// DOES cover this project's own overlay (the plan's own "UI sharpening" design).
// The no-op passthrough test only runs when RCAS didn't (pure pipeline
// validation -- a real effect already proves the pipeline works).
//
// GATED 2026-08-28 (issue #103, direct user request: "fsr needs the same
// working motion blur gameplay gate") -- this function had ZERO state gating
// of any kind until now, unlike motion blur (which has had a menu gate and an
// in-level gate since issue #96/#97). A direct isolation test found the real
// crash/hang + cutscene-break issue #103 was tracking reproduces with motion
// blur fully OFF, but stops with FSR also OFF (render-scale alone, no FSR, no
// motion blur, is clean) -- strongly implicating this exact function's own
// missing gates: an ungated full-screen capture-and-redraw running through
// every state (menus, loading, cutscenes, background asset-streaming during
// gameplay) is a real, concrete risk given issue #103's own evidence of a
// texture/asset-cache pool being torn down mid-session. Applies the SAME
// gates motion blur uses (menu-active + in-level), plus the same
// VisualFxClcStateTestValue one-value-at-a-time test harness (shared, not a
// separate value -- both effects are testing the same underlying question).
// ADDED 2026-08-28 (issue #104) -- direct user report, 100% reproducible:
// "quit to menu crashes and closes mw3 every time guaranteed" -- confirmed
// via a direct isolation test ("tested fsr off this time and no such
// issue") to be FSR specifically, same crash signature (Event Viewer:
// iw5sp.exe / d3d9.dll, access violation 0xc0000005, fault offset
// 0x0005e098) initially misattributed to the SetVertexDeclaration work on
// issue #100 -- that code was already fully reverted by the time this
// crash recurred identically, ruling it out and pointing back here.
// Real mechanism: kInLevelFlagAddr (0x00A98ACC) is a raw per-frame TIME
// DELTA, not a true level-state flag (documented elsewhere in this file) --
// it can plausibly still read >0 for one or more frames while a level is
// actively tearing down (frames keep rendering during that transition),
// letting this function's own capture-and-redraw run against a backbuffer/
// texture pool that's mid-teardown -- the exact same crash mechanism issue
// #103 already found and fixed for the general case, just on a specific
// transition (quit-to-menu) these existing gates don't reliably catch in
// time. Added as an EXTRA, independent check: clcState (0x00B36218) is a
// real native client-connection/screen-state enum, not a heuristic --
// this project's own prior RE independently confirmed clcState==0 means
// menu/disconnected (via the literal native "SCR_DrawScreenField: bad
// clcState" error string's own dispatcher) -- a much more direct, engine-
// driven signal for "we are no longer in a level" than a frame-time delta,
// and the ONE clcState value this project treats as settled (which exact
// value means "active gameplay" remains genuinely unresolved -- see issue
// #99/#100 -- but that dispute doesn't touch this specific, independently-
// confirmed value). NOT yet independently live-verified to close this
// exact crash -- a reasoned, additional safety check, not a proven fix;
// treat as strengthening the existing gates, not a replacement for
// understanding the real transition-timing gap.
void RunFullScreenPostProcessIfEnabled(void* device)
{
#if defined(_M_X64) || defined(_WIN64)
    // x64 gating (2026-09-12) -- real gates now wired, replacing the prior
    // unconditional return that followed the 2026-09-04 crash fix. Mirrors the
    // x86 gate sequence below exactly (VisualFxClcStateTestValue OR the normal
    // menu-active + in-level>0 + clcState!=0 triple) using
    // analog_input_hooks_x64.cpp's own resolved equivalents (g_menuActiveGateFlag
    // via IsMenuActiveX64_Exported, g_inLevelFlag via TryGetInLevelFlagX64, and
    // clcState -- derived from g_menuActiveGateFlag+8 -- via TryGetClcStateX64).
    // Fail-closed: any gate that can't be confirmed (signature didn't resolve)
    // blocks the pass, same posture x86 has for an unresolved address -- this is
    // the ENTIRE reason InternalRenderScalePercent/FSR RCAS were blocked pending
    // these two RE targets (known_issues_x64.md's "Visual-enhancement suite x64
    // port" entry) -- see analog_input_hooks_x64.cpp's own "Visual-enhancement
    // suite x64 gating" section for the full discovery trail. Do NOT ship with
    // fewer than x86's own three gates (issue #103/#104: menu-active alone
    // crashes on loading screens and quit-to-menu).
    if (g_modConfig.visualFxClcStateTestValue >= 0) {
        int clcState = 0;
        if (!TryGetClcStateX64(&clcState) || clcState != g_modConfig.visualFxClcStateTestValue) return;
    } else {
        if (IsMenuActiveX64_Exported()) return;
        int inLevel = 0;
        if (!TryGetInLevelFlagX64(&inLevel) || inLevel <= 0) return;
        int clcState = 0;
        if (!TryGetClcStateX64(&clcState) || clcState == 0) return; // 0 = confirmed menu/disconnected
    }
#else
    if (g_modConfig.visualFxClcStateTestValue >= 0) {
        constexpr uintptr_t kClcStateAddrForTest = 0x00B36218;
        if (*reinterpret_cast<volatile int*>(kClcStateAddrForTest) !=
            g_modConfig.visualFxClcStateTestValue) {
            return;
        }
    } else {
        if (IsMenuActive_Exported()) return;
        constexpr uintptr_t kInLevelFlagAddrForFsrGate = 0x00A98ACC;
        if (*reinterpret_cast<volatile int*>(kInLevelFlagAddrForFsrGate) <= 0) return;
        constexpr uintptr_t kClcStateAddrForMenuCheck = 0x00B36218;
        if (*reinterpret_cast<volatile int*>(kClcStateAddrForMenuCheck) == 0) return; // 0 = confirmed menu/disconnected
    }
#endif

    if (g_modConfig.fsrSharpenEnabled && EnsureRcasShader(device)) {
        DrawFullScreenPass(device, g_fsrRcasPixelShader, RcasShaderSetupCallback);
        return;
    }
    if (!g_modConfig.fullScreenPassthroughTest) return;
    if (!EnsureFullscreenPassthroughShader(device)) return;
    DrawFullScreenPass(device, g_fullscreenPassthroughPixelShader);
}

// [Video] ForceAnisotropicFiltering (2026-08-26) -- writes the real native
// r_texFilterAnisoMax/r_texFilterAnisoMin dvars to 16 via this project's own
// already-proven SetDvarFloat (real_settings.h/.cpp, the same mechanism
// vanilla_settings_sync.cpp already uses for the custom Options screen's
// native-setting writes) -- NOT a new D3D9-level sampler-state override.
// Deliberately reuses the real, already-native anisotropic filtering setting
// (this project's own ForceD3D9On12 investigation, issue #92, already found
// raising this in players2/config.cfg by hand gives a real sharpness
// improvement with zero D3D9On12-style risk) rather than force-writing
// D3DSAMP_MAXANISOTROPY on every sampler stage directly -- the native dvar
// path is what the engine's own renderer already reads every time it builds
// its real sampler states, so there's no separate D3D9-level force to keep in
// sync with it or fight against.
//
// Called every frame from Hook_EndScene (see its own call site below) --
// deliberately NOT called from Hook_CreateDevice, where an existing comment in
// this exact codebase (d3d9_hook.cpp's own res-diag block) documents a real,
// already-encountered loader-lock hang (issue #76) from calling into the dvar
// system too early in that specific function. By the time EndScene has fired
// even once, the device and a full render loop already exist, well past that
// risk window -- the same safe-timing precedent this project's other
// first-frame EndScene diagnostics already rely on. The dvar writes themselves
// only actually fire on a config value CHANGE (tracked via
// g_forcedAnisoLastApplied), not literally every frame -- cheap to call
// unconditionally each frame (one bool compare in the common case), and this
// naturally re-applies if the setting is hot-reload-toggled live without a
// restart.
namespace {
bool g_forcedAnisoLastApplied = false;
}

void ApplyForcedAnisotropicFilteringIfEnabled()
{
    if (g_modConfig.forceAnisotropicFiltering == g_forcedAnisoLastApplied) return;
    g_forcedAnisoLastApplied = g_modConfig.forceAnisotropicFiltering;
    if (!g_modConfig.forceAnisotropicFiltering) return; // turned off -- leaves whatever
        // value is already set (matches this project's other opt-out-is-inert
        // conventions elsewhere; doesn't try to restore a prior value since none
        // was recorded)
    SetDvarFloat("r_texFilterAnisoMax", 16.0f);
    SetDvarFloat("r_texFilterAnisoMin", 16.0f);
    LogFromController("[aniso-force] wrote r_texFilterAnisoMax/r_texFilterAnisoMin = 16 (ForceAnisotropicFiltering)");
}

// [Video] ForceHighQualityShadows/ForceHighQualityLighting (2026-08-29,
// issue #107, user request: "id like to chase better res shadows, lighting
// and reflections(strictly native not like reshade)"). Same shape as
// ForceAnisotropicFiltering above -- real, already-registered native dvars
// (confirmed via decompile of this engine's own renderer dvar-registration
// function, FUN_0043a1e0), forced via SetDvarBool rather than anything new.
// sm_fastSunShadow ("Fast sun shadow", default ON) is a genuine quality/perf
// toggle; r_cacheModelLighting/r_cacheSModelLighting ("Speed up model/
// static-model lighting by caching previous results", both default ON)
// trade a real, uncharacterized performance cost for fresher-every-frame
// lighting instead of a cached result. Shadow map RESOLUTION specifically
// (R_RENDERTARGET_SHADOWMAP_LARGE/_SMALL, confirmed real, same table-driven
// creation system InternalRenderScalePercent already touches) was
// investigated in real depth -- including a full, non--noanalysis Ghidra
// pass -- but the actual creation call site was not found; these two
// toggles cover what WAS confirmed, not a resolution override. See
// known_issues.md issue #107 for the complete investigation trail.
namespace {
bool g_forcedShadowsLastApplied = false;
bool g_forcedLightingLastApplied = false;
}

void ApplyForcedHighQualityShadowsIfEnabled()
{
    if (g_modConfig.forceHighQualityShadows == g_forcedShadowsLastApplied) return;
    g_forcedShadowsLastApplied = g_modConfig.forceHighQualityShadows;
    if (!g_modConfig.forceHighQualityShadows) return; // opt-out-is-inert, same
        // convention as ForceAnisotropicFiltering above
    SetDvarBool("sm_fastSunShadow", 0);
    LogFromController("[shadow-quality-force] wrote sm_fastSunShadow = 0 (ForceHighQualityShadows)");
}

// [Video] SunShadowDetail. Missions set sm_sunSampleSizeNear themselves, per section, so this divides whatever the
// game last chose instead of forcing one number: a value we did not write is the game's new choice. Twice a second.
void ApplySunShadowDetail()
{
#if defined(_M_X64)
    static ULONGLONG s_next = 0;
    static float s_base = 0.0f, s_written = 0.0f;
    const ULONGLONG now = GetTickCount64();
    if (now < s_next) return;
    s_next = now + 500;
    const float detail = g_modConfig.sunShadowDetail;
    if (detail == 1.0f && s_written == 0.0f) return; // never touched: stay inert
    const void* dvar = FindDvarX64_Exported("sm_sunSampleSizeNear");
    if (!dvar) return;
    const float current = *reinterpret_cast<const float*>(static_cast<const char*>(dvar) + 0x10);
    if (s_written == 0.0f || fabsf(current - s_written) > 0.0001f) s_base = current;
    float wanted = s_base / detail;
    if (wanted < 1.0f / 64.0f) wanted = 1.0f / 64.0f; // the setting's own lower limit
    if (fabsf(current - wanted) > 0.0001f) QueueDvarFloatWriteX64("sm_sunSampleSizeNear", wanted);
    s_written = detail == 1.0f ? 0.0f : wanted;
#endif
}

void ApplyForcedHighQualityLightingIfEnabled()
{
    if (g_modConfig.forceHighQualityLighting == g_forcedLightingLastApplied) return;
    g_forcedLightingLastApplied = g_modConfig.forceHighQualityLighting;
    if (!g_modConfig.forceHighQualityLighting) return; // opt-out-is-inert
    SetDvarBool("r_cacheModelLighting", 0);
    SetDvarBool("r_cacheSModelLighting", 0);
    LogFromController("[lighting-quality-force] wrote r_cacheModelLighting/r_cacheSModelLighting = 0 (ForceHighQualityLighting)");
}

// [Video] FpsLimitEnabled/FpsLimitTargetFps/FpsLimitEnhancementsOnly --
// REMOVED ENTIRELY 2026-08-29 (issue #99, second removal). See mod_config.h's
// own removal comment for the full story: confirmed via a real FPS counter to
// cap MENU framerate but not actual gameplay framerate, despite the
// com_maxfps write itself being confirmed correct and staying applied the
// whole session -- the engine evidently treats com_maxfps differently once
// connected/simulating than this project's own decompile (issue #90) assumed
// by analogy, a mechanism that was never actually confirmed via decompile.
//
// KNOWN RESIDUE: any player who had this enabled may still have `com_maxfps`
// sitting at their configured target (e.g. 60) in their own `players2/
// config.cfg`, since this feature's own restore-on-deactivate logic (removed
// along with everything else here) never got a chance to run for a player
// who simply updates without one more relaunch first. Reset it via the game's
// own in-game Advanced Video "Framerate" option if gameplay still feels
// capped after this update -- not something this project's own removal can
// silently undo on its own.

// [Experimental] DamageDiagLoggingEnabled (2026-08-28, issue #100) -- TEMPORARY,
// dev-only diagnostic, direct user request after eleven forks of static Ghidra RE
// plus existing-memdiff-dump analysis weakened/ruled out every specific native
// mechanism proposed for this issue (visionset_pain, the .shock/shellshock
// system, painvisionon) without landing on a confirmed cause, and confirmed the
// existing offline captures are genuinely exhausted for this transient state:
// Fork K found DAT_021ddf00 reads 0 in every offline snapshot regardless of
// capture timing (even the single tightest pre/post-hit window in a 22-snapshot
// session), most likely because it's only valid transiently during the live
// render pass itself; Fork J found the capture pairs relied on all session were
// never even a controlled A/B (an 8x elapsed-real-time mismatch between the
// armored and unarmored pairs). See known_issues.md issue #100 for the full
// trail.
//
// This sidesteps both problems by sampling from INSIDE the render thread, at the
// exact point this mod's own motion-blur/FSR full-screen passes already run
// (this function's own call site, Hook_EndScene's tail) -- the one place
// DAT_021ddf00 is most likely to actually be valid, with zero external-capture
// timing lag (every real frame, not an F9 press seconds after the fact).
//
// Detects a real hit the same way rumble.cpp's own PollDamageRumble does (a
// plausible single-frame health decrease, same guard bounds) via an INDEPENDENT
// health-poll baseline -- does NOT touch rumble.cpp's own g_lastKnownHealth, so
// this diagnostic can't interact with or be starved by vibration settings, and
// vice versa. On a real hit, logs one line per frame for kDamageDiagWindowFrames
// frames afterward, dumping every candidate native global this issue's own RE
// has turned up so far: DAT_021ddf00 (Fork B/K), the visionset blend struct's
// live-interpolated RGB output (0x021d3090/94/98, Fork B's own FUN_004cbd20
// decompile), the per-player vision-active flag (0x021d3474), the two still-
// unidentified vision-state edge-trigger flags FUN_0042c2f0 itself reads
// (DAT_009a1930/DAT_009a1938), clcState, and whether this mod's OWN motion-blur
// pass ran this exact frame -- so a live session can directly correlate "did
// anything native change" against "did our own pass run," something no offline
// snapshot could ever show.
//
// DEFAULT OFF. Not a permanent feature -- remove once issue #100 is resolved or
// this diagnostic is confirmed unhelpful. Purely read-only memory polling, same
// technique/risk class as PollDamageRumble/PollArmorFieldScanDiag -- no writes,
// no hooks installed.
namespace {
constexpr uintptr_t kDamageDiagLocalPlayerEntity = 0x01197AD8; // same address as rumble.cpp's own kLocalPlayerEntity (SP is always player index 0)
constexpr uintptr_t kDamageDiagHealthOffset = 0x150;
constexpr uintptr_t kDamageDiagRenderCtxPtrAddr = 0x021ddf00; // DAT_021ddf00 -- see this function's own header comment
constexpr uintptr_t kDamageDiagVisionActiveFlagAddr = 0x021d3474; // per-player "vision-set active" flag FUN_004cbd20 gates on (player 0 slot)
constexpr uintptr_t kDamageDiagBlendRAddr = 0x021d3090; // FUN_004cbd20's own live-interpolated color output (player 0), confirmed via direct decompile this session
constexpr uintptr_t kDamageDiagBlendGAddr = 0x021d3094;
constexpr uintptr_t kDamageDiagBlendBAddr = 0x021d3098;
constexpr uintptr_t kDamageDiagBlendFlagAddr = 0x021d309c; // byte flag FUN_004cbd20 computes fresh each frame from two other struct bytes
constexpr uintptr_t kDamageDiagVisionEdgeFlagAAddr = 0x009a1930; // FUN_0042c2f0's own two still-unidentified vision-state edge-trigger flags (Fork B) -- gate its OWN direct FUN_0053f110 calls, separate from visionset_pain's own path
constexpr uintptr_t kDamageDiagVisionEdgeFlagBAddr = 0x009a1938;
constexpr uintptr_t kDamageDiagClcStateAddr = 0x00B36218; // already-established real clcState global (issue #99/#100/#103)
constexpr int kDamageDiagWindowFrames = 120; // ~2s at 60fps -- generously past any blend duration seen in this issue's own struct dumps
constexpr int kDamageDiagMaxWindowsPerSession = 25; // hard cap, same convention as rumble.cpp's own kArmorScanMaxLogLines

int g_damageDiagLastHealth = -1;
int g_damageDiagFramesRemainingInWindow = 0;
int g_damageDiagWindowsLoggedThisSession = 0;
} // namespace

void PollDamageDiagLoggingIfEnabled()
{
#if defined(_M_X64) || defined(_WIN64)
    // x64: not yet ported -- same class of bug as RunFullScreenPostProcessIfEnabled
    // above (raw x86-only address reads: kDamageDiagRenderCtxPtrAddr and friends).
    // Called unconditionally every frame from the real Hook_EndScene dispatcher
    // (confirmed running on x64), only gated by damageDiagLoggingEnabled (default
    // off) -- an early return here is real, not just defensive, since the config
    // gate alone isn't a safe enough guarantee to leave the raw reads reachable.
    return;
#endif
    if (!g_modConfig.damageDiagLoggingEnabled) return;

    int health = *reinterpret_cast<volatile int*>(kDamageDiagLocalPlayerEntity + kDamageDiagHealthOffset);
    constexpr int kMaxPlausibleHealth = 1000; // same sanity bound as rumble.cpp's own PollDamageRumble
    bool healthLooksValid = (health >= 0 && health <= kMaxPlausibleHealth);

    if (!healthLooksValid) {
        g_damageDiagLastHealth = -1; // no real player right now -- reset baseline, same as PollDamageRumble
    } else if (g_damageDiagLastHealth < 0) {
        g_damageDiagLastHealth = health; // first real reading since a reset -- establish baseline only
    } else {
        int delta = g_damageDiagLastHealth - health;
        constexpr int kMaxPlausibleSingleFrameDamage = 200; // same bound as PollDamageRumble -- filters checkpoint/respawn resets
        if (delta > 0 && delta <= kMaxPlausibleSingleFrameDamage
            && g_damageDiagFramesRemainingInWindow == 0
            && g_damageDiagWindowsLoggedThisSession < kDamageDiagMaxWindowsPerSession) {
            char buf[256];
            sprintf_s(buf,
                "[dmgdiag] HIT #%d detected: health %d -> %d (delta=%d) -- starting %d-frame sample window",
                g_damageDiagWindowsLoggedThisSession + 1, g_damageDiagLastHealth, health, delta,
                kDamageDiagWindowFrames);
            LogFromController(buf);
            g_damageDiagFramesRemainingInWindow = kDamageDiagWindowFrames;
            g_damageDiagWindowsLoggedThisSession++;
        }
        g_damageDiagLastHealth = health;
    }

    if (g_damageDiagFramesRemainingInWindow > 0) {
        int frameIndex = kDamageDiagWindowFrames - g_damageDiagFramesRemainingInWindow;
        int renderCtxPtr = *reinterpret_cast<volatile int*>(kDamageDiagRenderCtxPtrAddr);
        int visionActive = *reinterpret_cast<volatile signed char*>(kDamageDiagVisionActiveFlagAddr);
        float blendR = *reinterpret_cast<volatile float*>(kDamageDiagBlendRAddr);
        float blendG = *reinterpret_cast<volatile float*>(kDamageDiagBlendGAddr);
        float blendB = *reinterpret_cast<volatile float*>(kDamageDiagBlendBAddr);
        int blendFlag = *reinterpret_cast<volatile signed char*>(kDamageDiagBlendFlagAddr);
        int edgeFlagA = *reinterpret_cast<volatile signed char*>(kDamageDiagVisionEdgeFlagAAddr);
        int edgeFlagB = *reinterpret_cast<volatile signed char*>(kDamageDiagVisionEdgeFlagBAddr);
        int clcState = *reinterpret_cast<volatile int*>(kDamageDiagClcStateAddr);

        char buf[384];
        sprintf_s(buf,
            "[dmgdiag] frame=%d health=%d renderCtxPtr=0x%08X visionActive=%d blendRGB=(%.4f,%.4f,%.4f) "
            "blendFlag=%d edgeFlagA=%d edgeFlagB=%d clcState=%d motionBlurRanThisFrame=%d",
            frameIndex, health, static_cast<unsigned int>(renderCtxPtr), visionActive, blendR, blendG, blendB,
            blendFlag, edgeFlagA, edgeFlagB, clcState, g_motionBlurRanThisFrame ? 1 : 0);
        LogFromController(buf);

        g_damageDiagFramesRemainingInWindow--;
        if (g_damageDiagFramesRemainingInWindow == 0) {
            LogFromController("[dmgdiag] sample window closed");
        }
    }
}

void FormatOptRowValue(const OptRow& row, char* outBuf, size_t outBufSize)
{
    switch (row.kind) {
        case OptRowKind::FloatValue:
            sprintf_s(outBuf, outBufSize, "%.0f", *row.floatPtr);
            break;
        case OptRowKind::BoolToggle:
            strcpy_s(outBuf, outBufSize, *row.boolPtr ? "Enabled" : "Disabled");
            break;
        case OptRowKind::StickLayoutEnum: {
            static const char* kNames[] = { "Default", "Southpaw", "Legacy", "Legacy Southpaw" };
            strcpy_s(outBuf, outBufSize, kNames[static_cast<int>(g_modConfig.stickLayout)]);
            break;
        }
        case OptRowKind::ButtonLayoutEnum: {
            static const char* kNames[] = { "Default", "Tactical", "Lefty", "Tactical Lefty", "Custom" };
            strcpy_s(outBuf, outBufSize, kNames[static_cast<int>(g_modConfig.buttonLayout)]);
            break;
        }
        case OptRowKind::CustomBindsEntry:
            strcpy_s(outBuf, outBufSize, "Edit >");
            break;
    }
}

// direction: -1 (Left) or +1 (Right). Bool rows toggle regardless of direction.
void AdjustOptRow(int rowIndex, int direction)
{
    OptRow& row = g_optRows[rowIndex];
    switch (row.kind) {
        case OptRowKind::FloatValue: {
            float v = *row.floatPtr + static_cast<float>(direction) * row.floatStep;
            if (v < row.floatMin) v = row.floatMin;
            if (v > row.floatMax) v = row.floatMax;
            *row.floatPtr = v;
            break;
        }
        case OptRowKind::BoolToggle:
            *row.boolPtr = !*row.boolPtr;
            break;
        case OptRowKind::StickLayoutEnum: {
            int v = (static_cast<int>(g_modConfig.stickLayout) + direction + 4) % 4;
            g_modConfig.stickLayout = static_cast<StickLayout>(v);
            g_buttonMap = ResolveButtonMap(g_modConfig.buttonLayout, g_modConfig.flipTriggers);
            break;
        }
        case OptRowKind::ButtonLayoutEnum: {
            // 5 entries now (2026-08-06, issue #66): the 4 real presets plus Custom
            // (whatever's currently in g_modConfig.customButtonMap, edited via the
            // Controller tab's own Custom Binds drill-down) -- ResolveButtonMap
            // already returns customButtonMap directly for ButtonLayout::Custom, no
            // special-casing needed here beyond the %5.
            int v = (static_cast<int>(g_modConfig.buttonLayout) + direction + kButtonLayoutOptionCount) % kButtonLayoutOptionCount;
            g_modConfig.buttonLayout = static_cast<ButtonLayout>(v);
            g_buttonMap = ResolveButtonMap(g_modConfig.buttonLayout, g_modConfig.flipTriggers);
            break;
        }
        case OptRowKind::CustomBindsEntry:
            break; // Left/Right do nothing -- Select/click opens the drill-down instead
    }
    SaveModConfig();
}

// ---- Unified tabs (2026-08-04, issue #66 full-scope pivot) ------------------------
//
// After the render-suppression approach was live-tested and found to prevent the
// game from launching at all (re_notes/known_issues.md issue #66), the project owner
// redirected to the original lower-risk alternative: draw fully over the top of the
// real screen and claim all input while open (both already true of this menu since
// round 1), rather than suppressing the real menu's own rendering. This section adds
// TAB navigation on top of that unchanged foundation, so the single flat 6-row
// Controller-only list becomes a tabbed screen covering the mod's own settings AND
// (phase 1) the real vanilla Look/Voice settings, via the vanilla_settings_table.h/
// vanilla_settings_sync.h layer built earlier this session.
//
// Phase 1 scope, deliberately narrow: Controller (unchanged g_optRows), Look, and
// Voice tabs only, and only their DvarFloat/DvarBool rows (fully editable, no
// ambiguity). NOT included yet, each for a real, specific reason rather than an
// oversight: Video/Audio/AdvancedVideo (need the staged-settings Apply-prompt UI,
// staged_settings.h, wired in -- not done this pass), Movement/Actions (pure
// keybinds -- need a "press a key to rebind" capture UX, not just display), Look's
// own 4 keybind rows and Voice's Push-to-Talk (same reason), DvarString/enum rows
// generally (this project doesn't yet have the real per-dvar enum choice lists, e.g.
// "Off/2x/4x" for anti-aliasing, only the raw dvar name/type -- adjusting a
// DvarString row via Left/Right with no real choice list to step through would be
// guessing, not a real control).
// Full-scope expansion (2026-08-06, issue #66, explicit direction: "getting our
// options menu to have EVERY SINGLE OPTION FROM NATIVE AND OUR MOD"). Order matches
// the real console reference screen's own tab order where this project has data for
// it (Look/Video/Audio/Voice/AdvancedVideo), with Movement/Actions (keybind-only
// tabs) after, Controller (this mod's own settings) first since it's the tab players
// actually came here for. Binds (this mod's own custom controller-binding editor,
// task #32) is deliberately NOT in kTabOrder -- 2026-08-06: "the custom binds section
// should be a subsection of the controller section for cleanliness" moved it from a
// standalone top-level tab to a drill-down launched from a row on Controller (see
// OptRowKind::CustomBindsEntry / g_optBindsDrilldownOpen); the enum value itself is
// kept only as EffectiveTab()'s return value while that drill-down is open, so every
// existing CurrentTabRow*/AdjustCurrentTabRow dispatch below still works unchanged.
enum class UnifiedTab { Controller, Look, Video, Audio, Voice, AdvancedVideo, Movement, Actions, Binds };
constexpr UnifiedTab kTabOrder[] = {
    UnifiedTab::Controller, UnifiedTab::Look, UnifiedTab::Video, UnifiedTab::Audio,
    UnifiedTab::Voice, UnifiedTab::AdvancedVideo, UnifiedTab::Movement, UnifiedTab::Actions,
};
constexpr int kUnifiedTabCount = sizeof(kTabOrder) / sizeof(kTabOrder[0]);

const char* UnifiedTabDisplayName(UnifiedTab tab)
{
    switch (tab) {
        case UnifiedTab::Controller:    return "Controller";
        case UnifiedTab::Look:          return "Look";
        case UnifiedTab::Video:         return "Video";
        case UnifiedTab::Audio:         return "Audio";
        case UnifiedTab::Voice:         return "Voice";
        case UnifiedTab::AdvancedVideo: return "Advanced Video";
        case UnifiedTab::Movement:      return "Movement";
        case UnifiedTab::Actions:       return "Actions";
        case UnifiedTab::Binds:         return "Custom Binds";
    }
    return "?";
}

// Maps a UnifiedTab to its real VanillaSettingTab counterpart -- every UnifiedTab
// except Controller (this mod's own rows) and Binds (this mod's own custom-binding
// editor, task #32) has a 1:1 real vanilla tab behind it.
VanillaSettingTab UnifiedTabToVanillaTab(UnifiedTab tab)
{
    switch (tab) {
        case UnifiedTab::Look:          return VanillaSettingTab::Look;
        case UnifiedTab::Video:         return VanillaSettingTab::Video;
        case UnifiedTab::Audio:         return VanillaSettingTab::Audio;
        case UnifiedTab::Voice:         return VanillaSettingTab::Voice;
        case UnifiedTab::AdvancedVideo: return VanillaSettingTab::AdvancedVideo;
        case UnifiedTab::Movement:      return VanillaSettingTab::Movement;
        case UnifiedTab::Actions:       return VanillaSettingTab::Actions;
        default:                        return VanillaSettingTab::Look; // never used (Controller/Binds short-circuit before this)
    }
}

int g_currentTabIndex = 0; // index into kTabOrder; Controller (0) is always the
                             // opening tab, see CustomOptionsMenu_TickInput's
                             // selectEdge-into-g_optMenuOpen branch

// The tab every CurrentTabRow*/AdjustCurrentTabRow function below actually operates
// on -- kTabOrder[g_currentTabIndex] normally, or UnifiedTab::Binds while the Custom
// Binds drill-down (g_optBindsDrilldownOpen) is open, since Binds isn't in kTabOrder
// (see that array's own comment) but still needs to reuse every one of those
// dispatch functions unchanged.
UnifiedTab EffectiveTab()
{
    return g_optBindsDrilldownOpen ? UnifiedTab::Binds : kTabOrder[g_currentTabIndex];
}

// Cached kVanillaSettings indices belonging to the CURRENT tab (Controller doesn't
// use this -- it reads g_optRows directly; Binds has its own separate data model,
// see task #32). Rebuilt only when the tab changes, not every frame/tick. Sized
// above Movement's real 16-row count (the largest single real tab) with margin.
int g_tabVanillaIndices[20];
int g_tabVanillaRowCount = 0;

void RebuildTabRowCache()
{
    g_tabVanillaRowCount = 0;
    UnifiedTab tab = kTabOrder[g_currentTabIndex];
    if (tab == UnifiedTab::Controller) return;
    VanillaSettingTab wantTab = UnifiedTabToVanillaTab(tab);
    for (int i = 0; i < kVanillaSettingCount; ++i) {
        const VanillaSettingDef& def = kVanillaSettings[i];
        if (def.tab != wantTab) continue;
        // Full-scope expansion (2026-08-06, issue #66): every real kind is now
        // editable -- DvarFloat/DvarBool (phase 1, unchanged), DvarString (real
        // value-cycling, AdjustCurrentTabRow), and Keybind (real rebind capture,
        // CustomOptionsMenu_TickInput's own capture-mode branch).
        if (g_tabVanillaRowCount < 20) g_tabVanillaIndices[g_tabVanillaRowCount++] = i;
    }
}

// ---- Custom controller bindings ("Binds" tab, 2026-08-06, issue #66 full-scope
// expansion, explicit direction: "add a controller bindings section for people who
// wish to use custom controller/stick layouts we dont yet offer") --------------------
//
// One row per real ButtonMap field, referenced via pointer-to-member so this doesn't
// need 12 hand-written get/set functions. Editing any row switches
// g_modConfig.buttonLayout to Custom (see that enum's own comment) and persists the
// exact assignment to g_modConfig.customButtonMap / mw3ncp_config.ini's [CustomBinds].
struct BindsRowDef { const char* label; PhysicalInput ButtonMap::*field; const char* description; };
constexpr BindsRowDef kBindsRows[] = {
    { "Fire",           &ButtonMap::fire,         "Assign the button for firing your weapon." },
    { "Aim Down Sight",  &ButtonMap::ads,          "Assign the button for aiming down sights." },
    { "Lethal Grenade",  &ButtonMap::lethal,       "Assign the button for throwing a lethal grenade." },
    { "Tactical Grenade",&ButtonMap::tactical,     "Assign the button for throwing a tactical grenade." },
    { "Reload / Use",    &ButtonMap::reloadUse,    "Assign the button for reloading or interacting." },
    { "Weapon Switch",   &ButtonMap::weaponSwitch, "Assign the button for switching weapons." },
    { "Jump / Mantle",   &ButtonMap::jump,         "Assign the button for jumping or mantling." },
    { "Crouch / Prone",  &ButtonMap::crouchProne,  "Assign the button for crouching or going prone." },
    { "Sprint",          &ButtonMap::sprint,       "Assign the button for sprinting." },
    { "Melee",           &ButtonMap::melee,        "Assign the button for a melee attack." },
    { "Pause",           &ButtonMap::pause,        "Assign the button for opening the pause menu." },
    { "Scoreboard",      &ButtonMap::scoreboard,   "Assign the button for the scoreboard." },
};
constexpr int kBindsRowCount = sizeof(kBindsRows) / sizeof(kBindsRows[0]);

const char* PhysicalInputShortName(PhysicalInput input)
{
    switch (input) {
        case PhysicalInput::RT: return "RT";
        case PhysicalInput::LT: return "LT";
        case PhysicalInput::RB: return "RB";
        case PhysicalInput::LB: return "LB";
        case PhysicalInput::X:  return "X";
        case PhysicalInput::Y:  return "Y";
        case PhysicalInput::A:  return "A";
        case PhysicalInput::B:  return "B";
        case PhysicalInput::LS: return "LS (Click)";
        case PhysicalInput::RS: return "RS (Click)";
        case PhysicalInput::Start: return "Start";
        case PhysicalInput::Back:  return "Back";
    }
    return "?";
}

// Every assignable physical input, in a stable cycling order (not the enum's own
// declaration order, which groups triggers/bumpers first) -- face buttons first since
// those are the most commonly reassigned in practice, then shoulders/triggers, then
// stick clicks, then Start/Back.
constexpr PhysicalInput kAllPhysicalInputs[] = {
    PhysicalInput::A, PhysicalInput::B, PhysicalInput::X, PhysicalInput::Y,
    PhysicalInput::LB, PhysicalInput::RB, PhysicalInput::LT, PhysicalInput::RT,
    PhysicalInput::LS, PhysicalInput::RS, PhysicalInput::Start, PhysicalInput::Back,
};
constexpr int kAllPhysicalInputCount = sizeof(kAllPhysicalInputs) / sizeof(kAllPhysicalInputs[0]);

void CurrentBindsRowValueString(int row, char* outBuf, size_t outBufSize)
{
    if (!outBuf || outBufSize == 0) return;
    outBuf[0] = '\0';
    if (row < 0 || row >= kBindsRowCount) return;
    strncpy_s(outBuf, outBufSize, PhysicalInputShortName(g_buttonMap.*(kBindsRows[row].field)), _TRUNCATE);
}

void AdjustBindsRow(int row, int direction)
{
    if (row < 0 || row >= kBindsRowCount) return;
    PhysicalInput current = g_buttonMap.*(kBindsRows[row].field);
    int idx = 0;
    for (int i = 0; i < kAllPhysicalInputCount; ++i) {
        if (kAllPhysicalInputs[i] == current) { idx = i; break; }
    }
    idx = (idx + direction + kAllPhysicalInputCount) % kAllPhysicalInputCount;
    g_modConfig.buttonLayout = ButtonLayout::Custom;
    g_modConfig.customButtonMap.*(kBindsRows[row].field) = kAllPhysicalInputs[idx];
    g_buttonMap = g_modConfig.customButtonMap;
    SaveModConfig();
}

int CurrentTabRowCount()
{
    UnifiedTab tab = EffectiveTab();
    if (tab == UnifiedTab::Controller) return kOptRowCount;
    if (tab == UnifiedTab::Binds) return kBindsRowCount;
    return g_tabVanillaRowCount;
}

const char* CurrentTabRowLabel(int row)
{
    UnifiedTab tab = EffectiveTab();
    if (tab == UnifiedTab::Controller) return g_optRows[row].label;
    if (tab == UnifiedTab::Binds) return (row >= 0 && row < kBindsRowCount) ? kBindsRows[row].label : "";
    return kVanillaSettings[g_tabVanillaIndices[row]].displayLabel;
}

// Full-scope expansion (2026-08-06, issue #66) -- real bound-key display for a
// Keybind-kind row, e.g. "W" or "LEFT SHIFT / CAPS LOCK" (this engine reports real
// OR-bound key pairs, matching its own UI's own convention), or "Unbound" if neither
// slot is set. KeynumToDisplayName needs a >=0x80 byte buffer per real_settings.h.
// ---- Custom controller bindings ("Binds" tab, 2026-08-06, issue #66 full-scope
// expansion, explicit direction: "add a controller bindings section for people who
void FormatKeybindDisplayString(const char* command, char* outBuf, size_t outBufSize)
{
    if (!outBuf || outBufSize == 0) return;
    outBuf[0] = '\0';
    int keynums[2] = { -1, -1 };
    GetKeybind(command, 0, keynums);
    if (keynums[0] < 0 && keynums[1] < 0) {
        strncpy_s(outBuf, outBufSize, "Unbound", _TRUNCATE);
        return;
    }
    char name1[128] = {}, name2[128] = {};
    if (keynums[0] >= 0) KeynumToDisplayName(keynums[0], name1, sizeof(name1));
    if (keynums[1] >= 0) KeynumToDisplayName(keynums[1], name2, sizeof(name2));
    if (keynums[0] >= 0 && keynums[1] >= 0) {
        _snprintf_s(outBuf, outBufSize, _TRUNCATE, "%s / %s", name1, name2);
    } else {
        strncpy_s(outBuf, outBufSize, keynums[0] >= 0 ? name1 : name2, _TRUNCATE);
    }
}

void CurrentTabRowValueString(int row, char* outBuf, size_t outBufSize)
{
    UnifiedTab tab = EffectiveTab();
    if (tab == UnifiedTab::Controller) { FormatOptRowValue(g_optRows[row], outBuf, outBufSize); return; }
    if (tab == UnifiedTab::Binds) { CurrentBindsRowValueString(row, outBuf, outBufSize); return; }
    int idx = g_tabVanillaIndices[row];
    const VanillaSettingDef& def = kVanillaSettings[idx];
    // Full-scope expansion (2026-08-06): Keybind rows show the real bound key, not a
    // raw dvar/staged value string. Every other kind now goes through
    // GetStagedOrLiveValueString (not the plain GetVanillaSettingValueString this
    // used to call directly) so a staged-but-not-yet-applied change stays visible
    // instead of silently reverting to the live value every frame -- see task #31.
    if (def.kind == VanillaSettingKind::Keybind) { FormatKeybindDisplayString(def.realName, outBuf, outBufSize); return; }
    GetStagedOrLiveValueString(idx, outBuf, outBufSize);
    // Live-reported (2026-08-06): "i dont like how its all raw numbers" -- a bare
    // "0"/"1" for a bool row reads as raw data, not a real setting, unlike the
    // Controller tab's own rows (FormatOptRowValue already says Enabled/Disabled).
    // Matches that same convention here instead of leaving vanilla bools as digits.
    if (def.kind == VanillaSettingKind::DvarBool) {
        bool on = atoi(outBuf) != 0;
        strncpy_s(outBuf, outBufSize, on ? "Enabled" : "Disabled", _TRUNCATE);
    }
    // Live-reported (2026-08-06): "stuff like AA and texture quality just say numbers
    // thats not user friendly" -- show the real display label (e.g. "2X"/"Extra")
    // instead of the raw float value whenever one's been written for this row.
    if (def.kind == VanillaSettingKind::DvarFloat && def.floatEnumCount > 0 && def.floatEnumLabels) {
        float current = static_cast<float>(atof(outBuf));
        int closest = 0;
        float bestDiff = fabsf(def.floatEnumValues[0] - current);
        for (int i = 1; i < def.floatEnumCount; ++i) {
            float diff = fabsf(def.floatEnumValues[i] - current);
            if (diff < bestDiff) { bestDiff = diff; closest = i; }
        }
        strncpy_s(outBuf, outBufSize, def.floatEnumLabels[closest], _TRUNCATE);
    }
}

bool CurrentTabRowIsBoolToggle(int row)
{
    UnifiedTab tab = EffectiveTab();
    if (tab == UnifiedTab::Controller) return g_optRows[row].kind == OptRowKind::BoolToggle;
    if (tab == UnifiedTab::Binds) return false;
    return kVanillaSettings[g_tabVanillaIndices[row]].kind == VanillaSettingKind::DvarBool;
}

// Live-reported (2026-08-06): "i dont like how its all raw numbers, it should be
// sliders, toggles or just generally polished looking settings." Returns true (with a
// 0..1 fill fraction) for any row a real slider bar makes sense for -- a plain linear
// DvarFloat/FloatValue range, OR a real discrete enum list (float or string), whose
// fraction is the value's INDEX within that list, not its raw numeric value (Anti-
// Aliasing's real values are 1/2/4, so "value 2 of 3 real steps" is the correct
// fraction, not (2-1)/(4-1)). Keybind/plain-DvarString/Bool rows return false -- bools
// get their own toggle-pill visual (CurrentTabRowIsBoolToggle already identifies
// them), and a row with no known range/list at all (Resolution/Display Refresh) has
// nothing meaningful to fill a bar with.
bool TryComputeCurrentTabRowFraction(int row, float& outFraction)
{
    UnifiedTab tab = EffectiveTab();
    if (tab == UnifiedTab::Controller) {
        const OptRow& r = g_optRows[row];
        if (r.kind != OptRowKind::FloatValue) return false;
        if (r.floatMax <= r.floatMin) return false;
        outFraction = (*r.floatPtr - r.floatMin) / (r.floatMax - r.floatMin);
        outFraction = outFraction < 0.0f ? 0.0f : (outFraction > 1.0f ? 1.0f : outFraction);
        return true;
    }
    if (tab == UnifiedTab::Binds) return false;

    const VanillaSettingDef& def = kVanillaSettings[g_tabVanillaIndices[row]];
    char buf[64];
    GetStagedOrLiveValueString(g_tabVanillaIndices[row], buf, sizeof(buf));
    if (def.kind == VanillaSettingKind::DvarFloat && def.floatEnumCount > 0) {
        float current = static_cast<float>(atof(buf));
        int closest = 0;
        float bestDiff = fabsf(def.floatEnumValues[0] - current);
        for (int i = 1; i < def.floatEnumCount; ++i) {
            float diff = fabsf(def.floatEnumValues[i] - current);
            if (diff < bestDiff) { bestDiff = diff; closest = i; }
        }
        outFraction = def.floatEnumCount > 1 ? static_cast<float>(closest) / static_cast<float>(def.floatEnumCount - 1) : 0.0f;
        return true;
    }
    if (def.kind == VanillaSettingKind::DvarFloat) {
        if (def.floatMax <= def.floatMin) return false;
        float current = static_cast<float>(atof(buf));
        outFraction = (current - def.floatMin) / (def.floatMax - def.floatMin);
        outFraction = outFraction < 0.0f ? 0.0f : (outFraction > 1.0f ? 1.0f : outFraction);
        return true;
    }
    if (def.kind == VanillaSettingKind::DvarString && def.stringEnumCount > 0) {
        int closest = 0;
        for (int i = 0; i < def.stringEnumCount; ++i) {
            if (_stricmp(def.stringEnumValues[i], buf) == 0) { closest = i; break; }
        }
        outFraction = def.stringEnumCount > 1 ? static_cast<float>(closest) / static_cast<float>(def.stringEnumCount - 1) : 0.0f;
        return true;
    }
    return false; // Keybind, plain DvarString with no known list, or DvarBool (its own toggle pill instead)
}

// Small horizontal slider/progress bar (2026-08-06, same live feedback as
// TryComputeCurrentTabRowFraction above) -- a dim background track plus a bright
// filled portion proportional to `fraction` (0..1), vertically centered on `centerY`.
// Reuses g_optWhiteTexture, same as every other flat-color quad in this file.
void DrawValueSliderBar(void* device, float x, float centerY, float width, float fraction, float scaleX, float scaleY)
{
    constexpr float kBarHeight = 8.0f;
    float y = centerY - kBarHeight * 0.5f;
    DrawGenericTexturedQuad(device, g_optWhiteTexture, x * scaleX, y * scaleY, width * scaleX, kBarHeight * scaleY, 0x30FFFFFFu);
    float fillW = width * (fraction < 0.0f ? 0.0f : (fraction > 1.0f ? 1.0f : fraction));
    if (fillW > 1.0f) {
        DrawGenericTexturedQuad(device, g_optWhiteTexture, x * scaleX, y * scaleY, fillW * scaleX, kBarHeight * scaleY, 0xFFFFFFFFu);
    }
}

// Small toggle-switch pill (2026-08-06, same live feedback) -- a rounded-look bar
// (drawn as a plain rect, no actual rounding primitive in this file) with a bright
// knob positioned left (off) or right (on), instead of relying on ENABLED/DISABLED
// text alone to communicate state at a glance.
void DrawToggleSwitch(void* device, float x, float centerY, bool on, float scaleX, float scaleY)
{
    constexpr float kTrackW = 52.0f, kTrackH = 22.0f, kKnobSize = 18.0f, kKnobPad = 2.0f;
    float y = centerY - kTrackH * 0.5f;
    DrawGenericTexturedQuad(device, g_optWhiteTexture, x * scaleX, y * scaleY, kTrackW * scaleX, kTrackH * scaleY,
                               on ? 0x8000FF80u : 0x40FFFFFFu);
    float knobX = on ? (x + kTrackW - kKnobSize - kKnobPad) : (x + kKnobPad);
    DrawGenericTexturedQuad(device, g_optWhiteTexture, knobX * scaleX, (centerY - kKnobSize * 0.5f) * scaleY,
                               kKnobSize * scaleX, kKnobSize * scaleY, 0xFFFFFFFFu);
}

// Full-scope expansion (2026-08-06): true for a real Keybind-kind row on a vanilla
// tab -- CustomOptionsMenu_TickInput uses this to route Select into rebind-capture
// mode (task #29) instead of the normal Left/Right/A handling.
bool CurrentTabRowIsKeybind(int row)
{
    UnifiedTab tab = EffectiveTab();
    if (tab == UnifiedTab::Controller || tab == UnifiedTab::Binds) return false;
    return kVanillaSettings[g_tabVanillaIndices[row]].kind == VanillaSettingKind::Keybind;
}

// Real-console-style one-line description for the currently focused row (2026-08-05
// restyle) -- drawn near the bottom of the settings panel, matching the real screen's
// own "Adjust your stick layout." convention. May be empty for rows this project
// hasn't written one for yet (VanillaSettingDef's own default-member-initializer
// leaves most non-phase-1 rows empty rather than guessed) -- caller skips drawing
// the line entirely when empty.
const char* CurrentTabRowDescription(int row)
{
    UnifiedTab tab = EffectiveTab();
    if (tab == UnifiedTab::Controller) return g_optRows[row].description;
    if (tab == UnifiedTab::Binds) return (row >= 0 && row < kBindsRowCount) ? kBindsRows[row].description : "";
    return kVanillaSettings[g_tabVanillaIndices[row]].description;
}

bool CurrentTabRowIsStickLayout(int row)
{
    // Must use EffectiveTab(), not kTabOrder[g_currentTabIndex] directly: while the
    // Custom Binds drill-down is open, g_currentTabIndex still points at Controller
    // (only g_optBindsDrilldownOpen changed), but `row` is now a Binds-list index
    // (0..kBindsRowCount-1) -- indexing g_optRows (only kOptRowCount==7 entries) with
    // that would read out of bounds. EffectiveTab() correctly returns Binds here.
    return EffectiveTab() == UnifiedTab::Controller && g_optRows[row].kind == OptRowKind::StickLayoutEnum;
}

bool CurrentTabRowIsButtonLayout(int row)
{
    return EffectiveTab() == UnifiedTab::Controller && g_optRows[row].kind == OptRowKind::ButtonLayoutEnum;
}

bool CurrentTabRowIsCustomBindsEntry(int row)
{
    return EffectiveTab() == UnifiedTab::Controller && g_optRows[row].kind == OptRowKind::CustomBindsEntry;
}

// Writes a new value for a vanilla setting, respecting VanillaSettingDef::staged --
// staged settings (Video/Audio/AdvancedVideo restart-required dvars) hold the value
// PENDING via SetStagedSettingPending instead of touching the real dvar immediately;
// task #31's own "Apply Settings?" flow commits or discards it later. Non-staged
// settings still write straight through, unchanged from before.
void WriteVanillaSettingValue(int settingIndex, const VanillaSettingDef& def, const char* value)
{
    if (def.staged) SetStagedSettingPending(settingIndex, value);
    else SetVanillaSettingFromString(def, value);
}

// direction: -1 (Left) or +1 (Right). Bool rows toggle regardless of direction.
void AdjustCurrentTabRow(int row, int direction)
{
    UnifiedTab tab = EffectiveTab();
    if (tab == UnifiedTab::Controller) { AdjustOptRow(row, direction); return; }
    if (tab == UnifiedTab::Binds) { AdjustBindsRow(row, direction); return; }

    int idx = g_tabVanillaIndices[row];
    const VanillaSettingDef& def = kVanillaSettings[idx];
    char buf[64];
    GetStagedOrLiveValueString(idx, buf, sizeof(buf));

    if (def.kind == VanillaSettingKind::DvarFloat && def.floatEnumCount > 0) {
        // Full-scope expansion (2026-08-06): real discrete, non-linear value list
        // (e.g. Anti-Aliasing's real values are 1/2/4) -- cycle through it instead of
        // a linear step, which would produce invalid intermediate values. Finds the
        // CLOSEST listed value to the current one (robust even if the current value
        // is somehow off-list) rather than requiring an exact match.
        float current = static_cast<float>(atof(buf));
        int closest = 0;
        float bestDiff = fabsf(def.floatEnumValues[0] - current);
        for (int i = 1; i < def.floatEnumCount; ++i) {
            float diff = fabsf(def.floatEnumValues[i] - current);
            if (diff < bestDiff) { bestDiff = diff; closest = i; }
        }
        int next = (closest + direction + def.floatEnumCount) % def.floatEnumCount;
        char newBuf[64];
        sprintf_s(newBuf, "%g", def.floatEnumValues[next]);
        WriteVanillaSettingValue(idx, def, newBuf);
    } else if (def.kind == VanillaSettingKind::DvarFloat) {
        float v = static_cast<float>(atof(buf)) + static_cast<float>(direction) * def.floatStep;
        if (v < def.floatMin) v = def.floatMin;
        if (v > def.floatMax) v = def.floatMax;
        char newBuf[64];
        sprintf_s(newBuf, "%g", v);
        WriteVanillaSettingValue(idx, def, newBuf);
    } else if (def.kind == VanillaSettingKind::DvarBool) {
        bool current = atoi(buf) != 0;
        WriteVanillaSettingValue(idx, def, current ? "0" : "1");
    } else if (def.kind == VanillaSettingKind::DvarString && def.stringEnumCount > 0) {
        // Real, confirmed value list (e.g. Output Config's real values are "Windows
        // default"/"Mono"/"Stereo"/"4 speakers"/"5.1 speakers", not the localized
        // display labels) -- cycle through it the same way as the float-enum case.
        int closest = 0;
        for (int i = 0; i < def.stringEnumCount; ++i) {
            if (_stricmp(def.stringEnumValues[i], buf) == 0) { closest = i; break; }
        }
        int next = (closest + direction + def.stringEnumCount) % def.stringEnumCount;
        WriteVanillaSettingValue(idx, def, def.stringEnumValues[next]);
    }
    // Plain DvarString rows with no confirmed value list (Resolution/DisplayRefresh --
    // both use a real dvarEnumList populated at runtime from the display's own
    // supported modes, not a static set this file can safely enumerate) are
    // deliberately left read-only here -- see VanillaSettingDef's own comment.
    // Keybind rows don't respond to Left/Right at all -- rebinding is Select-driven
    // capture mode (task #29, CustomOptionsMenu_TickInput), not a cyclable value.
}

// FIXED 2026-08-04 (round 2 live feedback: "way too horizontally squished"): this
// drew the quad at only measuredWidth+12 screen pixels wide while sampling the FULL
// texture (default u0=0/u1=1, the whole kTextureWidth=512 canvas) -- since real
// rendered text only occupies a small leading slice of that 512px canvas, stretching
// the WHOLE thing into a narrow quad crushed every glyph horizontally by roughly
// (drawWidth / 512). DrawOneGameplayHintSlot/DrawOneMenuHintSlot (proven working
// since 2026-07-31) never had this bug because they always crop the UV range to the
// real rendered-text slice instead of defaulting to the full texture -- this now
// does the same: samples only [8, 8+drawWidthPx) of the 512px canvas (8 = the fixed
// left margin RenderMaskLuminance always draws with) so 1 texel of real glyph maps to
// 1 texel of screen space, same as everywhere else in this file.
void DrawOptLeftAlignedText(void* device, TextTexCache& cache, const char* text, float x, float yCenter,
                             int fontHeightPx, DWORD color, float scaleX, float scaleY)
{
    if (!EnsureLeftAlignedTextTexture(device, cache.texture, cache.renderedFor, sizeof(cache.renderedFor),
                                        text, cache.lastFontHeightPx, fontHeightPx)) return;
    int measuredWidth = MeasureTextWidthPx(text, g_modConfig.overlayFontItalic, fontHeightPx);
    if (measuredWidth <= 0) return;
    constexpr int kTextRenderLeftMarginPx = kTextRenderMarginPx; // matches RenderMaskLuminance's own left inset
    int drawWidthPx = measuredWidth + 12; // small trailing margin, same rationale
                                            // as the hint renderer's own kHintTextWidthMarginPx
    float u0 = static_cast<float>(kTextRenderLeftMarginPx) / static_cast<float>(kTextureWidth);
    float u1 = static_cast<float>(kTextRenderLeftMarginPx + drawWidthPx) / static_cast<float>(kTextureWidth);
    float top = yCenter - static_cast<float>(kTextureHeight) * 0.5f;
    DrawGenericTexturedQuad(device, cache.texture, x * scaleX, top * scaleY,
                              static_cast<float>(drawWidthPx) * scaleX, static_cast<float>(kTextureHeight) * scaleY,
                              color, u0, 0.0f, u1, 1.0f, /*premultipliedAlpha=*/false, /*isTextOrGlyph=*/true);
}

// Right-aligns `text` so it ENDS at rightEdgeX -- matching the real native vertical
// lists in this menu (OPTIONS_LIST included), which right-align every row to a shared
// column rather than left-aligning (see analog_input_hooks.cpp's own "KEY FINDING"
// comment on itemX=605). Pass 1 of this feature left-aligned the extra row STARTING
// at that same column, which put its text nowhere near where the real list's text
// actually sits -- a real, visible reason it read as un-native. Reuses
// DrawOptLeftAlignedText/MeasureTextWidthPx rather than a separate DT_RIGHT texture
// path -- text is still rendered left-aligned into its texture, just anchored in
// screen space by its own measured width.
void DrawOptRightAlignedText(void* device, TextTexCache& cache, const char* text, float rightEdgeX, float yCenter,
                               int fontHeightPx, DWORD color, float scaleX, float scaleY)
{
    int measuredWidth = MeasureTextWidthPx(text, g_modConfig.overlayFontItalic, fontHeightPx);
    float leftX = rightEdgeX - static_cast<float>(measuredWidth);
    DrawOptLeftAlignedText(device, cache, text, leftX, yCenter, fontHeightPx, color, scaleX, scaleY);
}

// ---- Stick/Button Layout drill-down controller diagram (2026-08-05 restyle) -------
//
// Real console reference screenshots (project owner-supplied) show Stick Layout and
// Button Layout as their own sub-screens: a vertical option list on the left, and a
// live controller render on the right with labeled leader lines that update per the
// highlighted preset. **2026-08-05, upgraded from a procedural circle/rect schematic
// to real controller-body reference photos** (project owner supplied one real,
// alpha-corrected product photo per supported GlyphStyle: Xbox 360, Xbox Modern,
// PlayStation -- `assets/controller_diagrams/`, embedded the same RCDATA way as the
// button glyphs). Leader lines are still pure axis-aligned elbow connectors (this
// renderer has no rotated-quad support), a deliberate simplification of the
// reference's diagonal lines. The label DATA is real, not approximated:
// GetStickLayoutAxisSources wraps this project's own live RouteStickAxes routing,
// and ResolveButtonMap is the same real function InjectControllerButtons itself
// resolves against -- both read directly rather than hand-duplicated, so this can
// never drift out of sync with actual gameplay behavior.
//
// Anchor positions are per-image FRACTIONS (0..1) of that image's own width/height,
// not absolute screen coordinates -- necessary since the three real photos have
// different aspect ratios and button layouts (PS4's DualShock puts both sticks in
// the lower half with D-pad/face-buttons above, unlike the Xbox family's
// upper-left-stick layout). Face-button fractions were derived by literally
// colorsampling each image for its real button colors (Xbox 360/Modern's solid-fill
// Y/X/B/A) or estimated visually where color-sampling wasn't reliable (PS4's thin
// line-art icons, and every controller's sticks/D-pad/shoulders, which are all the
// same dark tone as the body) -- flagged here as a first-pass estimate needing
// live/screenshot calibration, same standing convention as every other on-screen
// position in this feature's history.
struct ControllerDiagramLayout {
    const char* imageAssetName;
    float aspect; // image width / height -- used to size the drawn quad without distortion
    float lsX, lsY, rsX, rsY, dpadX, dpadY;
    float aX, aY, bX, bY, xX, xY, yX, yY;
    float lbX, lbY, rbX, rbY, ltX, ltY, rtX, rtY;
};

// 2026-08-05 follow-up (live-reported: "the tags are still way misaligned, you need
// to compare with ref images as they deffo dont line up properly") -- re-verified
// every anchor against the real photos directly, not by eye: a small PowerShell/
// System.Drawing script drew a crosshair+label at each fraction's real pixel
// position ON A COPY of each PNG, viewed the result, and iterated. This caught a
// real, severe bug the original visual estimate missed entirely: LB/RB/LT/RT on all
// three images were floating in blank space well above the controller body, nowhere
// near the actual shoulder-button bumps (the original estimate treated "near the top
// corners of the CANVAS" as "near the shoulder buttons," which isn't true once the
// canvas has real letterboxing/padding around the controller). Face buttons/sticks/
// D-pad were already accurate on the two Xbox images (confirmed, not just assumed,
// by this same crosshair check) -- only PS4's sticks/D-pad/face buttons needed
// re-calibrating too, since Xbox's original visual estimate for those doesn't
// transfer (different photo, different padding/crop). All values below are the
// crosshair-CONFIRMED positions, not the original guesses.
// Xbox 360 (600x415 source photo). LB/RB/LT/RT re-calibrated 2026-08-05 via the new
// harness drag-and-export editor (tools/ui_harness/exported_diagram_layout.txt) --
// the first anchors in this feature's whole history actually placed by looking at
// the real rendered image and dragging, not reasoned about from a screenshot/script
// after the fact. LS/RS/D-pad/A/B/X/Y also nudged slightly the same session (the
// user dragged all 11, not just the ones previously flagged as wrong).
constexpr ControllerDiagramLayout kDiagLayoutXbox360 = {
    "controller_body_xbox360", 600.0f / 415.0f,
    0.202f, 0.272f,  0.651f, 0.529f,  0.349f, 0.529f,
    0.796f, 0.376f,  0.876f, 0.241f,  0.718f, 0.284f,  0.802f, 0.154f,
    0.151f, 0.047f,  0.865f, 0.059f,  0.222f, 0.000f,  0.747f, 0.000f,
};
// Xbox Series/Modern (620x620 source photo).
constexpr ControllerDiagramLayout kDiagLayoutXboxModern = {
    "controller_body_xboxmodern", 1.0f,
    0.242f, 0.355f,  0.629f, 0.532f,  0.315f, 0.532f,
    0.740f, 0.423f,  0.803f, 0.361f,  0.676f, 0.360f,  0.739f, 0.290f,
    0.22f, 0.19f,    0.78f, 0.19f,    0.22f, 0.15f,    0.78f, 0.15f,
};
// DualShock 4 / PS4 (447x447 source photo) -- structurally different layout from the
// Xbox family (both sticks sit in the LOWER half; D-pad and face buttons are upper).
// Field names stay generic (aX/bX/xX/yX etc, matching PhysicalInput's own naming) but
// hold each REAL PlayStation button's position at the same diamond direction as its
// Xbox counterpart (x=Square/west, y=Triangle/north, b=Circle/east, a=Cross/south --
// Sony's diamond is rotationally identical to Xbox's, just different symbols/colors).
// No separate L2/R2 vs L1/R1 could be distinguished in this front-on photo -- LT/RT
// reuse LB/RB's own position.
constexpr ControllerDiagramLayout kDiagLayoutPS4 = {
    "controller_body_ps4", 1.0f,
    0.28f, 0.55f,    0.66f, 0.55f,    0.17f, 0.33f,
    0.77f, 0.44f,    0.84f, 0.37f,    0.68f, 0.34f,    0.76f, 0.28f,
    0.20f, 0.18f,    0.80f, 0.18f,    0.20f, 0.18f,    0.80f, 0.18f,
};

// Mutable per-style working copies (2026-08-05, harness anchor editor) -- seeded
// from the shipped constexpr defaults above, live-edited by DiagramEditor_* while
// edit mode is on. Kept SEPARATE from the constexpr originals (never written back
// automatically) so toggling edit mode in the harness can never silently change
// what actually ships -- only an explicit DiagramEditor_ExportCurrentLayout() call
// produces something meant to be pasted back into source.
ControllerDiagramLayout g_diagLayoutLive[3] = { kDiagLayoutXbox360, kDiagLayoutXboxModern, kDiagLayoutPS4 };

int DiagLayoutIndexForStyle(GlyphStyle style)
{
    switch (style) {
        case GlyphStyle::XboxModern:  return 1;
        case GlyphStyle::PlayStation: return 2;
        default:                      return 0;
    }
}

ControllerDiagramLayout& GetDiagLayout(GlyphStyle style)
{
    return g_diagLayoutLive[DiagLayoutIndexForStyle(style)];
}

// One entry per real named anchor in ControllerDiagramLayout, in the same order the
// struct's own fields/constexpr initializers list them -- shared by the edit-mode
// handle drawer and the export formatter so neither can drift from the other.
struct DiagAnchorFieldRef { float* x; float* y; const char* label; };

int BuildDiagAnchorFieldRefs(ControllerDiagramLayout& layout, DiagAnchorFieldRef* out)
{
    int n = 0;
    out[n++] = { &layout.lsX, &layout.lsY, "LS" };
    out[n++] = { &layout.rsX, &layout.rsY, "RS" };
    out[n++] = { &layout.dpadX, &layout.dpadY, "DPAD" };
    out[n++] = { &layout.aX, &layout.aY, "A" };
    out[n++] = { &layout.bX, &layout.bY, "B" };
    out[n++] = { &layout.xX, &layout.xY, "X" };
    out[n++] = { &layout.yX, &layout.yY, "Y" };
    out[n++] = { &layout.lbX, &layout.lbY, "LB" };
    out[n++] = { &layout.rbX, &layout.rbY, "RB" };
    out[n++] = { &layout.ltX, &layout.ltY, "LT" };
    out[n++] = { &layout.rtX, &layout.rtY, "RT" };
    return n;
}

// ---- Harness-only anchor editor (2026-08-05) --------------------------------------
//
// See overlay_hud.h's own comment on DiagramEditor_ToggleEditMode -- never called
// from the real game, only from tools/ui_harness. Drag state is a single global
// (which anchor index, if any, is currently being dragged) since only one mouse
// can ever be dragging one handle at a time.
bool g_diagramEditModeActive = false;
int g_diagramDraggingIndex = -1;

// Draws a large, high-contrast draggable handle at each of the current layout's 11
// anchors and handles mouse drag -- called once per frame from both diagram draw
// functions (LS/RS/etc. positions are identical between the Stick and Button Layout
// screens for a given GlyphStyle, so calibrating from either screen edits the same
// shared g_diagLayoutLive entry). Reuses this screen's own already-proven mouse
// primitives (IsLeftMouseButtonHeld/GetLastMouseMoveClientPos), same as every other
// click-handling code in this file.
void DrawAndEditDiagramAnchors(void* device, ControllerDiagramLayout& layout, float imgX, float imgY,
                                 float imgW, float imgH, float scaleX, float scaleY)
{
    if (!EnsureWhiteTexture(device)) return;

    static bool s_lastLeftMouseHeld = false;
    bool leftMouseHeld = IsLeftMouseButtonHeld();
    bool leftClickEdge = leftMouseHeld && !s_lastLeftMouseHeld;
    s_lastLeftMouseHeld = leftMouseHeld;
    int mouseX = 0, mouseY = 0;
    bool haveMouse = GetLastMouseMoveClientPos(mouseX, mouseY);

    DiagAnchorFieldRef refs[16];
    int count = BuildDiagAnchorFieldRefs(layout, refs);

    constexpr float kHandleRadius = 16.0f;
    constexpr float kHandleHitRadius = 22.0f; // slightly larger than the drawn radius -- easier to grab

    if (!leftMouseHeld) g_diagramDraggingIndex = -1;

    if (haveMouse && leftClickEdge && g_diagramDraggingIndex < 0) {
        for (int i = 0; i < count; ++i) {
            float hx = (imgX + *refs[i].x * imgW) * scaleX;
            float hy = (imgY + *refs[i].y * imgH) * scaleY;
            float dx = static_cast<float>(mouseX) - hx, dy = static_cast<float>(mouseY) - hy;
            if (dx * dx + dy * dy <= kHandleHitRadius * kHandleHitRadius * scaleX * scaleY) {
                g_diagramDraggingIndex = i;
                break;
            }
        }
    }

    if (g_diagramDraggingIndex >= 0 && haveMouse) {
        float fracX = (static_cast<float>(mouseX) / scaleX - imgX) / imgW;
        float fracY = (static_cast<float>(mouseY) / scaleY - imgY) / imgH;
        if (fracX < 0.0f) fracX = 0.0f; if (fracX > 1.0f) fracX = 1.0f;
        if (fracY < 0.0f) fracY = 0.0f; if (fracY > 1.0f) fracY = 1.0f;
        *refs[g_diagramDraggingIndex].x = fracX;
        *refs[g_diagramDraggingIndex].y = fracY;
    }

    for (int i = 0; i < count; ++i) {
        float hx = imgX + *refs[i].x * imgW, hy = imgY + *refs[i].y * imgH;
        bool isDragging = (i == g_diagramDraggingIndex);
        DWORD color = isDragging ? 0xFF00FF00u : 0xFFFFA000u;
        DrawGenericTexturedQuad(device, g_optWhiteTexture, (hx - kHandleRadius) * scaleX, (hy - kHandleRadius) * scaleY,
                                  kHandleRadius * 2.0f * scaleX, kHandleRadius * 2.0f * scaleY, 0x90000000u | (color & 0x00FFFFFFu));
        DrawOptLeftAlignedText(device, g_diagEditHandleLabelCache[i], refs[i].label, hx + kHandleRadius + 4.0f, hy, 18, color, scaleX, scaleY);
    }
}

// ---- Per-label position editing (2026-08-05 follow-up: "now give me the ability to
// move the sprites and text on both the stick layout and button layout pages
// individually") ---------------------------------------------------------------
//
// The sprite-anchor editor above moves where each button/stick sits on the real
// controller PHOTO -- shared by both pages, since they draw the same image. This is
// a SEPARATE, independent override on top of that: where each label's own TEXT+icon
// block is drawn, per page, per style. Slots are keyed by the ACTION/role itself
// (e.g. "the label attached to LS's vertical-axis row," or "the FIRE action's own
// label"), not by on-screen stacking order -- both pages' stacking/side assignment
// can change per previewed preset (which physical stick handles Look, which side an
// action lands on under Lefty, etc.), but which STICK or which ACTION a given slot
// represents never does, so overrides stay attached to the right thing regardless
// of what preset is currently being previewed.
//
// Stick page: 6 slots, index = (isRightSide ? 3 : 0) + row (0=top, 1=mid, 2=bottom) --
// matches DrawOneStickLabels' own cacheIdx allocation order.
// Button page: 11 slots, index = kButtonMapLabels' own array index (0..9), or 10 for
// the single static D-pad/"KILLSTREAKS" label.
//
// Inactive (the default -- nothing dragged yet) means "use the existing computed
// position" (the anchor-relative offset for stick labels, the stacking algorithm for
// button labels) -- unchanged fallback behavior, same "mutable live copy, shipped
// defaults untouched until an explicit export" model as the sprite anchors.
struct LabelOverride { float x = 0.0f, y = 0.0f; bool active = false; };

// Xbox 360 Stick Layout page label positions, baked in from the first real harness
// drag session (2026-08-05) -- design-space ABSOLUTE (x,y), tied to the diagram
// box's current fixed position/size (kDiagBoxX/Y/kDiagBoxMaxW/H, declared further
// below in this same file) --
// unlike the sprite anchors (stored as fractions of the image rect, so they're
// independent of where the box sits on screen), these will need recalibrating via
// the same harness editor if the box's own position/size ever changes. Xbox Modern
// and PS4 have no drag data yet -- both stay all-inactive (computed default).
constexpr LabelOverride kStickLabelDefaultsXbox360[6] = {
    { 1019.0f, 364.4f, true }, // LS top (Move Forward/Look Up)
    { 966.0f,  438.7f, true }, // LS mid (Strafe/Rotate)
    { 1020.0f, 503.9f, true }, // LS bottom (Move Back/Look Down)
    { 1556.0f, 448.9f, true }, // RS top (Move Forward/Look Up)
    { 1589.0f, 529.3f, true }, // RS mid (Strafe/Rotate)
    { 1557.0f, 602.6f, true }, // RS bottom (Move Back/Look Down)
};

LabelOverride g_stickLabelOverride[3][6] = {
    { kStickLabelDefaultsXbox360[0], kStickLabelDefaultsXbox360[1], kStickLabelDefaultsXbox360[2],
      kStickLabelDefaultsXbox360[3], kStickLabelDefaultsXbox360[4], kStickLabelDefaultsXbox360[5] },
    {}, // XboxModern -- no drag data yet
    {}, // PS4 -- no drag data yet
};

// Xbox 360 Button Layout page label positions, from the second harness drag session
// (2026-08-05) -- only the 6 slots actually dragged are listed here; the rest stay
// inactive (default-constructed, i.e. {0,0,false}) so they keep using the computed
// per-side stacking algorithm (DrawStackedDiagLabels) until dragged too. Same
// design-space-ABSOLUTE caveat as kStickLabelDefaultsXbox360 above.
constexpr LabelOverride kButtonLabelDefaultsXbox360[11] = {
    {}, {}, {}, {}, // 0=FIRE, 1=AIM DOWN SIGHT, 2=THROW FRAG, 3=THROW TACTICAL -- not dragged yet
    { 1580.0f, 464.2f, true }, // 4: USE/RELOAD
    { 1619.0f, 331.8f, true }, // 5: SWITCH WEAPON
    { 1543.0f, 518.1f, true }, // 6: JUMP
    { 1579.0f, 416.3f, true }, // 7: CROUCH/PRONE
    {},                        // 8: SPRINT/BREATH -- not dragged yet
    { 1471.0f, 572.1f, true }, // 9: MELEE/ZOOM
    { 1105.0f, 567.0f, true }, // 10: KILLSTREAKS (D-pad)
};

LabelOverride g_buttonLabelOverride[3][11] = {
    { kButtonLabelDefaultsXbox360[0], kButtonLabelDefaultsXbox360[1], kButtonLabelDefaultsXbox360[2],
      kButtonLabelDefaultsXbox360[3], kButtonLabelDefaultsXbox360[4], kButtonLabelDefaultsXbox360[5],
      kButtonLabelDefaultsXbox360[6], kButtonLabelDefaultsXbox360[7], kButtonLabelDefaultsXbox360[8],
      kButtonLabelDefaultsXbox360[9], kButtonLabelDefaultsXbox360[10] },
    {}, // XboxModern -- no drag data yet
    {}, // PS4 -- no drag data yet
};

// A label's CURRENT drawn position (post-override) plus a pointer back to its own
// override slot, so dragging can activate/update it directly. Built fresh each
// frame by whichever page is currently open -- cheap, small, no need to persist.
struct LabelHandleRef { float x, y; LabelOverride* override; };

int g_diagramDraggingLabelIndex = -1;

// Same drag-a-small-handle interaction as DrawAndEditDiagramAnchors, operating on
// label positions instead of sprite anchors -- a separate, independent drag target
// (its own index, not unified with the anchor editor's) since the two live in
// visually distinct screen regions in practice; a click can't meaningfully hit both
// at once. Called once per page, after that page's labels have already been drawn
// (so these handles render on top, at each label's real current position).
void DrawAndEditLabelHandles(void* device, LabelHandleRef* handles, int count, float scaleX, float scaleY)
{
    if (!EnsureWhiteTexture(device)) return;

    static bool s_lastLeftMouseHeld = false;
    bool leftMouseHeld = IsLeftMouseButtonHeld();
    bool leftClickEdge = leftMouseHeld && !s_lastLeftMouseHeld;
    s_lastLeftMouseHeld = leftMouseHeld;
    int mouseX = 0, mouseY = 0;
    bool haveMouse = GetLastMouseMoveClientPos(mouseX, mouseY);

    constexpr float kHandleRadius = 10.0f;
    constexpr float kHandleHitRadius = 16.0f;

    if (!leftMouseHeld) g_diagramDraggingLabelIndex = -1;

    if (haveMouse && leftClickEdge && g_diagramDraggingLabelIndex < 0) {
        for (int i = 0; i < count; ++i) {
            float hx = handles[i].x * scaleX, hy = handles[i].y * scaleY;
            float dx = static_cast<float>(mouseX) - hx, dy = static_cast<float>(mouseY) - hy;
            if (dx * dx + dy * dy <= kHandleHitRadius * kHandleHitRadius * scaleX * scaleY) {
                g_diagramDraggingLabelIndex = i;
                break;
            }
        }
    }

    if (g_diagramDraggingLabelIndex >= 0 && haveMouse && g_diagramDraggingLabelIndex < count) {
        LabelHandleRef& h = handles[g_diagramDraggingLabelIndex];
        h.override->active = true;
        h.override->x = static_cast<float>(mouseX) / scaleX;
        h.override->y = static_cast<float>(mouseY) / scaleY;
        h.x = h.override->x;
        h.y = h.override->y;
    }

    for (int i = 0; i < count; ++i) {
        bool isDragging = (i == g_diagramDraggingLabelIndex);
        DWORD color = isDragging ? 0xFF00FFFFu : 0xFFFF00FFu;
        DrawGenericTexturedQuad(device, g_optWhiteTexture, (handles[i].x - kHandleRadius) * scaleX, (handles[i].y - kHandleRadius) * scaleY,
                                  kHandleRadius * 2.0f * scaleX, kHandleRadius * 2.0f * scaleY, 0x90000000u | (color & 0x00FFFFFFu));
    }
}

// Pure axis-aligned elbow leader line (horizontal segment at anchorY out to midX,
// then vertical segment from anchorY to labelY) -- this renderer has no rotated-quad
// support, so this is a deliberate simplification of the reference's diagonal lines.
void DrawDiagLeader(void* device, float anchorX, float anchorY, float midX, float labelY, float scaleX, float scaleY)
{
    constexpr float kThickness = 2.0f;
    constexpr DWORD kLineColor = 0x60FFFFFFu;
    float x0 = anchorX < midX ? anchorX : midX;
    float x1 = anchorX < midX ? midX : anchorX;
    DrawGenericTexturedQuad(device, g_optWhiteTexture, x0 * scaleX, (anchorY - kThickness * 0.5f) * scaleY,
                              (x1 - x0) * scaleX, kThickness * scaleY, kLineColor);
    float y0 = anchorY < labelY ? anchorY : labelY;
    float y1 = anchorY < labelY ? labelY : anchorY;
    DrawGenericTexturedQuad(device, g_optWhiteTexture, (midX - kThickness * 0.5f) * scaleX, y0 * scaleY,
                              kThickness * scaleX, (y1 - y0) * scaleY, kLineColor);
}

// 2026-08-05 follow-up (live-reported: "needs a bit of text fixing so it all fits on
// screen also on the text you should show the correlating glyph to make it super
// clear"). Draws up to TWO real controller-glyph icons (icon2 for the bidirectional
// Strafe/Rotate stick labels, which cover both a left- and a right-glyph; nullptr for
// every other label, which only needs one) between the leader line's elbow and the
// text -- showing the actual real button/stick-direction icon next to its label,
// same "no placeholder, always the real asset" standard as everywhere else in this
// file. This is also directly reusable groundwork for the future keybind-rebind UI
// (issue #66's still-pending Movement/Actions tabs) -- "action label + real bound
// glyph, side by side" is exactly what a rebind row needs to show too.
// minIconAreaWidth (2026-08-05, live-reported: "stick tags have misaligned") lets a
// GROUP of calls (the Stick Layout diagram's 3 rows per stick, which mix 1-icon
// Move/Look rows with a 2-icon Strafe/Rotate row) share the same text column instead
// of each row computing its own icon width independently -- without this, the row
// with 2 icons pushed its own text noticeably further from the leader line than the
// two 1-icon rows, so the three rows' text didn't line up. Icons still draw at their
// own real width, hugging the text (right-aligned within the reserved area on the
// text-on-right side, left-aligned on the text-on-left side) -- only the TEXT
// column position is forced consistent across the group. Defaults to 0 (pure
// auto-width, each call independent) for every other caller, which never reported
// this problem (the Button Layout diagram's rows are never grouped as directly
// comparable to each other the way one stick's 3 rows are).
void DrawDiagLabel(void* device, int cacheIndex, const char* text, const char* iconAssetName, const char* iconAssetName2,
                     float anchorX, float anchorY, float midX, float labelY, bool textOnRight, float scaleX, float scaleY,
                     float minIconAreaWidth = 0.0f)
{
    if (cacheIndex < 0 || cacheIndex >= 16) return;
    DrawDiagLeader(device, anchorX, anchorY, midX, labelY, scaleX, scaleY);
    // Bumped 2026-08-05 (live feedback: "text should be larger and more vertically
    // spaced out") -- 20px/22px read too small/cramped once actually laid out.
    constexpr int kLabelFontHeightPx = 26;
    constexpr DWORD kLabelColor = 0xFFE0E0E0u;
    constexpr float kIconSize = 28.0f;
    constexpr float kIconGapPx = 5.0f;
    constexpr float kIconTextGapPx = 10.0f;

    // Icon texture lookup is cached (GetOrLoadGlyphIconTexture), so measuring here and
    // drawing separately below costs nothing extra after the first frame.
    auto measureIcon = [&](const char* assetName) -> float {
        if (!assetName || !assetName[0]) return 0.0f;
        void* tex = nullptr; int texW = 0, texH = 0;
        if (!GetOrLoadGlyphIconTexture(device, assetName, tex, texW, texH) || texH <= 0) return 0.0f;
        return kIconSize * (static_cast<float>(texW) / static_cast<float>(texH));
    };
    auto drawIconAt = [&](const char* assetName, float x, float w) {
        if (w <= 0.0f) return;
        void* tex = nullptr; int texW = 0, texH = 0;
        if (!GetOrLoadGlyphIconTexture(device, assetName, tex, texW, texH)) return;
        DrawGenericTexturedQuad(device, tex, x * scaleX, (labelY - kIconSize * 0.5f) * scaleY, w * scaleX, kIconSize * scaleY,
                                  0xFFFFFFFF, 0.0f, 0.0f, 1.0f, 1.0f, /*premultipliedAlpha=*/true, /*isTextOrGlyph=*/true);
    };

    float w1 = measureIcon(iconAssetName), w2 = measureIcon(iconAssetName2);
    float iconsActualWidth = w1 + (w2 > 0.0f ? kIconGapPx + w2 : 0.0f);
    float iconAreaWidth = iconsActualWidth > minIconAreaWidth ? iconsActualWidth : minIconAreaWidth;
    float extra = iconAreaWidth > 0.0f ? iconAreaWidth + kIconTextGapPx : 0.0f;

    if (textOnRight) {
        float textX = midX + 12.0f + extra;
        float iconsStartX = textX - kIconTextGapPx - iconsActualWidth; // hug the text
        drawIconAt(iconAssetName, iconsStartX, w1);
        drawIconAt(iconAssetName2, iconsStartX + w1 + kIconGapPx, w2);
        DrawOptLeftAlignedText(device, g_diagLabelCache[cacheIndex], text, textX, labelY, kLabelFontHeightPx, kLabelColor, scaleX, scaleY);
    } else {
        float textRight = midX - 12.0f - extra;
        float iconsStartX = textRight + kIconTextGapPx; // hug the text
        drawIconAt(iconAssetName, iconsStartX, w1);
        drawIconAt(iconAssetName2, iconsStartX + w1 + kIconGapPx, w2);
        DrawOptRightAlignedText(device, g_diagLabelCache[cacheIndex], text, textRight, labelY, kLabelFontHeightPx, kLabelColor, scaleX, scaleY);
    }
}

// Reserved diagram area, design space -- sized/positioned (2026-08-05 follow-up) so
// the longest label (icon + text) on EITHER side clears the screen edge, not just the
// image itself: panel ends at x=672, screen ends at x=1920, leaving 1248px split into
// a left label zone (672-1030=358px), the image box itself (510px), and a right label
// zone (1920-1540=380px). Widened again the same day after the label font itself grew
// (20px->26px, "text should be larger") -- the box shrank slightly (560->510) to give
// both zones more room back under the bigger font.
constexpr float kDiagBoxX = 1030.0f, kDiagBoxY = 280.0f;
constexpr float kDiagBoxMaxW = 510.0f, kDiagBoxMaxH = 480.0f; // available space the real image is fit into, preserving its own aspect ratio
constexpr float kDiagLabelOffsetPx = 100.0f; // leader-line elbow distance from its anchor, reduced from 170 for the same reason

// Draws the real controller-body photo for the player's current GlyphStyle, fit
// (letterboxed, not stretched) into the reserved diagram box. Returns the actual
// on-screen rect it was drawn into so the caller can convert the layout's own
// per-image fractional anchors into real screen coordinates.
bool DrawControllerBodyImage(void* device, float scaleX, float scaleY, const ControllerDiagramLayout& layout,
                               float& outX, float& outY, float& outW, float& outH)
{
    void* tex = nullptr; int texW = 0, texH = 0;
    if (!GetOrLoadGlyphIconTexture(device, layout.imageAssetName, tex, texW, texH) || texH <= 0) return false;
    float w = kDiagBoxMaxW, h = kDiagBoxMaxW / layout.aspect;
    if (h > kDiagBoxMaxH) { h = kDiagBoxMaxH; w = kDiagBoxMaxH * layout.aspect; }
    outX = kDiagBoxX + (kDiagBoxMaxW - w) * 0.5f;
    outY = kDiagBoxY + (kDiagBoxMaxH - h) * 0.5f;
    outW = w;
    outH = h;
    DrawGenericTexturedQuad(device, tex, outX * scaleX, outY * scaleY, w * scaleX, h * scaleY,
                              0xFFFFFFFF, 0.0f, 0.0f, 1.0f, 1.0f, /*premultipliedAlpha=*/true);
    return true;
}

// Both sticks always carry exactly 3 label lines each, for every StickLayout preset
// (a real, provable property of the routing: moveY/lookY are always on opposite
// sticks, and so are moveX/lookX, so each stick gets exactly one 2-line vertical
// group -- Forward/Back or Look Up/Down -- plus one 1-line horizontal group --
// Strafe or Rotate). This function draws whichever combination applies to ONE stick.
// isRightSide does double duty -- both "is this the physical RIGHT stick" (semantic,
// for the routing lookup) and "should the label extend rightward on screen"
// (visual) -- true for every one of this project's 3 real reference photos (RS
// always sits right-of-center, LS always left-of-center in all of them), so this is
// safe in practice, not just a coincidence of the original procedural layout.
// styleIdx/slotBase (2026-08-05, per-label position editor): slotBase is 0 for LS,
// 3 for RS -- indexes into g_stickLabelOverride[styleIdx][slotBase+0/1/2]. outHandles/
// outHandleCount is null/ignored unless edit mode is active (see DrawStickLayoutDiagram).
void DrawOneStickLabels(void* device, float stickX, float stickY, bool isRightSide,
                          bool moveYFromRight, bool moveXFromRight, int& cacheIdx,
                          int styleIdx, int slotBase, LabelHandleRef* outHandles, int& outHandleCount,
                          float scaleX, float scaleY)
{
    bool verticalIsMove = (moveYFromRight == isRightSide);
    bool horizontalIsMove = (moveXFromRight == isRightSide);
    const char* stickPrefix = isRightSide ? "stick_rs_" : "stick_ls_"; // universal, brand-independent directional stick glyphs (assets/button_glyphs/, already used elsewhere in this project)
    char upAsset[24], downAsset[24], leftAsset[24], rightAsset[24];
    sprintf_s(upAsset, "%sup", stickPrefix);
    sprintf_s(downAsset, "%sdown", stickPrefix);
    sprintf_s(leftAsset, "%sleft", stickPrefix);
    sprintf_s(rightAsset, "%sright", stickPrefix);

    const char* topLabel = verticalIsMove ? "Move Forward" : "Look Up";
    const char* bottomLabel = verticalIsMove ? "Move Back" : "Look Down";
    // Shortened from "Strafe Left/Right"/"Rotate Left/Right" (2026-08-05, "needs a
    // bit of text fixing so it all fits on screen") -- the left+right glyph pair
    // drawn alongside already conveys the bidirectional part, so the text itself no
    // longer needs to spell it out.
    const char* midLabel = horizontalIsMove ? "Strafe" : "Rotate";
    float defaultMidX = isRightSide ? (stickX + kDiagLabelOffsetPx) : (stickX - kDiagLabelOffsetPx);
    // Vertical spacing widened 2026-08-05 (live feedback: "more vertically spaced
    // out") -- 50/90 was tuned for the smaller 20px label font, too tight once that
    // grew to 26px.
    //
    // kStickLabelAnchorSpread shrunk to near-zero the same day, separate follow-up
    // (live-reported: "the 3 channels starting from diff points when they should
    // all be coming from the same point maybe 5px apart") -- this constant controls
    // where each of the 3 leader LINES starts, not where the text lands (that's
    // still kStickLabelTextSpread, unchanged). All 3 rows describe the SAME physical
    // stick, so their lines should read as fanning out from one shared point on it,
    // not from 3 points scattered 140px apart top-to-bottom.
    constexpr float kStickLabelAnchorSpread = 5.0f, kStickLabelTextSpread = 130.0f;
    // Shared across all 3 rows (2026-08-05, live-reported: "stick tags have
    // misaligned") so the 2-icon Strafe/Rotate row's text lines up with the two
    // 1-icon Move/Look rows' text instead of sitting further out -- must match
    // DrawDiagLabel's own kIconSize(28)/kIconGapPx(5) constants (2*28+5=61).
    constexpr float kStickLabelIconAreaWidth = 61.0f;

    // Per-label position override (2026-08-05) -- inactive means "use the computed
    // default position above," same fallback model as the sprite anchors.
    auto emitRow = [&](int rowOffset, const char* text, const char* icon1, const char* icon2,
                         float anchorY, float defaultLabelY) {
        LabelOverride& ov = g_stickLabelOverride[styleIdx][slotBase + rowOffset];
        float midX = ov.active ? ov.x : defaultMidX;
        float labelY = ov.active ? ov.y : defaultLabelY;
        DrawDiagLabel(device, cacheIdx++, text, icon1, icon2, stickX, anchorY, midX, labelY, isRightSide, scaleX, scaleY,
                        kStickLabelIconAreaWidth);
        if (outHandles) outHandles[outHandleCount++] = { midX, labelY, &ov };
    };
    emitRow(0, topLabel, upAsset, nullptr, stickY - kStickLabelAnchorSpread, stickY - kStickLabelTextSpread);
    emitRow(1, midLabel, leftAsset, rightAsset, stickY, stickY);
    emitRow(2, bottomLabel, downAsset, nullptr, stickY + kStickLabelAnchorSpread, stickY + kStickLabelTextSpread);
}

void DrawStickLayoutDiagram(void* device, float scaleX, float scaleY, StickLayout previewLayout)
{
    ControllerDiagramLayout& layout = GetDiagLayout(g_modConfig.glyphStyle);
    float imgX = 0.0f, imgY = 0.0f, imgW = 0.0f, imgH = 0.0f;
    if (!DrawControllerBodyImage(device, scaleX, scaleY, layout, imgX, imgY, imgW, imgH)) return;

    float lsX = imgX + layout.lsX * imgW, lsY = imgY + layout.lsY * imgH;
    float rsX = imgX + layout.rsX * imgW, rsY = imgY + layout.rsY * imgH;

    bool moveXFromRight = false, moveYFromRight = false, lookXFromRight = false, lookYFromRight = false;
    GetStickLayoutAxisSources(previewLayout, moveXFromRight, moveYFromRight, lookXFromRight, lookYFromRight);
    int cacheIdx = 0;
    int styleIdx = DiagLayoutIndexForStyle(g_modConfig.glyphStyle);
    LabelHandleRef labelHandles[6];
    int labelHandleCount = 0;
    LabelHandleRef* outHandles = g_diagramEditModeActive ? labelHandles : nullptr;
    DrawOneStickLabels(device, lsX, lsY, false, moveYFromRight, moveXFromRight, cacheIdx, styleIdx, 0, outHandles, labelHandleCount, scaleX, scaleY);
    DrawOneStickLabels(device, rsX, rsY, true,  moveYFromRight, moveXFromRight, cacheIdx, styleIdx, 3, outHandles, labelHandleCount, scaleX, scaleY);

    if (g_diagramEditModeActive) {
        DrawAndEditLabelHandles(device, labelHandles, labelHandleCount, scaleX, scaleY);
        DrawAndEditDiagramAnchors(device, layout, imgX, imgY, imgW, imgH, scaleX, scaleY);
    }
}

struct DiagAnchor { float x, y; bool onRight; };

// onRight reflects each REAL button's actual on-screen half in every one of this
// project's 3 reference photos (all four face buttons and RS sit right-of-center;
// LS/D-pad/LB/LT sit left-of-center) -- not an arbitrary per-button choice.
DiagAnchor GetDiagAnchorForInput(const ControllerDiagramLayout& layout, float imgX, float imgY, float imgW, float imgH, PhysicalInput input)
{
    switch (input) {
        case PhysicalInput::RT: return { imgX + layout.rtX * imgW, imgY + layout.rtY * imgH, true };
        case PhysicalInput::LT: return { imgX + layout.ltX * imgW, imgY + layout.ltY * imgH, false };
        case PhysicalInput::RB: return { imgX + layout.rbX * imgW, imgY + layout.rbY * imgH, true };
        case PhysicalInput::LB: return { imgX + layout.lbX * imgW, imgY + layout.lbY * imgH, false };
        case PhysicalInput::X:  return { imgX + layout.xX * imgW,  imgY + layout.xY * imgH,  true };
        case PhysicalInput::Y:  return { imgX + layout.yX * imgW,  imgY + layout.yY * imgH,  true };
        case PhysicalInput::A:  return { imgX + layout.aX * imgW,  imgY + layout.aY * imgH,  true };
        case PhysicalInput::B:  return { imgX + layout.bX * imgW,  imgY + layout.bY * imgH,  true };
        case PhysicalInput::LS: return { imgX + layout.lsX * imgW, imgY + layout.lsY * imgH, false };
        case PhysicalInput::RS: return { imgX + layout.rsX * imgW, imgY + layout.rsY * imgH, true };
        default: return { imgX + imgW * 0.5f, imgY + imgH * 0.5f, true };
    }
}

// Labels shortened 2026-08-05 ("needs a bit of text fixing so it all fits on
// screen") now that each one draws alongside its own real button glyph -- the icon
// carries the "which button" information the longer phrasing used to have to spell
// out, so text only needs to name the action.
struct ButtonMapLabelEntry { PhysicalInput ButtonMap::* field; const char* label; };
constexpr ButtonMapLabelEntry kButtonMapLabels[] = {
    { &ButtonMap::fire,         "Fire" },
    { &ButtonMap::ads,          "Aim Down Sight" },
    { &ButtonMap::lethal,       "Throw Frag" },
    { &ButtonMap::tactical,     "Throw Tactical" },
    { &ButtonMap::reloadUse,    "Use/Reload" },
    { &ButtonMap::weaponSwitch, "Switch Weapon" },
    { &ButtonMap::jump,         "Jump" },
    { &ButtonMap::crouchProne,  "Crouch/Prone" },
    { &ButtonMap::sprint,       "Sprint/Breath" },
    { &ButtonMap::melee,        "Melee/Zoom" },
};

// overrideSlot (2026-08-05, per-label position editor): index into
// g_buttonLabelOverride[styleIdx][overrideSlot] -- the ACTION's own stable identity
// (kButtonMapLabels array index, or 10 for the static D-pad label), not the
// stacked on-screen position, which side of the panel an action lands on varies by
// previewed ButtonLayout preset.
struct DiagLabelEntry { float anchorX, anchorY; bool onRight; const char* text; const char* icon; int overrideSlot; };

// Stacks one side's labels (left or right) at an even fixed vertical step, centered
// on that side's own real average button height, rather than drawing each one
// directly at its button's own real Y position -- fixed 2026-08-05, live-reported:
// "theyre all overlapping a lot." Root cause: the real face-button cluster is only
// ~20-40px tall in these reference photos once scaled into the diagram box, far less
// than a label's own ~64px text-texture height, so several buttons' labels (and
// under Default's ButtonLayout, up to 7 of the 11 total labels land on the right
// side alone) were landing almost exactly on top of each other. The LEADER LINE still
// starts from each entry's real, unmodified anchor position (so it correctly points
// at the real button on the image); only the LABEL TEXT's own position is spread out.
void DrawStackedDiagLabels(void* device, DiagLabelEntry* entries, int* indices, int n, int& cacheIdx,
                             int styleIdx, LabelHandleRef* outHandles, int& outHandleCount, float scaleX, float scaleY)
{
    if (n <= 0) return;
    // Small N (at most 11 total, so at most 11 per side) -- plain insertion sort by
    // anchorY is more than fast enough and avoids a <algorithm> dependency.
    for (int i = 1; i < n; ++i) {
        int key = indices[i];
        float keyY = entries[key].anchorY;
        int j = i - 1;
        while (j >= 0 && entries[indices[j]].anchorY > keyY) {
            indices[j + 1] = indices[j];
            --j;
        }
        indices[j + 1] = key;
    }
    constexpr float kLabelStepY = 80.0f; // clears the ~64px text-texture height with margin
    float sumY = 0.0f;
    for (int i = 0; i < n; ++i) sumY += entries[indices[i]].anchorY;
    float startY = (sumY / static_cast<float>(n)) - (static_cast<float>(n - 1) * 0.5f * kLabelStepY);
    for (int i = 0; i < n; ++i) {
        const DiagLabelEntry& e = entries[indices[i]];
        float defaultLabelY = startY + static_cast<float>(i) * kLabelStepY;
        float defaultMidX = e.onRight ? (e.anchorX + kDiagLabelOffsetPx) : (e.anchorX - kDiagLabelOffsetPx);
        // Per-label position override (2026-08-05) -- keyed by the ACTION's own
        // stable slot, not this loop's own stacking index (see DiagLabelEntry's
        // comment on why).
        LabelOverride& ov = g_buttonLabelOverride[styleIdx][e.overrideSlot];
        float midX = ov.active ? ov.x : defaultMidX;
        float labelY = ov.active ? ov.y : defaultLabelY;
        DrawDiagLabel(device, cacheIdx++, e.text, e.icon, nullptr, e.anchorX, e.anchorY, midX, labelY, e.onRight, scaleX, scaleY);
        if (outHandles) outHandles[outHandleCount++] = { midX, labelY, &ov };
    }
}

void DrawButtonLayoutDiagram(void* device, float scaleX, float scaleY, ButtonLayout previewLayout)
{
    ControllerDiagramLayout& layout = GetDiagLayout(g_modConfig.glyphStyle);
    float imgX = 0.0f, imgY = 0.0f, imgW = 0.0f, imgH = 0.0f;
    if (!DrawControllerBodyImage(device, scaleX, scaleY, layout, imgX, imgY, imgW, imgH)) return;

    ButtonMap bm = ResolveButtonMap(previewLayout, g_modConfig.flipTriggers);
    constexpr int kMaxLabels = 11; // 10 ButtonMap fields + 1 static D-pad label
    DiagLabelEntry entries[kMaxLabels];
    int count = 0;
    for (const auto& entry : kButtonMapLabels) {
        PhysicalInput input = bm.*entry.field;
        DiagAnchor anchor = GetDiagAnchorForInput(layout, imgX, imgY, imgW, imgH, input);
        // Real glyph for the button this action is CURRENTLY bound to under the
        // previewed layout -- not the anchor's own fixed physical slot, so the icon
        // always matches what's actually drawn at that position for this preset.
        const char* iconAsset = GetControllerGlyphAssetName(input, g_modConfig.glyphStyle);
        entries[count] = { anchor.x, anchor.y, anchor.onRight, entry.label, iconAsset, count };
        ++count;
    }
    // D-pad isn't part of ButtonMap (its equipment/killstreak quick-select function
    // doesn't change between button layouts) and has no single representative glyph
    // (it's 4 separate directional binds), so this one label has no icon.
    float dpadX = imgX + layout.dpadX * imgW, dpadY = imgY + layout.dpadY * imgH;
    entries[count] = { dpadX, dpadY, false, "Killstreaks", nullptr, count };
    ++count;

    int leftIdx[kMaxLabels], rightIdx[kMaxLabels];
    int leftN = 0, rightN = 0;
    for (int i = 0; i < count; ++i) {
        if (entries[i].onRight) rightIdx[rightN++] = i;
        else leftIdx[leftN++] = i;
    }
    int cacheIdx = 0;
    int styleIdx = DiagLayoutIndexForStyle(g_modConfig.glyphStyle);
    LabelHandleRef labelHandles[kMaxLabels];
    int labelHandleCount = 0;
    LabelHandleRef* outHandles = g_diagramEditModeActive ? labelHandles : nullptr;
    DrawStackedDiagLabels(device, entries, leftIdx, leftN, cacheIdx, styleIdx, outHandles, labelHandleCount, scaleX, scaleY);
    DrawStackedDiagLabels(device, entries, rightIdx, rightN, cacheIdx, styleIdx, outHandles, labelHandleCount, scaleX, scaleY);

    if (g_diagramEditModeActive) {
        DrawAndEditLabelHandles(device, labelHandles, labelHandleCount, scaleX, scaleY);
        DrawAndEditDiagramAnchors(device, layout, imgX, imgY, imgW, imgH, scaleX, scaleY);
    }
}

// Called from Hook_EndScene every frame. Draws the full custom menu when open --
// nothing to draw otherwise, invocation is now the real pause menu's own "Options"
// button (see overlay_hud.h's header comment), not an appended row that needed
// drawing even while "reachable but not yet open".
void DrawCustomOptionsMenuIfOpen(void* device)
{
    if (!g_optMenuOpen) return;
    if (!EnsureWhiteTexture(device)) return;

    float scaleX = 1.0f, scaleY = 1.0f;
    GetResolutionScale(device, scaleX, scaleY);

    // Mouse click support (2026-08-04, issue #66 follow-up: "our im game cursor to
    // be able to click entries too") -- hit-tested INLINE with layout/drawing below,
    // immediate-mode style, rather than storing rects for a separate input pass: the
    // exact same numbers that position a row/tab on screen this frame are what
    // click/hover get tested against, so there's no way for the two to drift apart
    // (and no one-frame lag either, unlike splitting layout and input into separate
    // per-frame hooks). Real screen-space mouse position, same coordinate space
    // DrawGenericTexturedQuad's own x/y*scale arguments already use.
    static bool s_lastLeftMouseHeld = false;
    bool leftMouseHeld = IsLeftMouseButtonHeld();
    bool leftClickEdge = leftMouseHeld && !s_lastLeftMouseHeld;
    s_lastLeftMouseHeld = leftMouseHeld;
    int mouseX = 0, mouseY = 0;
    bool haveMouse = GetLastMouseMoveClientPos(mouseX, mouseY);
    auto PointInRect = [&](float rectX, float rectY, float rectW, float rectH) {
        return haveMouse && mouseX >= rectX && mouseX < rectX + rectW
                          && mouseY >= rectY && mouseY < rectY + rectH;
    };

    constexpr DWORD kWhiteColor = 0xFFFFFFFFu;
    constexpr DWORD kDimTextColor = 0xFFC8C8C8u;
    constexpr DWORD kDescColor = 0xFFA0A0A0u;

    // Panel restyle (2026-08-05, real-console reference screenshots supplied by the
    // project owner). The real screen is NOT a full-screen dim with a floating
    // bordered panel (rounds 1-4's own design) -- it's a solid, edge-to-edge dark
    // panel covering roughly the left third of the screen, with the live (blurred by
    // whatever real pause postprocess the engine already applies, if any) paused game
    // visible directly past its right edge, no border decoration at all. This project
    // never suppresses the real screen underneath (draw-over-top architecture, see
    // this file's own history on why a suppression hook was tried and reverted), so
    // that view is already there for free -- no full-screen dim quad needed anymore.
    constexpr float kPanelX = 0.0f;
    constexpr float kPanelW = 672.0f; // ~35% of 1920 design width, matches the reference
    constexpr float kPanelH = 1080.0f;

    // Right-side background blur (2026-08-05, live-reported: "we should add a
    // background blur to the menus right side specifically where the extra stuff
    // shows up like the controller layout etc") -- covers the whole right region
    // regardless of which sub-view is showing there (real game view + row values in
    // the main list, the controller diagram in drill-down), matching the real
    // console reference's own convention. MUST run before anything else this frame
    // draws into that region, so the panel/diagram/labels below render sharp on top
    // of it, not blurred themselves.
    //
    // First shipped as a shader-free StretchRect-downsample "poor man's blur" and
    // immediately live-reported to CRASH the game on every menu open. Root cause
    // (re_notes/known_issues.md issue #66): GetSurfaceLevel was fetched through the
    // DEVICE's own vtable, but that's an IDirect3DTexture9 method, not an
    // IDirect3DDevice9 one -- index 18 means something completely different on each
    // (GetBackBuffer vs GetSurfaceLevel), so this was actually invoking GetBackBuffer
    // with GetSurfaceLevel's 2-argument signature, a stack-corrupting wrong-function
    // call under __stdcall. Per explicit direction ("just make a shader for it
    // properly no hacks"), REPLACED same day with a real compiled ps_2_0 pixel shader
    // (see DrawBlurredBackgroundRegion's own header comment in this file for the full
    // fix) -- re-enabled here once that landed and the vtable bug was fixed.
    DrawBlurredBackgroundRegion(device, kPanelW, 0.0f, 1920.0f - kPanelW, kPanelH, scaleX, scaleY);

    DrawGenericTexturedQuad(device, g_optWhiteTexture, kPanelX * scaleX, 0.0f,
        kPanelW * scaleX, kPanelH * scaleY, 0xFF232323u);

    constexpr int kTitleFontHeightPx = 44;
    constexpr int kTabFontHeightPx = 24;
    constexpr int kListFontHeightPx = 28;
    constexpr int kDescFontHeightPx = 20;
    constexpr float kListRowSpacingPx = 56.0f;
    constexpr float kIconReserveWidthPx = 44.0f; // room for the inline A-glyph after a focused row's label

    float titleY = 76.0f;
    float labelRightX = kPanelW - 32.0f - kIconReserveWidthPx;
    float valueX = kPanelW + 64.0f; // past the panel edge, over the live game view
    float tabY = 138.0f;
    float listTopY = 198.0f;
    float descY = kPanelH - 70.0f;

    const char* titleText = "Options";
    if (g_optDrilldownOpen) {
        titleText = CurrentTabRowIsStickLayout(g_optSelectedRow) ? "Stick Layout" : "Button Layout";
    } else if (g_optBindsDrilldownOpen) {
        titleText = "Custom Binds";
    }
    DrawOptLeftAlignedText(device, g_optTitleCache, titleText, 56.0f, titleY, kTitleFontHeightPx, kWhiteColor, scaleX, scaleY);

    if (g_optDrilldownOpen) {
        bool isStick = CurrentTabRowIsStickLayout(g_optSelectedRow);
        static const char* kStickNames[4] = { "Default", "Southpaw", "Legacy", "Legacy Southpaw" };
        // 5th "Custom" entry (2026-08-06, issue #66): whatever's currently in
        // g_modConfig.customButtonMap, edited on the new Binds tab -- Stick Layout has
        // no custom-axis-routing concept yet, so it stays at its own real 4.
        static const char* kButtonNames[kButtonLayoutOptionCount] = { "Default", "Tactical", "Lefty", "Tactical Lefty", "Custom" };
        const char** names = isStick ? kStickNames : kButtonNames;
        int kOptionCount = isStick ? 4 : kButtonLayoutOptionCount;

        float rowY = listTopY + kListRowSpacingPx * 0.5f;
        for (int i = 0; i < kOptionCount; ++i) {
            float rowRectY = rowY - kListRowSpacingPx * 0.5f;
            bool hovered = PointInRect(kPanelX * scaleX, rowRectY * scaleY, kPanelW * scaleX, kListRowSpacingPx * scaleY);
            if (hovered) {
                g_optDrilldownSelectedRow = i;
                if (leftClickEdge) {
                    if (isStick) g_modConfig.stickLayout = static_cast<StickLayout>(i);
                    else g_modConfig.buttonLayout = static_cast<ButtonLayout>(i);
                    g_buttonMap = ResolveButtonMap(g_modConfig.buttonLayout, g_modConfig.flipTriggers);
                    SaveModConfig();
                }
            }
            bool selected = (i == g_optDrilldownSelectedRow);
            DWORD rowColor = selected ? kWhiteColor : kDimTextColor;
            if (selected) {
                DrawGradientQuad(device, g_optWhiteTexture, kPanelX * scaleX, rowRectY * scaleY,
                                   kPanelW * scaleX, kListRowSpacingPx * scaleY, 0x50FFFFFFu, 0x00FFFFFFu);
            }
            DrawOptRightAlignedText(device, g_optRowLabelCache[i], names[i], labelRightX, rowY, kListFontHeightPx, rowColor, scaleX, scaleY);
            if (selected) {
                const char* aAsset = GetControllerGlyphAssetName(PhysicalInput::A, g_modConfig.glyphStyle);
                if (aAsset && aAsset[0]) {
                    void* iconTex = nullptr; int iconW = 0, iconH = 0;
                    if (GetOrLoadGlyphIconTexture(device, aAsset, iconTex, iconW, iconH) && iconH > 0) {
                        float iconHpx = static_cast<float>(kListFontHeightPx);
                        float iconWpx = iconHpx * (static_cast<float>(iconW) / static_cast<float>(iconH));
                        DrawGenericTexturedQuad(device, iconTex, (labelRightX + 10.0f) * scaleX, (rowY - iconHpx * 0.5f) * scaleY,
                                                  iconWpx * scaleX, iconHpx * scaleY,
                                                  0xFFFFFFFF, 0.0f, 0.0f, 1.0f, 1.0f, /*premultipliedAlpha=*/true, /*isTextOrGlyph=*/true);
                    }
                }
            }
            rowY += kListRowSpacingPx;
        }

        if (isStick) {
            DrawStickLayoutDiagram(device, scaleX, scaleY, static_cast<StickLayout>(g_optDrilldownSelectedRow));
        } else {
            DrawButtonLayoutDiagram(device, scaleX, scaleY, static_cast<ButtonLayout>(g_optDrilldownSelectedRow));
        }
    } else {
        // Tab bar -- hidden while the Custom Binds drill-down is open (2026-08-06:
        // same "no tab bar" convention as the Stick/Button Layout drill-down above,
        // since Binds isn't a real selectable tab anymore, see kTabOrder's own
        // comment). Otherwise scrolls with LB/RB instead of overflowing past the
        // panel's own left-column edge (live-reported 2026-08-06: "the tabs need to
        // only go as far as the edge of that left side border" -- drawing all of them
        // in one unbroken row would run well past kPanelW into the blurred right-side
        // region). Recomputed fresh every frame from g_currentTabIndex rather than
        // tracked as separate persistent scroll state -- simpler, and correct
        // regardless of whether the tab changed via LB/RB (TickInput) or a mouse
        // click (right below, same as before).
        if (!g_optBindsDrilldownOpen) {
            constexpr float kTabGapPx = 44.0f;
            constexpr float kTabHitPadY = 12.0f;
            constexpr float kTabAreaLeftX = 56.0f;
            float tabAreaMaxWidth = kPanelW - kTabAreaLeftX - 40.0f; // matches the divider line's own right margin below
            int firstVisibleTab = 0;
            for (int start = 0; start <= g_currentTabIndex; ++start) {
                float w = 0.0f;
                int lastFit = start - 1;
                for (int t = start; t < kUnifiedTabCount; ++t) {
                    int tw = MeasureTextWidthPx(UnifiedTabDisplayName(kTabOrder[t]), g_modConfig.overlayFontItalic, kTabFontHeightPx);
                    float add = (t == start) ? static_cast<float>(tw) : (kTabGapPx + static_cast<float>(tw));
                    if (w + add > tabAreaMaxWidth) break;
                    w += add;
                    lastFit = t;
                }
                firstVisibleTab = start;
                if (lastFit >= g_currentTabIndex) break;
            }

            float tabX = kTabAreaLeftX;
            for (int t = firstVisibleTab; t < kUnifiedTabCount; ++t) {
                int tabWidth = MeasureTextWidthPx(UnifiedTabDisplayName(kTabOrder[t]), g_modConfig.overlayFontItalic, kTabFontHeightPx);
                if (t > firstVisibleTab && (tabX - kTabAreaLeftX) + static_cast<float>(tabWidth) > tabAreaMaxWidth) break;
                bool hovered = PointInRect(tabX * scaleX, (tabY - kTabHitPadY) * scaleY,
                                             static_cast<float>(tabWidth) * scaleX, (static_cast<float>(kTabFontHeightPx) + kTabHitPadY * 2.0f) * scaleY);
                if (hovered && leftClickEdge && t != g_currentTabIndex) {
                    g_currentTabIndex = t;
                    RebuildTabRowCache();
                    g_optSelectedRow = 0;
                }
                bool isCurrentTab = (t == g_currentTabIndex);
                DWORD tabColor = isCurrentTab ? kWhiteColor : (hovered ? 0xFFC0C0C0u : 0xFF808080u);
                DrawOptLeftAlignedText(device, g_tabBarCache[t], UnifiedTabDisplayName(kTabOrder[t]), tabX, tabY,
                                         kTabFontHeightPx, tabColor, scaleX, scaleY);
                tabX += static_cast<float>(tabWidth) + kTabGapPx;
            }
            DrawGenericTexturedQuad(device, g_optWhiteTexture, 56.0f * scaleX, (listTopY - 24.0f) * scaleY,
                (kPanelW - 112.0f) * scaleX, 2.0f * scaleY, 0x40FFFFFFu);
        }

        int rowCount = CurrentTabRowCount();
        // Scrollable row window (live-reported 2026-08-06: some tabs, e.g. Movement's
        // 16 rows, have more rows than fit between listTopY and descY) -- recomputed
        // fresh every frame from g_optSelectedRow, same "derive, don't track" approach
        // as the tab bar's own LB/RB scroll above. maxVisibleRows is how many whole
        // rows fit in the space actually available above the description line.
        int maxVisibleRows = static_cast<int>((descY - 24.0f - listTopY) / kListRowSpacingPx);
        if (maxVisibleRows < 1) maxVisibleRows = 1;
        int firstVisibleRow = 0;
        if (rowCount > maxVisibleRows) {
            firstVisibleRow = g_optSelectedRow - (maxVisibleRows - 1);
            if (firstVisibleRow < 0) firstVisibleRow = 0;
            int maxFirst = rowCount - maxVisibleRows;
            if (firstVisibleRow > maxFirst) firstVisibleRow = maxFirst;
        }
        int lastVisibleRowExclusive = firstVisibleRow + ((rowCount > maxVisibleRows) ? maxVisibleRows : rowCount);
        if (firstVisibleRow > 0) {
            DrawOptLeftAlignedText(device, g_optScrollUpHintCache, "^ MORE",
                                     labelRightX - 120.0f, listTopY - 14.0f, 18, kDimTextColor, scaleX, scaleY);
        }
        if (lastVisibleRowExclusive < rowCount) {
            DrawOptLeftAlignedText(device, g_optScrollDownHintCache, "MORE v",
                                     labelRightX - 120.0f, descY - 26.0f, 18, kDimTextColor, scaleX, scaleY);
        }
        float rowY = listTopY + kListRowSpacingPx * 0.5f;
        for (int i = firstVisibleRow; i < lastVisibleRowExclusive; ++i) {
            float rowRectY = rowY - kListRowSpacingPx * 0.5f;

            // Hover moves selection (matches the real native menu's own onFocus-on-hover
            // convention, confirmed in pausedmenu.menu/all_restart_popmenu.menu) -- click
            // acts: opens the drill-down for Stick/Button Layout; toggles a bool row
            // outright; a float row is split into a left half (decrement) and right
            // half (increment), same step as Left/Right already use.
            bool hovered = PointInRect(kPanelX * scaleX, rowRectY * scaleY, kPanelW * scaleX, kListRowSpacingPx * scaleY);
            if (hovered) {
                g_optSelectedRow = i;
                if (leftClickEdge) {
                    if (CurrentTabRowIsStickLayout(i) || CurrentTabRowIsButtonLayout(i)) {
                        g_optDrilldownOpen = true;
                        g_optDrilldownSelectedRow = CurrentTabRowIsStickLayout(i)
                            ? static_cast<int>(g_modConfig.stickLayout) : static_cast<int>(g_modConfig.buttonLayout);
                    } else if (CurrentTabRowIsCustomBindsEntry(i)) {
                        g_optBindsDrilldownReturnRow = i;
                        g_optBindsDrilldownOpen = true;
                        g_optSelectedRow = 0;
                    } else if (CurrentTabRowIsBoolToggle(i)) {
                        AdjustCurrentTabRow(i, +1);
                    } else {
                        float midX = (kPanelW * 0.5f) * scaleX;
                        AdjustCurrentTabRow(i, mouseX < midX ? -1 : +1);
                    }
                }
            }

            bool selected = (i == g_optSelectedRow);
            DWORD rowColor = selected ? kWhiteColor : kDimTextColor;
            if (selected) {
                // Real console's own gradient highlight bar -- bright near the panel's
                // left edge, fading toward the right (reference screenshot: the
                // highlighted row's own text reads relatively muted against the
                // brighter part of this same gradient, purely a contrast effect of the
                // bar itself, not a different text color).
                DrawGradientQuad(device, g_optWhiteTexture, kPanelX * scaleX, rowRectY * scaleY,
                                   kPanelW * scaleX, kListRowSpacingPx * scaleY, 0x50FFFFFFu, 0x00FFFFFFu);
            }
            DrawOptRightAlignedText(device, g_optRowLabelCache[i], CurrentTabRowLabel(i),
                                      labelRightX, rowY, kListFontHeightPx, rowColor, scaleX, scaleY);
            if (selected) {
                // Inline "press A" glyph -- real console convention: only the
                // currently focused row shows it, always the A button regardless of
                // what that row actually does (toggle a bool, adjust a value, or
                // drill into a Stick/Button Layout sub-screen).
                const char* aAsset = GetControllerGlyphAssetName(PhysicalInput::A, g_modConfig.glyphStyle);
                if (aAsset && aAsset[0]) {
                    void* iconTex = nullptr; int iconW = 0, iconH = 0;
                    if (GetOrLoadGlyphIconTexture(device, aAsset, iconTex, iconW, iconH) && iconH > 0) {
                        float iconHpx = static_cast<float>(kListFontHeightPx);
                        float iconWpx = iconHpx * (static_cast<float>(iconW) / static_cast<float>(iconH));
                        DrawGenericTexturedQuad(device, iconTex, (labelRightX + 10.0f) * scaleX, (rowY - iconHpx * 0.5f) * scaleY,
                                                  iconWpx * scaleX, iconHpx * scaleY,
                                                  0xFFFFFFFF, 0.0f, 0.0f, 1.0f, 1.0f, /*premultipliedAlpha=*/true, /*isTextOrGlyph=*/true);
                    }
                }
            }
            char valueBuf[64];
            CurrentTabRowValueString(i, valueBuf, sizeof(valueBuf));
            DrawOptLeftAlignedText(device, g_optRowValueCache[i], valueBuf,
                                     valueX, rowY, kListFontHeightPx, rowColor, scaleX, scaleY);
            // Live-reported (2026-08-06): "it should be sliders, toggles or just
            // generally polished looking settings" -- a real toggle switch for bool
            // rows, a real fill-proportional slider bar for anything with a known
            // range/enum list, drawn just past the value text on the same row.
            int valueTextW = MeasureTextWidthPx(valueBuf, g_modConfig.overlayFontItalic, kListFontHeightPx);
            constexpr float kWidgetGapPx = 24.0f;
            float widgetX = valueX + static_cast<float>(valueTextW) + kWidgetGapPx;
            if (CurrentTabRowIsBoolToggle(i)) {
                bool on = (_stricmp(valueBuf, "Enabled") == 0);
                DrawToggleSwitch(device, widgetX, rowY, on, scaleX, scaleY);
            } else {
                float frac = 0.0f;
                if (TryComputeCurrentTabRowFraction(i, frac)) {
                    constexpr float kSliderWidthPx = 180.0f;
                    DrawValueSliderBar(device, widgetX, rowY, kSliderWidthPx, frac, scaleX, scaleY);
                }
            }
            rowY += kListRowSpacingPx;
        }

        const char* desc = CurrentTabRowDescription(g_optSelectedRow);
        if (desc && desc[0]) {
            DrawOptLeftAlignedText(device, g_optDescCache, desc, 56.0f, descY, kDescFontHeightPx, kDescColor, scaleX, scaleY);
        }
    }

    // Corner "Back" hint (bottom-right of the WHOLE SCREEN, not the panel) -- matches
    // the real console screen exactly: it shows ONLY this, nothing else (the inline
    // A-glyph above already replaces a separate "A action" legend entry, and this
    // screen has no mouse-hint concept on console either). Replaces rounds 1-5's own
    // full-width footer bar -- authentic to the reference at the cost of no longer
    // advertising LB/RB tab-switching or mouse-click support via an on-screen legend
    // (both still work, just not called out visually, same as the console itself
    // doesn't call out its own navigation).
    {
        const char* bAsset = GetControllerGlyphAssetName(PhysicalInput::B, g_modConfig.glyphStyle);
        constexpr int kCornerFontHeightPx = 24;
        constexpr float kCornerIconHeight = 26.0f;
        constexpr float kCornerMarginX = 60.0f, kCornerMarginY = 60.0f, kCornerGapPx = 10.0f;
        const char* backText = "Back";
        int textW = MeasureTextWidthPx(backText, g_modConfig.overlayFontItalic, kCornerFontHeightPx);
        float iconW = kCornerIconHeight;
        void* iconTex = nullptr; int iconTexW = 0, iconTexH = 0;
        bool haveIcon = bAsset && bAsset[0] && GetOrLoadGlyphIconTexture(device, bAsset, iconTex, iconTexW, iconTexH) && iconTexH > 0;
        if (haveIcon) iconW = kCornerIconHeight * (static_cast<float>(iconTexW) / static_cast<float>(iconTexH));
        float totalW = static_cast<float>(textW) + kCornerGapPx + iconW;
        float startX = 1920.0f - kCornerMarginX - totalW;
        float cornerY = 1080.0f - kCornerMarginY;
        DrawOptLeftAlignedText(device, g_optCornerBackCache, backText, startX, cornerY, kCornerFontHeightPx, kWhiteColor, scaleX, scaleY);
        if (haveIcon) {
            DrawGenericTexturedQuad(device, iconTex, (startX + textW + kCornerGapPx) * scaleX, (cornerY - kCornerIconHeight * 0.5f) * scaleY,
                                      iconW * scaleX, kCornerIconHeight * scaleY,
                                      0xFFFFFFFF, 0.0f, 0.0f, 1.0f, 1.0f, /*premultipliedAlpha=*/true, /*isTextOrGlyph=*/true);
        }
    }

    // Full-scope Options expansion (2026-08-06, issue #66 tasks #29/#31) -- rebind-
    // capture and apply-confirm overlays, drawn last so they sit on top of the whole
    // panel/row list/corner hint above. Deliberately simple, centered boxes for this
    // first pass rather than a pixel-matched real-console popup -- real position/
    // sizing was never going to be right on the first guess for any element in this
    // whole screen's history (see the panel/diagram/label rounds above), so this
    // follows the same "ship something functional, refine from real feedback" pattern
    // rather than spending more guesses up front.
    if (g_optRebindCaptureActive) {
        constexpr float kBoxW = 700.0f, kBoxH = 140.0f;
        float boxX = (1920.0f - kBoxW) * 0.5f, boxY = (1080.0f - kBoxH) * 0.5f;
        DrawGenericTexturedQuad(device, g_optWhiteTexture, boxX * scaleX, boxY * scaleY,
                                   kBoxW * scaleX, kBoxH * scaleY, 0xF0101010u);
        const char* title = "Press Any Key Or Button To Rebind";
        int titleW = MeasureTextWidthPx(title, g_modConfig.overlayFontItalic, 30);
        DrawOptLeftAlignedText(device, g_optRebindPromptTitleCache, title,
                                 960.0f - static_cast<float>(titleW) * 0.5f, boxY + 55.0f, 30, kWhiteColor, scaleX, scaleY);
        const char* subtitle = "(Controller Back To Cancel)";
        int subtitleW = MeasureTextWidthPx(subtitle, g_modConfig.overlayFontItalic, 22);
        DrawOptLeftAlignedText(device, g_optRebindPromptSubtitleCache, subtitle,
                                 960.0f - static_cast<float>(subtitleW) * 0.5f, boxY + 95.0f, 22, kDimTextColor, scaleX, scaleY);
    } else if (g_optApplyConfirmActive) {
        // Real "Apply Settings?" popup (2026-08-06, live-reported: "we need a proper
        // popup apply settings yes/no like the og") -- redrawn as a real 2-item
        // navigable list (Yes/No), matching the exact structure confirmed straight
        // from the real menu file (zone_dump/ui/all_restart_popmenu.menu): title
        // "@MENU_APPLY_SETTINGS" ("Apply Settings?"), item 0 "@MENU_YES" ("Yes"),
        // item 1 "@MENU_NO" ("No"), defaulting focus to No -- see
        // g_optApplyConfirmSelectedRow's own comment. Styled with the same gradient-
        // highlight-bar + inline A-glyph convention as every other list in this
        // screen, not a bespoke one-off look.
        constexpr float kBoxW = 420.0f, kBoxH = 190.0f;
        constexpr float kRowH = 48.0f;
        float boxX = (1920.0f - kBoxW) * 0.5f, boxY = (1080.0f - kBoxH) * 0.5f;
        DrawGenericTexturedQuad(device, g_optWhiteTexture, boxX * scaleX, boxY * scaleY,
                                   kBoxW * scaleX, kBoxH * scaleY, 0xF0181818u);
        DrawGenericTexturedQuad(device, g_optWhiteTexture, boxX * scaleX, boxY * scaleY,
                                   kBoxW * scaleX, 2.0f * scaleY, 0x40FFFFFFu); // top border accent, matches the main panel's own divider line

        const char* title = "Apply Settings?";
        int titleW = MeasureTextWidthPx(title, g_modConfig.overlayFontItalic, 30);
        DrawOptLeftAlignedText(device, g_optApplyPromptTitleCache, title,
                                 960.0f - static_cast<float>(titleW) * 0.5f, boxY + 44.0f, 30, kWhiteColor, scaleX, scaleY);

        static const char* kApplyRowLabels[2] = { "Yes, Apply And Restart", "No, Discard" };
        static TextTexCache* kApplyRowCaches[2] = { &g_optApplyYesCache, &g_optApplyNoCache };
        float rowsTopY = boxY + 96.0f;
        for (int r = 0; r < 2; ++r) {
            float rowCenterY = rowsTopY + static_cast<float>(r) * kRowH;
            bool selected = (r == g_optApplyConfirmSelectedRow);
            int labelW = MeasureTextWidthPx(kApplyRowLabels[r], g_modConfig.overlayFontItalic, 24);
            if (selected) {
                DrawGradientQuad(device, g_optWhiteTexture, boxX * scaleX, (rowCenterY - kRowH * 0.5f) * scaleY,
                                   kBoxW * scaleX, kRowH * scaleY, 0x50FFFFFFu, 0x00FFFFFFu);
            }
            float textX = 960.0f - static_cast<float>(labelW) * 0.5f;
            DrawOptLeftAlignedText(device, *kApplyRowCaches[r], kApplyRowLabels[r], textX, rowCenterY, 24,
                                     selected ? kWhiteColor : kDimTextColor, scaleX, scaleY);
            if (selected) {
                const char* aAsset = GetControllerGlyphAssetName(PhysicalInput::A, g_modConfig.glyphStyle);
                if (aAsset && aAsset[0]) {
                    void* iconTex = nullptr; int iconW = 0, iconH = 0;
                    if (GetOrLoadGlyphIconTexture(device, aAsset, iconTex, iconW, iconH) && iconH > 0) {
                        float iconHpx = 24.0f;
                        float iconWpx = iconHpx * (static_cast<float>(iconW) / static_cast<float>(iconH));
                        DrawGenericTexturedQuad(device, iconTex, (textX - iconWpx - 12.0f) * scaleX, (rowCenterY - iconHpx * 0.5f) * scaleY,
                                                  iconWpx * scaleX, iconHpx * scaleY,
                                                  0xFFFFFFFF, 0.0f, 0.0f, 1.0f, 1.0f, /*premultipliedAlpha=*/true, /*isTextOrGlyph=*/true);
                    }
                }
            }
        }
    }

    // Click anywhere outside the panel closes the menu (common modal-dialog
    // convention, and the only way a mouse-only player could otherwise close this
    // screen at all -- B/Backspace is the controller/keyboard equivalent). Doesn't
    // apply while the drill-down is open -- clicking the game view there would be a
    // confusing double-purpose click (already used to preview/commit a list option).
    bool insidePanel = PointInRect(0.0f, 0.0f, kPanelW * scaleX, kPanelH * scaleY);
    if (leftClickEdge && !insidePanel && !g_optDrilldownOpen) {
        g_optMenuOpen = false;
    }
}

} // namespace

// ---- Public API (declared in overlay_hud.h) ----------------------------------------

// Harness-only diagram anchor editor (2026-08-05) -- these three, unlike everything
// else in this "Public API" section, are never called from the real game
// (analog_input_hooks.cpp has no key bound to them); only tools/ui_harness's own
// exports.cpp calls them. Declared with external linkage (here, not inside the
// anonymous namespace above) purely so that TU can see them -- everything they
// touch (g_diagramEditModeActive, g_diagLayoutLive, GetDiagLayout, etc.) is still
// anonymous-namespace-internal and stays visible to them from here, same as every
// other function in this "Public API" section already reads namespace-internal
// state.
void DiagramEditor_ToggleEditMode()
{
    g_diagramEditModeActive = !g_diagramEditModeActive;
    g_diagramDraggingIndex = -1;
    g_diagramDraggingLabelIndex = -1;
}

bool DiagramEditor_IsEditModeActive()
{
    return g_diagramEditModeActive;
}

void DiagramEditor_ExportCurrentLayout()
{
    ControllerDiagramLayout& layout = GetDiagLayout(g_modConfig.glyphStyle);
    DiagAnchorFieldRef refs[16];
    int count = BuildDiagAnchorFieldRefs(layout, refs);

    char exeDir[MAX_PATH] = {};
    GetModuleFileNameA(nullptr, exeDir, sizeof(exeDir));
    char* lastSlash = strrchr(exeDir, '\\');
    if (lastSlash) *lastSlash = '\0';
    char outPath[MAX_PATH];
    sprintf_s(outPath, "%s\\..\\..\\exported_diagram_layout.txt", exeDir);

    FILE* f = nullptr;
    if (fopen_s(&f, outPath, "w") != 0 || !f) {
        LogFromController("[diagram-editor] failed to open exported_diagram_layout.txt for writing");
        return;
    }
    const char* styleName = (g_modConfig.glyphStyle == GlyphStyle::XboxModern) ? "XboxModern"
                            : (g_modConfig.glyphStyle == GlyphStyle::PlayStation) ? "PS4" : "Xbox360";
    fprintf(f, "// Exported from ui_harness diagram anchor editor -- GlyphStyle=%s\n", styleName);
    fprintf(f, "// Paste this in place of the matching kDiagLayout* initializer in overlay_hud.cpp.\n");
    fprintf(f, "    \"%s\", %.6ff,\n", layout.imageAssetName, layout.aspect);
    for (int i = 0; i < count; i += 2) {
        fprintf(f, "    %.3ff, %.3ff,  ", *refs[i].x, *refs[i].y);
        if (i + 1 < count) fprintf(f, "%.3ff, %.3ff,", *refs[i + 1].x, *refs[i + 1].y);
        fprintf(f, "\n");
    }

    // Per-label position overrides (2026-08-05, "move the sprites and text ...
    // individually") -- only slots the user actually dragged are listed; everything
    // else is still using its computed default position. Design-space (x,y) pairs,
    // ready to hardcode as a real default once confirmed -- see this project's own
    // standing pattern of only baking real drag data into a permanent constexpr
    // table once it exists (re_notes/known_issues.md issue #66).
    int styleIdx = DiagLayoutIndexForStyle(g_modConfig.glyphStyle);
    static const char* kStickSlotNames[6] = {
        "LS top (Move Forward/Look Up)", "LS mid (Strafe/Rotate)", "LS bottom (Move Back/Look Down)",
        "RS top (Move Forward/Look Up)", "RS mid (Strafe/Rotate)", "RS bottom (Move Back/Look Down)",
    };
    fprintf(f, "\n// Stick Layout page label position overrides (GlyphStyle=%s):\n", styleName);
    bool anyStick = false;
    for (int i = 0; i < 6; ++i) {
        const LabelOverride& ov = g_stickLabelOverride[styleIdx][i];
        if (!ov.active) continue;
        anyStick = true;
        fprintf(f, "//   slot %d (%s): x=%.1f, y=%.1f\n", i, kStickSlotNames[i], ov.x, ov.y);
    }
    if (!anyStick) fprintf(f, "//   (none dragged -- all still using computed default positions)\n");

    fprintf(f, "\n// Button Layout page label position overrides (GlyphStyle=%s):\n", styleName);
    bool anyButton = false;
    for (int i = 0; i < 11; ++i) {
        const LabelOverride& ov = g_buttonLabelOverride[styleIdx][i];
        if (!ov.active) continue;
        anyButton = true;
        const char* slotName = (i < 10) ? kButtonMapLabels[i].label : "KILLSTREAKS (D-pad)";
        fprintf(f, "//   slot %d (%s): x=%.1f, y=%.1f\n", i, slotName, ov.x, ov.y);
    }
    if (!anyButton) fprintf(f, "//   (none dragged -- all still using computed default positions)\n");

    fclose(f);

    char msg[128];
    sprintf_s(msg, "[diagram-editor] exported %s layout to exported_diagram_layout.txt", styleName);
    LogFromController(msg);
}


bool CustomOptionsMenu_TickInput(bool openRequestedEdge,
                                   bool upEdge, bool downEdge, bool leftEdge, bool rightEdge,
                                   bool selectEdge, bool backEdge, bool tabPrevEdge, bool tabNextEdge)
{
    // Full-scope Options expansion (2026-08-06, issue #66) -- real keybind rebind
    // capture. Checked before everything else: while armed, this claims the tick
    // every frame regardless of what else is open, polling for a completed capture
    // (a real Win32 key/mouse message, captured by d3d9_hook.cpp's WndProc subclass,
    // NOT any of this function's own controller-edge parameters). backEdge (the
    // controller's own Back/B) cancels capture without rebinding anything -- the
    // natural "I changed my mind" path, since a real keyboard/mouse press is what
    // completes it, not any of these edges.
    if (g_optMenuOpen && g_optRebindCaptureActive) {
        if (backEdge) {
            CancelKeybindCapture();
            g_optRebindCaptureActive = false;
            return true;
        }
        char capturedName[32] = {};
        if (PollCapturedKeyName(capturedName, sizeof(capturedName))) {
            if (g_optRebindCaptureVanillaIndex >= 0 && g_optRebindCaptureVanillaIndex < kVanillaSettingCount) {
                const VanillaSettingDef& def = kVanillaSettings[g_optRebindCaptureVanillaIndex];
                int keynum = KeyNameToKeynum(capturedName);
                // Real "bind" console-command semantics (re_notes/known_issues.md's own
                // GetKeybind/SetKeybind research): binding a key already bound to a
                // DIFFERENT command implicitly steals it from that command -- this
                // project doesn't need to (and shouldn't) hunt down and clear whatever
                // else that key used to do; the real engine's own SetKeybind already
                // handles the single-slot overwrite semantics correctly.
                if (keynum >= 0) SetKeybind(def.realName, 0, keynum);
            }
            g_optRebindCaptureActive = false;
        }
        return true; // claim the tick either way -- nothing else should react while armed
    }

    // Full-scope Options expansion (2026-08-06, issue #66's own "add a proper apply
    // flow" follow-up, task #31) -- real "Apply Settings?" confirmation, same real
    // precedent as all_restart_popmenu.menu (confirmed straight from the real menu
    // file itself, zone_dump/ui/all_restart_popmenu.menu -- see
    // g_optApplyConfirmSelectedRow's own comment for the exact real structure this
    // replicates). Shown instead of immediately closing when backing out of the menu
    // with at least one uncommitted staged (Video/Audio/Advanced Video) change
    // pending. Up/Down moves between Yes (0) and No (1), A confirms whichever is
    // highlighted -- a real navigable 2-item list, same interaction convention as
    // every other list in this screen, not a bare "A=Yes/B=No" shortcut. B still
    // closes the prompt without applying (same effect as confirming No, and always
    // safe here regardless of which choice was actually highlighted, since nothing
    // real is ever written until a commit is explicitly confirmed).
    if (g_optMenuOpen && g_optApplyConfirmActive) {
        if (upEdge || downEdge) {
            g_optApplyConfirmSelectedRow = 1 - g_optApplyConfirmSelectedRow; // only 2 rows -- toggle
        }
        if (selectEdge) {
            if (g_optApplyConfirmSelectedRow == 0) CommitStagedSettings();
            else DiscardStagedChanges();
            g_optApplyConfirmActive = false;
            g_optMenuOpen = false;
            return true;
        }
        if (backEdge) {
            DiscardStagedChanges();
            g_optApplyConfirmActive = false;
            g_optMenuOpen = false;
            return true;
        }
        return true; // claim the tick -- Left/Right do nothing while this prompt is up
    }

    if (g_optMenuOpen && g_optBindsDrilldownOpen) {
        // Custom Binds drill-down (2026-08-06, moved off its own top-level tab into a
        // Controller subsection). Reuses the exact same row-list navigation as the
        // main list below (Up/Down/Left/Right/Select on g_optSelectedRow, now aimed at
        // the Binds row set via EffectiveTab()) rather than duplicating it -- only
        // Back and LB/RB (tab switching makes no sense while inside this sub-screen)
        // need their own handling here.
        if (backEdge) {
            g_optBindsDrilldownOpen = false;
            g_optSelectedRow = g_optBindsDrilldownReturnRow;
            return true;
        }
        int rowCount = CurrentTabRowCount(); // kBindsRowCount, via EffectiveTab()
        if (rowCount > 0) {
            if (upEdge) g_optSelectedRow = (g_optSelectedRow - 1 + rowCount) % rowCount;
            if (downEdge) g_optSelectedRow = (g_optSelectedRow + 1) % rowCount;
            if (leftEdge) AdjustCurrentTabRow(g_optSelectedRow, -1);
            if (rightEdge) AdjustCurrentTabRow(g_optSelectedRow, +1);
            if (selectEdge) AdjustCurrentTabRow(g_optSelectedRow, +1); // A also cycles, same convention as everywhere else
        }
        return true;
    }

    if (g_optMenuOpen && g_optDrilldownOpen) {
        // Stick/Button Layout drill-down (2026-08-05 restyle). Up/Down moves the
        // highlighted option AND commits it immediately -- same "no separate
        // confirm/apply step" convention this project already uses for these exact
        // two rows in the main list (Left/Right always applied instantly there too).
        // Back/Select both close back to the main list; committing again there is a
        // harmless no-op for controller nav (already committed by the Up/Down that
        // got here) and is what actually applies a mouse-hover-only preview that
        // never got clicked.
        bool isStick = CurrentTabRowIsStickLayout(g_optSelectedRow);
        auto commit = [&]() {
            if (isStick) g_modConfig.stickLayout = static_cast<StickLayout>(g_optDrilldownSelectedRow);
            else g_modConfig.buttonLayout = static_cast<ButtonLayout>(g_optDrilldownSelectedRow);
            g_buttonMap = ResolveButtonMap(g_modConfig.buttonLayout, g_modConfig.flipTriggers);
            SaveModConfig();
        };
        if (backEdge || selectEdge) {
            commit();
            g_optDrilldownOpen = false;
            return true;
        }
        // 5 entries for Button Layout (4 real presets + Custom), 4 for Stick Layout --
        // see kButtonLayoutOptionCount's own comment.
        int optionCount = isStick ? 4 : kButtonLayoutOptionCount;
        if (upEdge) { g_optDrilldownSelectedRow = (g_optDrilldownSelectedRow - 1 + optionCount) % optionCount; commit(); }
        if (downEdge) { g_optDrilldownSelectedRow = (g_optDrilldownSelectedRow + 1) % optionCount; commit(); }
        return true;
    }

    if (g_optMenuOpen) {
        if (backEdge) {
            // Full-scope Options expansion (2026-08-06, task #31): don't close
            // straight through if a staged (Video/Audio/Advanced Video) change is
            // still pending -- show the real "Apply Settings?" prompt instead, same
            // as the real menu's own all_restart_popmenu flow.
            if (HasPendingStagedChanges()) {
                g_optApplyConfirmActive = true;
                g_optApplyConfirmSelectedRow = 1; // real menu's own default focus -- "No"
            } else {
                g_optMenuOpen = false;
            }
            return true;
        }
        if (tabPrevEdge || tabNextEdge) {
            g_currentTabIndex = (g_currentTabIndex + (tabNextEdge ? 1 : -1) + kUnifiedTabCount) % kUnifiedTabCount;
            RebuildTabRowCache();
            g_optSelectedRow = 0; // switching tabs always lands on that tab's first row
        }
        int rowCount = CurrentTabRowCount();
        if (rowCount > 0) {
            if (upEdge) g_optSelectedRow = (g_optSelectedRow - 1 + rowCount) % rowCount;
            if (downEdge) g_optSelectedRow = (g_optSelectedRow + 1) % rowCount;
            if (leftEdge) AdjustCurrentTabRow(g_optSelectedRow, -1);
            if (rightEdge) AdjustCurrentTabRow(g_optSelectedRow, +1);
            if (selectEdge) {
                if (CurrentTabRowIsStickLayout(g_optSelectedRow) || CurrentTabRowIsButtonLayout(g_optSelectedRow)) {
                    g_optDrilldownOpen = true;
                    g_optDrilldownSelectedRow = CurrentTabRowIsStickLayout(g_optSelectedRow)
                        ? static_cast<int>(g_modConfig.stickLayout) : static_cast<int>(g_modConfig.buttonLayout);
                } else if (CurrentTabRowIsCustomBindsEntry(g_optSelectedRow)) {
                    g_optBindsDrilldownReturnRow = g_optSelectedRow;
                    g_optBindsDrilldownOpen = true;
                    g_optSelectedRow = 0;
                } else if (CurrentTabRowIsBoolToggle(g_optSelectedRow)) {
                    AdjustCurrentTabRow(g_optSelectedRow, +1); // A also toggles a bool row, same as Left/Right
                } else if (CurrentTabRowIsKeybind(g_optSelectedRow)) {
                    // Full-scope Options expansion (2026-08-06, task #29): arm real
                    // rebind capture instead of any Left/Right-style adjustment --
                    // see this function's own top-of-function handling for the rest
                    // of this flow.
                    g_optRebindCaptureVanillaIndex = g_tabVanillaIndices[g_optSelectedRow];
                    StartKeybindCapture();
                    g_optRebindCaptureActive = true;
                }
            }
        }
        return true; // claim everything while our own menu is open -- the real
                      // native menu underneath must see none of this input
    }

    // Gated on [Options] UseCustomOptionsScreen by the caller (analog_input_hooks.cpp
    // only ever passes openRequestedEdge=true when that's also enabled) -- default
    // OFF means this whole feature is invisible/inert unless explicitly enabled,
    // matching this project's standing pattern for structurally significant,
    // not-yet-verified changes.
    if (openRequestedEdge) {
        g_optMenuOpen = true;
        g_optDrilldownOpen = false;
        g_optBindsDrilldownOpen = false;
        g_optSelectedRow = 0;
        g_currentTabIndex = 0; // always opens on the Controller tab
        RebuildTabRowCache();
        return true; // claim this press -- do NOT forward it to the real pause menu,
                      // which would otherwise run its own real "open Options" action
    }

    return false; // nothing claimed -- caller forwards this tick normally
}

void CustomOptionsMenu_ResetOnMenuClose()
{
    g_optMenuOpen = false;
    g_optDrilldownOpen = false;
    g_optBindsDrilldownOpen = false;
    g_optSelectedRow = 0;
    g_currentTabIndex = 0;
    // Full-scope Options expansion (2026-08-06): if the real pause menu itself closes
    // out from under an active rebind-capture/apply-confirm state (e.g. Start toggled
    // the pause menu closed some other way), don't leave either armed -- a stray
    // real keypress after this point must never silently rebind something, and any
    // still-pending staged change is simply discarded rather than lost in limbo.
    if (g_optRebindCaptureActive) { CancelKeybindCapture(); g_optRebindCaptureActive = false; }
    if (g_optApplyConfirmActive) { DiscardStagedChanges(); g_optApplyConfirmActive = false; }
}

bool CustomOptionsMenu_IsOpen()
{
    return g_optMenuOpen;
}

// See overlay_hud.h's own comment -- tools/ui_harness's public entry point onto the
// exact same DrawCustomOptionsMenuIfOpen the real game calls from Hook_EndScene.
void RunCustomOptionsMenuHarnessFrame(void* device)
{
    DrawCustomOptionsMenuIfOpen(device);
}

// ---- MenuGfx_* (2026-08-16, tools/ui_harness .menu renderer, Phase 1) -------------
//
// Thin, STL-free forwarders exposing this file's own already-proven D3D9 draw
// primitives to menu_render.cpp (tools/ui_harness/ui_hot/) -- same "reuse the exact
// code that ships" principle as RunCustomOptionsMenuHarnessFrame above. No new
// drawing logic lives here, just plumbing: EnsureWhiteTexture/DrawGenericTexturedQuad/
// EnsureLeftAlignedTextTexture/MeasureTextWidthPx (all internal, anonymous-namespace)
// were never callable from outside this translation unit before this.
void MenuGfx_DrawColorQuad(void* device, float x, float y, float w, float h, unsigned long argbColor)
{
    if (!EnsureWhiteTexture(device)) return;
    DrawGenericTexturedQuad(device, g_optWhiteTexture, x, y, w, h, static_cast<DWORD>(argbColor));
}

void MenuGfx_DrawTexturedQuad(void* device, void* texture, float x, float y, float w, float h, unsigned long argbColor)
{
    if (!texture) return;
    DrawGenericTexturedQuad(device, texture, x, y, w, h, static_cast<DWORD>(argbColor));
}

// Phase 3 (2026-08-17) -- see overlay_hud.h's own comment for the full contract.
// Generalizes LoadGlyphIconTexture's CreateTexture/GetSurfaceLevel/LockRect upload
// pattern (above, hardcoded to A8R8G8B8 decoded PNG data) to an arbitrary D3D9 format
// and arbitrary row layout, so it also covers the compressed formats real .menu
// material DDS assets actually use.
void* MenuGfx_CreateTextureFromRawFormat(void* device, int width, int height, unsigned long d3dFormat,
                                          const unsigned char* rowData, int rowBytes, int rowCount)
{
    if (!device || width <= 0 || height <= 0 || !rowData || rowBytes <= 0 || rowCount <= 0) return nullptr;

    void** deviceVtbl = *reinterpret_cast<void***>(device);
    auto createTexture = reinterpret_cast<CreateTexture_t>(deviceVtbl[kCreateTextureVtableIndex]);
    void* texture = nullptr;
    HRESULT hr = createTexture(device, static_cast<UINT>(width), static_cast<UINT>(height), 1, 0,
                                 static_cast<DWORD>(d3dFormat), kD3DPOOL_MANAGED, &texture, nullptr);
    if (FAILED(hr) || !texture) return nullptr;

    void** texVtbl = *reinterpret_cast<void***>(texture);
    auto getSurfaceLevel = reinterpret_cast<GetSurfaceLevel_t>(texVtbl[kGetSurfaceLevelVtableIndex]);
    void* surface = nullptr;
    bool uploaded = false;
    if (SUCCEEDED(getSurfaceLevel(texture, 0, &surface)) && surface) {
        void** surfaceVtbl = *reinterpret_cast<void***>(surface);
        auto lockRect = reinterpret_cast<SurfaceLockRect_t>(surfaceVtbl[kSurfaceLockRectVtableIndex]);
        auto unlockRect = reinterpret_cast<SurfaceUnlockRect_t>(surfaceVtbl[kSurfaceUnlockRectVtableIndex]);
        auto releaseSurface = reinterpret_cast<Release_t>(surfaceVtbl[kSurfaceReleaseVtableIndex]);
        LockedRect locked = {};
        if (SUCCEEDED(lockRect(surface, &locked, nullptr, 0)) && locked.pBits) {
            int copyBytesPerRow = rowBytes < locked.Pitch ? rowBytes : locked.Pitch;
            for (int row = 0; row < rowCount; ++row) {
                memcpy(static_cast<BYTE*>(locked.pBits) + static_cast<size_t>(row) * locked.Pitch,
                       rowData + static_cast<size_t>(row) * rowBytes,
                       static_cast<size_t>(copyBytesPerRow));
            }
            unlockRect(surface);
            uploaded = true;
        }
        releaseSurface(surface);
    }

    if (!uploaded) {
        void** vtbl = *reinterpret_cast<void***>(texture);
        reinterpret_cast<Release_t>(vtbl[kSurfaceReleaseVtableIndex])(texture);
        return nullptr;
    }
    return texture;
}

// Mirrors DrawOptLeftAlignedText's own cache-then-draw shape exactly (see that
// function's own comment for the UV-cropping rationale) -- ioTexture/renderedForBuf/
// ioLastFontHeightPx are caller-owned persistent state (one triplet per distinct
// on-screen text label the caller wants to draw+cache), NOT a shared global -- the
// caller (menu_render.cpp) keeps one of these per parsed itemDef's text field.
void MenuGfx_DrawLeftText(void* device, void*& ioTexture, char* renderedForBuf, size_t renderedForBufSize,
                            int& ioLastFontHeightPx, const char* text, float x, float yCenter,
                            int fontHeightPx, unsigned long argbColor, float scaleX, float scaleY)
{
    if (!EnsureLeftAlignedTextTexture(device, ioTexture, renderedForBuf, renderedForBufSize,
                                        text, ioLastFontHeightPx, fontHeightPx)) return;
    int measuredWidth = MeasureTextWidthPx(text, g_modConfig.overlayFontItalic, fontHeightPx);
    if (measuredWidth <= 0) return;
    constexpr int kTextRenderLeftMarginPx = kTextRenderMarginPx; // matches RenderMaskLuminance's own left inset
    int drawWidthPx = measuredWidth + 12;
    float u0 = static_cast<float>(kTextRenderLeftMarginPx) / static_cast<float>(kTextureWidth);
    float u1 = static_cast<float>(kTextRenderLeftMarginPx + drawWidthPx) / static_cast<float>(kTextureWidth);
    float top = yCenter - static_cast<float>(kTextureHeight) * 0.5f;
    DrawGenericTexturedQuad(device, ioTexture, x * scaleX, top * scaleY,
                              static_cast<float>(drawWidthPx) * scaleX, static_cast<float>(kTextureHeight) * scaleY,
                              static_cast<DWORD>(argbColor), u0, 0.0f, u1, 1.0f, /*premultipliedAlpha=*/false, /*isTextOrGlyph=*/true);
}

int MenuGfx_MeasureTextWidthPx(const char* text, int fontHeightPx)
{
    return MeasureTextWidthPx(text, g_modConfig.overlayFontItalic, fontHeightPx);
}

namespace {

void DrawCustomCursorIfNeeded(void* device)
{
    __try {
        // Debug-freeze override (2026-08-25, direct request: cursor must be
        // available in ACTUAL gameplay while the glyph position editor is active,
        // not just in menus) -- computed up front so every native visFlag/uiState/
        // IsMenuActive gate below can be bypassed by it. The editor is a debug
        // tool, not a normal play state, so it deliberately ignores every one of
        // those normal-play heuristics rather than trying to extend them with
        // another special case.
        bool forceCursorForEditor = SwallowMouseClicksActive();

        int visFlag = 0;
        int uiState = 0;
#if defined(_M_X64) || defined(_WIN64)
        // x64 (2026-09-13 port, known_issues_x64.md issue #1): real signature-
        // scanned equivalents of x86's raw kCursorVisibleFlagAddr/kCursorUiStateAddr
        // addresses below (analog_input_hooks_x64.cpp, DAT_14260506c/DAT_142615b20 --
        // see that file's own "Custom mouse cursor overlay" section for the full
        // discovery trail). Fails closed: if either signature never resolved this
        // session, skip drawing entirely rather than guess -- same posture every
        // other not-yet-fully-proven x64 gate in this file already has. The editor
        // override still works even when the gate itself can't be read (matches
        // x86: the editor is a debug tool that deliberately bypasses this gate, not
        // a consumer of its resolved value).
        bool gateResolved = TryGetCursorGateX64(&visFlag, &uiState);
        if (!forceCursorForEditor && !gateResolved) return;
#else
        constexpr uintptr_t kCursorVisibleFlagAddr = 0x01c00474;
        constexpr uintptr_t kCursorUiStateAddr = 0x01c0ad14;
        visFlag = *reinterpret_cast<int*>(kCursorVisibleFlagAddr);
        uiState = *reinterpret_cast<int*>(kCursorUiStateAddr);
#endif
        // Live-reported 2026-08-02: with the input-method gating now working
        // correctly, a keyboard/mouse player sees the cursor persist through
        // ACTIVE gameplay (not just menus/pause) -- meaning the uiState exclusion
        // list below (0/6/10, guessed at issue #52's own original implementation)
        // never actually covered "ordinary live gameplay, no menu open" as its own
        // distinct state, and this was never solo-vs-co-op specific -- the
        // controller-priority hiding was just masking it for controller players the
        // whole time. Change-triggered logging (not gated on visFlag/uiState
        // passing, so it also logs the exact moment either one changes) to capture
        // real values during a live "cursor incorrectly showing mid-gameplay" repro
        // before guessing at another exclusion value.
        {
            // Rate-limited on top of the dedup key below (2026-09-13, live-reported
            // "we are logging too much again" -- re_notes/known_issues_x64.md's
            // logging-volume round): visFlag/uiState are a real native-engine read,
            // exactly the class of value this project's own [manual-glyph-diag] fix
            // (analog_input_hooks.cpp, 2026-09-05) already found CAN legitimately
            // flap frame-to-frame and defeat a pure change-detection dedup. Same
            // 250ms floor, same reasoning: still catches every genuine state change
            // promptly, bounds worst-case volume to 4/sec regardless of how often
            // this draw path runs.
            static int s_lastLoggedVisFlag = -1;
            static int s_lastLoggedUiState = -1;
            static DWORD s_lastCursorGateLogMs = 0;
            DWORD nowMsGate = GetTickCount();
            bool gateChanged = (visFlag != s_lastLoggedVisFlag ||
                                 (visFlag != 0 && uiState != s_lastLoggedUiState));
            if (gateChanged && (nowMsGate - s_lastCursorGateLogMs) >= 250) {
                s_lastLoggedVisFlag = visFlag;
                s_lastLoggedUiState = visFlag != 0 ? uiState : s_lastLoggedUiState;
                s_lastCursorGateLogMs = nowMsGate;
                char buf[96];
                sprintf_s(buf, "[cursor-gate-diag] visFlag=%d uiState=%d t=%lu", visFlag,
                          visFlag != 0 ? uiState : -1, nowMsGate);
                LogFromController(buf);
            }
        }
        if (!forceCursorForEditor && visFlag == 0) return;
        if (!forceCursorForEditor && (uiState == 0 || uiState == 6 || uiState == 10)) return;
        // Real fix (2026-08-02): a live capture showed uiState taking on several
        // values during ordinary active gameplay (1, 9 -- held 20+ seconds straight
        // -- and 2) that were never in the exclusion list above, and guessing more
        // magic numbers one at a time is a losing game. Require this project's own
        // already-proven-reliable "a real menu is open" signal instead (the same one
        // every corner hint/ESC-forward call already trusts) -- ordinary gameplay
        // reliably reads false here regardless of what uiState happens to be.
        //
        // x64 NOTE (2026-09-13, found while porting the cursor gate above):
        // IsMenuActive_Exported() itself is an x86-only real read (analog_input_hooks.cpp's
        // IsMenuActive()) that unconditionally returns false as its x64 stub (2026-09-04
        // crash fix, never since replaced there) -- calling it unguarded here would have
        // made this whole function a no-op on x64 outside the glyph editor (forceCursorForEditor
        // aside, "!forceCursorForEditor && !IsMenuActive_Exported()" is always true when the
        // stub always reports false, so this would return every single call). Use the REAL,
        // already-resolved x64 equivalent (IsMenuActiveX64_Exported, analog_input_hooks_x64.cpp)
        // on that platform instead -- same bit, same struct, already proven live for Pause/
        // motion-blur/FSR gating this session.
        //
        // MAIN-MENU FIX (2026-09-14, live report "i dont see our custom mouse cursor
        // in game just the default one," confirmed via direct log correlation to be
        // the true main menu specifically, not pause -- known_issues_x64.md's
        // "custom mouse cursor doesn't show at the MAIN MENU" round): a fresh Ghidra
        // decompile of DAT_1406e2550's real writer (FUN_14007f3b0, x64's confirmed
        // structural equivalent of x86's 0xB36210 gate) traced through its ONE real
        // caller path with a static call graph (FUN_14029f3f0, the confirmed x64
        // SetMenuState equivalent of x86's FUN_004396d0) -- every one of its real
        // menu-opening cases (pausedmenu=2, briefing=6, victoryscreen=7, pregame=3,
        // endofgame=4, coop_lobby=0xb, levels_challenge=0xc, main_specops=0xe) has a
        // real static call site passing that literal mode value, confirmed via
        // FindCallers.java -- EXCEPT case 0xd ("main_text", the real native main-menu
        // screen name, confirmed via RawStringScan.java to have exactly ONE reference
        // in the whole binary: the switch case itself), which has ZERO static callers
        // anywhere in iw5sp.exe. This matches the live evidence exactly (the gate read
        // 0x0 continuously while genuinely at the main menu) -- the true main menu
        // does not appear to be reachable through this dispatcher/gate-setter on this
        // build, so DAT_1406e2550 bit 0x10 never gets set there. Cross-checked against
        // x86: x86's OWN structurally-equivalent gate (IsMenuActive(), 0x10 @
        // 0xB36210) is CONFIRMED via live playtest (known_issues.md issue #22, D-pad+A
        // menu navigation) to correctly read true at the real main menu -- so this is
        // a genuine x64-specific gap, not a pre-existing x86 limitation inherited here.
        //
        // Real fix: OR in GetMenuStackDepthX64_Exported() > 0 -- the real native
        // menu-stack-depth primitive (ctx+0x14C0, independently confirmed via two
        // decompiled consumers, FUN_1402aaa80/FUN_1402ad530), already relied on
        // elsewhere in this codebase for real, live-confirmed gating (the x64 Custom
        // Options screen's own open-trigger and the highlighted-item A-glyph/F2-F3
        // glyph editor both consume it via TryGetRealFocusedGroupAndIndexX64/
        // GetMenuStackDepthX64_Exported, 2026-09-12) and structurally identical to
        // x86's own GetMenuStackDepth(), which x86's known_issues.md explicitly
        // documents as staying nonzero at the true main menu ("the main menu itself
        // already sits nested below a root/splash screen," issue #51). This is a
        // real, precedented, already-proven-elsewhere signal, not a fresh guess --
        // but this specific consumer (gating the cursor) has NOT been independently
        // live-tested yet; next playtest should confirm both that the cursor now
        // shows at the main menu AND that it does not regress by appearing during
        // ordinary active gameplay (the visFlag/uiState/IsControllerActiveInputMethod
        // checks around this block stay in place unchanged and are the real
        // second line of defense against that).
#if defined(_M_X64) || defined(_WIN64)
        bool anyNativeMenuActive = IsMenuActiveX64_Exported() || GetMenuStackDepthX64_Exported() > 0;
        if (!forceCursorForEditor && !anyNativeMenuActive) return;
#else
        if (!forceCursorForEditor && !IsMenuActive_Exported()) return;
#endif

        // BUG-004 co-op report (2026-08-02): the native visFlag/uiState combo above
        // can consider the cursor "visible" during co-op-only states (e.g. co-op's own
        // nameplate display) even when the player is actively on a controller with no
        // real mouse/keyboard input at all -- something solo play never triggers.
        //
        // FIRST ATTEMPT (same day) compared GetLastMouseMoveTickMs() vs.
        // GetLastControllerActivityTickMs() and drew whichever was more recent --
        // live-reported to flicker constantly during actual gameplay. Root cause,
        // reasoned from the symptom rather than re-guessed: this native visFlag/
        // uiState pair is exactly the same state this project suspects drives real
        // mouse behavior natively (e.g. any native cursor-clamping/repositioning
        // while "visible"), so treating mouse-move recency as a proxy for "the user
        // touched the mouse" is contaminated by the SAME native cursor logic this
        // whole check exists to override -- a race between two signals where one
        // side can be artificially refreshed by the very state being tested was
        // never going to be stable.
        //
        // FIX: make controller activity a plain, one-sided override with a short
        // decay window, not a comparison. As long as the controller was used within
        // the last kRecentControllerActivityMs, hide the cursor outright, full stop
        // -- immune to whatever the mouse-move timestamp is doing. Only once the
        // controller has been silent for that whole window does this fall through
        // to the native flags again (covers genuine keyboard/mouse play).
        //
        // Live-reported same day, round 2: the cursor came back "too fast" after
        // using the controller -- this check alone only asked "has the controller
        // been quiet for a bit," it never actually required genuine mouse movement
        // to have happened, so a normal brief pause in stick/button input (routine
        // during real gameplay -- aiming without moving, a half-second decision
        // pause) was enough to bring it back with a stale mouse position. Fixed at
        // the source: WM_MOUSEMOVE now applies a real pixel deadzone
        // (d3d9_hook.cpp, kMouseMoveDeadzonePx) before ever updating
        // GetLastMouseMoveTickMs(), filtering out any native engine-driven
        // snap/clamp along with genuine sensor jitter -- so it's now safe to also
        // require the mouse timestamp to be newer than the controller's last real
        // touch, not just require silence.
        //
        // User-requested (2026-08-02): this exact decision is now shared with the
        // glyph-hint overlays too (analog_input_hooks.cpp's ShouldDrawGlyphOverlay)
        // -- console never shows a mouse cursor and button-prompt glyphs at once,
        // and neither should this project. Single shared function
        // (controller_input.cpp's IsControllerActiveInputMethod) so the two
        // systems can never disagree about which input method is active.
        if (!forceCursorForEditor && IsControllerActiveInputMethod()) return;

        int mouseX = 0, mouseY = 0;
        if (!GetLastMouseMoveClientPos(mouseX, mouseY)) return;

        // Live-confirmed 2026-08-01 (two-point corner calibration: both cursors
        // overlap correctly at the top-left corner, but diverge by a consistent
        // ~1.33x -- exactly 4/3 -- toward the bottom-right): WM_MOUSEMOVE's lParam
        // is reported relative to the game WINDOW's own real client size, which is
        // NOT the same as the D3D9 device's actual render-target (viewport) size --
        // this engine renders to a smaller/different-sized backbuffer than the
        // window it's displayed in (an old stretch-blit-to-fill-the-window
        // technique). Two earlier theories were wrong: the internal DAT_01c00468/
        // 046c globals (unknown coordinate space) and a naive GetResolutionScale
        // multiply (that scale is always 1.0 when the viewport already matches
        // 1920x1080 -- it does nothing for THIS specific window-vs-viewport gap).
        // The correct fix: measure the real window client rect directly and scale
        // by (viewport size / window client size), not by any 1920x1080 assumption.
        int rawMouseX = mouseX, rawMouseY = mouseY;
        HWND hwnd = GetGameWindow();
        RECT clientRect{};
        bool gotRatio = false;
        int windowW = 0, windowH = 0, viewportW = 0, viewportH = 0;
        if (hwnd && GetClientRect(hwnd, &clientRect) &&
            (clientRect.right - clientRect.left) > 0 && (clientRect.bottom - clientRect.top) > 0) {
            windowW = clientRect.right - clientRect.left;
            windowH = clientRect.bottom - clientRect.top;
            GetRealScreenSize(device, viewportW, viewportH);
            mouseX = static_cast<int>(mouseX * (static_cast<float>(viewportW) / static_cast<float>(windowW)));
            mouseY = static_cast<int>(mouseY * (static_cast<float>(viewportH) / static_cast<float>(windowH)));
            gotRatio = true;
        }
        POINT pt{ mouseX, mouseY };

        // Live-reported 2026-08-08: "our mouse doesn't scale correctly either...way
        // off, unusable" at non-16:9. This code path's own math (a plain window-
        // client-to-viewport ratio) doesn't obviously depend on any 1920x1080/aspect
        // assumption at all, so a blind fix risks repeating this same session's
        // earlier wrong turns (the viewport-swap attempt, confidently asserted then
        // confirmed worse live). Logging every real input to this calculation
        // instead, deduped by value so it only fires on real change -- the next
        // repro's proxy_d3d9.log will show directly which of these numbers is
        // actually wrong (raw WM_MOUSEMOVE pos vs. window rect vs. viewport size vs.
        // the final scaled result) rather than guessing further.
        {
            // Rate-limited on top of the dedup key below (2026-09-13, live-reported
            // "we are logging too much again" -- re_notes/known_issues_x64.md's
            // logging-volume round). CONFIRMED GAP, not just a candidate: rawMouseX/
            // rawMouseY are fed straight from WM_MOUSEMOVE, so they change on
            // essentially every frame of real mouse movement -- pure change-detection
            // dedup does nothing to bound volume while the player is actually moving
            // the mouse (the exact scenario this draw path exists for, since it only
            // runs while the custom cursor is shown). Same [manual-glyph-diag]-
            // established 250ms floor as the [cursor-gate-diag] fix right above.
            static int s_lastLoggedRawX = -999999, s_lastLoggedRawY = -999999;
            static int s_lastLoggedFinalX = -999999, s_lastLoggedFinalY = -999999;
            static DWORD s_lastCursorPosLogMs = 0;
            DWORD nowMsPos = GetTickCount();
            bool posChanged = (rawMouseX != s_lastLoggedRawX || rawMouseY != s_lastLoggedRawY ||
                pt.x != s_lastLoggedFinalX || pt.y != s_lastLoggedFinalY);
            if (posChanged && (nowMsPos - s_lastCursorPosLogMs) >= 250) {
                s_lastLoggedRawX = rawMouseX; s_lastLoggedRawY = rawMouseY;
                s_lastLoggedFinalX = pt.x; s_lastLoggedFinalY = pt.y;
                s_lastCursorPosLogMs = nowMsPos;
                char buf[224];
                sprintf_s(buf, "[cursor-pos-diag] raw=(%d,%d) window=%dx%d viewport=%dx%d gotRatio=%d -> final=(%d,%d)",
                           rawMouseX, rawMouseY, windowW, windowH, viewportW, viewportH, gotRatio ? 1 : 0, pt.x, pt.y);
                LogFromController(buf);
            }
        }

        void* texture = nullptr;
        int texW = 0, texH = 0;
        if (!GetOrLoadGlyphIconTexture(device, "cursor_arrow", texture, texW, texH)) return;

        float scaleX = 1.0f, scaleY = 1.0f;
        GetResolutionScale(device, scaleX, scaleY);
        // Live-reported 2026-08-01: needed to be roughly 2.5x bigger than the first
        // attempt (32 design px). Re-cropped since then to pin the tip exactly at
        // (0,0) (see cursor_arrow.png's own generation notes) -- no longer square
        // (80x128 native), so scale by HEIGHT and derive width from the texture's
        // own real aspect ratio rather than stretching it back to square.
        constexpr float kCursorDesignHeight = 80.0f;
        float drawH = kCursorDesignHeight * scaleY;
        float drawW = texH > 0 ? drawH * (static_cast<float>(texW) / static_cast<float>(texH)) : drawH;
        // The source art's hotspot (the arrow's actual click point) sits at its own
        // top-left corner (confirmed during cropping -- the tip is right at the
        // image edge with only a few pixels of margin), so the real cursor position
        // maps directly to the quad's top-left with no centering offset needed.
        DrawGenericTexturedQuad(device, texture, static_cast<float>(pt.x), static_cast<float>(pt.y), drawW, drawH,
                                  0xFFFFFFFF, 0.0f, 0.0f, 1.0f, 1.0f, /*premultipliedAlpha=*/true);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        // Never let a bad read of these fixed addresses (e.g. too early in boot,
        // before the real UI system has initialized them) crash the game.
    }
}

// ---- IDirect3DDevice9::Reset hook (2026-07-31, live-reported CRITICAL bug) --------
//
// User report: "changing display mode crashes the whole game." This project creates
// several textures of its own (the toast, hint prefix/suffix, cached glyph icons, the
// debug marker) via CreateTexture in D3DPOOL_MANAGED -- normally the D3D9 runtime
// keeps a system-memory backup of MANAGED resources and re-uploads them across a
// Reset() automatically, with no explicit handling required. This project never
// participated in that lifecycle at all before now (no Reset hook existed) -- purely
// as a defensive fix (not yet confirmed as the exact root cause, since reproducing
// and live-debugging the actual crash wasn't done first): release every texture this
// project owns immediately BEFORE the real Reset() runs, and let them lazily recreate
// on next use afterward (EnsureTextTexture/EnsureLeftAlignedTextTexture/
// GetOrLoadGlyphIconTexture/EnsureDebugMarkerTexture already all check for a null
// pointer and recreate on demand -- no new "on reset" rebuild path needed, just
// clearing the stale handles is enough). If this doesn't fully resolve the crash,
// the next step is a real live-debugger repro (x32dbg) to get the actual fault
// address rather than guessing further.
typedef HRESULT(WINAPI* Reset_t)(void* This, void* pPresentationParameters);
Reset_t g_origReset = nullptr;

// Forward decls -- real definitions sit right before DrawBuildWatermark/
// DrawTextureCacheStatusBar further down this file (they need to be visible
// to those two draw functions directly, so they aren't declared up here
// instead). See those definitions' own comments for the real device-
// recreation stale-pointer bug this closes.
extern void* g_buildWatermarkTexture;
extern char g_buildWatermarkRenderedFor[128];
extern int g_buildWatermarkLastFontHeight;
extern void* g_buildStatusTexture;
extern char g_buildStatusRenderedFor[96];
extern int g_buildStatusLastFontHeight;
extern void* g_testConfigNoticeTexture;
extern char g_testConfigNoticeRenderedFor[64];
extern int g_testConfigNoticeLastFontHeight;
extern void* g_textureCacheStatusBarTexture;
extern char g_textureCacheStatusBarRenderedFor[256];
extern int g_textureCacheStatusBarLastFontHeight;

// Ray tracing debug view (2026-12-09): the traced image (rt_debug_x64.cpp) uploaded to a
// texture and drawn over the whole frame. Released with the other cached textures so a
// recreated device never sees a stale pointer.
void* g_rtDebugTexture = nullptr;
int g_rtDebugTextureW = 0;
int g_rtDebugTextureH = 0;

void DrawRtDebugOverlay(void* device)
{
#if defined(_M_X64) || defined(_WIN64)
    const uint32_t* pixels = nullptr;
    int w = 0, h = 0;
    if (!device || !RtDebugGetImageX64(&pixels, &w, &h)) return;
    void** deviceVtbl = *reinterpret_cast<void***>(device);
    if (g_rtDebugTexture && (g_rtDebugTextureW != w || g_rtDebugTextureH != h)) {
        void** vtbl = *reinterpret_cast<void***>(g_rtDebugTexture);
        reinterpret_cast<Release_t>(vtbl[kSurfaceReleaseVtableIndex])(g_rtDebugTexture);
        g_rtDebugTexture = nullptr;
    }
    if (!g_rtDebugTexture) {
        auto createTexture = reinterpret_cast<CreateTexture_t>(deviceVtbl[kCreateTextureVtableIndex]);
        if (FAILED(createTexture(device, static_cast<UINT>(w), static_cast<UINT>(h), 1, 0, kD3DFMT_A8R8G8B8,
                                 kD3DPOOL_MANAGED, &g_rtDebugTexture, nullptr)) || !g_rtDebugTexture) {
            g_rtDebugTexture = nullptr;
            return;
        }
        g_rtDebugTextureW = w;
        g_rtDebugTextureH = h;
    }
    void** texVtbl = *reinterpret_cast<void***>(g_rtDebugTexture);
    auto getSurfaceLevel = reinterpret_cast<GetSurfaceLevel_t>(texVtbl[kGetSurfaceLevelVtableIndex]);
    void* surface = nullptr;
    if (FAILED(getSurfaceLevel(g_rtDebugTexture, 0, &surface)) || !surface) return;
    void** surfaceVtbl = *reinterpret_cast<void***>(surface);
    auto lockRect = reinterpret_cast<SurfaceLockRect_t>(surfaceVtbl[kSurfaceLockRectVtableIndex]);
    auto unlockRect = reinterpret_cast<SurfaceUnlockRect_t>(surfaceVtbl[kSurfaceUnlockRectVtableIndex]);
    auto releaseSurface = reinterpret_cast<Release_t>(surfaceVtbl[kSurfaceReleaseVtableIndex]);
    LockedRect locked = {};
    bool uploaded = false;
    if (SUCCEEDED(lockRect(surface, &locked, nullptr, 0)) && locked.pBits) {
        const size_t rowBytes = static_cast<size_t>(w) * 4;
        for (int row = 0; row < h; ++row)
            memcpy(static_cast<BYTE*>(locked.pBits) + static_cast<size_t>(row) * locked.Pitch,
                   pixels + static_cast<size_t>(row) * w, rowBytes);
        unlockRect(surface);
        uploaded = true;
    }
    releaseSurface(surface);
    if (!uploaded) return;
    float scaleX = 1.0f, scaleY = 1.0f;
    GetResolutionScale(device, scaleX, scaleY);
    DrawGenericTexturedQuad(device, g_rtDebugTexture, 0.0f, 0.0f, 1920.0f * scaleX, 1080.0f * scaleY);
#else
    (void)device;
#endif
}

void ReleaseAllCachedTextures()
{
#if defined(_M_X64) || defined(_WIN64)
    EngineGlyphs_ReleaseTexturesX64();
#endif
    auto releaseIfSet = [](void*& tex) {
        if (!tex) return;
        void** vtbl = *reinterpret_cast<void***>(tex);
        reinterpret_cast<Release_t>(vtbl[kSurfaceReleaseVtableIndex])(tex);
        tex = nullptr;
    };
    // CRASH FIX (2026-08-08, found via a general rendering-code health audit, same bug
    // class as the already-fixed g_optBlurPixelShader crash above): g_optWhiteTexture
    // (the general-purpose 1x1 white fill texture nearly every solid-fill quad in the
    // ENTIRE custom Options screen draws with -- background panel, row highlights,
    // sliders, toggle switches, drag handles, leader lines, drilldown boxes) and EVERY
    // TextTexCache instance added during the Options-screen expansion were never once
    // added here. EnsureWhiteTexture/EnsureLeftAlignedTextTexture's own cache-hit fast
    // paths (`if (texture) return true;`) trust a non-null handle forever, with zero
    // device-recreation invalidation -- after a full device recreation (the same
    // `vid_restart` scenario the blur-shader crash above was caused by), every one of
    // these would bind a texture handle belonging to a destroyed device on the very
    // next frame the Options screen (or anything using these shared caches) draws.
    // Likely a BIGGER real-world crash risk than the blur-shader one, since these are
    // used far more widely (nearly everything the Options screen draws, not just its
    // background blur). releaseIfSetTextCache also clears renderedFor so the next draw
    // call sees this as "never rendered" and recreates from scratch, same convention
    // every other TextTexCache-consuming draw function already relies on.
    auto releaseIfSetTextCache = [&](TextTexCache& cache) {
        releaseIfSet(cache.texture);
        cache.renderedFor[0] = '\0';
        cache.lastFontHeightPx = 0;
    };
    releaseIfSet(g_optWhiteTexture);
    for (auto& c : g_optRowLabelCache) releaseIfSetTextCache(c);
    for (auto& c : g_optRowValueCache) releaseIfSetTextCache(c);
    for (auto& c : g_tabBarCache) releaseIfSetTextCache(c);
    releaseIfSetTextCache(g_optTitleCache);
    releaseIfSetTextCache(g_optDescCache);
    releaseIfSetTextCache(g_optScrollUpHintCache);
    releaseIfSetTextCache(g_optScrollDownHintCache);
    releaseIfSetTextCache(g_optCornerBackCache);
    releaseIfSetTextCache(g_optRebindPromptTitleCache);
    releaseIfSetTextCache(g_optRebindPromptSubtitleCache);
    releaseIfSetTextCache(g_optApplyPromptTitleCache);
    releaseIfSetTextCache(g_optApplyYesCache);
    releaseIfSetTextCache(g_optApplyNoCache);
    for (auto& c : g_diagLabelCache) releaseIfSetTextCache(c);
    for (auto& c : g_diagEditHandleLabelCache) releaseIfSetTextCache(c);
    releaseIfSet(g_textTexture);
    g_textureRenderedFor[0] = '\0';
    releaseIfSet(g_warningTextTexture);
    g_warningTextureRenderedFor[0] = '\0';
    for (auto& slot : g_gameplayHintSlots) {
        releaseIfSet(slot.prefixTexture);
        slot.prefixRenderedFor[0] = '\0';
        releaseIfSet(slot.suffixTexture);
        slot.suffixRenderedFor[0] = '\0';
        releaseIfSet(slot.topLineTexture);
        slot.topLineRenderedFor[0] = '\0';
    }
    releaseIfSet(g_debugMarkerTexture);
    for (int i = 0; i < g_glyphIconCacheCount; ++i) {
        releaseIfSet(g_glyphIconCache[i].texture);
    }
    g_glyphIconCacheCount = 0;
    for (auto& slot : g_menuHintSlots) {
        releaseIfSet(slot.prefixTexture);
        slot.prefixRenderedFor[0] = '\0';
        releaseIfSet(slot.suffixTexture);
        slot.suffixRenderedFor[0] = '\0';
    }
    // g_optBlurTexture (2026-08-05) is D3DPOOL_DEFAULT, unlike every texture above --
    // MUST be released before a real Reset() (D3D9 requirement), and unlike MANAGED-
    // pool textures, won't silently survive a device recreation either -- see its own
    // header comment for why.
    releaseIfSet(g_optBlurTexture);
    // CRASH FIX (2026-08-06, live-reported: "after restarting the device for a
    // settings change, if you reopen the pause menu it crashes mw3 entirely").
    // g_optBlurPixelShader was deliberately NOT released here when it was added --
    // the reasoning ("a shader object is not D3DPOOL-based and is not invalidated by
    // Reset()") is correct for a real IDirect3DDevice9::Reset() on the SAME device,
    // but this function is ALSO called from OnDeviceRecreated() (Hook_CreateDevice's
    // own "no Reset() call seen, the whole device got destroyed and recreated from
    // scratch" path -- exactly what a real `vid_restart` after a staged Advanced
    // Video setting fires, see CommitStagedSettings). A shader object belongs to the
    // device that created it; once THAT device is destroyed, the shader handle is a
    // dangling reference to freed memory, not merely "different" -- EnsureBlurShader
    // saw the stale non-null pointer, assumed it was still valid, and skipped
    // recreating it for the new device, so the very next DrawBlurredBackgroundRegion
    // call (opening the pause menu) called SetPixelShader on the NEW device with a
    // shader handle from the OLD, already-destroyed one. Released unconditionally
    // here (cheap to recreate -- a 34-instruction shader, EnsureBlurShader already
    // recreates it lazily on next use) rather than trying to distinguish the two
    // real-Reset-vs-full-recreate cases, since correctness matters far more than
    // avoiding one redundant CreatePixelShader call on an ordinary Reset.
    releaseIfSet(g_optBlurPixelShader);
    // Phase A (visual-suite plan) full-screen capture texture -- same D3DPOOL_DEFAULT
    // lifecycle as g_optBlurTexture above, same reasoning applies: must be released
    // before Reset() and won't survive a full device recreation on its own.
    releaseIfSet(g_fullscreenCaptureTexture);
    ReleaseSmaaResources(); // SMAA render targets/shaders are D3DPOOL_DEFAULT / device-bound, same lifecycle
    g_fullscreenCaptureTexW = 0;
    g_fullscreenCaptureTexH = 0;
    // Same device-bound-shader reasoning as g_optBlurPixelShader above -- released
    // unconditionally so EnsureFullscreenPassthroughShader recreates it for whichever
    // device (same or new) is actually current on next use.
    releaseIfSet(g_fullscreenPassthroughPixelShader);
    // Phase B's own RCAS shader, same device-bound-resource reasoning. Also resets
    // the cached device-caps check (g_fsrRcasDeviceCapsChecked) so a real device
    // recreation re-validates PixelShaderVersion rather than trusting a stale
    // result from a possibly-different device.
    releaseIfSet(g_fsrRcasPixelShader);
    g_fsrRcasDeviceCapsChecked = false;
    g_fsrRcasDeviceSupportsPS3 = false;
    // Phase E's own motion-blur shader, same device-bound-resource reasoning.
    releaseIfSet(g_motionBlurPixelShader);
    // g_screenVertexDeclaration's own releaseIfSet call REMOVED 2026-08-28
    // along with the SetVertexDeclaration-based fix itself -- see
    // DrawFullScreenPass's own header comment and known_issues.md issue
    // #100 for the real crash this caused and the current state.

    // Real bug fix (2026-09-29) -- see these globals' own definitions
    // (right before DrawBuildWatermark/DrawTextureCacheStatusBar) for the
    // full incident.
    releaseIfSet(g_buildWatermarkTexture);
    g_buildWatermarkRenderedFor[0] = '\0';
    g_buildWatermarkLastFontHeight = 0;
    releaseIfSet(g_buildStatusTexture);
    g_buildStatusRenderedFor[0] = '\0';
    g_buildStatusLastFontHeight = 0;
    releaseIfSet(g_testConfigNoticeTexture);
    g_testConfigNoticeRenderedFor[0] = '\0';
    g_testConfigNoticeLastFontHeight = 0;
    releaseIfSet(g_textureCacheStatusBarTexture);
    g_textureCacheStatusBarRenderedFor[0] = '\0';
    g_textureCacheStatusBarLastFontHeight = 0;
    releaseIfSet(g_rtDebugTexture);
    g_rtDebugTextureW = g_rtDebugTextureH = 0;
}

} // namespace -- closes the file-wide anonymous namespace (see the matching close's
                  // own comment further up this file for why) -- InvalidateText...
                  // needs real external linkage (mod_config.cpp calls it). Reopened
                  // right after this function ends, below.

// See overlay_hud.h's own comment for the bug this fixes. Deliberately narrower than
// ReleaseAllCachedTextures(false) above -- only releases actual TEXT caches, not
// g_optWhiteTexture/g_optBlurTexture/g_optBlurPixelShader/g_debugMarkerTexture
// (none of those are text, none are affected by a font-family/italic config change,
// and the blur shader specifically is now eagerly prewarmed at device-creation time
// -- see PrewarmGlyphIconTextures's own comment -- releasing it here would silently
// undo that prewarm until the next device-creation event, reintroducing the exact
// shader-compile-stutter class that prewarm exists to prevent, the next time the
// Options screen's blur happened to be needed after an unrelated font-only reload).
void InvalidateTextTextureCachesOnConfigChange()
{
    auto releaseIfSet = [](void*& tex) {
        if (!tex) return;
        void** vtbl = *reinterpret_cast<void***>(tex);
        reinterpret_cast<Release_t>(vtbl[kSurfaceReleaseVtableIndex])(tex);
        tex = nullptr;
    };
    auto releaseIfSetTextCache = [&](TextTexCache& cache) {
        releaseIfSet(cache.texture);
        cache.renderedFor[0] = '\0';
        cache.lastFontHeightPx = 0;
    };
    for (auto& c : g_optRowLabelCache) releaseIfSetTextCache(c);
    for (auto& c : g_optRowValueCache) releaseIfSetTextCache(c);
    for (auto& c : g_tabBarCache) releaseIfSetTextCache(c);
    releaseIfSetTextCache(g_optTitleCache);
    releaseIfSetTextCache(g_optDescCache);
    releaseIfSetTextCache(g_optScrollUpHintCache);
    releaseIfSetTextCache(g_optScrollDownHintCache);
    releaseIfSetTextCache(g_optCornerBackCache);
    releaseIfSetTextCache(g_optRebindPromptTitleCache);
    releaseIfSetTextCache(g_optRebindPromptSubtitleCache);
    releaseIfSetTextCache(g_optApplyPromptTitleCache);
    releaseIfSetTextCache(g_optApplyYesCache);
    releaseIfSetTextCache(g_optApplyNoCache);
    for (auto& c : g_diagLabelCache) releaseIfSetTextCache(c);
    for (auto& c : g_diagEditHandleLabelCache) releaseIfSetTextCache(c);
    releaseIfSet(g_textTexture);
    g_textureRenderedFor[0] = '\0';
    releaseIfSet(g_warningTextTexture);
    g_warningTextureRenderedFor[0] = '\0';
    for (auto& slot : g_gameplayHintSlots) {
        releaseIfSet(slot.prefixTexture);
        slot.prefixRenderedFor[0] = '\0';
        releaseIfSet(slot.suffixTexture);
        slot.suffixRenderedFor[0] = '\0';
        releaseIfSet(slot.topLineTexture);
        slot.topLineRenderedFor[0] = '\0';
    }
    for (auto& slot : g_menuHintSlots) {
        releaseIfSet(slot.prefixTexture);
        slot.prefixRenderedFor[0] = '\0';
        releaseIfSet(slot.suffixTexture);
        slot.suffixRenderedFor[0] = '\0';
    }
    ClearMeasureTextWidthCache(); // 2026-08-25 -- see its own comment; a font change
                                   // would otherwise leave stale widths cached against
                                   // the OLD font family/italic/height.
    LogFromController("[overlay-hud] config hot-reload -- invalidated all cached text textures");
}

namespace { // reopens -- everything from here back to this file's own real close
            // stays internal-linkage exactly as before this edit.

HRESULT WINAPI Hook_Reset(void* device, void* pPresentationParameters)
{
#if defined(_M_X64) || defined(_WIN64)
    RtReleaseViewmodelResourcesX64(); // default-pool depth copy: gone before the device resets
    NcpPluginRaiseDeviceResetX64(device); // plugins drop their default-pool resources too
#endif
    LogFromController("[overlay-hud] Reset() called -- releasing this project's own cached textures first");
    ReleaseAllCachedTextures();
    HRESULT hr = g_origReset(device, pPresentationParameters);
    char buf[96];
    sprintf_s(buf, "[overlay-hud] real Reset() returned hr=0x%08lX", hr);
    LogFromController(buf);
    return hr;
}

// FpsLimitEnabled/FpsLimitTargetFps/FpsLimitEnhancementsOnly (2026-08-27) --
// built, live-tested same night, FAILED (real added input latency + bad
// pacing) and REMOVED entirely. The wait was placed right after the real
// EndScene call returns, assumed to be effectively "post-Present" -- very
// likely wrong: EndScene and the real Present call are probably two separate
// D3D9 calls, with Present invoked by the game's own loop AFTER EndScene
// returns, meaning the wait actually landed BEFORE the real display event (a
// front-edge wait holding an already-rendered frame back, not the intended
// back-edge one). See known_issues.md issue #99 for the full trail. Use an
// external limiter (RivaTuner Statistics Server) instead -- do not
// reintroduce this without first confirming the real EndScene/Present call
// separation and redesigning the wait's placement accordingly.

// ---- Pre-1.0 dev-build watermark (2026-09-22) ---------------------------------------------------------------------
// Small, ~70%-opacity, bottom-right build stamp on every frame -- same idea as Fortnite/Rocket League's dev-build
// corner text, derived from (build date - release version/commit), not hand-maintained (see GetBuildWatermarkString,
// mod_config.cpp). REMOVE ENTIRELY once 1.0 ships (see CLAUDE.md/AGENTS.md "pre-1.0" rule); every pre-1.0 version
// must carry it, so this call is intentionally unconditional -- no config toggle.
// MW32011NCP, 2026-09-24: real external-linkage accessor into
// analog_input_hooks_x64.cpp's own anonymous-namespace jitter-probe state
// (returns nullptr when the probe is off). See its own header comment for
// the full rationale. REVISED same day -- one fixed candidate per process
// launch now (see g_modConfig.projectionMatrixJitterProbeCandidateIndex),
// no more active/clean phase to track.
#if defined(_M_X64) || defined(_WIN64)
extern "C" const char* GetCurrentJitterProbeCandidateNameX64();
#endif

// MW32011NCP, 2026-09-24: draws the currently selected jitter-probe
// candidate name in large, bright text top-center of the screen -- pure
// RE-verification tooling (see ProjectionMatrixJitterProbeEnabled's own
// comment, mod_config.h). Draws every frame the probe is enabled; a no-op
// (single accessor call, no texture work) the rest of the time.
void DrawJitterProbeOverlayIfEnabled(void* device)
{
#if defined(_M_X64) || defined(_WIN64)
    const char* candidateName = GetCurrentJitterProbeCandidateNameX64();
    if (!candidateName) return;

    float scaleX = 1.0f, scaleY = 1.0f;
    GetResolutionScale(device, scaleX, scaleY);
    static void* s_jpTexture = nullptr;
    static char s_jpRenderedFor[128] = "";
    static int s_jpLastFontHeight = 0;
    constexpr int kJpFontHeightPx = 42;
    char text[160];
    sprintf_s(text, "JITTER PROBE: %s", candidateName);
    if (!EnsureLeftAlignedTextTexture(device, s_jpTexture, s_jpRenderedFor, sizeof(s_jpRenderedFor), text,
                                       s_jpLastFontHeight, kJpFontHeightPx, FontRole::Default))
        return;
    const int widthPx = MeasureTextWidthPx(text, g_modConfig.overlayFontItalic, kJpFontHeightPx, FontRole::Default);
    const float jpScale = static_cast<float>(kJpFontHeightPx) / 20.0f;
    const float drawX = (1920.0f - static_cast<float>(widthPx)) * 0.5f; // horizontally centered, 1920x1080 design space
    constexpr float kJpTopMarginPx = 60.0f;
    constexpr DWORD kJpColor = 0xFFFF3030u; // bright red, fully opaque -- unmissable
    DrawGenericTexturedQuad(device, s_jpTexture, drawX * scaleX, kJpTopMarginPx * scaleY,
                              static_cast<float>(kTextureWidth) * scaleX * jpScale,
                              static_cast<float>(kTextureHeight) * scaleY * jpScale,
                              kJpColor, 0.0f, 0.0f, 1.0f, 1.0f, /*premultipliedAlpha=*/true, /*isTextOrGlyph=*/true);
#else
    (void)device;
#endif
}

// Real bug fix (2026-09-29): these were function-local `static` variables --
// invisible to ReleaseAllCachedTextures (which only knows about file-scope
// globals it's told to iterate), so after a real device recreation (this
// engine destroys and fully recreates the D3D9 device on any display-mode
// change, e.g. fullscreen<->windowed-borderless -- see Hook_CreateDevice's
// own comment) this texture kept a stale pointer into the just-destroyed
// device. Live-reported crash chain this closes: a display-mode switch
// triggering the device recreation, followed by "Direct3DDevice9::Present
// failed: Unspecified error" and/or an outright crash on the very next
// frame this stale texture got bound. Hoisted to file scope so
// ReleaseAllCachedTextures can null them out on every real recreation, same
// as every other cached texture in this file.
void* g_buildWatermarkTexture = nullptr;
char g_buildWatermarkRenderedFor[128] = "";
int g_buildWatermarkLastFontHeight = 0;
// The version-status line drawn just above the watermark ("Status: LTS candidate", from versions.json).
void* g_buildStatusTexture = nullptr;
char g_buildStatusRenderedFor[96] = "";
int g_buildStatusLastFontHeight = 0;
// TEST CONFIG notice (2026-12-15), drawn top-center whenever mw32011ncptest.ini is the active config -- a deliberate
// loud, high-contrast warning (unlike the watermark's low-opacity grey), since the whole point is that the player or
// dev testing it must not mistake it for their real settings.
void* g_testConfigNoticeTexture = nullptr;
char g_testConfigNoticeRenderedFor[64] = "";
int g_testConfigNoticeLastFontHeight = 0;

// Ambient corner text (build watermark, cache status bar) is laid out on a 1920x1080 design grid and scaled linearly,
// so below 1080p its drawn glyph height shrank to unreadable (13 px -> ~9 px at 720p). Raise the font height so the
// DRAWN height never falls under kMinDrawnTextPx; at 1080p and above the base height is returned unchanged.
// (known_issues_x64.md issue #31.)
// The raised height is stepped back down if the text would no longer fit the 512 px text texture (it would clip).
static int EffectiveAmbientFontPx(int basePx, float scaleY, const char* longestText)
{
    constexpr float kMinDrawnTextPx = 12.0f;
    if (scaleY <= 0.0f || scaleY >= 1.0f) return basePx;
    int px = static_cast<int>(kMinDrawnTextPx / scaleY + 0.999f);
    if (px < basePx) return basePx;
    while (px > basePx && longestText &&
           MeasureTextWidthPx(longestText, g_modConfig.overlayFontItalic, px, FontRole::Default) > kTextureWidth - 8) --px;
    return px;
}

// TEST CONFIG notice (2026-12-15): loud, top-center, every frame mw32011ncptest.ini is the active config -- the
// whole point of the test-config override is that it's easy to forget it's there, so this has to be impossible to
// miss, unlike the build watermark's deliberately-subtle corner text.
void DrawTestConfigNoticeX64(void* device)
{
    if (!IsTestConfigActiveX64()) return;
    float scaleX = 1.0f, scaleY = 1.0f;
    GetResolutionScale(device, scaleX, scaleY);
    const char* text = "TEST CONFIG ACTIVE"; // short on purpose -- see kTextureWidth (512px); the watermark's own
    // longer build string only fits at a much smaller font than this notice deliberately uses
    const int fontPx = EffectiveAmbientFontPx(18, scaleY, text);
    if (!EnsureLeftAlignedTextTexture(device, g_testConfigNoticeTexture, g_testConfigNoticeRenderedFor,
                                        sizeof(g_testConfigNoticeRenderedFor), text,
                                        g_testConfigNoticeLastFontHeight, fontPx, FontRole::Default))
        return;
    const int widthPx = MeasureTextWidthPx(text, g_modConfig.overlayFontItalic, fontPx, FontRole::Default);
    const float scale = static_cast<float>(fontPx) / 20.0f; // EnsureLeftAlignedTextTexture's own baseline is 20px
    const float drawX = (1920.0f - static_cast<float>(widthPx) * scale) * 0.5f; // top-center, design space
    const float drawY = 8.0f;
    constexpr DWORD kNoticeColor = 0xFFFF3030u; // opaque bright red-orange -- deliberately loud, unlike the watermark
    DrawGenericTexturedQuad(device, g_testConfigNoticeTexture, drawX * scaleX, drawY * scaleY,
                              static_cast<float>(kTextureWidth) * scaleX * scale,
                              static_cast<float>(kTextureHeight) * scaleY * scale,
                              kNoticeColor, 0.0f, 0.0f, 1.0f, 1.0f, /*premultipliedAlpha=*/true, /*isTextOrGlyph=*/true);
}

void DrawBuildWatermark(void* device)
{
    float scaleX = 1.0f, scaleY = 1.0f;
    GetResolutionScale(device, scaleX, scaleY);
    const int kWmFontHeightPx = EffectiveAmbientFontPx(13, scaleY, GetBuildWatermarkString());
    const char* text = GetBuildWatermarkString();
    if (!EnsureLeftAlignedTextTexture(device, g_buildWatermarkTexture, g_buildWatermarkRenderedFor,
                                       sizeof(g_buildWatermarkRenderedFor), text,
                                       g_buildWatermarkLastFontHeight, kWmFontHeightPx, FontRole::Default))
        return;
    const int widthPx = MeasureTextWidthPx(text, g_modConfig.overlayFontItalic, kWmFontHeightPx, FontRole::Default);
    const float wmScale = static_cast<float>(kWmFontHeightPx) / 20.0f; // EnsureLeftAlignedTextTexture's own baseline is 20px
    // Bottom-right, close to the very edge (design space, 1920x1080 basis) -- pulled in further after it clipped
    // other UI at a 10px margin.
    constexpr float kWmRightMarginPx = -40.0f; // moved 50px further right (was 10)
    constexpr float kWmBottomMarginPx = -15.0f; // moved 10px further down (was -5)
    const float drawX = 1920.0f - kWmRightMarginPx - static_cast<float>(widthPx);
    const float drawY = 1080.0f - kWmBottomMarginPx - static_cast<float>(kTextureHeight) * wmScale;
    // Grey, ~25% alpha. At low opacity a pale grey blends toward white against a dark background -- darkened the RGB
    // (0x50 instead of 0x80) so the hue still reads as grey rather than washing out to a whitish smudge.
    const DWORD kWmColor = (scaleY < 0.9f) ? 0x60606060u : 0x40505050u; // a little more opaque below 1080p (issue #31)
    DrawGenericTexturedQuad(device, g_buildWatermarkTexture, drawX * scaleX, drawY * scaleY,
                              static_cast<float>(kTextureWidth) * scaleX * wmScale,
                              static_cast<float>(kTextureHeight) * scaleY * wmScale,
                              kWmColor, 0.0f, 0.0f, 1.0f, 1.0f, /*premultipliedAlpha=*/true, /*isTextOrGlyph=*/true);

    // This version's release status (versions.json, set by the loader) on its own line just above, right-aligned
    // with the watermark. Separate line rather than appended: the watermark already nearly fills its 512px texture.
    char status[64];
    if (!GetVersionStatusLabel(status, sizeof(status))) return;
    char statusLine[96];
    sprintf_s(statusLine, "Status: %s", status);
    if (!EnsureLeftAlignedTextTexture(device, g_buildStatusTexture, g_buildStatusRenderedFor,
                                       sizeof(g_buildStatusRenderedFor), statusLine,
                                       g_buildStatusLastFontHeight, kWmFontHeightPx, FontRole::Default))
        return;
    const int statusWidthPx = MeasureTextWidthPx(statusLine, g_modConfig.overlayFontItalic, kWmFontHeightPx, FontRole::Default);
    // The quad is drawn scaled by wmScale, so a line's real drawn width is its measured width * wmScale. Right-align the
    // status line to the watermark's actual drawn right edge (positioning from the unscaled width pushed the shorter
    // status line past the screen edge).
    const float watermarkRight = drawX + static_cast<float>(widthPx) * wmScale;
    const float statusX = watermarkRight - static_cast<float>(statusWidthPx) * wmScale;
    const float statusY = drawY - static_cast<float>(kWmFontHeightPx) - 3.0f;
    DrawGenericTexturedQuad(device, g_buildStatusTexture, statusX * scaleX, statusY * scaleY,
                              static_cast<float>(kTextureWidth) * scaleX * wmScale,
                              static_cast<float>(kTextureHeight) * scaleY * wmScale,
                              kWmColor, 0.0f, 0.0f, 1.0f, 1.0f, /*premultipliedAlpha=*/true, /*isTextOrGlyph=*/true);
}

extern "C" void SendSyntheticEscX64(); // analog_input_hooks_x64.cpp -- real
    // native ESC synthesis; the same key the real engine's own key handler
    // already treats as pause-open when unpaused (and resume when paused).

// Real, one-time auto-pause for the texture-cache-building notice
// (2026-09-29, direct instruction: "also pause the game (after 5s delay -
// unless modal dismissed)", timer/gate revised same day: "better make the
// auto pause gated on active gameplay and maybe mae the timer 15s").
// kCacheBuildNoticeText (overlay_hud.h) already tells the player pausing is
// recommended and that staying up triggers an automatic pause -- this is
// that trigger, checked every frame alongside the status bar. Deliberately
// keyed off the modal actually being the CURRENT on-screen dismiss-required
// modal (not merely "was ever shown"), so the clock starts when the player
// actually SEES it, not when it was first queued behind some other modal.
//
// Gated on real active gameplay (2026-09-29 revision): the modal can show
// at the main menu too (e.g. the main-menu weapon-preview model captures
// real textures -- see the same day's "even does it while im on main menu"
// finding), where auto-pressing ESC would be meaningless or could back out
// of a menu the player is actively navigating. Uses the same real
// in-level>0 + clcState!=0 pair this project's own visual-suite safety
// gates (motion blur/FSR) already established as the correct "genuinely in
// a level, not menu/loading/disconnected" signal -- checked at fire time
// only, not as a pause on the countdown itself, so time spent at the main
// menu before loading into a level doesn't burn down the clock for nothing.
void CheckCacheBuildAutoPause()
{
    static bool s_wasActiveLastFrame = false;
    static DWORD s_activeSinceMs = 0;
    static bool s_fired = false; // real, permanent one-shot -- once fired,
        // never re-armed. Without this, every frame after the timer mark
        // (while the modal is still undismissed, which is expected --
        // pausing doesn't auto-dismiss it) would re-send ESC and erratically
        // toggle pause on/off.
    if (s_fired) return;

    AcquireSRWLockExclusive(&g_overlayLock);
    bool isActiveNow = g_overlayActive && g_overlayRequiresDismiss &&
        strcmp(g_overlayText, kCacheBuildNoticeText) == 0;
    ReleaseSRWLockExclusive(&g_overlayLock);

    if (isActiveNow && !s_wasActiveLastFrame) s_activeSinceMs = GetTickCount();
    s_wasActiveLastFrame = isActiveNow;

    constexpr DWORD kAutoPauseDelayMs = 15000;
    if (isActiveNow && (GetTickCount() - s_activeSinceMs) >= kAutoPauseDelayMs) {
        int inLevel = 0, clcState = 0;
        bool inActiveGameplay = TryGetInLevelFlagX64(&inLevel) && inLevel > 0
            && TryGetClcStateX64(&clcState) && clcState == 6; // 6 = playing. "!= 0" also matched the
            // loading states (1-4), so the synthetic ESC could land mid level load and hang the load
            // (hang dumps 2026-12-10); it now waits until the player is actually in the level.
        if (!inActiveGameplay) return; // stay armed -- re-check next frame,
            // e.g. still sitting at the main menu once the timer elapses;
            // fires the first frame both the timer AND the gameplay gate
            // are true together.
        s_fired = true;
        if (!IsMenuActiveX64_Exported()) SendSyntheticEscX64(); // don't fire
            // if the player already paused (or opened any other menu)
            // themselves in the meantime -- ESC would then RESUME instead.
    }
}

// Real, persistent, live-updating texture-upscale-cache progress bar
// (2026-09-29, direct instruction: "we need parralellism and proper modal
// caching dfollowing our popup modal pecednent but with a proper status bar
// etc" -- parallelism itself was dropped from that ask mid-session once a
// real log trace showed the earlier "overlay just stops" report was a
// logging-only cap, not an actual stall; see analog_input_hooks_x64.cpp's
// own 2026-09-29 fix removing the [texture-upscale-sub] 100-hit log cap).
// Replaces the old per-job "[NCP] Upscaling .../Cached upscaled ..." toast
// pair (texture_upscale_worker.cpp's own ProcessJob) -- a real session can
// queue upward of 1800 distinct textures, which made that a near-constant
// toast for the whole session; a single aggregate bar is the actually
// useful signal. Same "popup modal precedent" as DrawBuildWatermark just
// above (own text texture via EnsureLeftAlignedTextTexture, same
// screen-space-quad draw), not the dismiss-required warning-modal pipeline
// (DrawWarningModal) -- this is ambient status, never something the player
// needs to acknowledge.
// Real bug fix (2026-09-29): same device-recreation stale-pointer class as
// g_buildWatermarkTexture above -- these were originally function-local
// `static` variables, invisible to ReleaseAllCachedTextures. Hoisted to file
// scope for the identical reason: a live-reported crash chain (a
// display-mode switch triggering this engine's real device destroy+
// recreate, then "Direct3DDevice9::Present failed" / a crash on the next
// frame that bound one of these stale texture handles).
void* g_textureCacheStatusBarTexture = nullptr;
char g_textureCacheStatusBarRenderedFor[256] = "";
int g_textureCacheStatusBarLastFontHeight = 0;

void DrawTextureCacheStatusBar(void* device)
{
    uint32_t queued = 0, processed = 0, failed = 0;
    TextureUpscaleWorker::GetProgressSnapshot(&queued, &processed, &failed);
    char levelText[160];
    int levelPercent = 0;
    const bool level = LevelBuild::Progress(levelText, sizeof(levelText), &levelPercent); // an add-on's level is being built: it has the line for itself
    if (level) { queued = 100; processed = static_cast<uint32_t>(levelPercent < 100 ? levelPercent : 99); failed = 0; }
    // Only while something is really being done (2026-12-29: it stood at 76% for good, counting textures that are never upscaled).
    else if (TextureUpscaleWorker::Outstanding() == 0 && !TexturePrecacheOrchestrator::IsWorking()) return;
    if (queued == 0 || processed >= queued) return; // nothing queued yet, or
        // fully caught up -- the bar only shows while there's a real,
        // active backlog, same "inert unless there's something to say"
        // convention as every other opt-in overlay in this file.

    constexpr int kBarSegments = 20;
    int filledSegments = static_cast<int>((static_cast<uint64_t>(processed) * kBarSegments) / queued);
    if (filledSegments > kBarSegments) filledSegments = kBarSegments; // real
        // safety clamp only -- processed can never exceed queued by this
        // function's own contract, but integer-division edge cases are
        // cheap to guard against outright rather than trust.
    int percent = static_cast<int>((static_cast<uint64_t>(processed) * 100) / queued);

    char barChars[kBarSegments + 1];
    for (int i = 0; i < kBarSegments; ++i) barChars[i] = (i < filledSegments) ? '#' : '-';
    barChars[kBarSegments] = '\0';

    char text[260];
    if (level) {
        sprintf_s(text, "[NCP] %s (%d%%) [%s]", levelText, percent, barChars);
    } else if (failed > 0) {
        sprintf_s(text, "[NCP] Caching textures: %u/%u (%d%%) [%s] (%u failed)",
            processed, queued, percent, barChars, failed);
    } else {
        sprintf_s(text, "[NCP] Caching textures: %u/%u (%d%%) [%s]",
            processed, queued, percent, barChars);
    }

    float scaleX = 1.0f, scaleY = 1.0f;
    GetResolutionScale(device, scaleX, scaleY);
    const int kBarFontHeightPx = EffectiveAmbientFontPx(14, scaleY, "[NCP] Caching textures: 99999/99999 (100%) [####################] (99999 failed)");
    if (!EnsureLeftAlignedTextTexture(device, g_textureCacheStatusBarTexture, g_textureCacheStatusBarRenderedFor,
                                       sizeof(g_textureCacheStatusBarRenderedFor), text,
                                       g_textureCacheStatusBarLastFontHeight, kBarFontHeightPx, FontRole::Default))
        return;
    const float barScale = static_cast<float>(kBarFontHeightPx) / 20.0f; // EnsureLeftAlignedTextTexture's own baseline is 20px
    // The very top-right corner (2026-12-13, direct request): at bottom-left it was drawn over the money counter.
    // Right-aligned by the text's measured width (the quad is wider than the text and drawn scaled by barScale).
    constexpr float kBarRightMarginPx = 6.0f;
    constexpr float kBarTopMarginPx = 2.0f;
    const int textWidthPx = MeasureTextWidthPx(text, g_modConfig.overlayFontItalic, kBarFontHeightPx, FontRole::Default);
    const float drawX = 1920.0f - kBarRightMarginPx - static_cast<float>(textWidthPx) * barScale;
    const float drawY = kBarTopMarginPx;
    // Slightly more visible than the watermark's own 25% grey -- this is
    // real, actionable status (a background pass is actively running),
    // not a passive build stamp.
    constexpr DWORD kBarColor = 0x80C0C0C0u;
    DrawGenericTexturedQuad(device, g_textureCacheStatusBarTexture, drawX * scaleX, drawY * scaleY,
                              static_cast<float>(kTextureWidth) * scaleX * barScale,
                              static_cast<float>(kTextureHeight) * scaleY * barScale,
                              kBarColor, 0.0f, 0.0f, 1.0f, 1.0f, /*premultipliedAlpha=*/true, /*isTextOrGlyph=*/true);
}

#if defined(_M_X64) || defined(_WIN64)
extern "C" void NcpPluginRaiseFrameX64(void* device); // core_plugin_api_x64.cpp
#endif
HRESULT WINAPI Hook_EndScene(void* device)
{
    RtDiagOnFrameEndX64(); // developer-only counters, inert unless dump_shaders.txt exists
    PollDeviceRecoveryX64(device); // lost GPU device -> vid_restart
#if defined(_M_X64) || defined(_WIN64)
    g_scenePassIsFinal = IsPluginFramePass(device); // once per scene: it counts them
#endif
    // Set inside the map-change-detection block below, consumed AFTER the
    // real g_origEndScene call further down this same function -- declared
    // here at function scope (not nested) so both sites can see it. See the
    // consumption site's own comment for why (2026-09-30, a real live boot
    // freeze forced moving every proactive-preload call to after frame
    // presentation, not before it).
    static bool s_deferredQueueLevelPreload = false;

    // 2026-09-24 -- real render-thread diagnostic, renderer_architecture_map.md
    // section 4/6's own still-open question ("whether the render backend runs on
    // its own thread on PC"). Logs only on a real CHANGE of calling thread ID (not
    // every frame) so this stays cheap and low-volume while still catching the
    // one fact that matters: does EndScene ever fire from a thread other than
    // g_mainThreadId? If it never changes from g_mainThreadId, that's real,
    // direct, live evidence D3D9 submission itself is single-threaded on this x64
    // build -- if it DOES vary, that's real evidence of a genuine backend thread,
    // and the specific alternating thread ID(s) become a real, concrete next lead
    // (cross-reference against the already-mapped worker-thread slots in section 7).
    {
        static DWORD s_lastLoggedEndSceneThreadId = 0xFFFFFFFF; // sentinel, differs from any real TID
        static bool s_haveSeenBackendThread = false; // real dedicated-thread settle,
            // NOT counting the known startup transient (first 1-2 calls on main
            // thread before it settles, per this diagnostic's own earlier live data)
        DWORD currentThreadId = GetCurrentThreadId();
        if (currentThreadId != s_lastLoggedEndSceneThreadId) {
            s_lastLoggedEndSceneThreadId = currentThreadId;
            DWORD mainThreadId = GetMainThreadId();

            // Real caller-identification diagnostic, 2026-09-25, direct instruction
            // to chase the fallback mechanism itself ("its the fact now the game is
            // still falling back, half committed ass port"). issue #4's own real
            // next step (renderer_architecture_map.md section 6): find what native
            // code path drives EndScene's rare main-thread fallback. Same shallow
            // stack-walk technique already proven for the CreateTexture-storm
            // investigation (asset_capture.cpp) -- CaptureStackBackTrace, no
            // allocation, no symbol resolution, safe in a hot per-frame path. Only
            // fires on the REAL fallback transition (main thread, after the
            // dedicated backend thread has already been observed at least once --
            // excludes the known, harmless startup transient).
#if defined(_M_X64) || defined(_WIN64)
            // 2026-09-26 EXTENDED: previously only captured the FALLBACK
            // direction (backend -> main). Direct instruction to keep
            // chasing this mechanism ("renderdoc was unuseful yesterday"),
            // per issue #4's own still-open "identify what native condition
            // drives the view-index burst" next step -- reasoning about the
            // fallback stack in isolation hit a wall (several of its own
            // frames turned out to be real functions with zero static
            // callers, per this session's earlier console-font-init trail).
            // Capturing the RECOVERY direction too (main -> backend, the
            // far more common transition) gives a real comparison baseline:
            // whatever's structurally different between the two stacks at
            // the moment of transition is the more likely place to find the
            // actual scheduling decision, rather than trying to explain the
            // fallback stack with nothing to contrast it against.
            if (s_haveSeenBackendThread) {
                constexpr int kFallbackMaxFrames = 8;
                void* frames[kFallbackMaxFrames];
                // FramesToSkip=1: skips CaptureStackBackTrace's own frame, landing
                // frame[0] on Hook_EndScene's real MinHook-trampoline caller --
                // i.e. the actual native code that invoked EndScene this time.
                WORD frameCount = CaptureStackBackTrace(1, kFallbackMaxFrames, frames, nullptr);
                char stackBuf[600];
                int w = sprintf_s(stackBuf, "[render-thread-diag-stack] %s caller chain:",
                    currentThreadId == mainThreadId ? "main-thread FALLBACK" : "backend-thread RECOVERY");
                for (WORD i = 0; i < frameCount && w > 0 && w < 560; ++i) {
                    uintptr_t ghidraAddr = ToGhidraAddressLocalX64(frames[i]);
                    w += sprintf_s(stackBuf + w, sizeof(stackBuf) - w, " 0x%llX",
                        static_cast<unsigned long long>(ghidraAddr));
                }
                LogFromController(stackBuf);
            }
            if (currentThreadId != mainThreadId) s_haveSeenBackendThread = true;
#endif

            char buf[128];
            sprintf_s(buf, "[render-thread-diag] EndScene calling thread changed -> %lu (main thread = %lu, %s)",
                       currentThreadId, mainThreadId,
                       currentThreadId == mainThreadId ? "SAME as main" : "DIFFERENT from main");
            LogFromController(buf);
        }
    }

    // Real per-frame render-view-fire-count sampling, 2026-09-25 -- direct
    // instruction/hypothesis: "something internally is causing 2-4x round
    // trips per frame causing directly correlating 120-60-30 fps on diff
    // missions/scenes." Samples every 30 real frames (not every frame, to
    // keep log volume sane across a whole mission at 120fps) plus
    // unconditionally on any frame whose own real wall-clock delta exceeds
    // 40ms (<25fps) so a genuine slow moment is never missed between
    // samples. Real, direct QueryPerformanceCounter timing, independent of
    // frame_benchmark.cpp's own infrastructure -- this is measuring actual
    // wall-clock time between consecutive real EndScene calls, the ground
    // truth for "how long did this frame really take."
#if defined(_M_X64) || defined(_WIN64)
    {
        static LARGE_INTEGER s_freq{};
        static LARGE_INTEGER s_lastEndSceneTime{};
        static bool s_haveLastTime = false;
        static long long s_frameCounter = 0;
        if (s_freq.QuadPart == 0) QueryPerformanceFrequency(&s_freq);

        LARGE_INTEGER now{};
        QueryPerformanceCounter(&now);
        double frameMs = 0.0;
        if (s_haveLastTime) {
            frameMs = (static_cast<double>(now.QuadPart - s_lastEndSceneTime.QuadPart) * 1000.0) /
                static_cast<double>(s_freq.QuadPart);
        }
        s_lastEndSceneTime = now;
        s_haveLastTime = true;
        ++s_frameCounter;

        // Always read+reset every frame (regardless of whether this frame
        // gets logged) -- the underlying counter/buffer must never
        // accumulate across frame boundaries, same as the plain-count
        // version this replaces.
        constexpr int kSeqCap = 128;
        static int s_seqBuf[kSeqCap];
        int totalFires = GetAndResetRenderViewSequenceX64(s_seqBuf, kSeqCap);
        int realTransitions = GetAndResetRenderViewTransitionCountX64();

        // MW32011NCP, 2026-09-26: real map-name tagging, direct instruction
        // ("lets add the map detection via the map string... so_underground
        // etc"). `coop_mapName` is a real string dvar (default
        // "so_nyse_manhattan", confirmed via decompile of its registration
        // call) -- checked every frame (cheap: one dvar-string lookup, no
        // allocation) so a map transition is caught immediately rather than
        // only on the next throttled sample, and logged as its own,
        // unmissable line the moment it changes -- makes splitting a log
        // that spans multiple maps (e.g. Dome vs Underground) automatic
        // instead of relying on a human noting timestamps.
        static char s_lastMapName[64] = "";
        const char* currentMapName = GetDvarStringX64_Exported("coop_mapName");
        if (currentMapName == nullptr) currentMapName = "";
        if (strcmp(currentMapName, s_lastMapName) != 0) {
            // Two %s substitutions (up to 63 chars each, matching
            // s_lastMapName/currentMapName's own real size) plus the
            // literal text and %lld -- 160 would NOT have been enough
            // (same overflow class as today's earlier InstallOcclusionLod-
            // ScaleFixX64 crash); sized with real margin this time.
            char mapBuf[256];
            sprintf_s(mapBuf, "[x64-map-diag] map changed: \"%s\" -> \"%s\" at frame=%lld",
                       s_lastMapName, currentMapName, s_frameCounter);
            LogFromController(mapBuf);
            LogMaterialPoolSummaryOnMapChangeX64(); // issue #27 material-pool diagnostic
            // 2026-09-29, level-load asset-pool enumeration groundwork (direct
            // instruction to RE the map/asset-load mechanism so upscaled textures
            // could eventually be hijacked in at level load) -- dump real table
            // stats on every real map change to confirm the table is live/populated
            // with this level's own real image assets, before any proactive-preload
            // logic is built on top of it. Skips the very first transition (cold
            // DLL init, s_lastMapName still empty, no real level loaded yet) --
            // checked BEFORE the strncpy_s below overwrites s_lastMapName.
            const bool wasRealTransition = (s_lastMapName[0] != '\0');
            strncpy_s(s_lastMapName, currentMapName, _TRUNCATE);
            if (wasRealTransition) {
                LogAssetPoolImageStatsX64_Exported();
                // 2026-09-29, the actual "hijack" step -- queues every not-yet-loaded
                // image this level's own asset table references for proactive preload.
                // A no-op unless [Video] ProactiveLevelTexturePreload=1 (default OFF).
                // Deferred to after the real EndScene call below (2026-09-30) --
                // see that call site's own comment.
                s_deferredQueueLevelPreload = true;
            }
        }

        if ((s_frameCounter % 30) == 0 || frameMs >= 40.0) {
            // 2026-09-26: direct user report -- "cl paused flag doesnt work
            // on this build." Real, confirmed reason: `cl_paused` is a
            // genuine dvar, but this game's co-op/Survival mode (matching
            // real CoD design -- one player pausing can't be allowed to
            // freeze the world for everyone else) never actually sets it
            // even when the pause menu is visibly open in solo Survival --
            // the dvar read itself was never broken, the game just doesn't
            // use it here. Swapped to the already-established, more
            // reliable `IsMenuActiveX64_Exported()` (the real native
            // "any menu is currently active" bit, already used to gate
            // FSR/motion-blur elsewhere in this file) -- this reflects the
            // pause OVERLAY being open regardless of whether world
            // simulation itself is frozen, which is the real thing this
            // diagnostic needs to correlate against for the "pause runs
            // measurably worse than live gameplay" investigation.
            int menuActive = IsMenuActiveX64_Exported() ? 1 : 0;
            char loopDiag[400];
            FormatAndResetRenderLoopDiagX64(loopDiag, sizeof(loopDiag));
            char buf[800];
            sprintf_s(buf, "[x64-renderview-rate] frame=%lld frameMs=%.2f fps=%.1f renderViewFires=%d realTransitions=%d menuActive=%d map=\"%s\"%s",
                s_frameCounter, frameMs, frameMs > 0.0 ? (1000.0 / frameMs) : 0.0, totalFires, realTransitions, menuActive,
                s_lastMapName, loopDiag);
            LogFromController(buf);

            // Real sequence dump, ONLY on genuinely slow frames (not the
            // routine every-30-frames sample -- that alone would flood the
            // log with sequences from ordinary smooth play) -- this is the
            // real data point that identifies WHICH view index(es) account
            // for the extra fires during a slow moment.
            if (frameMs >= 40.0 && totalFires > 0) {
                int copyCount = totalFires < kSeqCap ? totalFires : kSeqCap;
                char seqBuf[900];
                int w = sprintf_s(seqBuf, "[x64-renderview-seq] frame=%lld frameMs=%.2f indices:",
                    s_frameCounter, frameMs);
                for (int i = 0; i < copyCount && w > 0 && w < 860; ++i) {
                    w += sprintf_s(seqBuf + w, sizeof(seqBuf) - w, " %d", s_seqBuf[i]);
                }
                if (totalFires > copyCount) {
                    sprintf_s(seqBuf + w, sizeof(seqBuf) - w, " ...(+%d more, buffer cap reached)",
                        totalFires - copyCount);
                }
                LogFromController(seqBuf);
            }
        }
    }
#endif

    // 2026-08-08 fix (issue #70, round 4): the ONLY real D3D9 device pointer this
    // project ever sees, refreshed every frame -- exposed via GetLastKnownRenderDevice()
    // so hook-context code with no device of its own (analog_input_hooks.cpp) can call
    // GetResolutionScale/GetRealScreenSize with the SAME ground truth this file's own
    // draw calls use below, instead of a no-device GetClientRect fallback that can
    // disagree with the real viewport (root cause of "broke 16:9" after round 3: the
    // hook's conversion and this file's draw-time re-scale used two different
    // resolution sources, so they only cancelled out by coincidence).
    g_lastKnownRenderDevice = device;
    DrawBuildWatermark(device);
    DrawTestConfigNoticeX64(device);
    DrawTextureCacheStatusBar(device);
    CheckCacheBuildAutoPause();
#if defined(_M_X64) || defined(_WIN64)
    NativeSettings_FrameX64();
#endif
    DrawJitterProbeOverlayIfEnabled(device);
#if defined(_M_X64) || defined(_WIN64)
    // Ray tracing (2026-12-09): builds/releases the level's acceleration
    // structures. No-op unless [Video] RayTracing=1 and ray queries are available.
    RtSceneFrameTickX64(device);
    RtDebugFrameTickX64(device);
    DrawRtDebugOverlay(device);
    // Real, direct QueryPerformanceCounter timing (2026-09-24) -- NOT wrapped
    // by ourOwnTotalMs (frame_benchmark.cpp's own hardcoded 6-category sum,
    // which predates every one of these calls and doesn't include any of
    // them -- the SAME blind spot the 2026-09-23 VRAM-diagnostic timing fix
    // above already caught once for a different set of new calls; "ourOwnTotalMs
    // stays near-zero" was WRONGLY read as ruling out this project's own code
    // for the live-reported sustained fps drop this session). Logs only when
    // a call takes >=1ms, same convention as that precedent, so this stays
    // silent in the normal/fast case.
    // Real backend gate, 2026-09-26 (direct instruction, following the
    // GraphicsApi default flip to Vulkan): "make sure theyre code gated
    // based on api too, we dont wanna accidentally enable weird
    // behavbiopuirs" -- every function in this block was already safe
    // (each has its own internal early-return once Vulkan/Streamline state
    // isn't present -- StreamlineFrameTick on g_streamlineVulkanInfoSet,
    // the two Tag* functions on ResolveVulkanFunctionsIfNeeded's own cheap
    // VK_NULL_HANDLE check, CaptureObjectMotionSnapshotX64 on its own
    // resolve flag) but ran unconditionally regardless, paying real
    // per-frame overhead (4x QueryPerformanceCounter plus each function's
    // own early-exit checks) for zero purpose under LegacyD3D9 or with
    // StreamlineEnabled=0. One explicit gate here, matching every other
    // Streamline-adjacent entry point fixed the same session (see
    // IsStreamlineInitializedX64's own comment, streamline_integration_x64.cpp).
    if (IsStreamlineInitializedX64()) {
        // REVISED, 2026-09-27: output/motion-vector tagging and the real
        // slEvaluateFeature/composite call all moved OFF this call site,
        // onto the earlier per-viewport boundary TriggerMotionBlurFromEngineHook
        // already fires at (FUN_14018def0 on x64) -- see
        // RunDlssEvaluateAndCompositeX64's own header comment
        // (streamline_evaluate_x64.cpp) for why. This call site's own real
        // remaining job is just what's left: the per-real-frame composite
        // guard reset (must happen exactly once per frame, and this is still
        // the one confirmed exactly-once-per-real-frame hook point) and
        // StreamlineFrameTick() itself, which must still run LAST -- after
        // this frame's own tagging/evaluation (now earlier in the frame, but
        // still earlier than this point) is done with the token that was
        // actually current while this frame rendered, before advancing to
        // the next one.
        LARGE_INTEGER freq{}, t0{}, t1{}, t2{};
        QueryPerformanceFrequency(&freq);
        auto ms = [&](LARGE_INTEGER a, LARGE_INTEGER b) {
            return (static_cast<double>(b.QuadPart - a.QuadPart) * 1000.0) / static_cast<double>(freq.QuadPart);
        };

        QueryPerformanceCounter(&t0);
        CaptureObjectMotionSnapshotX64();
        QueryPerformanceCounter(&t1);
        StreamlineFrameTick();
        QueryPerformanceCounter(&t2);
        ResetDlssCompositeFrameGuardX64();

        double msDobj = ms(t0, t1), msFrameTick = ms(t1, t2);
        double msTotal = msDobj + msFrameTick;
        if (msTotal >= 1.0) {
            // CRITICAL FIX, 2026-09-29 -- real, guaranteed sprintf_s buffer overflow
            // (FAST_FAIL_INVALID_ARG, the same recurring bug class this project has
            // now hit five times: 2026-09-05, twice on 2026-09-13/14, 2026-09-16, and
            // this one), confirmed via a live WER crash dump's own call stack
            // (Hook_EndScene -> sprintf_s<200>). The literal format string below is
            // 277 bytes on its own, BEFORE any %.3f substitution -- guaranteed to
            // overflow a 200-byte buffer on every single call, not an edge case. Only
            // fires when msTotal >= 1.0 (a real frame-timing hitch), which explains
            // why this went unnoticed for a while and why it surfaced specifically
            // during a cutscene/loading transition -- exactly when a frame is most
            // likely to spike above 1ms for the first time in a session. Widened with
            // real margin (400, not just barely enough) per this project's own
            // standing lesson: a buffer-safety sweep never retroactively covers a
            // string that grows later -- verify the actual byte count, don't guess.
            char buf[400];
            sprintf_s(buf, "[x64-streamline-timing] dobjCapture=%.3fms frameTick=%.3fms total=%.3fms "
                "(outputTag/mvecTag/evaluate/composite timing now logged separately by "
                "[x64-streamline-composite]/[x64-streamline-evaluate] -- moved to the earlier "
                "per-viewport trigger, see RunDlssEvaluateAndCompositeX64)",
                msDobj, msFrameTick, msTotal);
            LogFromController(buf);
        }
    }
#endif

    // CreateTexture-storm caller-ID diagnostic (2026-09-23) -- safe to call every
    // real frame, internally rate-limited to ~2s and a fast no-op otherwise (see
    // asset_capture.h's own big comment for why this replaced a version that
    // logged synchronously inside the CreateTexture hot path and very likely
    // caused a real crash).
    AssetCapture_DumpCreateTextureStormIfDue();
    // Unconditional first-N-calls caller trace (2026-09-28), texture-upscale-cache
    // Phase 2 groundwork -- see asset_capture.h's own header comment. One-shot,
    // fast no-op once dumped or before the buffer fills.
    AssetCapture_DumpFirstNCreateTextureCallersIfDue();

    // Real driver-reported VRAM diagnostic (2026-09-23) -- SP damage/pause/level-transition
    // stutter investigation, direct user question: the resource-diag thread in dllmain.cpp
    // only ever measured CPU-side process commit (K32GetProcessMemoryInfo), never actual GPU
    // memory. GetAvailableTextureMemory is the real, standard D3D9 API for this -- a single,
    // cheap, read-only call, safe every frame in principle but rate-limited to ~1s to match
    // the existing resource-diag cadence and keep log volume sane.
    {
        static DWORD s_lastVramLogMs = 0;
        DWORD nowMs = GetTickCount();
        if (nowMs - s_lastVramLogMs >= 1000) {
            s_lastVramLogMs = nowMs;

            // Self-audit timing (2026-09-23) -- direct user reports of a sustained
            // ADS/pause/mission FPS drop with GPU/RAM/VRAM all confirmed flat started
            // ONLY after these two VRAM diagnostics were added this session, and
            // neither call is wrapped by this project's own ourOwnTotalMs metric
            // (frame_benchmark.cpp: a hardcoded sum of 6 named categories, none of
            // which include anything added today) -- every "our own code is near-zero"
            // conclusion drawn earlier today was structurally blind to this. Real,
            // direct QueryPerformanceCounter timing added here to settle it either way
            // rather than keep guessing -- logs only when a call takes >=1ms, so this
            // stays silent in the normal/fast case.
            LARGE_INTEGER vramTimeFreq{}, vramTimeStart{}, vramTimeEnd{};
            QueryPerformanceFrequency(&vramTimeFreq);

            QueryPerformanceCounter(&vramTimeStart);
            void** deviceVtbl = *reinterpret_cast<void***>(device);
            auto getAvailableTextureMemory = reinterpret_cast<GetAvailableTextureMemory_t>(
                deviceVtbl[kGetAvailableTextureMemoryVtableIndex]);
            UINT availBytes = getAvailableTextureMemory(device);
            QueryPerformanceCounter(&vramTimeEnd);
            double legacyCallMs = (static_cast<double>(vramTimeEnd.QuadPart - vramTimeStart.QuadPart) * 1000.0) / static_cast<double>(vramTimeFreq.QuadPart);

            // CRITICAL LESSON (recurring bug class, now hit 5+ times in this project --
            // see known_issues_x64.md's own standing note on this): sprintf_s's UCRT
            // fails FAST (FAST_FAIL_INVALID_ARG, c0000409) on overflow rather than
            // truncating. This exact line crashed on 2026-09-23 with a 128-byte buffer
            // against a real ~150-byte worst-case message -- fixed here with real,
            // generous margin, not a bare fit to the computed worst case.
            char vramBuf[256];
            sprintf_s(vramBuf, "[vram-diag] GetAvailableTextureMemory=%.1fMB (LEGACY D3D9 API, widely known unreliable -- see [vram-diag-real] for the authoritative DXGI number)",
                       static_cast<double>(availBytes) / (1024.0 * 1024.0));
            LogFromController(vramBuf);
            if (legacyCallMs >= 1.0) {
                char timingBuf[128];
                sprintf_s(timingBuf, "[vram-diag-timing] GetAvailableTextureMemory call itself took %.3fms", legacyCallMs);
                LogFromController(timingBuf);
            }

            // Real, authoritative VRAM diagnostic (2026-09-23) -- vram_diag.cpp,
            // IDXGIAdapter3::QueryVideoMemoryInfo. Same ~1s rate limit as the legacy
            // call above, kept side by side for direct comparison rather than replacing
            // it outright.
            QueryPerformanceCounter(&vramTimeStart);
            LogRealVramDiagIfDue();
            QueryPerformanceCounter(&vramTimeEnd);
            double realCallMs = (static_cast<double>(vramTimeEnd.QuadPart - vramTimeStart.QuadPart) * 1000.0) / static_cast<double>(vramTimeFreq.QuadPart);
            if (realCallMs >= 1.0) {
                char timingBuf[128];
                sprintf_s(timingBuf, "[vram-diag-timing] LogRealVramDiagIfDue (DXGI QueryVideoMemoryInfo) call itself took %.3fms", realCallMs);
                LogFromController(timingBuf);
            }
        }
    }

    // Issue #95 Round 4 -- reset the once-per-real-frame motion-blur guard here.
    // Hook_EndScene fires exactly once per real frame, always AFTER every
    // FUN_00497210 call this frame already happened (see
    // RunPreOverlayMotionBlurPassIfEnabled's own header comment for why that
    // engine function itself can fire more than once per frame) -- so resetting
    // it here correctly re-arms the guard for the NEXT frame's call(s), not
    // this one.
    g_motionBlurRanThisFrame = false;
    g_pluginSceneRanThisFrame = false;
    MapDataFrameTickX64();
    g_rtGiRanThisFrame = false;

    ++g_endSceneFireCount;
    if (g_endSceneFireCount == 1) {
        LogFromController("[overlay-hud] EndScene hook fired for the first time -- confirmed alive");

        // Diagnostic (2026-08-11, "major audit" pass -- see re_notes/known_issues.md
        // issue #74): a GPT-relayed theory (via the user) claimed Steam Overlay can
        // shift the game exe's own module base on some machines, which would make
        // this project's ~13 hardcoded absolute hook-target VAs (every real hook in
        // this codebase, per CODE_STANDARDS.md's own documented gap -- none of them
        // are base+RVA or runtime-pattern-scanned except the one rumble.cpp hook)
        // resolve to the WRONG code on that machine. Logged once, here, rather than
        // guessed: by the time EndScene has fired at least once, Steam/Steam Overlay
        // (if present) has definitely finished injecting, so this is the correct
        // point to check, not DllMain (too early to guarantee overlay injection has
        // happened yet). If a future affected user's log shows a base other than
        // 0x00400000, that's real evidence for the theory; if it's always
        // 0x00400000 regardless of who reports "no glyphs," that's real evidence
        // against it -- either way, better than reasoning about it blind.
        HMODULE gameModule = GetModuleHandleA(nullptr);
        char envBuf[256];
        sprintf_s(envBuf, "[overlay-hud][env-diag] game module base=%p (expected 0x00400000) "
                            "GameOverlayRenderer.dll=%s GameOverlayRenderer64.dll=%s steam_api.dll=%s",
            static_cast<void*>(gameModule),
            GetModuleHandleA("GameOverlayRenderer.dll") ? "loaded" : "not loaded",
            GetModuleHandleA("GameOverlayRenderer64.dll") ? "loaded" : "not loaded",
            GetModuleHandleA("steam_api.dll") ? "loaded" : "not loaded");
        LogFromController(envBuf);
    }
    // Custom Options menu drawn FIRST (2026-08-05 fix, live-reported: "all our in
    // game sprites like glyphs and cursor dont show up in the custom ui"). This used
    // to be drawn after every other overlay element below -- since its own
    // fullscreen dim layer + panel are large, near-opaque quads, drawing them LAST
    // painted them directly over every glyph icon/hint slot the earlier calls had
    // just drawn that same frame, hiding all of them. The real pause menu underneath
    // is never told to stop rendering (see overlay_hud.h's own comment on why), so
    // it keeps requesting its own real corner hints every frame regardless -- this
    // menu is meant to be a BACKGROUND those layer on top of, not the topmost thing.
    // The cursor already drew last before this fix and still does; it just wasn't
    // the only thing affected.
    // 2026-08-17 stutter investigation -- see frame_benchmark.h's own header comment.
    // QueryPerformanceCounter is cheap enough (a handful of nanoseconds) to call
    // unconditionally here without its own config-flag guard; FrameBenchmark_LogFrame
    // itself is the one that's a no-op when FrametimeBenchmarkLogging is off, so this
    // costs nothing extra in the normal (flag off) case beyond a few QPC calls.
    LARGE_INTEGER benchFreq{}, tOptionsStart{}, tOptionsEnd{}, tOverlayStart{}, tOverlayEnd{},
        tGlyphStart{}, tGlyphEnd{}, tHintStart{}, tHintEnd{};
    QueryPerformanceFrequency(&benchFreq);
    auto BenchMs = [&benchFreq](LARGE_INTEGER start, LARGE_INTEGER end) -> double {
        return (static_cast<double>(end.QuadPart - start.QuadPart) * 1000.0) /
               static_cast<double>(benchFreq.QuadPart);
    };

    QueryPerformanceCounter(&tOptionsStart);
    DrawCustomOptionsMenuIfOpen(device);
    QueryPerformanceCounter(&tOptionsEnd);

    QueryPerformanceCounter(&tOverlayStart);
    DrawOverlayMessage(device);
    QueryPerformanceCounter(&tOverlayEnd);

    QueryPerformanceCounter(&tGlyphStart);
    DrawGlyphIconIfRequested(device);
    QueryPerformanceCounter(&tGlyphEnd);

    QueryPerformanceCounter(&tHintStart);
    DrawGameplayHintSlotsIfRequested(device);
    QueryPerformanceCounter(&tHintEnd);

    InjectSyntheticBackHintIfNeeded();
    // ResetMenuListItemOrdinalForFrame() must run BEFORE DrawMenuHintsIfRequested()
    // (2026-08-03 fix): its own manual-position A-glyph block (issue #51) calls
    // RequestMenuHintOverlay() directly, populating a slot for THIS frame's draw
    // pass below -- calling it after DrawMenuHintsIfRequested() (the previous
    // order) meant every manual-position request only ever got drawn one frame
    // late, off the PREVIOUS frame's now-already-drawn slot array.
    ResetMenuListItemOrdinalForFrame();
    DrawMenuHintsIfRequested(device);
    DrawDebugMarkerIfRequested(device);
    // Always last -- see DrawCustomCursorIfNeeded's own comment for why the cursor
    // specifically needs to be the final thing drawn each frame.
    DrawCustomCursorIfNeeded(device);

    FrameBenchmark_LogFrame(BenchMs(tOptionsStart, tOptionsEnd), BenchMs(tOverlayStart, tOverlayEnd),
        BenchMs(tGlyphStart, tGlyphEnd), BenchMs(tHintStart, tHintEnd));

    // Phase A/B, visual-suite plan -- RCAS/passthrough-test run LAST, after every
    // other draw call above (this project's own overlay included), matching the
    // plan's own design: this pass captures the COMPLETE, final frame, sharpening
    // this project's own UI along with the game's own rendering. Motion blur runs
    // SEPARATELY, EARLY (see RunPreOverlayMotionBlurPassIfEnabled's own call site
    // near the top of this function) -- it deliberately does NOT share this call.
    RunFullScreenPostProcessIfEnabled(device);

    // [Video] ForceAnisotropicFiltering -- see this function's own header comment
    // for why here (well past device creation, avoiding a real, already-
    // documented loader-lock risk in Hook_CreateDevice) rather than at startup.
    ApplyForcedAnisotropicFilteringIfEnabled();

    // [Video] ForceHighQualityShadows/ForceHighQualityLighting -- same
    // timing rationale as ForceAnisotropicFiltering directly above.
    ApplyForcedHighQualityShadowsIfEnabled();
    ApplySunShadowDetail();
    ApplyForcedHighQualityLightingIfEnabled();

    // [Video] FpsLimitEnabled -- REMOVED ENTIRELY 2026-08-29 (issue #99,
    // second removal). Full story in mod_config.h's own removal comment and
    // this file's own removed-code comment (where ApplyFpsLimitIfEnabled
    // used to live, right after ApplyForcedAnisotropicFilteringIfEnabled's
    // definition above).

    // [Experimental] DamageDiagLoggingEnabled -- issue #100, see
    // PollDamageDiagLoggingIfEnabled's own header comment. Runs last, after
    // this mod's own full-screen passes above, so motionBlurRanThisFrame
    // already reflects the real outcome for this exact frame by the time it's
    // read here.
    PollDamageDiagLoggingIfEnabled();

    // [Video] FramePacingEnabled -- issue #99's third attempt, x64-only, see
    // frame_pacing_x64.cpp's own header comment for the full attribution and
    // why this is structurally different from both prior failed attempts.
    // Runs LAST, immediately before the real EndScene/Present call-through
    // below -- this is deliberately where the wait belongs, since delaying
    // here delays the actual frame presentation, not just this hook's own
    // draw work.
#if defined(_M_X64) || defined(_WIN64)
    OnEndSceneFramePacingX64();
#endif

    // [Experimental] GpuSyncTimingLogging -- see gpu_timing_probe_x64.cpp's own header
    // comment for the full rationale (built after every CPU-side static-RE lead and
    // every CPU-side timing tool this session tried proved structurally unable to see
    // real GPU execution time). Brackets the real native EndScene call -- the same
    // call chain this whole investigation's own per-light-shadow/SSAO/post-effect
    // tracing has been chasing all session -- with two real hardware GPU sync points,
    // so the logged interval between consecutive "frame-end" marks is genuinely
    // GPU-inclusive frame time, not just CPU submission time.
#if defined(_M_X64) || defined(_WIN64)
    if (g_modConfig.gpuSyncTimingLogging) GpuSyncMarkX64("frame-start");
#endif

#if defined(_M_X64) || defined(_WIN64)
    // Plugin frame callbacks, after NCP's own overlay. Not on the offscreen blur/tint passes, which also end scenes.
    if (g_scenePassIsFinal) NcpPluginRaiseFrameX64(device);
#endif
    HRESULT gpuSyncHr = g_origEndScene(device);

#if defined(_M_X64) || defined(_WIN64)
    if (g_modConfig.gpuSyncTimingLogging) GpuSyncMarkX64("frame-end");
#endif

    // Real fix (2026-09-30), moved here from BEFORE g_origEndScene above after
    // a real, live-confirmed boot freeze: the proactive-preload trigger calls
    // a real native file load synchronously -- a genuinely uncached first load
    // of a real multi-megabyte .iwi file blocked the frame for 1.3+ seconds
    // (diskReadOpsThisSecond spiked to 117354 at the exact frame), and since
    // the old call site ran BEFORE the real EndScene/Present call-through,
    // that block delayed frame presentation itself -- the game looked
    // completely frozen rather than just hitching between frames. Running
    // these here instead means any blocking I/O happens strictly AFTER the
    // current frame has already been presented -- the visible frame already
    // reached the screen; only the return to the game's own per-frame loop
    // is delayed, the same class of stall a real disk-bound native asset
    // load would cause anyway. See known_issues_x64.md issue #19's newest
    // round for the complete incident record.
    if (s_deferredQueueLevelPreload) {
        s_deferredQueueLevelPreload = false;
        QueueLevelImagePreloadX64_Exported();
    }
    PumpLevelImagePreloadX64_Exported();
    PumpLevelImageNameResolveX64_Exported(); // 2026-09-29, name-driven fetch --
        // see its own header comment (analog_input_hooks_x64.cpp).

    return gpuSyncHr;
}

} // namespace

// Size of the swap-chain back buffer when the current render target IS the back buffer (the visible presentation
// pass), else false. Cached per millisecond: this is reached from every hint and every mouse event.
static bool GetVisibleBackBufferSize(void* device, int& outW, int& outH)
{
    static DWORD s_tick = 0;
    static void* s_device = nullptr;
    static bool s_ok = false;
    static int s_w = 0, s_h = 0;
    const DWORD now = GetTickCount();
    if (device == s_device && now == s_tick) { outW = s_w; outH = s_h; return s_ok; }
    s_device = device; s_tick = now; s_ok = false; s_w = s_h = 0;
    typedef HRESULT(WINAPI* GetBackBuffer_t)(void* This, UINT iSwapChain, UINT iBackBuffer, DWORD Type, void** ppBackBuffer);
    void** deviceVtbl = *reinterpret_cast<void***>(device);
    auto getRenderTarget = reinterpret_cast<GetRenderTarget_t>(deviceVtbl[kGetRenderTargetVtableIndex]);
    auto getBackBuffer = reinterpret_cast<GetBackBuffer_t>(deviceVtbl[18]);
    void* rt = nullptr;
    void* bb = nullptr;
    if (SUCCEEDED(getRenderTarget(device, 0, &rt)) && rt && SUCCEEDED(getBackBuffer(device, 0, 0, 0, &bb)) && bb) {
        SurfaceDesc rd{}, bd{};
        if (SUCCEEDED(reinterpret_cast<SurfaceGetDesc_t>((*reinterpret_cast<void***>(rt))[kSurfaceGetDescVtableIndex])(rt, &rd)) &&
            SUCCEEDED(reinterpret_cast<SurfaceGetDesc_t>((*reinterpret_cast<void***>(bb))[kSurfaceGetDescVtableIndex])(bb, &bd)) &&
            rd.Width == bd.Width && rd.Height == bd.Height && rd.Width > 0 && rd.Height > 0) {
            s_w = static_cast<int>(rd.Width); s_h = static_cast<int>(rd.Height); s_ok = true;
        }
    }
    if (rt) reinterpret_cast<Release_t>((*reinterpret_cast<void***>(rt))[kSurfaceReleaseVtableIndex])(rt);
    if (bb) reinterpret_cast<Release_t>((*reinterpret_cast<void***>(bb))[kSurfaceReleaseVtableIndex])(bb);
    outW = s_w; outH = s_h;
    return s_ok;
}

void GetRealScreenSize(void* deviceIn, int& outWidth, int& outHeight)
{
    outWidth = 1920;
    outHeight = 1080;
    bool gotViewport = false;
    DWORD vpX = 0, vpY = 0; // logged below, not yet applied as a draw offset anywhere -- see this
                             // function's own diagnostic-log comment for why.
    if (deviceIn) {
        // SEH-guarded (2026-09-29) -- real, live-confirmed crash (WER dump):
        // a caller can still legitimately pass a device pointer that's
        // fresh at the call site but races a real device-recreation event
        // (this engine destroys and fully recreates the D3D9 device on any
        // display-mode change) landing between the caller reading it and
        // this vtable call actually executing. The real, root-cause fix is
        // each such caller keeping its own device tracking current (see
        // SetLastKnownRenderDevice's own callers) -- this guard is real,
        // cheap defense-in-depth on top of that, matching this project's
        // own established "engine memory is on the other side of every
        // call, guard it" convention (e.g. dvar_write_x64.cpp's ApplyOne):
        // a crash here degrades to the same window-rect fallback below,
        // never takes the whole process down.
        __try {
            void** deviceVtbl = *reinterpret_cast<void***>(deviceIn);
            auto getViewport = reinterpret_cast<GetViewport_t>(deviceVtbl[kGetViewportVtableIndex]);
            D3DViewport9 vp = {};
            if (SUCCEEDED(getViewport(deviceIn, &vp)) && vp.Width > 0 && vp.Height > 0) {
                outWidth = static_cast<int>(vp.Width);
                outHeight = static_cast<int>(vp.Height);
                vpX = vp.X;
                vpY = vp.Y;
                gotViewport = true;
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            gotViewport = false;
        }
    }
    // With the engine's own internal resolution (InternalRenderScalePercent=0 renders at 720p), the viewport the
    // engine last set can be smaller than the back buffer the overlay actually draws into, while its 2D draw
    // positions are in back buffer pixels. Everything here (hint scale, centring, mouse mapping) then used the
    // small viewport and landed in the top-left. On the visible pass the back buffer is the real screen.
    if (gotViewport && vpX == 0 && vpY == 0 && deviceIn) {
        int bw = 0, bh = 0;
        bool ok = false;
        __try { ok = GetVisibleBackBufferSize(deviceIn, bw, bh); } __except (EXCEPTION_EXECUTE_HANDLER) { ok = false; }
        if (ok && (bw > outWidth || bh > outHeight)) { outWidth = bw; outHeight = bh; }
    }
    if (!gotViewport) {
        HWND hwnd = GetGameWindow();
        RECT clientRect;
        if (hwnd && GetClientRect(hwnd, &clientRect)) {
            outWidth = clientRect.right - clientRect.left;
            outHeight = clientRect.bottom - clientRect.top;
        }
    }

    // Live-reported 2026-07-31 (second round, 1440p): glyphs/text still landed wrong
    // even after scaling by the window's GetClientRect -- logged once per distinct
    // reading (not every frame) so a live repro's proxy_d3d9.log shows whether the real
    // viewport (ground truth for our own quads' coordinate space) ever actually
    // disagreed with the window's client rect, confirming or ruling out that theory.
    //
    // Live-reported 2026-08-08: "major scaling issues at small resolutions" -- corner
    // hints landed in the WRONG POSITION ENTIRELY at 800x600 (4:3, not this project's
    // usual 16:9 reference aspect). Working hypothesis, NOT YET CONFIRMED: this
    // engine has a real `ui_r_aspectratio` dvar (vanilla_settings_table.h), so it
    // may render its own UI at non-16:9 output resolutions via a letterboxed/
    // pillarboxed viewport (a real D3D9 SetViewport with a non-zero X/Y origin and a
    // sub-backbuffer Width/Height) rather than stretching -- if so, our own quads
    // (D3DFVF_XYZRHW, drawn assuming the backbuffer's origin is always (0,0), see
    // this struct's own header comment) would land offset by however much that
    // viewport's real X/Y differs from zero, since neither is ever read or applied
    // anywhere in this file. vpX/vpY are now included in this log line specifically
    // so a live repro at a non-16:9 resolution (800x600 confirmed reproducing the
    // bug; also worth checking an ultra-wide 21:9+ res, the opposite letterbox
    // direction) will show directly whether this hook's OWN GetViewport call ever
    // actually sees a non-zero X/Y -- if it does, that confirms the theory and the
    // fix is to add that offset to every quad's draw position; if it stays (0,0)
    // even when the bug reproduces, this theory is wrong and something else (the
    // real UI ortho/safe-area transform, unrelated to this hook's own viewport read)
    // is the actual cause. Deliberately NOT guessing a fix from this alone -- see
    // `re_notes/known_issues.md`'s own "never guess positioning without live data"
    // precedent (already burned several rounds on the manual-position glyph tables).
    static int s_lastLoggedWidth = -1, s_lastLoggedHeight = -1;
    static DWORD s_lastLoggedVpX = 0xFFFFFFFFu, s_lastLoggedVpY = 0xFFFFFFFFu;
    static int s_resScaleLogLines = 0; // cap: viewport size alternates between render targets and thrashed the change-only check
    if ((g_modConfig.unboundedDevLog || s_resScaleLogLines < 20) && (outWidth != s_lastLoggedWidth || outHeight != s_lastLoggedHeight ||
        vpX != s_lastLoggedVpX || vpY != s_lastLoggedVpY)) {
        ++s_resScaleLogLines;
        s_lastLoggedWidth = outWidth;
        s_lastLoggedHeight = outHeight;
        s_lastLoggedVpX = vpX;
        s_lastLoggedVpY = vpY;
        char buf[192];
        sprintf_s(buf, "[overlay-hud][res-scale] real screen size=%dx%d vp.X=%lu vp.Y=%lu (source=%s)",
                   outWidth, outHeight, vpX, vpY, gotViewport ? "GetViewport" : "GetClientRect-fallback");
        LogFromController(buf);
    }
}

void* GetLastKnownRenderDevice()
{
    return g_lastKnownRenderDevice;
}

void SetLastKnownRenderDevice(void* device)
{
    if (device) g_lastKnownRenderDevice = device;
}

void GetResolutionScale(void* deviceIn, float& outScaleX, float& outScaleY)
{
    int width = 1920, height = 1080;
    GetRealScreenSize(deviceIn, width, height);
    // REVERTED 2026-08-03: a same-day theory that this engine's real UI design
    // space is 720p (not 1080p) was tried here and confirmed WRONG live -- it
    // broke the cursor size and corner hints (both previously correct) and
    // still didn't fix the issue #51 manual-position list glyphs it was meant
    // to address. Back to the original, proven-correct 1920x1080 reference.
    // The manual-position glyphs' real problem is still open -- see issue #51.
    outScaleX = static_cast<float>(width) / 1920.0f;
    outScaleY = static_cast<float>(height) / 1080.0f;
}

// Live-reported 2026-08-16 (glyph position editor, issue #51 follow-up): "we still
// cant drag the icon" -- clicks were landing at exactly the raw WM_MOUSEMOVE value
// with zero conversion applied (confirmed via a click-diagnostic log:
// mouseDesign always == mouseRaw, even at a 2560x1440 window / 1920x1080 viewport
// where a real conversion should have visibly differed). Root cause: the glyph
// editor was (wrongly) using ConvertRealScreenPosToDesignSpace (analog_input_hooks.cpp),
// which divides by GetResolutionScale -- i.e. viewport-size-vs-1920 -- built for a
// DIFFERENT input space entirely (a native draw call's own param_2/param_3, already
// in VIEWPORT/backbuffer pixels, per that function's own header comment). A raw
// WM_MOUSEMOVE position is NOT in that space -- it's real WINDOW CLIENT pixels
// (2560x1440 here), a third, separate coordinate system this engine's own
// stretch-blit-to-fill-the-window rendering technique introduces (see
// DrawCustomCursorIfNeeded's own 2026-08-01 comment thread, which already solved
// exactly this problem for the custom cursor overlay via a proven, live-tested
// two-step window-to-viewport-to-design conversion). Dividing by GetResolutionScale
// alone (1.0 whenever the viewport already equals 1920x1080, exactly this repro)
// silently no-ops when window and viewport sizes differ -- which is why the click
// diagnostic showed mouseDesign identically equal to mouseRaw. Algebraically,
// DrawCustomCursorIfNeeded's two-step ratio (window->viewport, then viewport->design
// via GetResolutionScale) reduces to a single multiply against the real window size
// alone -- the viewport size cancels out entirely -- so this is that same proven
// math, just in its simplified single-step form, exposed for analog_input_hooks.cpp
// (a different translation unit) to use for mouse-driven UI hit-testing.
void ConvertMouseClientPosToDesignSpace(int mouseClientX, int mouseClientY, float& outDesignX, float& outDesignY)
{
    HWND hwnd = GetGameWindow();
    RECT clientRect{};
    if (hwnd && GetClientRect(hwnd, &clientRect) &&
        (clientRect.right - clientRect.left) > 0 && (clientRect.bottom - clientRect.top) > 0) {
        float windowW = static_cast<float>(clientRect.right - clientRect.left);
        float windowH = static_cast<float>(clientRect.bottom - clientRect.top);
        outDesignX = static_cast<float>(mouseClientX) * (1920.0f / windowW);
        outDesignY = static_cast<float>(mouseClientY) * (1080.0f / windowH);
        return;
    }
    outDesignX = static_cast<float>(mouseClientX);
    outDesignY = static_cast<float>(mouseClientY);
}

// See this function's own header comment (overlay_hud.h) for the full root-cause
// story. Returns the SMALLER of the two per-axis scale factors -- guarantees a
// SIZE multiplied by this never overflows either real screen dimension, and
// (critically) uses the SAME single value for both width and height of a given
// element, so a fixed-aspect asset (a glyph icon PNG, an icon-to-text gap
// relative to that icon) never gets stretched/squished out of its real
// proportions the way independently scaling width by scaleX and height by
// scaleY does. Identical to scaleX==scaleY at any 16:9 resolution (every
// resolution this project had ever been live-tested at before this fix), so
// every already-confirmed-correct 16:9 size is provably unaffected.
float GetUniformSizeScale(void* deviceIn)
{
    float scaleX = 1.0f, scaleY = 1.0f;
    GetResolutionScale(deviceIn, scaleX, scaleY);
    return scaleX < scaleY ? scaleX : scaleY;
}

void OnDeviceRecreated()
{
    LogFromController("[overlay-hud] device recreated (no Reset() call seen) -- releasing this project's own cached textures");
    ReleaseAllCachedTextures();
}

// ---- StretchRect downscale filter (2026-09-21) -------------------------------------------
// Live report: at InternalRenderScalePercent=200 the image still looks low-res / aliased. The scene is
// rendered at 2x, then the engine resolves it down to native; if that resolve uses a POINT/NONE filter
// the extra samples are thrown away (no supersampling benefit). This hook logs every distinct
// StretchRect size/filter combination once (capped) so the real resolve is identifiable, and forces
// LINEAR for any genuine downscale (an exact 2:1 bilinear is a 2x2 box average = real SSAA).
typedef HRESULT(WINAPI* StretchRectHook_t)(void* This, void* pSrc, const RECT* pSrcRect, void* pDst, const RECT* pDstRect, DWORD filter);
StretchRectHook_t g_origStretchRect = nullptr;

HRESULT WINAPI Hook_StretchRect(void* This, void* pSrc, const RECT* pSrcRect, void* pDst, const RECT* pDstRect, DWORD filter)
{
    DWORD useFilter = filter;
    if (pSrc && pDst && filter != kD3DTEXF_LINEAR && !pSrcRect && !pDstRect) {
        SurfaceDesc sd{}, dd{};
        void** sv = *reinterpret_cast<void***>(pSrc);
        void** dv = *reinterpret_cast<void***>(pDst);
        const bool okS = SUCCEEDED(reinterpret_cast<SurfaceGetDesc_t>(sv[kSurfaceGetDescVtableIndex])(pSrc, &sd));
        const bool okD = SUCCEEDED(reinterpret_cast<SurfaceGetDesc_t>(dv[kSurfaceGetDescVtableIndex])(pDst, &dd));
        if (okS && okD) {
            static DWORD s_seen[32][5];
            static int s_seenCount = 0;
            bool isNew = true;
            for (int i = 0; i < s_seenCount; ++i)
                if (s_seen[i][0] == sd.Width && s_seen[i][1] == sd.Height && s_seen[i][2] == dd.Width &&
                    s_seen[i][3] == dd.Height && s_seen[i][4] == filter) { isNew = false; break; }
            if (isNew && s_seenCount < 32) {
                s_seen[s_seenCount][0] = sd.Width; s_seen[s_seenCount][1] = sd.Height;
                s_seen[s_seenCount][2] = dd.Width; s_seen[s_seenCount][3] = dd.Height;
                s_seen[s_seenCount][4] = filter;
                ++s_seenCount;
                char b[160];
                sprintf_s(b, "[stretchrect] %lux%lu -> %lux%lu filter=%lu fmtS=%lu fmtD=%lu", sd.Width, sd.Height,
                          dd.Width, dd.Height, filter, sd.Format, dd.Format);
                LogFromController(b);
            }
            const bool downscale = sd.Width > dd.Width && sd.Height > dd.Height;
            if (downscale && g_modConfig.internalRenderScalePercent > 100 && dd.Width >= 640) {
                const HRESULT hr = g_origStretchRect(This, pSrc, pSrcRect, pDst, pDstRect, kD3DTEXF_LINEAR);
                if (SUCCEEDED(hr)) return hr;
            }
        }
    }
    return g_origStretchRect(This, pSrc, pSrcRect, pDst, pDstRect, useFilter);
}

void InstallEndSceneHook(void* realDevice)
{
    if (!realDevice) return;

    // Runs on EVERY call, not just the first -- unlike the hook installation below
    // (guarded by g_origEndScene, since MinHook only needs to patch EndScene/Reset
    // once ever), the icon texture cache genuinely needs repopulating after a device
    // recreation too (OnDeviceRecreated already cleared it via
    // ReleaseAllCachedTextures by the time d3d9_hook.cpp calls this). See
    // PrewarmGlyphIconTextures's own comment for why this needs to happen here at
    // all rather than staying lazy.
    PrewarmGlyphIconTextures(realDevice);

    // Same "pay it up front, not during play" precedent extended to every other
    // lazily-created UI resource in this file, 2026-08-24. EnsureWhiteTexture is a
    // trivial 1x1 fill, but EnsureBlurShader is a REAL CreatePixelShader call from
    // precompiled ps_2_0 bytecode (options_blur_ps.h) -- literally the shader-
    // compilation-stutter pattern this whole prewarm approach is modeled on, and it
    // was previously left to fire the first time the custom Options screen's blurred
    // background region was ever drawn, mid-gameplay. EnsureDebugMarkerTexture is
    // TEMPORARY debug scaffolding (see its own comment) and negligible either way,
    // included for completeness since it costs nothing extra to warm here too.
    EnsureWhiteTexture(realDevice);
    EnsureBlurTexture(realDevice);
    EnsureBlurShader(realDevice);
    EnsureDebugMarkerTexture(realDevice);

#if defined(_M_X64) || defined(_WIN64)
    InstallRtDiagX64(realDevice);
    InstallViewmodelHookX64();               // weapon silhouette for the RT composite
    InstallRtSunShadowHooksX64(realDevice); // RT sun shadows (rt_sunshadow_x64.cpp), only when enabled
    InstallDepthStencilHookX64(realDevice); // real resource-tagging groundwork,
        // 2026-09-24 -- guarded internally (g_origSetDepthStencilSurface), safe
        // to call every time this function runs.
    EnsureObjectMotionGlobalsResolvedX64(); // real one-time signature scan,
        // 2026-09-24 -- guarded internally, safe to call every time this
        // function runs; moved here (device-creation time) specifically to
        // keep the actual scan off the live render loop -- see that
        // function's own comment for the "huge fps cost" this fixes.
#endif

    // Already installed: for every device where MinHook did it, for this one only through the method table (com_hook.h).
    const auto needs = [realDevice](const void* original, int index, void* detour) { return !original || ComMethodLeftOut(realDevice, index, detour); };
    if (!needs(reinterpret_cast<const void*>(g_origEndScene), kEndSceneVtableIndex, reinterpret_cast<void*>(&Hook_EndScene))) return;
    // Reset first: the overlay creates default-pool resources from EndScene, and without the Reset
    // hook releasing them a display-mode change would fail. No Reset hook, no overlay.
    // See the big comment above Hook_Reset for why this exists (live-reported
    // CRITICAL crash on display-mode change).
    bool resetHooked = g_origReset != nullptr;
    if (needs(reinterpret_cast<const void*>(g_origReset), kResetVtableIndex, reinterpret_cast<void*>(&Hook_Reset))) {
        resetHooked = HookComMethod(realDevice, kResetVtableIndex, reinterpret_cast<void*>(&Hook_Reset),
            reinterpret_cast<void***>(&g_origReset), "Reset", &LogFromController) == MH_OK;
    }

    if (!resetHooked) {
        LogFromController("[overlay-hud] Reset could not be hooked -- overlay not installed");
        return;
    }

    HookComMethod(realDevice, kEndSceneVtableIndex, reinterpret_cast<void*>(&Hook_EndScene),
        reinterpret_cast<void***>(&g_origEndScene), "EndScene", &LogFromController);
    if (needs(reinterpret_cast<const void*>(g_origStretchRect), kStretchRectVtableIndex, reinterpret_cast<void*>(&Hook_StretchRect))) // the downscale filter
        HookComMethod(realDevice, kStretchRectVtableIndex, reinterpret_cast<void*>(&Hook_StretchRect),
            reinterpret_cast<void***>(&g_origStretchRect), "StretchRect", &LogFromController);

    // 2026-08-17: runtime material/texture capture for tools/ui_harness's .menu
    // renderer -- see asset_capture.h's own header comment. No-op internally when
    // g_modConfig.captureRuntimeMenuAssets is off.
    AssetCapture_InstallHookIfEnabled(realDevice);

    // 2026-09-29: viewport-triggered texture capture (the third real capture
    // path for the texture-upscale-cache feature) -- see
    // texture_viewport_capture.h's own header comment. No-op internally when
    // TextureRenderRes==1.
    TextureViewportCapture::InstallSetTextureHook(realDevice);
}

namespace {
// Handles from AddFontMemResourceEx -- each represents this DLL's own private,
// in-process-only registration of one embedded .ttf. nullptr means "not loaded"
// (either LoadOverlayFonts was never called, or it failed and was logged).
HANDLE g_fontResourceRegular = nullptr;
HANDLE g_fontResourceItalic = nullptr;
// The second bundled variant (2026-08-24) -- "Isotherm Sans UI", the general
// default; see resource.h's own comment for why two variants exist.
HANDLE g_fontResourceUiRegular = nullptr;
HANDLE g_fontResourceUiItalic = nullptr;

bool LoadOneFontResource(HMODULE selfModule, int resourceId, HANDLE& outHandle, const char* label)
{
    HRSRC res = FindResourceA(selfModule, MAKEINTRESOURCEA(resourceId), RT_RCDATA);
    if (!res) {
        char buf[192];
        sprintf_s(buf, "[overlay-font] FindResourceA failed for %s (id %d) -- GetLastError=%lu",
            label, resourceId, GetLastError());
        LogFromController(buf);
        return false;
    }
    HGLOBAL loaded = LoadResource(selfModule, res);
    void* data = loaded ? LockResource(loaded) : nullptr;
    DWORD size = SizeofResource(selfModule, res);
    if (!data || size == 0) {
        char buf[192];
        sprintf_s(buf, "[overlay-font] LoadResource/LockResource failed for %s -- GetLastError=%lu",
            label, GetLastError());
        LogFromController(buf);
        return false;
    }
    DWORD numFontsAdded = 0;
    HANDLE fontHandle = AddFontMemResourceEx(data, size, nullptr, &numFontsAdded);
    if (!fontHandle || numFontsAdded == 0) {
        char buf[192];
        sprintf_s(buf, "[overlay-font] AddFontMemResourceEx failed for %s (%lu bytes) -- GetLastError=%lu",
            label, size, GetLastError());
        LogFromController(buf);
        return false;
    }
    outHandle = fontHandle;
    char buf[192];
    sprintf_s(buf, "[overlay-font] %s loaded as a private in-process font (%lu bytes, %lu face(s))",
        label, size, numFontsAdded);
    LogFromController(buf);
    return true;
}
} // namespace

bool LoadOverlayFonts(void* selfModuleHandle)
{
    HMODULE selfModule = static_cast<HMODULE>(selfModuleHandle);
    g_selfModule = selfModule; // also needed by the glyph-icon loader (issue #48)
    // 2026-08-24: Isotherm Sans replaces Barlow Condensed SemiBold as the bundled
    // default -- always registered here regardless of g_modConfig.overlayFontFamily,
    // so the compiled-in default keeps working even if the config ever specifies a
    // system font that isn't actually installed (GDI falls back to whatever's
    // currently registered under the requested name, which for "Isotherm Sans"
    // itself is always this private registration).
    bool okRegular = LoadOneFontResource(selfModule, IDR_FONT_ISOTHERMSANS,
        g_fontResourceRegular, "Isotherm Sans");
    bool okItalic = LoadOneFontResource(selfModule, IDR_FONT_ISOTHERMSANS_ITALIC,
        g_fontResourceItalic, "Isotherm Sans Italic");
    // Second bundled variant (2026-08-24) -- "Isotherm Sans UI", the general default
    // (see resource.h's own comment). Loaded unconditionally alongside the Condensed
    // pair above, same reasoning: the compiled-in default must keep working
    // regardless of anything g_modConfig.overlayFontFamily or a per-hint override
    // ever requests.
    bool okUiRegular = LoadOneFontResource(selfModule, IDR_FONT_ISOTHERMSANS_UI,
        g_fontResourceUiRegular, "Isotherm Sans UI");
    bool okUiItalic = LoadOneFontResource(selfModule, IDR_FONT_ISOTHERMSANS_UI_ITALIC,
        g_fontResourceUiItalic, "Isotherm Sans UI Italic");
    return okRegular && okItalic && okUiRegular && okUiItalic;
}

void UnloadOverlayFonts()
{
    if (g_fontResourceRegular) {
        RemoveFontMemResourceEx(g_fontResourceRegular);
        g_fontResourceRegular = nullptr;
    }
    if (g_fontResourceItalic) {
        RemoveFontMemResourceEx(g_fontResourceItalic);
        g_fontResourceItalic = nullptr;
    }
    if (g_fontResourceUiRegular) {
        RemoveFontMemResourceEx(g_fontResourceUiRegular);
        g_fontResourceUiRegular = nullptr;
    }
    if (g_fontResourceUiItalic) {
        RemoveFontMemResourceEx(g_fontResourceUiItalic);
        g_fontResourceUiItalic = nullptr;
    }
}

void ShowOverlayMessage(const char* text, unsigned long durationMs, OverlayAnimStyle style)
{
    // 2026-12-27: they queue (short_messages.h). A notice that waits for an answer still comes first, but nothing is lost
    // behind it any more, and a new message lets the one on screen be read before it takes its place.
    //
    // 2026-09-15 -- an ordinary, auto-expiring toast must never silently clobber a
    // dismiss-required warning (ShowOverlayMessageUntilDismissed) already on screen.
    // Before this guard, any routine ShowOverlayMessage call racing an active warning
    // (e.g. the real "MW32011NCP Started" toast d3d9_hook.cpp fires at device-create
    // time, which runs AFTER DllMain -- exactly the ordering a real must-see warning
    // shown from DllMain would race against) unconditionally set
    // g_overlayRequiresDismiss = false, silently replacing the warning modal with a
    // normal timed toast the player could miss by looking away for a few seconds --
    // defeating the entire point of ShowOverlayMessageUntilDismissed's own "must not
    // be missable" guarantee. Real priority, not just a different draw path: an
    // active warning modal now blocks every ordinary toast until it's actually
    // dismissed by the player.
    AcquireSRWLockExclusive(&g_overlayLock);
    const bool notice = g_overlayActive && g_overlayRequiresDismiss, sameAgain = g_overlayActive && !notice && short_messages::SameButNumbers(g_overlayText, text);
    if (g_overlayActive && !sameAgain) {
        g_shortMessages.Add(text, durationMs, static_cast<int>(style));
        ReleaseSRWLockExclusive(&g_overlayLock);
        return;
    }
    strncpy_s(g_overlayText, text, _TRUNCATE);
    g_overlayStartMs = GetTickCount();
    g_overlayDurationMs = durationMs;
    g_overlayStyle = style;
    g_overlayRequiresDismiss = false;
    g_overlayActive = true;
    ReleaseSRWLockExclusive(&g_overlayLock);
}

// Issue #92, 2026-08-26 -- real, safety-relevant warnings (currently: the
// ForceD3D9On12/InternalRenderScalePercent vid_restart guard) that must not be
// missable by looking away for a few seconds, unlike an ordinary timed toast.
// Stays on screen until the player presses Enter/Space/left-click -- see
// DrawOverlayMessage's own dismiss-handling for the mechanism.
//
// v0.0.3-x64: queued, not replacing -- if a dismiss-required modal is already on screen, this one waits its turn (see
// g_modalQueue). An identical message already showing or waiting is not added twice. If the queue is ever full the
// NEW message is dropped (and logged): the ones already queued were raised first and may be the more important.
// A timed toast on screen is simply replaced, as before.
namespace {
void ShowModalImpl(const char* text, OverlayAnimStyle style, int tag, unsigned flags)
{
    if (!text || !text[0]) return;
    bool dropped = false;
    AcquireSRWLockExclusive(&g_overlayLock);
    const bool alreadyThere = tag != 0
        ? ((g_overlayActive && g_overlayRequiresDismiss && g_overlayModalTag == tag) || FindQueuedTagLocked(tag) >= 0)
        : IsModalShownOrQueuedLocked(text);
    if (alreadyThere) {
        // already visible or waiting -- nothing to do (a tagged modal's owner uses UpdateTaggedModal to change it)
    } else if (!(g_overlayActive && g_overlayRequiresDismiss)) {
        ActivateModalLocked(text, style, tag, flags);
    } else if (g_modalQueueCount < kModalQueueCapacity) {
        QueuedModal& slot = g_modalQueue[(g_modalQueueHead + g_modalQueueCount) % kModalQueueCapacity];
        strncpy_s(slot.text, text, _TRUNCATE);
        slot.style = style;
        slot.tag = tag;
        slot.flags = flags;
        ++g_modalQueueCount;
    } else {
        dropped = true;
    }
    ReleaseSRWLockExclusive(&g_overlayLock);
    if (dropped) {
        // Logged outside the lock. The text itself is not interpolated (unbounded length -- this project's recurring
        // sprintf_s crash class), so log a fixed line followed by the message as its own line.
        LogFromController("[overlay] modal queue full -- dropped this dismiss-required message:");
        LogFromController(text);
    }
}
} // namespace

bool NcpModalOnScreenX64()
{
    AcquireSRWLockShared(&g_overlayLock);
    const bool up = g_overlayActive && g_overlayRequiresDismiss;
    ReleaseSRWLockShared(&g_overlayLock);
    return up;
}

void ShowOverlayMessageUntilDismissed(const char* text, OverlayAnimStyle style)
{
    ShowModalImpl(text, style, 0, 0);
}

void ShowTaggedModal(int tag, const char* text, unsigned flags)
{
    if (tag == 0) return;
    ShowModalImpl(text, OverlayAnimStyle::Plain, tag, flags);
}

bool UpdateTaggedModal(int tag, const char* text, unsigned flags)
{
    if (tag == 0 || !text || !text[0]) return false;
    bool found = false;
    AcquireSRWLockExclusive(&g_overlayLock);
    if (g_overlayActive && g_overlayRequiresDismiss && g_overlayModalTag == tag) {
        const bool wasBusy = (g_overlayModalFlags & kModalFlagBusy) != 0;
        strncpy_s(g_overlayText, text, _TRUNCATE);
        g_overlayModalFlags = flags;
        if (wasBusy && !(flags & kModalFlagBusy)) {
            // Becoming dismissable: require a fresh release + the 200ms guard, so an input held during the busy phase
            // can't instantly dismiss the result.
            g_overlayStartMs = GetTickCount();
            g_modalDismissArmed = false;
        }
        found = true;
    } else {
        const int i = FindQueuedTagLocked(tag);
        if (i >= 0) {
            QueuedModal& q = g_modalQueue[(g_modalQueueHead + i) % kModalQueueCapacity];
            strncpy_s(q.text, text, _TRUNCATE);
            q.flags = flags;
            found = true;
        }
    }
    ReleaseSRWLockExclusive(&g_overlayLock);
    return found;
}

void CloseTaggedModal(int tag)
{
    if (tag == 0) return;
    AcquireSRWLockExclusive(&g_overlayLock);
    if (g_overlayActive && g_overlayRequiresDismiss && g_overlayModalTag == tag) {
        g_overlayModalTag = 0;
        g_overlayModalFlags = 0;
        if (!PopNextQueuedModalLocked()) NextShortMessageLocked();
    } else {
        const int i = FindQueuedTagLocked(tag);
        if (i >= 0) RemoveQueuedAtLocked(i);
    }
    ReleaseSRWLockExclusive(&g_overlayLock);
}

ModalChoice TakeTaggedModalChoice(int tag)
{
    ModalChoice result = ModalChoice::None;
    AcquireSRWLockExclusive(&g_overlayLock);
    if (tag != 0 && g_modalChoiceTag == tag) {
        result = static_cast<ModalChoice>(g_modalChoice);
        g_modalChoiceTag = 0;
        g_modalChoice = 0;
    }
    ReleaseSRWLockExclusive(&g_overlayLock);
    return result;
}

bool IsTaggedModalShownOrQueued(int tag)
{
    if (tag == 0) return false;
    AcquireSRWLockExclusive(&g_overlayLock);
    const bool there = (g_overlayActive && g_overlayRequiresDismiss && g_overlayModalTag == tag) || FindQueuedTagLocked(tag) >= 0;
    ReleaseSRWLockExclusive(&g_overlayLock);
    return there;
}

void RequestGlyphIconOverlay(float x, float y, float w, float h, const char* assetName)
{
    strncpy_s(g_pendingIconAssetName, assetName, _TRUNCATE);
    g_pendingIconX = x;
    g_pendingIconY = y;
    g_pendingIconW = w;
    g_pendingIconH = h;
    g_pendingIconRequestedThisFrame = true;
}

void RequestCustomHintOverlay(float x, float y, const char* prefixText, const char* suffixText,
                               const char* assetName, bool centerOnScreen, bool flashIcon,
                               GameplayHintSlotId slotId, const char* topLineText, FontRole fontRole)
{
#if defined(_M_X64) || defined(_WIN64)
    if (EngineGlyphs_ReplacesOverlayX64()) return; // the engine draws the game's prompts and menu buttons itself
#endif
    GameplayHintSlot& slot = g_gameplayHintSlots[static_cast<int>(slotId)];
    strncpy_s(slot.prefixText, prefixText, _TRUNCATE);
    strncpy_s(slot.suffixText, suffixText, _TRUNCATE);
    strncpy_s(slot.assetName, assetName, _TRUNCATE);
    slot.x = x;
    slot.y = y;
    slot.centerOnScreen = centerOnScreen;
    slot.flashIcon = flashIcon;
    strncpy_s(slot.topLineText, topLineText, _TRUNCATE);
    slot.fontRole = fontRole;
    slot.requestedThisFrame = true;
}

void AppendCustomHintSuffix(const char* extraText, GameplayHintSlotId slotId)
{
    GameplayHintSlot& slot = g_gameplayHintSlots[static_cast<int>(slotId)];
    if (!slot.requestedThisFrame) return;
    strncat_s(slot.suffixText, extraText, _TRUNCATE);
}

// Menu-hint counterpart to RequestCustomHintOverlay above -- see the big comment
// above g_menuHintSlots for why this is a small pool of slots (appended to, one per
// call THIS FRAME) rather than a single overwritten request. Silently drops the
// request if more than kMaxMenuHintSlots menu hints somehow fire in one frame --
// safe degradation (that hint just doesn't get its icon this frame) rather than a
// buffer overrun or a crash.
void RequestMenuHintOverlay(float x, float y, const char* prefixText, const char* suffixText,
                             const char* assetName, DWORD color, bool isBackShortcut)
{
#if defined(_M_X64) || defined(_WIN64)
    if (EngineGlyphs_ReplacesOverlayX64()) return; // the engine draws the game's prompts and menu buttons itself
#endif
    // Live-reported 2026-08-01: on a modal popup (e.g. "Choose Game Mode" over
    // Special Ops), the UNDERLYING screen's own corner hint ("Friends") kept
    // showing instead of the modal's own ("Back") -- "the game doesnt show it
    // [Friends], friends is meant to be behind the greyed out background." Root
    // cause: the underlying screen's hint call still fires every frame even while
    // a modal covers it (its owning screen doesn't know/care it's obscured) --
    // natively it gets painted over by the modal's own darkening overlay and
    // disappears, but this project's redraw happens at end-of-frame (EndScene),
    // after everything else, so it always ends up on top regardless of native
    // paint order. Fix: if a NEW request this frame lands at roughly the same
    // screen position as an EARLIER one this same frame (both hints share one
    // fixed corner-hint box, confirmed live: Friends/Back's own p2 values are only
    // 5px apart), OVERWRITE that earlier slot instead of adding a new one -- since
    // Hook_DrawGlyphText calls happen in the same order the game itself issues its
    // draw commands, "last call wins" for a shared position approximates native
    // paint order (the modal's own hint, drawn after the screen it covers,
    // naturally overwrites the obscured one). Genuinely different positions still
    // coexist as separate slots.
    //
    // isBackShortcut ROLE-based collapse (2026-08-25, live-reported: "b back shows
    // twice on the buy station screens when you go 3 layers deep") -- the position-
    // tolerance fix above assumes both hints share the SAME standard corner
    // position, true for the main-menu-style screens it was built against, but NOT
    // true for every popup family: a Survival buy-station popup's own real corner
    // hint can land at a genuinely different pixel position than the screen it
    // covers. Since there's only ever conceptually ONE "current Back/ESC-forward
    // hint" regardless of which screen it visually belongs to, a Back-shortcut
    // request collapses into any OTHER slot already marked isBackShortcut this
    // frame first, independent of position -- same "last call wins == native paint
    // order" reasoning as the position-based fix, just keyed on semantic role
    // instead of pixel proximity for this one specific, uniquely-identifiable hint.
    // 2026-09-27: both searches below run over every OWNED slot (MenuHintSlot::inUse), not only the ones requested so
    // far this frame, so a hint re-requested every frame lands back in its own slot and keeps its own fade state -- see
    // MenuHintSlot::inUse. "Last call wins" within a frame is unchanged: the later request overwrites the same slot.
    if (isBackShortcut) {
        for (int i = 0; i < kMaxMenuHintSlots; ++i) {
            MenuHintSlot& existing = g_menuHintSlots[i];
            if (existing.inUse && existing.isBackShortcut) {
                strncpy_s(existing.prefixText, prefixText, _TRUNCATE);
                strncpy_s(existing.suffixText, suffixText, _TRUNCATE);
                strncpy_s(existing.assetName, assetName, _TRUNCATE);
                existing.x = x;
                existing.y = y;
                existing.color = color;
                existing.requestedThisFrame = true;
                return;
            }
        }
    }
    constexpr float kSamePositionToleragePx = 20.0f;
    for (int i = 0; i < kMaxMenuHintSlots; ++i) {
        MenuHintSlot& existing = g_menuHintSlots[i];
        if (!existing.inUse) continue;
        if (fabsf(existing.x - x) < kSamePositionToleragePx && fabsf(existing.y - y) < kSamePositionToleragePx) {
            strncpy_s(existing.prefixText, prefixText, _TRUNCATE);
            strncpy_s(existing.suffixText, suffixText, _TRUNCATE);
            strncpy_s(existing.assetName, assetName, _TRUNCATE);
            existing.x = x;
            existing.y = y;
            existing.color = color;
            existing.isBackShortcut = isBackShortcut;
            existing.requestedThisFrame = true;
            return;
        }
    }
    // New hint: take a free slot; if none is free, reclaim the owned slot that has gone longest without a request
    // (necessarily one only held/fading, never one requested this frame) -- a fading-out hint must not starve a newly
    // appearing one (issue #51's own slot-starvation precedent). Every slot requested this frame = pool genuinely full
    // this frame: dropped, same safe degradation as before.
    int freeIndex = -1;
    for (int i = 0; i < kMaxMenuHintSlots && freeIndex < 0; ++i) {
        if (!g_menuHintSlots[i].inUse) freeIndex = i;
    }
    if (freeIndex < 0) {
        const DWORD now = GetTickCount();
        DWORD oldestAge = 0;
        for (int i = 0; i < kMaxMenuHintSlots; ++i) {
            if (g_menuHintSlots[i].requestedThisFrame) continue;
            const DWORD age = now - g_menuHintFade[i].lastSeenMs; // unsigned difference: GetTickCount-wrap safe
            if (freeIndex < 0 || age > oldestAge) {
                freeIndex = i;
                oldestAge = age;
            }
        }
    }
    if (freeIndex < 0) return;
    MenuHintSlot& slot = g_menuHintSlots[freeIndex];
    g_menuHintFade[freeIndex] = HintFadeState{};
    slot.inUse = true;
    slot.requestedThisFrame = true;
    slot.isBackShortcut = isBackShortcut;
    strncpy_s(slot.prefixText, prefixText, _TRUNCATE);
    strncpy_s(slot.suffixText, suffixText, _TRUNCATE);
    strncpy_s(slot.assetName, assetName, _TRUNCATE);
    slot.x = x;
    slot.y = y;
    slot.color = color;
}

void RequestDebugPositionMarker(int slot, float x, float y)
{
    if (slot < 0 || slot >= kMaxDebugMarkerSlots) return;
    g_pendingMarkerX[slot] = x;
    g_pendingMarkerY[slot] = y;
    g_pendingMarkerRequestedThisFrame[slot] = true;
}

namespace {
struct TestVariant { const char* text; OverlayAnimStyle style; };
const TestVariant kTestVariants[] = {
    { "MW32011NCP Started", OverlayAnimStyle::Plain },
    { "MW32011NCP Started - Thanks For Supporting The Project :P", OverlayAnimStyle::Plain },
    { "MW32011NCP Started", OverlayAnimStyle::Gold },
    { "MW32011NCP Started", OverlayAnimStyle::Rainbow },
    { "MW32011NCP Started", OverlayAnimStyle::Sweep },
};
constexpr int kTestVariantCount = sizeof(kTestVariants) / sizeof(kTestVariants[0]);
constexpr DWORD kTestVariantHoldMs = 4000; // long enough to actually look at each one

bool g_testCycleRunning = false;
int g_testCycleIndex = -1;
DWORD g_testCycleNextAdvanceMs = 0;
} // namespace

void TickOverlayTestCycle()
{
    if (!g_modConfig.overlayTestCycleAllVariants) {
        g_testCycleRunning = false; // config turned off mid-session -- clean restart if re-enabled
        return;
    }

    DWORD now = GetTickCount();
    if (g_testCycleRunning && now < g_testCycleNextAdvanceMs) return;

    g_testCycleRunning = true;
    g_testCycleIndex = (g_testCycleIndex + 1) % kTestVariantCount;
    const TestVariant& v = kTestVariants[g_testCycleIndex];
    // "Removing the timeout" per the user's own request: give this variant the FULL
    // cycle interval as its duration, so it's never cut short early -- the next
    // scheduled call simply overwrites it exactly when the interval elapses.
    ShowOverlayMessage(v.text, kTestVariantHoldMs, v.style);
    g_testCycleNextAdvanceMs = now + kTestVariantHoldMs;
}

// True if an effect with this name is one a dust map profile replaces (see DustProfile). Called from the
// asset-load hook, so it only touches the lazily loaded profile list.
extern "C" bool DustProfileMatchesFxX64(const char* name)
{
    if (!name) return false;
    EnsureDustProfiles();
    for (int i = 0; i < g_dustProfileCount; ++i)
        for (int k = 0; k < g_dustProfiles[i].fxCount; ++k)
            if (strstr(name, g_dustProfiles[i].fx[k])) return true;
    return false;
}
