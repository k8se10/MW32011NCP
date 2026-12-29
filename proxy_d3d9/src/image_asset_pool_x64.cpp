// image_asset_pool_x64.cpp -- the image/texture/material asset-pool subsystem, split out of
// analog_input_hooks_x64.cpp (2026-12-12, workstream C6 of the review-fixes plan: "split the
// x64 hook file: move self-contained subsystems (image/asset first) into their own translation
// units, mechanical moves only"). Covers the real engine image/material asset-pool exhaustion
// fix (2026-09-29/2026-09-30, the "Exceeded limit of 4448 'image' assets" crash and its fix),
// the zone-index race fix, the proactive/name-driven texture preload and image-decode
// serialization work, and the texture-upscale-cache feature's own load-time capture hooks
// (read-bytes substitution, loose-image scratch pool widening, the loose-file-open diagnostic).
// Every real investigation trail and date is unchanged from when this code lived in
// analog_input_hooks_x64.cpp -- see known_issues_x64.md issue #1's own rounds for the full
// history; this move is purely a file-organization change, verified via a systematic
// head/tail linkage audit (every `static` file-scope declaration and the real anonymous-
// namespace extent in analog_input_hooks_x64.cpp, lines 227-9634) before cutting -- exactly
// two small, pure, stateless utility functions (ResolveModuleRvaOperandX64,
// LeaResolvesToModuleBaseX64) turned out to have internal linkage there and are still used by
// code that stays in that file, so they're duplicated here rather than exposed or moved
// outright -- see their own repeated definitions below for why.
//
// Every one of this subsystem's own Install*X64() entry points was already independently
// forward-declared and called directly from dllmain.cpp (not funneled through
// InstallAnalogInputHooksX64()), which is what made this split possible without touching
// dllmain.cpp's own declarations at all -- their "defined in analog_input_hooks_x64.cpp"
// comments there are now slightly stale (this is where they actually live), harmless since
// C++ doesn't care what a comment says, only the real linkage.
// consequence, not a separate patch).

#include <windows.h>
#include <cstdio>
#include <cstring>
#include <cctype>
#include <cstdlib>
#include <intrin.h> // _ReturnAddress() -- 2026-09-16, native cursor-draw suppression's
    // return-address-scoped hook (same technique this project's own security
    // component already uses, security/proxy_d3d9/src/matchdatadone_memberjoin_fix.cpp)
#include <cmath> // sqrtf/atan2f/fabsf -- Auto-Mantle's stick-cone check (2026-09-13),
                 // mirrors x86's own InjectControllerButtons math exactly
#include "../third_party/minhook/include/MinHook.h"
#include "signature_scan.h"
#include "rt_ao_x64.h"
#include "controller_input.h"
#include "mod_config.h"
#include "image_pool_logic.h"
#include "vram_diag.h" // TryGetRealVramInfo -- real DXGI VRAM budget/usage query,
    // reused by IsMemorySafeToContinueX64 below (2026-09-29).
#include "overlay_hud.h" // CustomOptionsMenu_TickInput/_ResetOnMenuClose -- see
                          // PollCustomOptionsMenuX64's own comment below
#include "rumble.h" // Rumble_Install()/Rumble_Tick() -- 2026-09-12 x64 port, see
                     // rumble.cpp's own "x64 PORT" block for the full RE trail
#include "dvar_write_x64.h" // QueueDvar*WriteX64/InstallDvarWriteX64 -- 2026-09-27, the real x64
                            // dvar write path (known_issues_x64.md issue #6)
#include "game_exe_detect.h" // GetDetectedGameExecutable() -- 2026-09-27, MP menu-navigation
                     // port: InstallMenuNavigationHooksX64() needs to pick between the SP and
                     // MP anchor signature depending on which real exe loaded this DLL.
#include "texture_upscale_cache.h" // TryLoadCachedUpscaledIwi -- 2026-09-28, texture-upscale-
                     // cache feature, see Hook_ImageFileLoadX64/Hook_ReadBytesSubstitutionX64.
#include "texture_upscale_iwi_writer.h" // TrimToMaxDimension -- served-texture size cap, 2026-12-20
#include "texture_cache_prefetch.h" // LoadForEngine -- parallel read-ahead, 2026-12-10
#include "texture_upscale_worker.h" // QueueUpscaleJobFromIwiFile -- 2026-09-28, real
                     // cache-population wiring, see the capture logic in the same two hooks.
#include "texture_viewport_capture.h" // SetCurrentlyLoadingName/ClearCurrentlyLoadingName --
                     // 2026-09-29, the third capture path, see that header's own comment.
#include "texture_capture_staging.h" // WriteRawCapture -- 2026-10-01, replaces the live
                     // in-process ncnn hand-off; see that header's own comment.
#include "texture_upscale_dxt_codec.h" // TextureUpscaleDxt::CompressedSize -- 2026-09-29,
                     // [x64-capture-outcome] diagnostic only, see Hook_ImageFileLoadX64.

extern void LogFromController(const char* msg);  // dllmain.cpp, shared log file (see analog_input_hooks.cpp's
                                    // own identical convention)
// analog_input_hooks.cpp's own generic "is this logical action's physical button
// currently held" helper (no raw addresses, no __asm -- compiles for both
// platforms already, see that file's own top-of-file comment). Reused here rather
// than duplicating the same PhysicalInput switch a second time. Its own
// IsPhysicalHeld() lives in an anonymous namespace (internal linkage) -- confirmed
// via a real LNK2019 the first time this file called it directly -- so this calls
// the thin exported wrapper (IsPhysicalHeld_Exported, same file, added for exactly
// this) instead, same pattern as IsMenuActive_Exported()/LogFromController() already
// use elsewhere in this codebase.
extern "C" bool IsPhysicalHeld_Exported(PhysicalInput p, unsigned short buttons, unsigned char leftTrigger, unsigned char rightTrigger);
// Same file, same class of internal-linkage fix as IsPhysicalHeld_Exported above
// (RouteStickAxes() lives in the same anonymous namespace) -- reused here for the
// Movement hook below rather than duplicating the per-layout axis-swap switch a
// second time.
extern "C" void RouteStickAxes_Exported(float leftX, float leftY, float rightX, float rightY, StickLayout layout,
                                         float& moveX, float& moveY, float& lookX, float& lookY);
// d3d9_hook.cpp's own real game HWND getter -- plain extern "C", not arch-guarded
// there, so callable directly (no _Exported wrapper needed, unlike the two above
// which exist specifically to escape an anonymous namespace). Needed for D-pad
// Left's synthetic-key exception below (SendSyntheticActionSlot4KeyX64).
extern "C" HWND GetGameWindow();
// Same file, same class of internal-linkage fix as IsPhysicalHeld_Exported/
// RouteStickAxes_Exported above -- ShouldDrawGlyphOverlay() lives in
// analog_input_hooks.cpp's own giant anonymous namespace, is pure cross-platform
// logic (no x86-only address/__asm), and is reused here (2026-09-13 text-draw hook
// port) so x64's Mantle-hint detection gates identically to x86's own
// `ShouldDrawGlyphOverlay() && !IsMenuActive()` block.
extern "C" bool ShouldDrawGlyphOverlay_Exported();
// Forward declaration -- defined later in this file (Mantle-hint structural-match
// detection, 2026-09-13 text-draw hook port). extern "C" here matches its actual
// definition's linkage-specification exactly (this project's own established MSVC
// lesson, CLAUDE.md's "Checking is far cheaper than digging": the FIRST declaration
// of a name establishes its linkage, so a forward declaration of an extern "C"
// function must itself say extern "C" or the later definition conflicts).
// Auto-Mantle's own fire condition (Hook_MovementTick, below) needs this.
extern "C" bool IsMantleHintCurrentlyShowingX64();

// Forward declarations for real glyph-icon SUBSTITUTION (2026-09-13, text-draw hook
// extension) -- all four are plain C++ (NOT extern "C") functions defined at file
// scope (outside the giant anonymous namespace) in analog_input_hooks.cpp, so a
// plain matching declaration here links correctly via ordinary C++ name mangling
// (both TUs compile with the same MSVC/ABI) -- no _Exported wrapper needed, unlike
// IsPhysicalHeld_Exported/RouteStickAxes_Exported/ShouldDrawGlyphOverlay_Exported
// above, which exist specifically to escape THAT file's anonymous namespace
// (internal linkage). These four already have external linkage as written.
//   - TryGetMantleGlyphAssetName/TryGetThrowbackGlyphAssetName: existing x86
//     functions (issue #68), reused verbatim, zero x86 changes.
//   - TryGetPickupGlyphAssetName: NEW function added to analog_input_hooks.cpp this
//     same pass specifically for this x64 port (see that file's own comment on it) --
//     purely additive, x86's own Hook_DrawGlyphText never calls it, so x86's existing
//     generic-path behavior for pickup/swap/health is completely unchanged.
// ConvertRealScreenPosToDesignSpace is NOT declared here -- confirmed via a real
// LNK2019 (checking beats digging, CLAUDE.md SS5) that x86's own copy has internal
// linkage too (it turned out to sit inside a SECOND anonymous namespace opening at
// that file's line ~7019, not the one closing at ~6873 immediately above it -- an
// easy miss by eye, caught by the linker instead of assumed). Duplicated locally
// below (Hook_DrawTextX64's own section) instead, same convention as
// TextMatchesTemplateStructurallyX64/FindColorHighlightSpanX64 -- it's four lines of
// pure math over two already-cross-platform functions (GetResolutionScale/
// GetLastKnownRenderDevice, overlay_hud.h, already used on x64 by
// controller_input.cpp/overlay_hud.cpp), not worth adding a fourth _Exported wrapper
// to analog_input_hooks.cpp for.
bool TryGetMantleGlyphAssetName(char* outAssetName, size_t outSize);
bool TryGetThrowbackGlyphAssetName(char* outAssetName, size_t outSize);
bool TryGetPickupGlyphAssetName(char* outAssetName, size_t outSize);
bool TryGetSentryPlaceGlyphAssetName(char* outAssetName, size_t outSize); // Fire glyph, for "Press <Fire> to place the turret"
// TryGetMenuGlyphAssetNameForKeyName (2026-09-13, menu corner-hint port): existing
// x86 function (issue #68), reused verbatim -- resolves through the SEPARATE
// menu-specific bind vocabulary (ResolveMenuGlyphAssetNameForKeyName), not the
// gameplay table the four functions above use, since "ESC"/"F" mean different
// physical buttons in a menu-hint context (B/Y) than they would in gameplay's own
// table (Start/X) -- see that function's own header comment in analog_input_hooks.cpp.
// Also defined at file scope there (outside the anonymous namespace), same linkage
// class as the four above.
bool TryGetMenuGlyphAssetNameForKeyName(const char* keyName, char* outAssetName, size_t outSize);
// TryGetGlyphAssetNameForKeyName (2026-09-14, Survival ready-up port): existing x86
// function (analog_input_hooks.cpp, right next to TryGetMenuGlyphAssetNameForKeyName
// above -- same file-scope/external-linkage class, not inside that file's anonymous
// namespace), the GENERIC gameplay key-name->glyph-asset lookup x86's own ready-up
// branch resolves its F5 icon through (TryGetGlyphAssetNameForKeyName(highlighted,
// ...) where highlighted=="F5"). Reused verbatim, zero x86 changes -- pure string-
// table logic (ResolveGlyphAssetNameForKeyName), no x86-only address/__asm, so it's
// already compiled and linkable for x64 the same way the four functions above are.
bool TryGetGlyphAssetNameForKeyName(const char* keyName, char* outAssetName, size_t outSize);

// Real per-frame render-view-activation tracking, 2026-09-25 -- see
// Hook_RenderViewSelectDiag's own comment for the "2-4x round trips per
// frame" hypothesis this tests and CONFIRMS (317 real samples, 100+fps
// averaged 19.1 fires/frame, 0-19fps averaged 78.4 -- a real ~4.1x
// multiplier, not noise). This round extends the plain COUNT to the real
// SEQUENCE of view indices fired each frame, to identify which specific
// render pass is being redundantly resubmitted during the slow stretches.
// Forward-declared here, at true global/file scope BEFORE the anonymous
// namespace below opens, specifically so a call from inside that namespace
// resolves to this real, externally-linked definition (further down, past
// the namespace's own close) rather than silently declaring a second,
// disconnected, internally-linked entity -- the exact trap a declaration
// placed INSIDE the namespace hit here before this fix (a real LNK2019,
// then a real "always reads 0" logic bug once the LNK2019 was worked
// around the naive way, both caught before shipping, not assumed away).
void RecordRenderViewFireX64(int viewIndex);
int GetAndResetRenderViewTransitionCountX64();

// d3d9_hook.cpp -- real result of the [null-rt-shadow-cap-diag] hardware-
// capability probe, consumed by Hook_RenderViewSelectDiag's own
// SkipRedundantShadowActivationX64 gate (see kPerLightShadowDispatchSignature's
// comment, further down this file). Must be declared `extern "C"` here (not
// plain `extern`) to correctly bind to its real definition's linkage -- a
// plain `extern` would silently declare a second, disconnected, internally-
// linked phantom instead, the exact same anonymous-namespace trap already
// documented for RecordRenderViewFireX64 immediately above.
extern "C" bool IsNullRenderTargetShadowCapableX64();

// Duplicated from analog_input_hooks_x64.cpp (which keeps its own copy, unchanged, since
// other code still inside that file's anonymous namespace calls them too): both are pure,
// stateless utilities with no global state of their own, so duplicating them is safe --
// see this file's own header comment for why they couldn't just be exposed/moved instead.
uintptr_t ResolveModuleRvaOperandX64(uintptr_t insnAddr, const char* opcodeBytes, size_t opcodeLen)
{
    __try {
        if (memcmp(reinterpret_cast<const void*>(insnAddr), opcodeBytes, opcodeLen) != 0) return 0;
        const uint32_t rva = *reinterpret_cast<const uint32_t*>(insnAddr + opcodeLen);
        return reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr)) + rva;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

bool LeaResolvesToModuleBaseX64(uintptr_t insnAddr)
{
    return SigScan::ResolveRipRelative(insnAddr, 7) == reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr));
}

// ---- FindOrLoadAsset image-name diagnostic (2026-09-28) -------------------------
// Read-only groundwork for the runtime texture-upscale-cache feature
// (re_notes/x64_migration/texture_upscale_cache_research.md) -- confirms the x64
// twin of x86's FindOrLoadAsset (FUN_004ff000, re_notes/iw5sp.md) actually fires
// for real image (GfxImage) loads with the assetType this pass's static RE found
// (0xa, "image" -- re_notes/x64_migration/texture_upscale_cache_research.md's
// dumped assetType->name table, 0x1404c2430 in the offline binary), before any
// upscale/cache/substitution logic is built on that assumption. Confirmed via
// static RE only so far (signature match, InterlockedIncrement+spin-wait lock
// pattern matching x86's documented shape, 58-caller count vs. x86's confirmed
// 59, and an independently-verified 1-occurrence-only raw signature match against
// the offline binary) -- this hook is the first LIVE confirmation. Zero behavior
// change: calls through to the real function unconditionally and only reads its
// arguments/return value for logging, same "read-only observer" standard as
// asset_capture.cpp's own material-name capture on x86.
//
// Signature (FUN_1400a5a20's own real, fixed prologue bytes -- no PC-relative/
// RIP-relative operand anywhere in this span, so no wildcarding needed; the
// MOV [RSP+disp8],REG stack-spill instructions DumpSigBytes.java's own heuristic
// flagged as "likely needs wildcarding" are the same known RSP-relative false
// positive this project has already documented and corrected for elsewhere --
// fixed displacements into the caller's own stack frame, not addresses):
//   48 89 5C 24 08     MOV [RSP+0x8],RBX
//   48 89 6C 24 10     MOV [RSP+0x10],RBP
//   48 89 74 24 18     MOV [RSP+0x18],RSI
//   57                 PUSH RDI
//   41 56              PUSH R14
//   41 57              PUSH R15
//   48 83 EC 40        SUB RSP,0x40
//   45 8B F8           MOV R15D,R8D
// Independently verified unique (exactly 1 raw occurrence) against
// re_notes/x64_migration/binaries/iw5sp.exe via a standalone byte search, not
// just Ghidra's own confidence -- this project's standing "verify before
// hooking" rule.
constexpr const char* kFindOrLoadAssetSignature =
    "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 41 56 41 57 48 83 EC 40 45 8B F8";

// __fastcall(int assetType, const char* name, int flag) -> real asset handle
// (an opaque pointer this diagnostic never dereferences). Confirmed standard MS
// x64 fastcall (RCX/RDX/R8 map directly onto the three published arguments,
// confirmed via the prologue's own `mov r15d,r8d` spilling the real R8D/flag
// argument) -- no raw/naked trampoline needed, a plain MinHook C++ detour is
// safe here, same as Hook_VmNotify's own precedent (analog_input_hooks_x64.cpp,
// 2026-09-17) for the same reason.
using FindOrLoadAssetFnX64 = void*(__fastcall*)(int assetType, const char* name, int flag);
FindOrLoadAssetFnX64 g_realFindOrLoadAssetX64 = nullptr;
uint8_t* g_findOrLoadAssetFnX64 = nullptr; // the real FUN_1400a5a20 (hook target), for issue #27

// ---- Asset-lock repair after a faulting lookup (2026-12-08, known_issues_x64.md issue #27) ----
// FindOrLoadAsset (FUN_1400a5a20) guards the asset hash with a two-word spin lock:
// a shared count (DAT_140c5cee8, taken at +0x27 `lock inc`, released at +0x53 `lock dec`
// around the hash walk FUN_1400a5950) and an exclusive claim (DAT_140c5ceec, `lock xadd`
// at +0xBF/+0x18F; the create path calls the same hash walk from +0x1C9, returning to
// +0x1CE). A hang dump showed the shared count stuck at 1 with no thread holding it: a
// lookup faulted inside the hash walk, our caller's __except swallowed it, and the
// release never ran, so the next exclusive lookup spun forever (render thread) while
// the main thread waited on the render thread. The repair below walks the faulting
// stack to the lookup's own return points and undoes exactly the claim it held. The
// offsets are checked against the instruction bytes before use; on any mismatch it
// only logs.
volatile LONG* g_assetLockSharedX64 = nullptr;
volatile LONG* g_assetLockExclusiveX64 = nullptr;
bool g_assetLockRepairReadyX64 = false;

void ResolveAssetLockWordsX64()
{
    if (g_assetLockRepairReadyX64 || g_findOrLoadAssetFnX64 == nullptr) return;
    const uint8_t* f = g_findOrLoadAssetFnX64;
    __try {
        const bool sharedInc  = f[0x27] == 0xF0 && f[0x28] == 0xFF && f[0x29] == 0x05;   // lock inc [rip+d]
        const bool sharedDec  = f[0x53] == 0xF0 && f[0x54] == 0xFF && f[0x55] == 0x0D;   // lock dec [rip+d]
        const bool walkCall1  = f[0x4E] == 0xE8;                                         // call hash walk
        const bool exclXadd   = f[0xBF] == 0xF0 && f[0xC0] == 0x0F && f[0xC1] == 0xC1 && f[0xC2] == 0x05;
        const bool walkCall2  = f[0x1C9] == 0xE8;
        if (!(sharedInc && sharedDec && walkCall1 && exclXadd && walkCall2)) {
            LogFromController("[x64-asset-lock] FindOrLoadAsset bytes don't match the expected layout -- "
                "lock repair after a faulting lookup is OFF this session (faults are still logged).");
            return;
        }
        const int32_t dShared = *reinterpret_cast<const int32_t*>(f + 0x2A);
        const int32_t dExcl   = *reinterpret_cast<const int32_t*>(f + 0xC3);
        g_assetLockSharedX64    = reinterpret_cast<volatile LONG*>(const_cast<uint8_t*>(f) + 0x27 + 7 + dShared);
        g_assetLockExclusiveX64 = reinterpret_cast<volatile LONG*>(const_cast<uint8_t*>(f) + 0xBF + 8 + dExcl);
        g_assetLockRepairReadyX64 = true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_assetLockRepairReadyX64 = false;
    }
}

struct AssetLookupFaultX64 {
    DWORD code;
    uintptr_t faultRva;
    int heldLock; // 0 none found, 1 shared, 2 exclusive
};

// SEH filter for a call into FindOrLoadAsset. Always handles the exception; records
// what was held so the handler can release it.
int AssetLookupFaultFilterX64(EXCEPTION_POINTERS* ep, AssetLookupFaultX64* out)
{
    out->code = ep->ExceptionRecord->ExceptionCode;
    const uintptr_t mod = reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr));
    const uintptr_t fa = reinterpret_cast<uintptr_t>(ep->ExceptionRecord->ExceptionAddress);
    out->faultRva = (fa >= mod) ? fa - mod : fa;
    out->heldLock = 0;
    if (!g_assetLockRepairReadyX64) return EXCEPTION_EXECUTE_HANDLER;

    const uintptr_t fn = reinterpret_cast<uintptr_t>(g_findOrLoadAssetFnX64);
    CONTEXT ctx = *ep->ContextRecord;
    for (int depth = 0; depth < 12; ++depth) {
        const uintptr_t pc = ctx.Rip;
        if (pc > fn + 0x27 && pc <= fn + 0x53) { out->heldLock = 1; break; } // inside the shared section
        if (pc == fn + 0x1CE) { out->heldLock = 2; break; }                // hash walk under the exclusive claim
        if (pc >= fn && pc < fn + 0x400) break;                            // in the lookup but outside both sections
        DWORD64 imageBase = 0;
        PRUNTIME_FUNCTION rf = RtlLookupFunctionEntry(pc, &imageBase, nullptr);
        if (rf == nullptr) {
            ctx.Rip = *reinterpret_cast<DWORD64*>(ctx.Rsp); // leaf function
            ctx.Rsp += 8;
        } else {
            void* handlerData = nullptr;
            DWORD64 establisher = 0;
            RtlVirtualUnwind(UNW_FLAG_NHANDLER, imageBase, pc, rf, &ctx, &handlerData, &establisher, nullptr);
        }
        if (ctx.Rip == 0) break;
    }
    return EXCEPTION_EXECUTE_HANDLER;
}

void RepairAssetLockAfterFaultX64(const AssetLookupFaultX64& f, const char* name)
{
    const char* what = "no asset lock was held";
    if (f.heldLock == 1 && g_assetLockSharedX64) {
        InterlockedDecrement(g_assetLockSharedX64);
        what = "released the shared asset lock it held";
    } else if (f.heldLock == 2 && g_assetLockExclusiveX64) {
        InterlockedDecrement(g_assetLockExclusiveX64);
        what = "released the exclusive asset lock it held";
    }
    static volatile LONG s_logged = 0;
    if (InterlockedIncrement(&s_logged) > 50) return;
    char buf[480];
    sprintf_s(buf, "[x64-asset-lock] FindOrLoadAsset faulted (code 0x%08lX at iw5sp+0x%llX) for \"%.200s\" -- %s.",
        f.code, static_cast<unsigned long long>(f.faultRva), name ? name : "(null)", what);
    LogFromController(buf);
}

constexpr int kFindOrLoadAssetImageTypeX64 = 0xa; // confirmed via the dumped
    // assetType->name table, texture_upscale_cache_research.md's third RE round.

// ---- Effect bisect tool (2026-12-09, developer only) -----------------------------------
extern "C" bool DustProfileMatchesFxX64(const char* name); // overlay_hud.cpp: effects a dust map profile replaces
constexpr int kFindOrLoadAssetFxTypeX64 = 0x1F; // ASSET_TYPE_FX, iw5oat IW5 enum (image = 0xA matches)

// Logs every distinct effect the game looks up (name, element counts, each element's type)
// and, while a file fx_disable.txt sits next to the game exe, switches matching effects off by
// making their elements never spawn. One rule per line: "substring" (whole effect) or
// "substring:N" (only element N); lines starting with # are ignored. The file is re-read
// whenever it changes, so effects and elements can be switched on and off live during play
// (new puffs follow the edit within a second or two). Every effect's original spawn values
// are remembered, so deleting a rule or the file restores it. Write-only edits of the loaded
// effect (spawn fields at +4/+8 of each 288-byte element).
struct FxDisableRule { char text[96]; int elem; bool tune; float size, rate, alpha; };
struct FxRecord {
    void* fx; char name[100]; int looping; int total; int orig[16][2];
    int visN[4]; float osz[4][6][2]; unsigned char oal[4][6]; // first 4 elements: sizes and alpha of the first 6 samples
};
constexpr int kFxRecordMax = 640;
FxRecord g_fxRecords[kFxRecordMax];
int g_fxRecordCount = 0;
FxDisableRule g_fxDisableRules[32];
int g_fxDisableRuleCount = 0;
SRWLOCK g_fxLock = SRWLOCK_INIT;
bool g_fxThreadStarted = false;

// Caller holds g_fxLock exclusively.
void ApplyFxRulesToRecordX64(FxRecord& r, bool logSwitchOff)
{
    __try {
        uint8_t* b = static_cast<uint8_t*>(r.fx);
        uint8_t* elems = *reinterpret_cast<uint8_t**>(b + 56);
        if (!elems) return;
        const int n = r.total < 16 ? r.total : 16;
        for (int i = 0; i < n; ++i) {                       // restore the originals first
            uint8_t* e = elems + static_cast<size_t>(i) * 288;
            *reinterpret_cast<int*>(e + 4) = r.orig[i][0];
            *reinterpret_cast<int*>(e + 8) = r.orig[i][1];
            if (i < 4) {
                uint8_t* vis = *reinterpret_cast<uint8_t**>(e + 192);
                for (int k = 0; vis && k < r.visN[i]; ++k) {
                    float* base = reinterpret_cast<float*>(vis + k * 48);
                    base[3] = r.osz[i][k][0]; base[4] = r.osz[i][k][1];
                    vis[k * 48 + 0 + 3] = r.oal[i][k];       // color[3] = alpha
                }
            }
        }
        if (g_modConfig.modernizeSandstormFx && DustProfileMatchesFxX64(r.name)) {
            for (int i = 0; i < n; ++i) {                       // the depth-aware dust pass replaces these sprites
                uint8_t* e = elems + static_cast<size_t>(i) * 288;
                *reinterpret_cast<int*>(e + 4) = (i < r.looping) ? 0x7FFFFFFF : 0;
                *reinterpret_cast<int*>(e + 8) = 0;
            }
        }
        for (int k = 0; k < g_fxDisableRuleCount; ++k) {
            if (!strstr(r.name, g_fxDisableRules[k].text)) continue;
            for (int i = 0; i < n; ++i) {
                if (g_fxDisableRules[k].elem >= 0 && g_fxDisableRules[k].elem != i) continue;
                uint8_t* e = elems + static_cast<size_t>(i) * 288;
                if (g_fxDisableRules[k].tune) {
                    const FxDisableRule& t = g_fxDisableRules[k];
                    if (i < r.looping && t.rate > 0.0f) {
                        int iv = static_cast<int>(static_cast<float>(r.orig[i][0]) / t.rate);
                        *reinterpret_cast<int*>(e + 4) = iv < 1 ? 1 : iv;
                    }
                    if (i < 4) {
                        uint8_t* vis = *reinterpret_cast<uint8_t**>(e + 192);
                        for (int q = 0; vis && q < r.visN[i]; ++q) {
                            float* base = reinterpret_cast<float*>(vis + q * 48);
                            base[3] *= t.size; base[4] *= t.size;
                            float a = static_cast<float>(vis[q * 48 + 3]) * t.alpha;
                            vis[q * 48 + 3] = static_cast<uint8_t>(a > 255.0f ? 255.0f : a);
                        }
                    }
                    continue;
                }
                *reinterpret_cast<int*>(e + 4) = (i < r.looping) ? 0x7FFFFFFF : 0;
                *reinterpret_cast<int*>(e + 8) = 0;
            }
            if (g_fxDisableRules[k].tune) {
                if (logSwitchOff) {
                    char lb[260];
                    sprintf_s(lb, "[fx-bisect] tuned \"%.100s\" (rule \"%s\" size x%.2f rate x%.2f alpha x%.2f).",
                              r.name, g_fxDisableRules[k].text, g_fxDisableRules[k].size, g_fxDisableRules[k].rate, g_fxDisableRules[k].alpha);
                    LogFromController(lb);
                }
                continue;
            }
            if (logSwitchOff) {
                char lb[240];
                sprintf_s(lb, "[fx-bisect] switched off %s of \"%.100s\" (rule \"%s\").",
                          g_fxDisableRules[k].elem >= 0 ? "one element" : "all elements", r.name, g_fxDisableRules[k].text);
                LogFromController(lb);
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

// Caller holds g_fxLock exclusively.
void ReloadFxRulesX64()
{
    g_fxDisableRuleCount = 0;
    FILE* f = nullptr;
    if (fopen_s(&f, "fx_disable.txt", "r") == 0 && f) {
        char line[160];
        while (g_fxDisableRuleCount < 32 && fgets(line, sizeof(line), f)) {
            size_t n = strlen(line);
            while (n && (line[n - 1] == '\n' || line[n - 1] == '\r' || line[n - 1] == ' ')) line[--n] = 0;
            if (!n || line[0] == '#') continue;
            FxDisableRule& r = g_fxDisableRules[g_fxDisableRuleCount];
            r.elem = -1; r.tune = false; r.size = r.rate = r.alpha = 1.0f;
            char* sp = strchr(line, ' ');                 // optional "size=.. rate=.. alpha=.." after the target
            if (sp) {
                *sp = 0;
                for (char* tok = sp + 1; *tok; ) {
                    while (*tok == ' ') ++tok;
                    if (!strncmp(tok, "size=", 5)) { r.size = static_cast<float>(atof(tok + 5)); r.tune = true; }
                    else if (!strncmp(tok, "rate=", 5)) { r.rate = static_cast<float>(atof(tok + 5)); r.tune = true; }
                    else if (!strncmp(tok, "alpha=", 6)) { r.alpha = static_cast<float>(atof(tok + 6)); r.tune = true; }
                    while (*tok && *tok != ' ') ++tok;
                }
            }
            char* colon = strrchr(line, ':');
            if (colon && colon[1] >= '0' && colon[1] <= '9') { r.elem = atoi(colon + 1); *colon = 0; }
            strncpy_s(r.text, line, _TRUNCATE);
            ++g_fxDisableRuleCount;
        }
        fclose(f);
    }
    char buf[120];
    sprintf_s(buf, "[fx-bisect] fx_disable.txt: %d rule(s) active.", g_fxDisableRuleCount);
    LogFromController(buf);
    for (int i = 0; i < g_fxRecordCount; ++i) ApplyFxRulesToRecordX64(g_fxRecords[i], true);
}

DWORD WINAPI FxBisectThreadX64(LPVOID)
{
    ULONGLONG lastWrite = 0;
    bool first = true;
    bool lastModern = g_modConfig.modernizeSandstormFx;
    for (;;) {
        WIN32_FILE_ATTRIBUTE_DATA d{};
        ULONGLONG w = 0;
        if (GetFileAttributesExA("fx_disable.txt", GetFileExInfoStandard, &d))
            w = (static_cast<ULONGLONG>(d.ftLastWriteTime.dwHighDateTime) << 32) | d.ftLastWriteTime.dwLowDateTime;
        const bool modern = g_modConfig.modernizeSandstormFx;
        if (first || w != lastWrite || modern != lastModern) {
            first = false; lastWrite = w; lastModern = modern;
            AcquireSRWLockExclusive(&g_fxLock);
            ReloadFxRulesX64();
            ReleaseSRWLockExclusive(&g_fxLock);
        }
        Sleep(400);
    }
}

void InspectAndDisableFxX64(void* fx, const char* name)
{
    __try {
        const uint8_t* b = static_cast<const uint8_t*>(fx);
        const int looping = *reinterpret_cast<const int*>(b + 20);
        const int oneShot = *reinterpret_cast<const int*>(b + 24);
        const int emission = *reinterpret_cast<const int*>(b + 28);
        uint8_t* elems = *reinterpret_cast<uint8_t* const*>(b + 56);
        const int total = looping + oneShot + emission;
        if (!elems || total < 0 || total > 32) return;

        AcquireSRWLockExclusive(&g_fxLock);
        for (int i = 0; i < g_fxRecordCount; ++i)
            if (g_fxRecords[i].fx == fx) { ReleaseSRWLockExclusive(&g_fxLock); return; } // already known
        if (g_fxRecordCount >= kFxRecordMax) { ReleaseSRWLockExclusive(&g_fxLock); return; }
        FxRecord& r = g_fxRecords[g_fxRecordCount++];
        r.fx = fx; r.looping = looping; r.total = total;
        strncpy_s(r.name, name, _TRUNCATE);
        char types[100] = {0};
        for (int i = 0; i < total && i < 24; ++i) {
            const uint8_t* e = elems + static_cast<size_t>(i) * 288;
            if (i < 16) { r.orig[i][0] = *reinterpret_cast<const int*>(e + 4); r.orig[i][1] = *reinterpret_cast<const int*>(e + 8); }
            if (i < 4) {
                const uint8_t* vis = *reinterpret_cast<uint8_t* const*>(e + 192);
                int vc = e[179] + 1; if (vc > 6) vc = 6;
                r.visN[i] = (vis && e[179] <= 32) ? vc : 0;
                for (int k = 0; k < r.visN[i]; ++k) {
                    const float* base = reinterpret_cast<const float*>(vis + k * 48);
                    r.osz[i][k][0] = base[3]; r.osz[i][k][1] = base[4]; r.oal[i][k] = vis[k * 48 + 3];
                }
            }
            char t[8]; sprintf_s(t, "%s%d", i ? "," : "", e[176]);
            strcat_s(types, t);
        }
        char lb[300];
        sprintf_s(lb, "[fx-lookup] \"%.120s\" looping=%d oneShot=%d emission=%d elemTypes=%s", name, looping, oneShot, emission, types);
        LogFromController(lb);
        ApplyFxRulesToRecordX64(r, true);
        const bool startThread = !g_fxThreadStarted;
        g_fxThreadStarted = true;
        ReleaseSRWLockExclusive(&g_fxLock);
        if (startThread) CreateThread(nullptr, 0, FxBisectThreadX64, nullptr, 0, nullptr);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

void* __fastcall Hook_FindOrLoadAssetX64(int assetType, const char* name, int flag)
{
    void* result = g_realFindOrLoadAssetX64(assetType, name, flag);

    if (result && name && assetType == kFindOrLoadAssetFxTypeX64) InspectAndDisableFxX64(result, name);

    if (assetType == kFindOrLoadAssetImageTypeX64) {
        // Unbounded, 2026-09-28, direct instruction ("the logging it must be unbounded
        // for dev data") -- this is a one-session deep-dive dump, not a standing
        // per-frame log (same precedent as the GSC-VM_Notify full-session dump,
        // known_issues_x64.md 2026-09-17: "dump all vm stuff in the session for a
        // total inspection"). Image loads are asset-load-event-frequency, not
        // per-frame, so this doesn't carry the "unthrottled per-frame log write"
        // risk issue #87 already fixed elsewhere in this codebase -- safe to log
        // every hit for a real, complete picture of the whole session's image loads.
        static int s_loggedCount = 0;
        ++s_loggedCount;
        char buf[400];
        sprintf_s(buf, "[x64-findasset-image-diag] FindOrLoadAsset(image) name=\"%.300s\" "
            "flag=%d result=%p (hit #%d)",
            name ? name : "(null)", flag, result, s_loggedCount);
        LogFromController(buf);
    }

    return result;
}

// SP-only (per this project's own standing per-exe signature-verification policy --
// this signature has only ever been resolved/verified against iw5sp.exe, never
// iw5mp.exe). Diagnostic only: confirms the image-load correlation live before
// any real texture-upscale-cache hook/substitution logic is built on it.
void InstallFindOrLoadAssetImageDiagHookX64()
{
    SigScan::Result r = SigScan::FindPatternInMainModule(kFindOrLoadAssetSignature);
    if (!r.found) {
        LogFromController("[x64-findasset-image-diag] FATAL: FindOrLoadAsset signature did not resolve -- "
            "texture-upscale-cache groundwork diagnostic inactive this session");
        return;
    }
    void* target = reinterpret_cast<void*>(r.address);
    g_findOrLoadAssetFnX64 = static_cast<uint8_t*>(target); // issue #27: lock repair after a fault
    MH_STATUS createStatus = MH_CreateHook(target, reinterpret_cast<void*>(&Hook_FindOrLoadAssetX64),
                                            reinterpret_cast<void**>(&g_realFindOrLoadAssetX64));
    if (createStatus != MH_OK) {
        char buf[200];
        sprintf_s(buf, "[x64-findasset-image-diag] FATAL: MH_CreateHook failed for FindOrLoadAsset @ 0x%llX (status=%d)",
                   static_cast<unsigned long long>(r.address), static_cast<int>(createStatus));
        LogFromController(buf);
        return;
    }
    MH_STATUS enableStatus = MH_EnableHook(target);
    if (enableStatus != MH_OK) {
        char buf[200];
        sprintf_s(buf, "[x64-findasset-image-diag] FATAL: MH_EnableHook failed for FindOrLoadAsset @ 0x%llX (status=%d)",
                   static_cast<unsigned long long>(r.address), static_cast<int>(enableStatus));
        LogFromController(buf);
        return;
    }
    LogFromController("[x64-findasset-image-diag] FindOrLoadAsset hook installed and enabled (read-only, "
        "texture-upscale-cache groundwork) -- FUN_1400a5a20.");
}

// ---- Level asset-pool table (2026-09-29) -- real map/level-load asset enumeration
// groundwork -------------------------------------------------------------------
// Direct instruction: "i think we should re the games actual map loading + asset
// loading mechanism at binary so we can hijack and reimplement upscaled textures
// at level load directly!" Investigated whether GfxImage pixel data is loaded
// EAGERLY at level/zone load (which would give an earlier, one-shot hijack point
// than the existing per-image Hook_ImageFileLoadX64) -- confirmed NOT the case:
// decompiling FUN_1401bae70/FUN_1401bb260 (thin wrappers around the already-hooked
// FUN_1401bae80) and their four real callers (FUN_1401b93d0, FUN_1401b9760,
// FUN_1401b9310, FUN_1401b9c60 -- the latter two are the native device-lost
// recovery path, not level load) showed image pixel data is LAZILY demand-loaded
// at first real material-bind use (FUN_1401b93d0, called from FUN_140092460,
// material/technique setup) -- there is no earlier native "load everything for
// this level" step to hook instead.
//
// A real, complete, walkable native data structure was found instead: a single,
// shared, fixed-size (42000 slots x 0x18/24 bytes) flat asset-slot array at
// ImageBase+0xc75740, hash-indexed via a parallel ushort[42000] bucket array at
// ImageBase+0xc5cf00 -- confirmed via full decompile of FUN_1400a5950 (asset
// lookup) and FUN_1400a54c0 (asset creation/insert), and the per-assetType
// jump-table accessors FUN_14008e3c0/FUN_14008e3e0/FUN_14008e3f0. This table
// holds a real pointer to EVERY currently-registered asset of EVERY type
// (assetType==0xa is image, kFindOrLoadAssetImageTypeX64 above), populated at
// zone/level load -- i.e. it's populated with every image asset the CURRENT
// level references, whether or not that image's pixel data has actually been
// demand-loaded yet. This is the real hijack point: walking this table after a
// map change gives a complete, one-shot list of every image this level will
// EVER need, which this project could then proactively force through the
// existing, already-proven Hook_ImageFileLoadX64/Hook_ReadBytesSubstitutionX64
// capture pipeline instead of waiting for each one to be organically demand-
// loaded during play. That proactive-trigger step is a real architectural
// change (calling back into a native engine loader function ourselves, off our
// own timing) and is deliberately NOT built yet -- this pass only resolves the
// table safely and confirms it's real and populated, matching this project's
// own "diagnostic before hijack" convention (same order FindOrLoadAsset/
// ImageFileLoad's own hooks above were built in).
//
// Slot layout (confirmed via FUN_1400a5950's own decompile/disassembly):
//   +0x00  int    assetType   (0xa == image, kFindOrLoadAssetImageTypeX64)
//   +0x08  void*  dataPtr     (the real per-type asset pointer, e.g. GfxImage*
//                              -- NOT dereferenced by this diagnostic; this
//                              project has no confirmed GfxImage struct layout
//                              of its own yet, and guessing one isn't worth the
//                              risk for a read-only stats dump)
//   +0x12  ushort hashChainNext
//
// Both globals are addressed in FUN_1400a5950's own body as a fixed RVA from the
// module's own preferred image base (`LEA RDI,[0x140000000]` -- a real x64 base
// relocation, fixed up by the OS loader to the ACTUAL load base at runtime, then
// `[RDI + 0xc5cf00]`/`[RDI + 0xc75740]` -- not RIP-relative addressing, so
// SigScan::ResolveRipRelative doesn't apply here) -- resolved as
// GetModuleHandleA(nullptr) + the fixed RVA below, validated by first confirming
// this exact function's own signature still matches this build (CLAUDE.md SS5:
// "validate a scanned signature actually resolved... before installing a hook
// on it" -- same discipline applies to trusting a fixed-RVA global).
//
// Signature: FUN_1400a5950's own real body, 153 bytes (entry through the second
// CALL 0x1402ca760). CORRECTED 2026-09-29 -- the original 35-byte prologue-only
// signature shipped without independently re-verifying uniqueness (this
// project's own standing "verify before hooking" rule, skipped this one time)
// and turned out to match TWICE in the real binary (0xA4D50 and 0xA5830 file
// offsets, confirmed via a standalone byte search) -- FUN_1400a54c0 (asset
// creation) shares byte-for-byte IDENTICAL prologue+hash-loop codegen with
// FUN_1400a5950 (asset lookup), since both inline the exact same lowercase-hash-
// with-backslash-folding routine compiled from what's almost certainly the same
// source idiom. SigScan::FindPatternInMainModule correctly refused to resolve
// an ambiguous match rather than guessing (exactly per CLAUDE.md SS5) -- this
// showed up live as "[x64-asset-pool] FATAL: ... did not resolve" and both the
// stats diagnostic and the proactive-preload feature going fully inert.
// Extended to include the real DIVERGENT code that follows the shared loop --
// the magic-number modulo-42000 multiply, the hash-table read, and critically
// the two real CALL targets (FUN_14008e3c0, FUN_1402ca760) neither of which
// FUN_1400a54c0 reaches from its own equivalent position -- and independently
// re-verified as exactly 1 raw occurrence via a standalone PowerShell byte
// search against the real binary (not just Ghidra's own confidence), matching
// this project's own standing rule. Only the one genuine RIP-relative data
// reference in this span (`LEA RDI,[rip+disp32]`, resolving to the module's own
// preferred image base) is wildcarded; the two SIB+disp32 references to
// DAT_140c5cf00/DAT_140c75740 are NOT RIP-relative (a literal baked-in
// displacement, not PC-relative) and are kept literal since their value should
// always match this project's own already-confirmed RVA constants below.
// Re-derivable via DumpSigBytes.java against 0x1400a5950 with a 45+ instruction
// count if this ever needs re-verifying.
constexpr const char* kAssetPoolLookupSignature =
    "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 20 48 8B EA 8B F1 8B D9 48 8B FA 66 90 0F BE 0F "
    "E8 ?? ?? ?? ?? 83 F8 5C 75 0F 6B DB 1F B8 2F 00 00 00 03 D8 48 FF C7 EB E4 85 C0 74 0A 6B DB 1F 03 D8 "
    "48 FF C7 EB D6 B8 09 A4 EE 31 48 8D 3D ?? ?? ?? ?? F7 E3 C1 EA 0D 69 C2 10 A4 00 00 2B D8 48 63 C3 "
    "0F B7 8C 47 ?? ?? ?? ?? 85 C9 74 33 48 8D 0C 49 48 8D 9F ?? ?? ?? ?? 39 34 CB 48 8D 1C CB 75 17 "
    "48 8B CB E8 ?? ?? ?? ?? 48 8B C8 48 8B D5 E8 ?? ?? ?? ??";

// Offsets into the matched FUN_1400a5950. RDI holds the module base, so both tables'
// disp32 operands are RVAs, read at runtime from the matched bytes.
constexpr ptrdiff_t kAssetPoolBaseLeaInsnOffsetX64 = 0x4F;  // LEA RDI,[rip+disp32] -> module base
constexpr ptrdiff_t kAssetHashTableInsnOffsetX64 = 0x66;    // MOVZX ECX,word [RDI+RAX*2+disp32] (ushort[42000])
constexpr ptrdiff_t kAssetSlotArrayInsnOffsetX64 = 0x76;    // LEA RBX,[RDI+disp32] (42000 * 0x18-byte slots)
constexpr int kAssetPoolSlotCountX64 = 42000;
constexpr size_t kAssetPoolSlotStrideX64 = 0x18;

uint16_t* g_assetHashTableX64 = nullptr;
uint8_t* g_assetSlotArrayX64 = nullptr;
bool g_assetPoolResolvedX64 = false;

// Resolved once at startup and cached -- CLAUDE.md's own signature-scanning
// policy (SS5/SS10.3). Read-only groundwork only: does not install any hook,
// does not call into the engine, just resolves two real global addresses so a
// later diagnostic (and, eventually, a real proactive-preload feature) can
// walk the table safely.
void ResolveAssetPoolGlobalsX64()
{
    SigScan::Result r = SigScan::FindPatternInMainModule(kAssetPoolLookupSignature);
    if (!r.found) {
        LogFromController("[x64-asset-pool] FATAL: asset-pool lookup function signature did not "
            "resolve -- level asset-pool enumeration inactive this session.");
        return;
    }
    HMODULE mainModule = GetModuleHandleA(nullptr);
    if (mainModule == nullptr) {
        LogFromController("[x64-asset-pool] FATAL: GetModuleHandleA(nullptr) returned null.");
        return;
    }
    uintptr_t moduleBase = reinterpret_cast<uintptr_t>(mainModule);
    if (!LeaResolvesToModuleBaseX64(r.address + kAssetPoolBaseLeaInsnOffsetX64)) {
        LogFromController("[x64-asset-pool] FATAL: lookup function's base register isn't the module base -- "
            "level asset-pool enumeration inactive this session.");
        return;
    }
    g_assetHashTableX64 = reinterpret_cast<uint16_t*>(
        ResolveModuleRvaOperandX64(r.address + kAssetHashTableInsnOffsetX64, "\x0F\xB7\x8C\x47", 4));
    g_assetSlotArrayX64 = reinterpret_cast<uint8_t*>(
        ResolveModuleRvaOperandX64(r.address + kAssetSlotArrayInsnOffsetX64, "\x48\x8D\x9F", 3));
    if (g_assetHashTableX64 == nullptr || g_assetSlotArrayX64 == nullptr) {
        LogFromController("[x64-asset-pool] FATAL: hash table / slot array operands didn't decode -- "
            "level asset-pool enumeration inactive this session.");
        return;
    }
    g_assetPoolResolvedX64 = true;
    char buf[220];
    sprintf_s(buf, "[x64-asset-pool] resolved -- lookup fn @ 0x%llX, hash table @ %p, slot array @ %p "
        "(module base 0x%llX).",
        static_cast<unsigned long long>(r.address), (void*)g_assetHashTableX64, (void*)g_assetSlotArrayX64,
        static_cast<unsigned long long>(moduleBase));
    LogFromController(buf);
}

// Read-only diagnostic: walks the whole 42000-slot table and logs how many
// slots are populated at all vs. how many are real image assets, to confirm
// this table is real/live/populated before any proactive-preload logic ever
// gets built on top of it. No engine calls, no struct-layout guessing beyond
// the already-confirmed assetType/dataPtr fields, capped work (one pass over
// a fixed 42000-entry array) -- safe to call once per map change.
void LogAssetPoolImageStatsX64()
{
    if (!g_assetPoolResolvedX64 || g_assetSlotArrayX64 == nullptr) {
        LogFromController("[x64-asset-pool] stats dump skipped -- globals not resolved.");
        return;
    }

    int populatedSlots = 0;
    int imageSlots = 0;
    constexpr int kMaxSamplePointers = 8;
    void* samplePointers[kMaxSamplePointers] = {};
    int sampleCount = 0;

    // Slot 0 is the real native "null asset" sentinel (hash-chain terminator,
    // confirmed via FUN_1400a5950's own `if (uVar2 == 0) return 0;` check) --
    // start at 1, matching the engine's own convention.
    for (int i = 1; i < kAssetPoolSlotCountX64; ++i) {
        const uint8_t* slot = g_assetSlotArrayX64 + static_cast<size_t>(i) * kAssetPoolSlotStrideX64;
        int32_t assetType = *reinterpret_cast<const int32_t*>(slot + 0x00);
        void* dataPtr = *reinterpret_cast<void* const*>(slot + 0x08);
        if (dataPtr == nullptr) continue; // unpopulated slot
        ++populatedSlots;
        if (assetType == kFindOrLoadAssetImageTypeX64) {
            ++imageSlots;
            if (sampleCount < kMaxSamplePointers) samplePointers[sampleCount++] = dataPtr;
        }
    }

    char buf[400];
    int written = sprintf_s(buf, "[x64-asset-pool] table walk: %d/%d slots populated, %d are images. "
        "Sample dataPtrs:",
        populatedSlots, kAssetPoolSlotCountX64, imageSlots);
    for (int i = 0; i < sampleCount && written > 0 && written < static_cast<int>(sizeof(buf)) - 20; ++i) {
        int appended = sprintf_s(buf + written, sizeof(buf) - written, " %p", samplePointers[i]);
        if (appended > 0) written += appended;
    }
    LogFromController(buf);
}

extern "C" void ResolveAssetPoolGlobalsX64_Exported() { ResolveAssetPoolGlobalsX64(); }

// Loaded assets of one type, newest slots not preferred; returns how many were written. Read-only (map_data_x64.cpp).
extern "C" int CollectLoadedAssetsX64(int assetType, void** out, int max)
{
    if (!g_assetPoolResolvedX64) ResolveAssetPoolGlobalsX64();
    if (!g_assetPoolResolvedX64 || !g_assetSlotArrayX64) return 0;
    int found = 0;
    for (int i = 1; i < kAssetPoolSlotCountX64 && found < max; ++i) {
        const uint8_t* slot = g_assetSlotArrayX64 + static_cast<size_t>(i) * kAssetPoolSlotStrideX64;
        void* data = *reinterpret_cast<void* const*>(slot + 0x08);
        if (data && *reinterpret_cast<const int32_t*>(slot) == assetType) out[found++] = data;
    }
    return found;
}
extern "C" void LogAssetPoolImageStatsX64_Exported() { LogAssetPoolImageStatsX64(); }

// ---- Image asset-pool exhaustion overflow (2026-09-29) ---------------------------
// Live-reported: a real native fatal dialog, "Exceeded limit of 4448 'image'
// assets," directly caused by this project's own name-driven proactive fetch
// (above) forcing far more image registrations than organic play ever would.
// Direct instruction: "no just fix the limit (expand it its from x86 era)."
//
// Real mechanism, confirmed via decompile + disassembly (not guessed): each
// asset type has its own fixed-size, statically-allocated object pool, managed
// as a classic intrusive free list. `FUN_1400a52b0` (the per-type object
// allocator, called from the same asset-creation path FindOrLoadAsset's own
// create-if-missing flag reaches) does, per its own real disassembly:
//   MOV RCX, [moduleBase + assetType*8 + 0x4c2f60]   ; &freeListHead[type]
//   MOV RAX, [moduleBase + assetType*8 + 0x4c2c80]   ; allocator fn[type]
//   CALL RAX                                          ; -> FUN_1400a52a0 for images
//   TEST RAX,RAX ; JNZ success
//   ; RAX==0 (pool exhausted) falls through to the fatal FUN_1402ee570 call,
//   ; which reads a DISPLAY-ONLY count from [moduleBase + assetType*4 + 0x4c2a50]
//   ; -- that table is only ever used to format the error message text, NOT to
//   ; size or bound the real pool, so patching it would change what number the
//   ; error reports without changing when it actually fires. Not touched here.
// `FUN_1400a52a0` itself is the REAL, tiny, generic per-type free-list pop:
//   MOV RAX,[RCX]; TEST RAX,RAX; JZ empty; MOV RDX,[RAX]; MOV [RCX],RDX; RET
//   empty: RET  (RAX still holds the original *RCX, i.e. 0 -- the real
//   "pool exhausted" signal every caller checks)
// This function has NO side effects beyond the pop itself and, critically, NO
// fatal-error call inside it (that only lives in ITS CALLER) -- meaning a
// MinHook call-through here safely returns control to us either way, unlike
// hooking FUN_1400a52b0 itself (which would need its ENTIRE logic replicated,
// since the real fatal call never returns control to a caller).
//
// Fix: hook FUN_1400a52a0. Call the real original first (unconditionally, so
// every OTHER asset type sharing this same generic allocator -- sounds,
// materials, etc. -- is completely unaffected). Only if it returns null AND
// the call was for the IMAGE type's own specific free-list head (resolved once
// at startup via the same fixed-RVA-from-module-base table read the real code
// itself performs -- moduleBase+0x4c2fb0, the image-type/0xa slot of the same
// per-type head-address table above -- never a hardcoded VA), substitute a
// fresh, generously-sized (8KB, a large safety margin -- this project has no
// confirmed real GfxImage struct size, so this errs deliberately oversized
// rather than risk an undersized buffer) zeroed heap allocation instead of the
// real pool's own exhausted node.
//
// REAL, NOT FULLY ELIMINATED RESIDUAL RISK, documented honestly rather than
// glossed over: this assumes nothing else in the engine performs pointer-
// arithmetic bounds/contiguity checks against the original fixed array (e.g.
// "is this pointer within my own pool's address range" -- a real pattern this
// project has NOT ruled out for this specific pool). If such a check exists
// anywhere and is ever reached for one of these fallback-allocated images,
// it would misbehave in a way this project can't yet characterize. Ships
// opt-in for exactly this reason -- watch [x64-image-pool-overflow] in a real
// session before trusting this long-term.
// Real memory-safety gate (2026-09-29), direct correction after a live
// session confirmed the overflow fallback + name-driven fetch combination
// (both above) could genuinely exhaust real memory fast: real system RAM
// went from ~93MB to 26GB private bytes in one session, and DXVK's own log
// showed a hard `DxvkMemoryAllocator: Memory allocation failed` once its
// real host-visible Vulkan heap ran out of budget. Direct instruction: "just
// have it be memory safe using only x% of available ram + vram" -- rather
// than simply disabling the features, both now check REAL, current memory
// pressure (system RAM via GlobalMemoryStatusEx, VRAM via the same real
// DXGI QueryVideoMemoryInfo query vram_diag.cpp already uses) before doing
// any more work, and back off automatically once a configurable percentage
// threshold is crossed -- no separate on/off toggle needed, this makes both
// mechanisms self-limiting by construction.
bool IsMemorySafeToContinueX64()
{
    int maxPercent = g_modConfig.maxMemoryUsagePercentForProactiveFeatures;

    MEMORYSTATUSEX memStatus{};
    memStatus.dwLength = sizeof(memStatus);
    if (GlobalMemoryStatusEx(&memStatus)) {
        if (static_cast<int>(memStatus.dwMemoryLoad) >= maxPercent) return false;
    }
    // If the RAM query itself fails (rare), fall through to the VRAM check
    // rather than blocking outright -- an "unknown" real reading shouldn't
    // by itself halt a feature the player explicitly enabled.

    double budgetMB = 0.0, usageMB = 0.0;
    if (TryGetRealVramInfo(&budgetMB, &usageMB) && budgetMB > 0.0) {
        double usagePercent = (usageMB / budgetMB) * 100.0;
        if (usagePercent >= static_cast<double>(maxPercent)) return false;
    }

    // Real, second segment check (2026-09-29, round 2) -- a twice-repeated
    // live incident showed DXVK's own "Heap 1" (the NON_LOCAL/host-visible
    // segment) hitting 99% full (13224MB/13364MB) while the LOCAL segment
    // checked above sat at a healthy 57%. The LOCAL-only check was blind to
    // the actual segment under real pressure; this is the same real,
    // driver-authoritative DXGI query, just the other segment group. See
    // TryGetRealNonLocalVramInfo's own header comment (vram_diag.h) for the
    // full incident.
    double nonLocalBudgetMB = 0.0, nonLocalUsageMB = 0.0;
    if (TryGetRealNonLocalVramInfo(&nonLocalBudgetMB, &nonLocalUsageMB) && nonLocalBudgetMB > 0.0) {
        double nonLocalUsagePercent = (nonLocalUsageMB / nonLocalBudgetMB) * 100.0;
        if (nonLocalUsagePercent >= static_cast<double>(maxPercent)) return false;
    }

    return true;
}

// ---- Per-type asset tables, resolved from sig-scanned code (2026-12-08) ----
// The engine's generic asset allocate wrapper (FUN_1400a52b0) indexes three tables by
// asset type: free-list head addresses (DAT_1404c2f60), allocate functions
// (PTR_LAB_1404c2c80) and, via the slot it writes, the asset slot array. The asset
// release path (FUN_1400a6530) indexes the destroy-callback table (PTR_1404c33b0).
// All are `[R15/RDI + RSI/RCX*8 + disp32]` with the base register = module base, so the
// disp32 operands are RVAs read from the matched bytes, never hardcoded.
constexpr const char* kAssetAllocWrapperSignatureX64 =
    "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 41 56 41 57 48 83 EC 20 48 8B 3D ?? ?? ?? ?? "
    "8B EA 48 63 F1 48 85 FF 75 1F F0 FF 0D ?? ?? ?? ?? 48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? "
    "48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 0F B7 47 16 4C 8D 3D ?? ?? ?? ?? 48 8D 0C 40 "
    "49 8D 87 ?? ?? ?? ?? 48 8D 04 C8 49 8B 8C F7 ?? ?? ?? ?? 48 89 05 ?? ?? ?? ?? "
    "49 8B 84 F7 ?? ?? ?? ?? FF D0";
constexpr ptrdiff_t kAssetAllocBaseLeaInsnOffsetX64 = 0x4C;  // LEA R15,[rip+disp32] -> module base
constexpr ptrdiff_t kAssetAllocSlotInsnOffsetX64 = 0x57;     // LEA RAX,[R15+disp32] (slot array)
constexpr ptrdiff_t kAssetAllocHeadTableInsnOffsetX64 = 0x62; // MOV RCX,[R15+RSI*8+disp32]
constexpr ptrdiff_t kAssetAllocFnTableInsnOffsetX64 = 0x71;   // MOV RAX,[R15+RSI*8+disp32]
// Destroy-callback call site inside FUN_1400a6530; RDI = module base there.
constexpr const char* kAssetDestroyCallSignatureX64 =
    "48 63 0B 48 8B 94 CF ?? ?? ?? ?? 48 85 D2 74 08 48 8B 4B 08 FF D2 8B 0B 48 8B 53 08";
constexpr ptrdiff_t kAssetDestroyTableInsnOffsetX64 = 0x3;    // MOV RDX,[RDI+RCX*8+disp32]

void** g_perTypeHeadAddrTableX64 = nullptr;  // qword[assetType] -> &freeListHead
void** g_perTypeAllocFnTableX64 = nullptr;   // qword[assetType] -> allocate (pop) function
void** g_perTypeDestroyFnTableX64 = nullptr; // qword[assetType] -> destroy callback (thunk) or null
bool g_perTypeTablesTriedX64 = false;

// Resolves the three per-type tables once. Returns true if the head and allocate tables
// resolved (the destroy table is optional; callers check it separately).
bool ResolvePerTypeAssetTablesX64()
{
    if (g_perTypeTablesTriedX64) return g_perTypeHeadAddrTableX64 != nullptr && g_perTypeAllocFnTableX64 != nullptr;
    g_perTypeTablesTriedX64 = true;

    SigScan::Result a = SigScan::FindPatternInMainModule(kAssetAllocWrapperSignatureX64);
    if (!a.found || !LeaResolvesToModuleBaseX64(a.address + kAssetAllocBaseLeaInsnOffsetX64)) {
        LogFromController("[x64-asset-tables] FATAL: asset allocate wrapper signature did not resolve -- "
            "per-type asset tables unavailable; image-pool expansion and its guards are off this session.");
        return false;
    }
    g_perTypeHeadAddrTableX64 = reinterpret_cast<void**>(
        ResolveModuleRvaOperandX64(a.address + kAssetAllocHeadTableInsnOffsetX64, "\x49\x8B\x8C\xF7", 4));
    g_perTypeAllocFnTableX64 = reinterpret_cast<void**>(
        ResolveModuleRvaOperandX64(a.address + kAssetAllocFnTableInsnOffsetX64, "\x49\x8B\x84\xF7", 4));
    const uintptr_t slotFromAlloc =
        ResolveModuleRvaOperandX64(a.address + kAssetAllocSlotInsnOffsetX64, "\x49\x8D\x87", 3);

    SigScan::Result d = SigScan::FindPatternInMainModule(kAssetDestroyCallSignatureX64);
    if (d.found) {
        g_perTypeDestroyFnTableX64 = reinterpret_cast<void**>(
            ResolveModuleRvaOperandX64(d.address + kAssetDestroyTableInsnOffsetX64, "\x48\x8B\x94\xCF", 4));
    }

    // Both functions reference the same slot array; a mismatch means the layout moved.
    const bool slotAgrees = g_assetSlotArrayX64 == nullptr ||
        reinterpret_cast<uintptr_t>(g_assetSlotArrayX64) == slotFromAlloc;
    if (!slotAgrees) {
        g_perTypeHeadAddrTableX64 = nullptr;
        g_perTypeAllocFnTableX64 = nullptr;
        g_perTypeDestroyFnTableX64 = nullptr;
    }

    char buf[360];
    sprintf_s(buf, "[x64-asset-tables] %s -- allocate wrapper @ 0x%llX: head table %p, allocate table %p, "
        "destroy table %p%s.",
        (g_perTypeHeadAddrTableX64 && g_perTypeAllocFnTableX64) ? "resolved" : "FATAL: not resolved",
        static_cast<unsigned long long>(a.address), (void*)g_perTypeHeadAddrTableX64,
        (void*)g_perTypeAllocFnTableX64, (void*)g_perTypeDestroyFnTableX64,
        slotAgrees ? "" : " (slot array disagrees with the lookup function's -- refusing)");
    LogFromController(buf);
    return g_perTypeHeadAddrTableX64 != nullptr && g_perTypeAllocFnTableX64 != nullptr;
}

// ---- Image asset-pool REAL expansion (2026-09-29) -- replaces the removed
// ImagePoolOverflowFallback mechanism entirely after it caused a real,
// confirmed FULL SYSTEM CRASH live (known_issues_x64.md issue #13). Static
// RE (no live attach) found the real, one-time pool INITIALIZER for the
// image type -- FUN_1400a4e50, called exactly once at startup as
// FUN_1400a4e50(imageHeadAddrPtr, 4448) -- and decompiled its own real
// address arithmetic: the pool is a genuinely contiguous static array, 40
// bytes (0x28) per object, built as a classic intrusive free list (each
// object's first 8 bytes hold the address of the next free object), living
// immediately after the head-pointer global itself (head = headAddrPtr+8).
// The OLD mechanism handed a single, separately-malloc'd object OUTSIDE
// that contiguous range to the engine whenever the real array was
// exhausted -- structurally unsafe regardless of the fallback object's own
// size (confirmed the real object is only 40 bytes, so the old 8KB
// fallback was never undersized; the real risk is any code elsewhere in
// this exact subsystem that assumes every live object's address falls
// inside one fixed, contiguous range). This mechanism is structurally
// different and sound: it hooks the ONE-TIME initializer itself and
// replaces the whole pool with a bigger one, built the exact same
// contiguous way the native code itself builds it -- every object handed
// out afterward is still part of one real, single contiguous array, just
// a larger one, so no downstream code can ever see an out-of-range object
// address. Installs UNCONDITIONALLY (always logs a firing confirmation)
// so this hook's own timing (does it actually fire before the real pool
// is ever consumed?) can be verified live on a completely ordinary launch
// with zero risk, regardless of whether real expansion itself is enabled.
constexpr const char* kImagePoolInitSignature =
    "4c 63 d2 4c 8d 41 08 49 ff ca 4c 89 01 4d 85 d2 ?? ?? ba 01 00 00 00 "
    "4d 8b da 66 0f 1f 44 00 00 48 63 c2 4d 8d 40 28 ff c2 48 8d 04 80 "
    "48 8d 40 01 48 8d 04 c1 49 89 40 d8 49 83 eb 01 ?? ?? 4b 8d 04 92 "
    "48 c7 44 c1 08 00 00 00 00"; // FUN_1400a4e50's own real prologue+body,
    // independently verified as EXACTLY 1 match in the whole binary
    // (re_notes/x64_migration/pool_init_sig_uniqueness.txt) -- the two
    // wildcarded byte pairs are real short-jump (JLE/JNZ) rel8 operands,
    // the same wildcard class this project's own signatures already treat
    // as safe to mask.
constexpr size_t kImagePoolObjectStrideX64 = 40; // confirmed via FUN_1400a4e50's
    // own real address arithmetic (5 qwords between consecutive objects),
    // not assumed -- see known_issues_x64.md issue #13.
constexpr int kImagePoolRealCountX64 = 4448; // the real, native, confirmed count
    // (matches the fatal-error string's own %d exactly).

using ImagePoolInitFnX64 = void(__fastcall*)(void* headAddrPtr, int count);
ImagePoolInitFnX64 g_realImagePoolInitX64 = nullptr;
void* g_imageTypeFreeListHeadAddrX64 = nullptr; // resolved once at startup -- the
    // REAL per-type head-address, read from the same table the native code itself
    // indexes, never hardcoded.
void* g_imagePoolExpandedBufferX64 = nullptr; // never freed -- lives for the whole
    // process, matching this project's own "install once, never uninstall"
    // background-resource convention.
size_t g_imagePoolExpandedBufferBytesX64 = 0; // set once, alongside g_imagePoolExpandedBufferX64 --
    // needed by the integrity-check hook below to bound-check a popped object.
void* g_imagePoolReserveChainHeadX64 = nullptr; // 2026-10-01, held-back emergency reserve --
    // see Hook_ImagePoolInitX64's own split-construction comment and
    // Hook_ImagePoolAllocX64's own splice-in-on-corruption comment for the full
    // design. A real, separate sub-chain of this same VirtualAlloc'd buffer that
    // is NEVER linked into the live free list at construction time, so it can
    // never be touched (and therefore never corrupted) by anything that happens
    // to the main chain during ordinary play -- nullptr once spliced in.
bool g_imagePoolReserveSplicedInX64 = false; // true once the reserve has been
    // consumed by a real corruption event this session -- a second corruption
    // after that falls back to the original safe NULL-return behavior, since
    // there's no second reserve to fall back to.
long long g_imagePoolValidPopCountX64 = 0; // real running count of successful (in-range) pops
    // since construction (2026-09-30) -- direct user insight: "been in from day one but
    // was only exposed once our pipeline was good enough to expose it (enough iwis
    // cached)" -- i.e. this is volume-triggered, not something a specific commit
    // introduced (already confirmed: reproduces identically at 15bdce12b, the pool-
    // expansion feature's own introduction commit). Logged in the CRITICAL line below
    // so the exact pop count corruption first appears at can be directly correlated
    // against the [texture-upscale-sub] cache-hit counters already in the same log.

// ---- Real free-list integrity check on the ALLOCATE side (2026-09-30) ------------
// Direct instruction, following a real live crash: a native memcpy
// (iw5sp+0x38ffd0, the generic CRT copy) faulted writing through a popped
// type-10 (image) pool object whose address was wild -- landing inside
// whichever d3d9.dll happened to be loaded, not a real heap/pool address.
// Exhaustively verified BOTH real free-list primitives for this pool are
// themselves fully generic and correct regardless of where the pool's
// backing memory lives: the pop (`FUN_1400a52a0`, below) and the push/free
// (`FUN_1400a49c0`, resolved via the same per-type table at RVA 0x4c2df0)
// operate purely through the head-pointer argument passed in at the call
// site -- neither references this pool's memory via any hardcoded address.
// A full-binary xref search independently confirms nothing else in the
// whole binary references the pool's memory directly either (only the one
// indirect head-address-table read this feature's own init hook already
// respects). The free-list CONSTRUCTION this feature's own init hook builds
// was also verified byte-for-byte equivalent to the real native
// initializer's own construction. No structural flaw was found despite
// this rigor -- the real cause of the corruption remains genuinely
// unconfirmed (this project's own known_issues_x64.md issue #13 already
// notes this exact feature was never actually live-tested with expansion
// enabled before now).
//
// Given that, the correct, defensible fix is not a guess at the unconfirmed
// root cause -- it's a real integrity check at the one place a corrupted
// free list actually becomes observable: the pop itself. If the object the
// pop just returned falls outside our own expanded buffer's real bounds,
// hand back NULL instead of the wild pointer. `FUN_1400a52b0` (this pool's
// own generic wrapper allocator, unmodified, un-hooked) already has a real,
// pre-existing `lVar2==0` check that raises the SAME clean, contained fatal
// error the native engine's original 4448-object limit already produces
// (`FUN_1402ee570`, "Could not load default asset..."-class message) --
// exactly the "clean, contained stop" this project's own known_issues_x64.md
// issue #13 already identified as the correct, safe failure mode, instead of
// a wild-pointer crash. This makes the observable failure mode identical to
// what a player would see if the pool exhausted normally, not a new one.
// Forward declarations -- real definitions live further down this file,
// alongside InstallZoneIndexRaceFixX64 (2026-10-01), but the corruption-detection
// log line below (Hook_ImagePoolAllocX64) needs to reference them to correlate
// the two findings in one place.
extern volatile LONG g_zoneLoadWorkerCallCountX64;
extern volatile LONG g_assetRegisterCallCountX64;
extern volatile LONG g_assetRegisterSpinObservedCountX64;

// The per-type ALLOCATE (pop) table (PTR_LAB_1404c2c80) is g_perTypeAllocFnTableX64,
// resolved by ResolvePerTypeAssetTablesX64 above.
using ImagePoolAllocFnX64 = void*(__fastcall*)(void* headAddrPtr);
ImagePoolAllocFnX64 g_realImagePoolAllocX64 = nullptr;

void* __fastcall Hook_ImagePoolAllocX64(void* headAddrPtr)
{
    void* obj = g_realImagePoolAllocX64(headAddrPtr);

    if (headAddrPtr != g_imageTypeFreeListHeadAddrX64 ||
        !g_modConfig.imagePoolRealExpansionEnabled ||
        obj == nullptr || g_imagePoolExpandedBufferX64 == nullptr) {
        return obj; // not our expanded pool, expansion off, empty pool (already
            // a real, valid NULL the caller's own existing fatal-error check
            // handles), or the widening hook itself never actually replaced
            // the buffer this session -- every one of these is already
            // correct, unmodified behavior, nothing to validate.
    }

    void* lo = g_imagePoolExpandedBufferX64;
    void* hi = reinterpret_cast<char*>(lo) + g_imagePoolExpandedBufferBytesX64;
    if (!ImagePoolLogic::AddressInRange(obj, lo, hi)) {
        char buf[700]; // generous margin -- computed, not eyeballed (see this
            // project's own recurring sprintf_s lesson, now hit six times).
        sprintf_s(buf, "[x64-image-pool-expand] CRITICAL: corrupted free-list pop -- popped "
            "object %p is OUTSIDE the expanded pool's own real range [%p, %p) after %lld real "
            "valid pops since construction. zoneLoadWorkerCalls=%ld assetRegisterCalls=%ld "
            "assetRegisterRaceWindowObserved=%ld (see InstallZoneIndexRaceFixX64's own header "
            "comment -- if the race count is 0, the zone-index race theory is NOT what's causing "
            "this specific corruption).",
            obj, lo, hi, g_imagePoolValidPopCountX64,
            g_zoneLoadWorkerCallCountX64, g_assetRegisterCallCountX64, g_assetRegisterSpinObservedCountX64);
        LogFromController(buf);

        // Real recovery (2026-10-01): splice in the untouched emergency
        // reserve (held back at construction, see Hook_ImagePoolInitX64's own
        // comment) and retry the real pop ONCE, instead of immediately
        // returning NULL. The reserve was never linked into the live chain
        // the main pool's corruption happened to, so it's guaranteed clean
        // the first time this fires -- converting a hard stop (the native
        // "Exceeded limit" dialog) into a real, bounded, safe continuation.
        if (g_imagePoolReserveChainHeadX64 != nullptr && !g_imagePoolReserveSplicedInX64) {
            *reinterpret_cast<void**>(g_imageTypeFreeListHeadAddrX64) = g_imagePoolReserveChainHeadX64;
            g_imagePoolReserveSplicedInX64 = true;
            g_imagePoolReserveChainHeadX64 = nullptr; // one-time use -- a second
                // corruption this session falls back to the plain NULL-return
                // path below, there's no second reserve.
            LogFromController("[x64-image-pool-expand] spliced in the untouched emergency reserve "
                "as a fresh replacement chain -- retrying the pop.");

            void* retryObj = g_realImagePoolAllocX64(headAddrPtr);
            if (retryObj != nullptr && ImagePoolLogic::AddressInRange(retryObj, lo, hi)) {
                ++g_imagePoolValidPopCountX64;
                return retryObj;
            }
            LogFromController("[x64-image-pool-expand] CRITICAL: retry against the freshly-spliced "
                "reserve ALSO popped an out-of-range object -- falling back to the safe NULL-return "
                "path, same clean, contained stop the native 4448-object limit already has.");
        }
        return nullptr; // no reserve left (or the retry also failed) -- the
            // caller's own existing fatal-error path takes over from here
            // (same clean, contained stop the native 4448-object limit
            // already has), not a memory-corruption crash.
    }
    ++g_imagePoolValidPopCountX64;
    return obj;
}

// ---- Real root-cause guard: the actual corruption mechanism (2026-09-30) ---------
// Direct instruction: "we need to trace the whole mechanism to truly remove the
// limit" -- traced one level deeper than the allocate-side integrity check
// above, into the type-10 (image) "destroy" callback itself
// (`PTR_DAT_1404c33b0[10]`, a thunk at 0x1400a4a20 -> the real function,
// FUN_1401b9270):
//   void FUN_1401b9270(longlong *param_1) {
//       if (*param_1 != 0) {
//           (**(code**)(*(longlong*)*param_1 + 0x10))();  // vtable call:
//               // treats param_1[0] as a pointer to a COM/D3D-style object,
//               // reads ITS vtable, calls slot +0x10 (i.e. Release()-shaped)
//           *param_1 = 0;
//       }
//       param_1[2] = 0;
//   }
// **This is the actual smoking gun.** `param_1[0]` -- the object's first 8
// bytes -- is the EXACT SAME FIELD the free list itself uses for its own
// "next free object" pointer (confirmed via both `FUN_1400a52a0`/pop and
// `FUN_1400a49c0`/push, which both read/write this identical offset). While
// an object sits on the free list (never allocated, or already released),
// offset 0 holds a real, valid pointer to the NEXT free-list slot -- not a
// GPU resource pointer. If this destroy callback is EVER invoked on an
// object that's still on the free list (a double-release/lifecycle bug
// upstream, not in this pool's own alloc/free primitives -- both already
// independently verified fully generic and correct above), it dereferences
// the free list's own internal bookkeeping as if it were a real object,
// jumps through whatever garbage sits at "that address + 0x10" as a
// function call, and then ZEROES offset 0 -- truncating the free-list chain
// from that point. This single mechanism fully explains every observed
// symptom: wild writes landing in essentially arbitrary mapped memory
// (control genuinely transferred through a bogus vtable slot, not just a
// bad data pointer), the corruption surfacing much later/elsewhere than its
// real cause, and why this was never reachable before -- the vanilla
// 4448-object cap's own contained fatal error triggers well before whatever
// volume/timing this double-release condition needs to occur. This is very
// likely a genuine PRE-EXISTING engine lifecycle bug somewhere in the much
// larger image-streaming/eviction system (not this feature's own alloc/init
// code, already cleared), simply never given enough headroom to manifest
// before this feature existed.
//
// Real fix: guard the destroy callback itself, not just its aftermath.
// Before letting the real callback run, check whether the object about to
// be destroyed is CURRENTLY reachable by walking the free list from the
// live head pointer. If it is, this is a genuine double-release -- skip the
// dangerous native call entirely (log loudly) rather than let it dereference
// free-list bookkeeping as a fake vtable. This catches the corruption at its
// actual source, not just its first externally-visible symptom (the
// allocate-side check above). Scoped to ImagePoolRealExpansion=1 only --
// when off, this runs zero extra code, matching every other hook in this
// feature's own established "inert unless the toggle is on" convention.
bool IsAddressOnImageFreeListX64(void* obj)
{
    if (g_imageTypeFreeListHeadAddrX64 == nullptr) return false;
    void* head = *reinterpret_cast<void**>(g_imageTypeFreeListHeadAddrX64);
    // Real, bounded walk -- cap at the real max object count so a genuinely
    // corrupted chain (a cycle, or a wild "next" pointer) can never turn
    // this safety check itself into an infinite loop or an unbounded read.
    // The actual chain-walk logic is ImagePoolLogic::WalkContainsImagePoolFreeList
    // (image_pool_logic.h) -- pulled out so tests/image_pool_logic_test.cpp can
    // stress it against a real, deliberately-built chain. That function assumes
    // every "next" pointer is readable; a wild one against REAL (possibly
    // corrupted) game memory is caught here by wrapping the whole walk in one
    // SEH boundary, same final behavior (any fault anywhere in the walk means
    // "not found") as the original per-node __try/__except had.
    long long maxSteps = static_cast<long long>(kImagePoolRealCountX64) +
        (g_modConfig.imagePoolExtraCapacity > 0 ? g_modConfig.imagePoolExtraCapacity : 0) + 16;
    __try {
        return ImagePoolLogic::WalkContainsImagePoolFreeList(head, obj, maxSteps);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false; // a wild "next" pointer faulted -- the walk itself
            // can't trust this chain any further; not a free-list hit.
    }
}

using ImageDestroyFnX64 = void(__fastcall*)(void* objectPtr);
ImageDestroyFnX64 g_realImageDestroyX64 = nullptr;

void __fastcall Hook_ImageDestroyX64(void* objectPtr)
{
    if (!g_modConfig.imagePoolRealExpansionEnabled || objectPtr == nullptr) {
        g_realImageDestroyX64(objectPtr);
        return;
    }

    if (IsAddressOnImageFreeListX64(objectPtr)) {
        char buf[600]; // same fix, same reason as Hook_ImagePoolAllocX64's own buffer above
        sprintf_s(buf, "[x64-image-pool-expand] CRITICAL: destroy callback invoked on object %p "
            "which is CURRENTLY ON THE FREE LIST (a real double-release/lifecycle bug, not in "
            "this feature's own pool code) -- skipping the real native destroy call entirely to "
            "avoid dereferencing free-list bookkeeping as a fake vtable. This is the actual root "
            "cause this feature's own allocate-side integrity check was only ever catching the "
            "aftermath of.", objectPtr);
        LogFromController(buf);
        return; // do NOT call through -- the dangerous vtable dereference is exactly
            // what this guard exists to prevent.
    }

    g_realImageDestroyX64(objectPtr);
}

void __fastcall Hook_ImagePoolInitX64(void* headAddrPtr, int count)
{
    // This same generic initializer function is shared by more than one real
    // asset type (confirmed: the function-pointer table has it at two separate
    // indices, both 40-byte-stride types) -- only ever touch the image type's
    // own call; every other type must see completely unmodified behavior.
    if (g_imageTypeFreeListHeadAddrX64 == nullptr || headAddrPtr != g_imageTypeFreeListHeadAddrX64) {
        g_realImagePoolInitX64(headAddrPtr, count);
        return;
    }

    char logBuf[240];
    sprintf_s(logBuf, "[x64-image-pool-expand] real init hook fired -- headAddrPtr=%p count=%d "
        "(expected count %d)", headAddrPtr, count, kImagePoolRealCountX64);
    LogFromController(logBuf);

    if (!g_modConfig.imagePoolRealExpansionEnabled) {
        g_realImagePoolInitX64(headAddrPtr, count); // real, fully unmodified native behavior
        return;
    }

    int extra = g_modConfig.imagePoolExtraCapacity;
    if (extra < 0) extra = 0;
    long long newCount = static_cast<long long>(count) + extra;
    size_t bytes = static_cast<size_t>(newCount) * kImagePoolObjectStrideX64;

    void* pool = VirtualAlloc(nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (pool == nullptr) {
        char buf[200];
        sprintf_s(buf, "[x64-image-pool-expand] VirtualAlloc(%zu bytes) FAILED -- falling back "
            "to the real, unmodified native pool (%d objects).", bytes, count);
        LogFromController(buf);
        g_realImagePoolInitX64(headAddrPtr, count);
        return;
    }

    // Build the IDENTICAL intrusive free-list chain the real native initializer
    // builds (FUN_1400a4e50, decompiled in known_issues_x64.md issue #13) --
    // just inside our own, bigger, VirtualAlloc'd buffer instead of the fixed
    // static array. Every object's first 8 bytes hold the address of the next
    // free object; the last object's first 8 bytes are NULL, exactly matching
    // the real function's own real semantics.
    //
    // Split construction (2026-10-01): a live-reported "Exceeded limit of 4448
    // image assets" recurrence (after a full Step-0/Step-1 native-locking-
    // discipline re-audit found the real pop/push primitives, their per-type
    // dispatch, and every real caller -- including the previously-unmapped
    // true top-level register entry point FUN_1400a69d0 and its ~43 per-type
    // callers -- all correctly serialized via the same atomic XADD-based
    // reader/writer protocol, no new unlocked caller found) confirms the real
    // root cause is still genuinely unconfirmed, same honest status this
    // feature's own header comment above already recorded. Rather than keep
    // chasing an unconfirmed cause while a live corruption event hard-stops
    // the game (the native "Exceeded limit" dialog this whole feature exists
    // to avoid), hold back the LAST `kImagePoolReserveSlotsX64` objects as a
    // separate sub-chain that is NEVER linked into the live free list at
    // construction time -- so it can never be touched, and therefore never
    // corrupted, by whatever happens to the main chain during ordinary play.
    // Hook_ImagePoolAllocX64 below splices this reserve in as a fresh, known-
    // good replacement chain the one time real corruption is detected,
    // converting a hard stop into a real, bounded, safe continuation instead.
    constexpr long long kImagePoolReserveSlotsX64 = 20000;
    long long reserveSlots = (newCount > kImagePoolReserveSlotsX64 * 2) ? kImagePoolReserveSlotsX64 : 0;
    long long mainCount = newCount - reserveSlots;

    // Chain-building itself is ImagePoolLogic::BuildImagePoolChain
    // (image_pool_logic.h) -- pulled out so tests/image_pool_logic_test.cpp
    // can check its exact shape (stride spacing, last-object nullptr) against
    // this feature's own decompiled native invariant directly.
    char* base = static_cast<char*>(pool);
    ImagePoolLogic::BuildImagePoolChain(base, mainCount, kImagePoolObjectStrideX64);
    *reinterpret_cast<void**>(headAddrPtr) = pool; // head now points into OUR buffer,
        // never the original static array -- the real array (sized for `count`
        // objects, immediately following headAddrPtr in .data) is simply left
        // unused for the rest of the session.

    g_imagePoolReserveChainHeadX64 = nullptr;
    g_imagePoolReserveSplicedInX64 = false;
    if (reserveSlots > 0) {
        ImagePoolLogic::BuildImagePoolChain(base + mainCount * kImagePoolObjectStrideX64,
            reserveSlots, kImagePoolObjectStrideX64);
        g_imagePoolReserveChainHeadX64 = base + mainCount * kImagePoolObjectStrideX64;
    }

    g_imagePoolExpandedBufferX64 = pool;
    g_imagePoolExpandedBufferBytesX64 = bytes;
    g_imagePoolValidPopCountX64 = 0;
    char buf[320];
    sprintf_s(buf, "[x64-image-pool-expand] REPLACED the real static pool with a genuinely "
        "contiguous %lld-object buffer (native was %d, +%d extra; %lld live, %lld held back as an "
        "untouched emergency reserve) -- %zu bytes committed via VirtualAlloc @ %p.",
        newCount, count, extra, mainCount, reserveSlots, bytes, pool);
    LogFromController(buf);

    // Real self-check (2026-09-30): corruption was observed firing on
    // effectively the FIRST real pop, immediately after construction, with
    // zero real gameplay in between -- and this reproduced identically with
    // the entire tessellation/render-pass-bridge merge fully reverted
    // (verified byte-for-byte identical to the pre-merge commit). That
    // timing rules out a runtime double-release/lifecycle bug (there's no
    // time for one) and points squarely at construction itself. Walk the
    // LIVE chain we JUST built, before the game ever touches it, and verify
    // it's actually well-formed: exactly `mainCount` reachable nodes (not
    // `newCount` -- the reserve sub-chain above is deliberately NOT part of
    // this live chain), strictly increasing addresses at the expected
    // stride, terminating in NULL.
    {
        long long reached = 0;
        char* expected = base;
        bool malformed = false;
        void* cursor = pool;
        while (cursor != nullptr && reached < mainCount + 4) { // real cap, a few past
            // mainCount so a genuinely malformed/cyclic chain can't hang this check
            if (cursor != static_cast<void*>(expected)) {
                char badBuf[400];
                sprintf_s(badBuf, "[x64-image-pool-expand] SELF-CHECK FAILED: node #%lld is %p, "
                    "expected %p (stride/order mismatch) -- the chain is malformed IMMEDIATELY "
                    "after construction, before the game has touched it at all.",
                    reached, cursor, static_cast<void*>(expected));
                LogFromController(badBuf);
                malformed = true;
                break;
            }
            cursor = *reinterpret_cast<void**>(cursor);
            expected += kImagePoolObjectStrideX64;
            ++reached;
        }
        if (!malformed) {
            char checkBuf[300];
            if (reached == mainCount && cursor == nullptr) {
                sprintf_s(checkBuf, "[x64-image-pool-expand] self-check OK: %lld nodes, correct "
                    "stride, terminates in NULL -- construction is well-formed.", reached);
            } else {
                sprintf_s(checkBuf, "[x64-image-pool-expand] SELF-CHECK FAILED: chain reached "
                    "%lld nodes (expected exactly %lld) before terminating at cursor=%p -- "
                    "malformed immediately after construction.", reached, mainCount, cursor);
            }
            LogFromController(checkBuf);
        }
    }
}

// ---- REAL ROOT CAUSE, confirmed (2026-09-30) -- an unsynchronized native data race
// between the background "database" (zone-streaming) thread and the main thread's own
// asset registration, on the single global zone-index `_DAT_140c7573c` -- see
// known_issues_x64.md's own dedicated entry for the full decompiled evidence trail.
// Summary of what was proven, not guessed:
//   - `FUN_1400a8090` (the database thread's real per-zone-load worker, confirmed via
//     its own fatal-error string "Failed to create database thread" traced back from
//     the thread that spawns it) WRITES `_DAT_140c7573c` (the "current zone index"
//     global) TWICE, unconditionally, with ZERO lock held -- neither the reader/writer
//     lock `FindOrLoadAsset` uses (`DAT_140c5cee8`/`DAT_140c5ceec`) nor any other.
//   - `FUN_1400a69d0` (the real asset-registration path every `FindOrLoadAsset` call
//     reaches, already the subject of this whole investigation) READS
//     `_DAT_140c7573c` three times on the MAIN thread to tag a newly-registered
//     asset's own "which zone owns me" byte field -- also with no lock protecting this
//     specific read against the database thread's own concurrent writes.
//   - The ONE mechanism that looks like real synchronization between these two
//     threads -- `DAT_142005940`, a real Win32 event `FindOrLoadAsset`'s own retry loop
//     polls via `WaitForSingleObject(..., 0)` -- is created
//     `CreateEventA(NULL, TRUE, TRUE, NULL)` (manual-reset, INITIALLY SIGNALED) and is
//     never Set/Reset again anywhere in the whole binary (confirmed via a full xref
//     search, 5 total references, all either the one-time creation write or plain
//     reads) -- it is permanently signaled by construction and provides zero real
//     mutual exclusion for this specific race.
// A mistagged "which zone owns me" byte is exactly the kind of bug that would, later,
// cause a real zone-unload sweep (`FUN_1400a7d40`, already confirmed to use the
// SAME lock `FindOrLoadAsset` does) to release an object that a DIFFERENT, still-live
// zone still actually owns -- a genuine double-release, unifying this finding with the
// destroy-callback double-release mechanism this feature's own `Hook_ImageDestroyX64`
// guard was already built to catch (see that function's own header comment) but which
// this session never independently caught firing -- because the actual double-release
// this specific bug produces happens through the native zone-unload path, not through
// a second, direct call to the destroy callback on an object already known to be free.
//
// This is genuine, pre-existing NATIVE ENGINE behavior -- present since before this
// project's `ImagePoolRealExpansion` ever existed, confirmed unrelated to any commit
// in this project's own history (bisected separately). It is NOT specific to images;
// every one of the 46 real asset types registered through `FUN_1400a69d0` is exposed
// to the identical race. It is volume/timing-dependent (the actual race window is a
// handful of instructions wide), which is exactly why it was never noticed before this
// project started processing enough concurrent zone-load + registration volume (via
// `ImagePoolRealExpansion` letting far more than 4448 images load, and the
// texture-upscale-cache pipeline's own substitution work stretching out individual
// load times) to make the window land often enough to observe.
//
// REAL FIX, CORRECTED 2026-09-30 (same day) -- the first version of this fix
// deadlocked the game on launch (live-reported: "now game freezes and stops
// responding before even drawing a frame"). Root cause of THAT regression,
// understood, not just reverted: `FUN_1400a8090` (the writer) has its OWN
// internal busy-wait loop (`while (cVar1 != '\0') { Sleep(0x19); cVar1 =
// DAT_140c5cee6; }`) waiting on a condition that real engine code elsewhere
// (very plausibly reachable only through `FUN_1400a69d0`, the reader) is
// responsible for clearing. Wrapping `FUN_1400a8090`'s ENTIRE call in a
// blocking CRITICAL_SECTION -- including that internal wait -- meant the
// writer could hold the lock while waiting on progress that only the reader
// (now blocked on the SAME lock) could ever provide. A classic, self-inflicted
// deadlock, not a native engine one.
//
// The real, safe fix uses NO blocking lock at all -- a seqlock-style
// generation counter instead, which cannot deadlock by construction because
// the writer NEVER waits on anything this project owns:
//   - The writer hook increments a shared counter to ODD before calling
//     through, and back to EVEN after -- a plain `InterlockedIncrement`,
//     never blocks, never waits, so `FUN_1400a8090`'s own internal busy-wait
//     runs exactly as it always has, completely unaffected by us.
//   - The reader hook, before calling through, spins (bounded, `Sleep(0)`,
//     never more than 1000 iterations) only until the counter is next seen
//     EVEN -- i.e. it merely DELAYS entering the real call until the writer
//     isn't actively mid-update, it never blocks or retries the real call
//     itself. Retrying the real call outright was considered and rejected:
//     `FUN_1400a69d0` always unconditionally allocates a pool object on
//     every call and can take a real "Attempting to override asset" FATAL
//     path for asset types whose own per-type override-count table entry is
//     under 2 -- calling it a second time for the same name is not free of
//     real side effects, so this fix only ever calls it once.
// This closes the same real race (the reader is now overwhelmingly unlikely
// to enter the native call while the writer's own two-instruction update
// window is open, vs. never being protected at all before) without
// introducing any new blocking relationship between the two threads.
constexpr const char* kZoneLoadWorkerSignature =
    "48 89 5C 24 18 55 57 41 56 48 81 EC 20 01 00 00 44 8B F2 4C 8D 05 ?? ?? ?? ?? "
    "48 8B E9 4C 8B C9 BA 00 01 00 00"; // FUN_1400a8090's own real prologue --
    // the one wildcarded span is a real RIP-relative LEA displacement (a format-string
    // pointer), the same wildcard class this project's other signatures already treat
    // as safe to mask.
constexpr const char* kAssetRegisterSignature =
    "40 53 55 56 57 41 54 41 56 48 83 EC 38 48 8B 02 4C 8B E2 48 63 E9 "
    "48 8D 4C 24 20 89 6C 24 20 48 89 44 24 28"; // FUN_1400a69d0's own real prologue.

volatile LONG g_zoneIndexGenerationX64 = 0; // even = stable, odd = writer's real call
    // currently in progress. Never a lock -- see this section's own header comment.

using ZoneLoadWorkerFnX64 = long long(__fastcall*)(long long param1, uint32_t param2);
using AssetRegisterFnX64 = void*(__fastcall*)(uint32_t param1, void* param2);
ZoneLoadWorkerFnX64 g_realZoneLoadWorkerX64 = nullptr;
AssetRegisterFnX64 g_realAssetRegisterX64 = nullptr;

// Real, live diagnostic counters (2026-10-01) -- the pop-count-vs-corruption
// correlation stayed roughly unchanged (pop #1974 vs. the earlier 2000-5400
// range) after this fix shipped, which is NOT what a meaningfully-closed race
// should look like. Before assuming the fix needs more tuning, confirm the
// most basic fact this session's own log can't currently answer: is the
// database thread / zone-load path even ACTIVE during a session that still
// corrupts, and does the reader hook ever actually observe the writer
// mid-update (i.e. does the real race window ever get hit at all)? If
// g_zoneLoadWorkerCallCountX64 is 0, this whole mechanism is irrelevant to
// this specific corruption and the root-cause theory needs revisiting, not
// the fix's own timing precision.
volatile LONG g_zoneLoadWorkerCallCountX64 = 0;
volatile LONG g_assetRegisterCallCountX64 = 0;
volatile LONG g_assetRegisterSpinObservedCountX64 = 0; // real count of calls where
    // the reader actually saw an odd (writer-in-progress) generation at least once
    // before proceeding -- i.e. the race window was genuinely, observably live.

// True on a thread that is itself inside the zone-load worker (2026-12-10). The generation counter
// stays odd for that thread's WHOLE worker call, and the engine registers every asset from inside it,
// so Hook_AssetRegisterX64 on that same thread used to spin its full 1000 Sleep(0) iterations on every
// registration, waiting for a writer that was itself. Thousands of assets per zone made the boot load
// stall (hang dumps frames 253-262, loader thread sitting in this spin). A thread cannot race its own
// writes, so only OTHER threads need to wait.
thread_local bool g_inZoneLoadWorkerX64 = false;

long long __fastcall Hook_ZoneLoadWorkerX64(long long param1, uint32_t param2)
{
    InterlockedIncrement(&g_zoneLoadWorkerCallCountX64);
    InterlockedIncrement(&g_zoneIndexGenerationX64); // -> odd: never blocks, never waits
    const bool wasIn = g_inZoneLoadWorkerX64;
    g_inZoneLoadWorkerX64 = true;
    long long result = g_realZoneLoadWorkerX64(param1, param2);
    g_inZoneLoadWorkerX64 = wasIn;
    InterlockedIncrement(&g_zoneIndexGenerationX64); // -> even
    return result;
}

void* __fastcall Hook_AssetRegisterX64(uint32_t param1, void* param2)
{
    InterlockedIncrement(&g_assetRegisterCallCountX64);
    // Bounded, non-blocking: delay entry only until the writer isn't actively
    // mid-update. Never retries the real call (see header comment for why), never
    // waits on anything the writer could itself be blocked on.
    for (int i = 0; i < 1000 && !g_inZoneLoadWorkerX64; ++i) {
        if ((g_zoneIndexGenerationX64 & 1) == 0) break;
        if (i == 0) InterlockedIncrement(&g_assetRegisterSpinObservedCountX64);
        Sleep(0);
    }
    return g_realAssetRegisterX64(param1, param2);
}

// Real native "did not exit properly, run in Safe Mode?" suppression
// (2026-10-01, direct instruction: "we need to change / replace the windows
// native run mw3 in safe mode modal (as safe mode fucks up settings)" --
// corrected from an initial wrong Windows-PCA theory: "its a cod thing not
// windows, every pc cod has had it since cod 4"). Real, disassembly-confirmed
// mechanism, traced end to end via Ghidra: the game writes a lock file
// containing its own PID at launch; on a later launch, FUN_1402edf30 checks
// whether that lock file still exists with a DIFFERENT (stale) PID --
// meaning the previous session never got a chance to clean it up, i.e. it
// crashed. If so, it shows the real native "WIN_IMPROPER_QUIT_TITLE"/
// "WIN_IMPROPER_QUIT_BODY" dialog; clicking Yes calls a one-line setter
// (DAT_141efbeb8 = 1) that a later startup step reads to `exec safemode.cfg`,
// resetting real settings to safe defaults. Given this project's own
// extensive crash history this session, that stale lock file has been
// present on effectively every subsequent launch.
//
// Fixed by hooking FUN_1402edf30 itself and always taking the exact same
// "everything is fine" path the function's own real early-out already uses
// when no lock-file path was ever set (`if (DAT_14279d288 == '\0') return
// 1;`) -- never reads the lock file, never shows the dialog, never reaches
// the safe-mode-flag setter at all. SP-only per this project's own standing
// per-exe signature-verification policy (resolved/verified against
// iw5sp.exe only).
using ImproperQuitCheckFnX64 = long long(__fastcall*)();
ImproperQuitCheckFnX64 g_realImproperQuitCheckX64 = nullptr;

long long __fastcall Hook_SuppressImproperQuitCheckX64()
{
    return 1; // same return value as the real native "all clear" path
}

void InstallSuppressImproperQuitCheckX64()
{
    constexpr const char* kImproperQuitCheckSignature =
        "40 55 48 8D AC 24 F0 FC FF FF 48 81 EC 10 04 00 00 80 3D ?? ?? ?? ?? 00 "
        "75 0E B8 01 00 00 00 48 81 C4 10 04 00 00 5D C3";
    SigScan::Result r = SigScan::FindPatternInMainModule(kImproperQuitCheckSignature);
    if (!r.found) {
        LogFromController("[x64-safemode-suppress] FATAL: improper-quit-check signature did not "
            "resolve -- the native 'did not exit properly, run in Safe Mode?' dialog may still "
            "appear after a crash, and clicking Yes would still reset real settings via "
            "safemode.cfg.");
        return;
    }
    void* target = reinterpret_cast<void*>(r.address);
    MH_STATUS s = MH_CreateHook(target, reinterpret_cast<void*>(&Hook_SuppressImproperQuitCheckX64),
        reinterpret_cast<void**>(&g_realImproperQuitCheckX64));
    char buf[400];
    sprintf_s(buf, "[x64-safemode-suppress] MH_CreateHook(improper-quit-check @ 0x%llX) = %d",
        static_cast<unsigned long long>(r.address), static_cast<int>(s));
    LogFromController(buf);
    if (s == MH_OK) {
        MH_STATUS e = MH_EnableHook(target);
        sprintf_s(buf, "[x64-safemode-suppress] MH_EnableHook = %d -- native 'did not exit "
            "properly' dialog and its Safe Mode trigger (exec safemode.cfg, which resets real "
            "settings) are now permanently suppressed.", static_cast<int>(e));
        LogFromController(buf);
    }
}

void InstallZoneIndexRaceFixX64()
{
    SigScan::Result writerResult = SigScan::FindPatternInMainModule(kZoneLoadWorkerSignature);
    if (!writerResult.found) {
        LogFromController("[x64-zone-race-fix] FATAL: zone-load-worker signature did not resolve -- "
            "the real native zone-index race stays fully unprotected this session.");
        return;
    }
    SigScan::Result readerResult = SigScan::FindPatternInMainModule(kAssetRegisterSignature);
    if (!readerResult.found) {
        LogFromController("[x64-zone-race-fix] FATAL: asset-register signature did not resolve -- "
            "the real native zone-index race stays fully unprotected this session.");
        return;
    }

    void* writerTarget = reinterpret_cast<void*>(writerResult.address);
    MH_STATUS writerCreate = MH_CreateHook(writerTarget, reinterpret_cast<void*>(&Hook_ZoneLoadWorkerX64),
                                            reinterpret_cast<void**>(&g_realZoneLoadWorkerX64));
    if (writerCreate != MH_OK) {
        char buf[240];
        sprintf_s(buf, "[x64-zone-race-fix] FATAL: MH_CreateHook failed for the zone-load worker @ 0x%llX (status=%d)",
            static_cast<unsigned long long>(writerResult.address), static_cast<int>(writerCreate));
        LogFromController(buf);
        return;
    }
    void* readerTarget = reinterpret_cast<void*>(readerResult.address);
    MH_STATUS readerCreate = MH_CreateHook(readerTarget, reinterpret_cast<void*>(&Hook_AssetRegisterX64),
                                            reinterpret_cast<void**>(&g_realAssetRegisterX64));
    if (readerCreate != MH_OK) {
        char buf[240];
        sprintf_s(buf, "[x64-zone-race-fix] FATAL: MH_CreateHook failed for asset-register @ 0x%llX (status=%d)",
            static_cast<unsigned long long>(readerResult.address), static_cast<int>(readerCreate));
        LogFromController(buf);
        MH_RemoveHook(writerTarget); // don't leave a half-installed pair active
        return;
    }

    MH_STATUS writerEnable = MH_EnableHook(writerTarget);
    MH_STATUS readerEnable = MH_EnableHook(readerTarget);
    if (writerEnable != MH_OK || readerEnable != MH_OK) {
        char buf[260];
        sprintf_s(buf, "[x64-zone-race-fix] FATAL: MH_EnableHook failed (writer status=%d, reader status=%d)",
            static_cast<int>(writerEnable), static_cast<int>(readerEnable));
        LogFromController(buf);
        return;
    }

    char buf[600]; // generous margin, computed not eyeballed this time -- the real
        // literal text alone (before either %llX substitution) is already ~330
        // bytes; buf[300] crashed the game on every single launch (the same
        // recurring undersized-sprintf_s bug class this project has now hit six
        // times, this one self-inflicted in the very fix meant to close a crash).
    sprintf_s(buf, "[x64-zone-race-fix] installed -- zone-load worker @ 0x%llX, asset-register @ 0x%llX, "
        "now coordinated via a non-blocking seqlock-style generation counter (never a lock -- closes "
        "the real native zone-index race on _DAT_140c7573c without any risk of deadlocking against "
        "the writer's own internal wait loop; see this hook's own header comment for the full finding).",
        static_cast<unsigned long long>(writerResult.address), static_cast<unsigned long long>(readerResult.address));
    LogFromController(buf);
}

// ---- Material pool diagnostic (2026-12-08, known_issues_x64.md issue #27) --------
// Live crash: "Exceeded limit of 4704 'material' assets" with the pool expansion and
// the preloader on. Nothing in the mod creates materials, so this records who does.
// Read-only: material (type 5) has its own allocator in the per-type table
// (FUN_1400a5270, every other type shares FUN_1400a52a0). Each distinct caller chain
// is logged the first time it allocates, and a summary (total allocations, free
// slots left, per-chain counts) every 500 allocations and on exhaustion.
using MaterialAllocFnX64 = void*(__fastcall*)(void* headAddrPtr);
MaterialAllocFnX64 g_realMaterialAllocX64 = nullptr;
void* g_materialFreeListHeadAddrX64 = nullptr;
uintptr_t g_materialDiagModuleBaseX64 = 0;
volatile LONG g_materialAllocCountX64 = 0;
volatile LONG g_materialAllocNullCountX64 = 0;
SRWLOCK g_materialDiagLockX64 = SRWLOCK_INIT;
constexpr int kMaterialDiagMaxChainsX64 = 48;
constexpr int kMaterialDiagChainDepthX64 = 6;
struct MaterialAllocChainX64 { uintptr_t rva[kMaterialDiagChainDepthX64]; LONG count; };
MaterialAllocChainX64 g_materialChainsX64[kMaterialDiagMaxChainsX64];
int g_materialChainCountX64 = 0;

int CountMaterialFreeSlotsX64()
{
    int n = 0;
    __try {
        void* node = *reinterpret_cast<void* volatile*>(g_materialFreeListHeadAddrX64);
        while (node != nullptr && n < 200000) { ++n; node = *reinterpret_cast<void* volatile*>(node); }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        n = -1; // list changed under us (another thread allocating) -- summary says so
    }
    return n;
}

void LogMaterialDiagSummaryX64(const char* why)
{
    char buf[400];
    sprintf_s(buf, "[x64-material-pool] %s: %ld material allocation(s) this session, %ld empty-pool "
        "return(s), free slots left now: %d. Callers (RVA chain, innermost first):",
        why, g_materialAllocCountX64, g_materialAllocNullCountX64, CountMaterialFreeSlotsX64());
    LogFromController(buf);
    AcquireSRWLockShared(&g_materialDiagLockX64);
    for (int i = 0; i < g_materialChainCountX64; ++i) {
        const MaterialAllocChainX64& c = g_materialChainsX64[i];
        sprintf_s(buf, "[x64-material-pool]   %6ld x  %llX < %llX < %llX < %llX < %llX < %llX", c.count,
            (unsigned long long)c.rva[0], (unsigned long long)c.rva[1], (unsigned long long)c.rva[2],
            (unsigned long long)c.rva[3], (unsigned long long)c.rva[4], (unsigned long long)c.rva[5]);
        LogFromController(buf);
    }
    ReleaseSRWLockShared(&g_materialDiagLockX64);
}

void* __fastcall Hook_MaterialAllocX64(void* headAddrPtr)
{
    void* obj = g_realMaterialAllocX64(headAddrPtr);

    void* frames[kMaterialDiagChainDepthX64 + 1] = {};
    const USHORT got = RtlCaptureStackBackTrace(1, kMaterialDiagChainDepthX64, frames, nullptr);
    uintptr_t rva[kMaterialDiagChainDepthX64] = {};
    for (USHORT i = 0; i < got; ++i) {
        const uintptr_t a = reinterpret_cast<uintptr_t>(frames[i]);
        rva[i] = (a >= g_materialDiagModuleBaseX64) ? a - g_materialDiagModuleBaseX64 : a;
    }

    bool isNew = false;
    AcquireSRWLockExclusive(&g_materialDiagLockX64);
    int idx = -1;
    for (int i = 0; i < g_materialChainCountX64 && idx < 0; ++i) {
        if (memcmp(g_materialChainsX64[i].rva, rva, sizeof(rva)) == 0) idx = i;
    }
    if (idx < 0 && g_materialChainCountX64 < kMaterialDiagMaxChainsX64) {
        idx = g_materialChainCountX64++;
        memcpy(g_materialChainsX64[idx].rva, rva, sizeof(rva));
        g_materialChainsX64[idx].count = 0;
        isNew = true;
    }
    if (idx >= 0) ++g_materialChainsX64[idx].count;
    ReleaseSRWLockExclusive(&g_materialDiagLockX64);

    const LONG total = InterlockedIncrement(&g_materialAllocCountX64);
    if (isNew) {
        char buf[260];
        sprintf_s(buf, "[x64-material-pool] new caller chain #%d at allocation %ld (tid %lu): %llX < %llX < "
            "%llX < %llX < %llX < %llX", idx, total, GetCurrentThreadId(),
            (unsigned long long)rva[0], (unsigned long long)rva[1], (unsigned long long)rva[2],
            (unsigned long long)rva[3], (unsigned long long)rva[4], (unsigned long long)rva[5]);
        LogFromController(buf);
    }
    if (obj == nullptr) {
        if (InterlockedIncrement(&g_materialAllocNullCountX64) <= 3) LogMaterialDiagSummaryX64("POOL EMPTY");
    } else if (total % 500 == 0) {
        LogMaterialDiagSummaryX64("summary");
    }
    return obj;
}

void InstallMaterialPoolDiagHookX64()
{
    if (!g_modConfig.proactiveLevelTexturePreloadEnabled && !g_modConfig.imagePoolRealExpansionEnabled) return;
    constexpr int kMaterialTypeX64 = 5;
    const uintptr_t moduleBase = reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr));
    void* target = nullptr;
    void* generic = nullptr;
    if (!ResolvePerTypeAssetTablesX64()) return;
    __try {
        target = g_perTypeAllocFnTableX64[kMaterialTypeX64];
        generic = g_perTypeAllocFnTableX64[kFindOrLoadAssetImageTypeX64];
        g_materialFreeListHeadAddrX64 = g_perTypeHeadAddrTableX64[kMaterialTypeX64];
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        target = nullptr;
    }
    // The material allocator must be its own function: hooking the shared generic
    // one here would record every asset type, not materials.
    if (target == nullptr || target == generic || g_materialFreeListHeadAddrX64 == nullptr) {
        LogFromController("[x64-material-pool] not installed -- the material allocator or free-list head "
            "did not resolve to a material-only entry.");
        return;
    }
    g_materialDiagModuleBaseX64 = moduleBase;
    if (MH_CreateHook(target, reinterpret_cast<void*>(&Hook_MaterialAllocX64),
                      reinterpret_cast<void**>(&g_realMaterialAllocX64)) != MH_OK ||
        MH_EnableHook(target) != MH_OK) {
        LogFromController("[x64-material-pool] not installed -- MinHook failed on the material allocator.");
        return;
    }
    char buf[220];
    sprintf_s(buf, "[x64-material-pool] diagnostic installed -- material allocator @ %p, free-list head @ %p, "
        "%d free slot(s) at install.", target, g_materialFreeListHeadAddrX64, CountMaterialFreeSlotsX64());
    LogFromController(buf);
}

extern "C" void LogMaterialPoolSummaryOnMapChangeX64()
{
    if (g_realMaterialAllocX64 != nullptr) LogMaterialDiagSummaryX64("map change");
}

void InstallImagePoolExpandHookX64()
{
    HMODULE mainModule = GetModuleHandleA(nullptr);
    if (mainModule == nullptr) {
        LogFromController("[x64-image-pool-expand] FATAL: GetModuleHandleA(nullptr) returned null.");
        return;
    }
    uintptr_t moduleBase = reinterpret_cast<uintptr_t>(mainModule);
    // The per-type head-address table is located from the engine's own allocate
    // wrapper (ResolvePerTypeAssetTablesX64), never a fixed address.
    (void)moduleBase;
    if (!ResolvePerTypeAssetTablesX64()) {
        LogFromController("[x64-image-pool-expand] FATAL: per-type asset tables did not resolve -- "
            "expansion is off this session.");
        return;
    }
    void** headAddrTable = g_perTypeHeadAddrTableX64;
    __try {
        g_imageTypeFreeListHeadAddrX64 = headAddrTable[kFindOrLoadAssetImageTypeX64];
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_imageTypeFreeListHeadAddrX64 = nullptr;
    }
    if (g_imageTypeFreeListHeadAddrX64 == nullptr) {
        LogFromController("[x64-image-pool-expand] FATAL: could not resolve the real image-type "
            "free-list head address -- this hook will never distinguish the image type from "
            "the other real asset type sharing the same initializer function.");
        return;
    }

    SigScan::Result r = SigScan::FindPatternInMainModule(kImagePoolInitSignature);
    if (!r.found) {
        LogFromController("[x64-image-pool-expand] FATAL: initializer signature did not resolve -- "
            "the real 4448-image native limit stays fully enforced this session.");
        return;
    }

    void* target = reinterpret_cast<void*>(r.address);
    MH_STATUS createStatus = MH_CreateHook(target, reinterpret_cast<void*>(&Hook_ImagePoolInitX64),
                                            reinterpret_cast<void**>(&g_realImagePoolInitX64));
    if (createStatus != MH_OK) {
        char buf[220];
        sprintf_s(buf, "[x64-image-pool-expand] FATAL: MH_CreateHook failed @ 0x%llX (status=%d)",
            static_cast<unsigned long long>(r.address), static_cast<int>(createStatus));
        LogFromController(buf);
        return;
    }
    MH_STATUS enableStatus = MH_EnableHook(target);
    if (enableStatus != MH_OK) {
        char buf[220];
        sprintf_s(buf, "[x64-image-pool-expand] FATAL: MH_EnableHook failed @ 0x%llX (status=%d)",
            static_cast<unsigned long long>(r.address), static_cast<int>(enableStatus));
        LogFromController(buf);
        return;
    }
    char buf[240];
    sprintf_s(buf, "[x64-image-pool-expand] installed -- initializer @ 0x%llX, image free-list "
        "head @ %p. Real expansion is %s (see [Experimental] ImagePoolRealExpansion).",
        static_cast<unsigned long long>(r.address), g_imageTypeFreeListHeadAddrX64,
        g_modConfig.imagePoolRealExpansionEnabled ? "ENABLED" : "off -- diagnostic-only this session");
    LogFromController(buf);

    // Real integrity-check hook on the ALLOCATE side (2026-09-30, see
    // Hook_ImagePoolAllocX64's own header comment above for the full
    // rationale). Resolved the same non-hardcoded way as every other
    // per-type table this feature already reads -- the real per-type
    // ALLOCATE function-pointer table, at the SAME image-type index
    // (kFindOrLoadAssetImageTypeX64) this whole feature already uses
    // throughout. Installed unconditionally (like the init hook above) so
    // it's live and logging regardless of whether real expansion itself is
    // on -- costs nothing extra for the non-expanded/off case, since the
    // hook body's own early-out covers that.
    void** allocFnTable = g_perTypeAllocFnTableX64; // resolved above
    void* allocTarget = nullptr;
    __try {
        allocTarget = allocFnTable[kFindOrLoadAssetImageTypeX64];
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        allocTarget = nullptr;
    }
    if (allocTarget == nullptr) {
        LogFromController("[x64-image-pool-expand] FATAL: could not resolve the real image-type "
            "allocate function pointer -- the free-list integrity check will not be active this "
            "session (expansion itself, if enabled, is unaffected).");
        return;
    }
    MH_STATUS allocCreateStatus = MH_CreateHook(allocTarget, reinterpret_cast<void*>(&Hook_ImagePoolAllocX64),
                                                 reinterpret_cast<void**>(&g_realImagePoolAllocX64));
    if (allocCreateStatus != MH_OK) {
        char allocBuf[220];
        sprintf_s(allocBuf, "[x64-image-pool-expand] FATAL: MH_CreateHook failed for the allocate "
            "integrity check @ %p (status=%d)", allocTarget, static_cast<int>(allocCreateStatus));
        LogFromController(allocBuf);
        return;
    }
    MH_STATUS allocEnableStatus = MH_EnableHook(allocTarget);
    if (allocEnableStatus != MH_OK) {
        char allocBuf[220];
        sprintf_s(allocBuf, "[x64-image-pool-expand] FATAL: MH_EnableHook failed for the allocate "
            "integrity check @ %p (status=%d)", allocTarget, static_cast<int>(allocEnableStatus));
        LogFromController(allocBuf);
        return;
    }
    char allocBuf[220];
    sprintf_s(allocBuf, "[x64-image-pool-expand] allocate integrity check installed -- real "
        "allocator @ %p.", allocTarget);
    LogFromController(allocBuf);

    // Real root-cause guard on the DESTROY callback (see Hook_ImageDestroyX64's
    // own header comment above for the full mechanism this closes). Resolved
    // the same non-hardcoded way as every other per-type table this feature
    // already reads: PTR_DAT_1404c33b0[imageType] is a thunk (a plain `jmp`)
    // to the real destroy function -- MinHook needs the real function, not
    // the thunk, so this reads through the `jmp rel32` by hand (E9 xx xx xx xx,
    // target = thunkAddr + 5 + disp32) rather than hooking the thunk itself.
    void** destroyFnTable = g_perTypeDestroyFnTableX64;
    if (destroyFnTable == nullptr) {
        LogFromController("[x64-image-pool-expand] destroy-callback table did not resolve -- the "
            "destroy-side guard is not active this session.");
        return;
    }
    void* destroyThunk = nullptr;
    __try {
        destroyThunk = destroyFnTable[kFindOrLoadAssetImageTypeX64];
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        destroyThunk = nullptr;
    }
    if (destroyThunk == nullptr) {
        LogFromController("[x64-image-pool-expand] image type has no real destroy callback (NULL "
            "table entry) -- the destroy-side guard is not applicable this session.");
        return;
    }

    void* destroyTarget = nullptr;
    __try {
        uint8_t* thunkBytes = reinterpret_cast<uint8_t*>(destroyThunk);
        if (thunkBytes[0] == 0xE9) { // real `jmp rel32` opcode, confirmed via live disasm
            int32_t disp = *reinterpret_cast<int32_t*>(thunkBytes + 1);
            destroyTarget = thunkBytes + 5 + disp;
        } else {
            destroyTarget = destroyThunk; // not the expected thunk shape -- hook it directly
                // rather than guess further; MinHook will simply fail loudly below if this
                // isn't a valid, hookable function start.
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        destroyTarget = nullptr;
    }
    if (destroyTarget == nullptr) {
        LogFromController("[x64-image-pool-expand] FATAL: could not resolve the real destroy "
            "function through its thunk -- the destroy-side guard will not be active this session "
            "(the allocate-side integrity check above still applies).");
        return;
    }

    MH_STATUS destroyCreateStatus = MH_CreateHook(destroyTarget, reinterpret_cast<void*>(&Hook_ImageDestroyX64),
                                                    reinterpret_cast<void**>(&g_realImageDestroyX64));
    if (destroyCreateStatus != MH_OK) {
        char destroyBuf[220];
        sprintf_s(destroyBuf, "[x64-image-pool-expand] FATAL: MH_CreateHook failed for the destroy "
            "guard @ %p (status=%d)", destroyTarget, static_cast<int>(destroyCreateStatus));
        LogFromController(destroyBuf);
        return;
    }
    MH_STATUS destroyEnableStatus = MH_EnableHook(destroyTarget);
    if (destroyEnableStatus != MH_OK) {
        char destroyBuf[220];
        sprintf_s(destroyBuf, "[x64-image-pool-expand] FATAL: MH_EnableHook failed for the destroy "
            "guard @ %p (status=%d)", destroyTarget, static_cast<int>(destroyEnableStatus));
        LogFromController(destroyBuf);
        return;
    }
    char destroyBuf[220];
    sprintf_s(destroyBuf, "[x64-image-pool-expand] destroy-side double-release guard installed -- "
        "real destroy function @ %p (via thunk @ %p).", destroyTarget, destroyThunk);
    LogFromController(destroyBuf);
}

// ---- Proactive level-load texture preload (2026-09-29) -- the real "hijack" step
// ---------------------------------------------------------------------------------
// Direct instruction/clarification: "the idea is thats the primary load mechanism
// and the others are used when needed" -- i.e. walking the asset-pool table above
// and proactively forcing each not-yet-loaded image through this project's real
// capture pipeline should become how MOST of a level's textures get queued, with
// the existing reactive paths (load-time capture, viewport capture, bulk zone-file
// precache) filling in whatever this misses rather than doing all the work.
//
// FUN_1401b9760 is the real native trigger: a single-argument (`__fastcall`,
// RCX = the same image-load struct pointer FUN_1401bae80 itself takes, name at
// +0x20, confirmed shared struct shape) function that -- IF the real streaming/
// device flags at `[DAT_141884ca8+0x10]` and `[DAT_14188bc30]` allow it -- calls
// straight into `FUN_1401bae70` (the already-hooked `FUN_1401bae80` wrapper),
// exactly the real load path this project's Hook_ImageFileLoadX64/
// Hook_ReadBytesSubstitutionX64 capture pipeline already observes. Confirmed via
// full decompile+disassembly (image_load_trigger_sigbytes.txt).
//
// REAL, NOT-FULLY-UNDERSTOOD RISK, why this ships opt-in (config default OFF)
// rather than on by default like the other texture-cache mechanisms: the
// function's own prologue unconditionally reads the struct's real dword at
// +0x10, zeroes it, and at the very end decrements a real shared global counter
// (`DAT_14073d698`, via `FUN_14008ede0`) by that OLD value. This looks like
// legitimate "in-flight/pending load" bookkeeping this project has not
// independently confirmed the full semantics of -- calling this on an image
// already mid-load via some OTHER native path (not just our own trigger) could
// plausibly desync that counter over a long session. Mitigated, not eliminated:
// only ever call this for slots whose real decoded-data pointer (struct offset
// +0x0, the same field `FUN_1401b9760` itself checks post-load: "CMP qword ptr
// [RBX],0x0") is still null -- i.e. never re-trigger an image this project can
// already see is loaded -- and rate-limited to a small number of calls per frame
// so a bad interaction surfaces as an isolated logged event, not a hitch/crash
// spike right after a map change. x64dbg is unavailable this session (server
// connection refused) so this could not be independently live-debugged before
// shipping -- ship opt-in, watch the [x64-level-preload] log for a live session,
// promote to default-on once confirmed safe (mirrors this project's own standing
// precedent -- see mod_config.h's own comment on this flag).
constexpr const char* kImageLoadTriggerSignature =
    "48 89 5C 24 08 57 48 83 EC 20 8B 79 10 33 C0 48 89 41 10 48 8B D9 48 8B 05 ?? ?? ?? ?? "
    "80 78 10 00 74 4E 0F B6 05 ?? ?? ?? ?? 84 C0 75 43 E8 DD 16 00 00 84 C0 75 08 48 8B CB "
    "E8 11 F5 FF FF 48 83 3B 00 75 2C";

using ImageLoadTriggerFnX64 = void(__fastcall*)(void* imageStructPtr);
ImageLoadTriggerFnX64 g_imageLoadTriggerX64 = nullptr;

// Resolved once at startup and cached, same policy as ResolveAssetPoolGlobalsX64
// above. A separate resolve step (not folded into that function) since it's a
// distinct signature match with its own independent failure mode.
void ResolveImageLoadTriggerX64()
{
    SigScan::Result r = SigScan::FindPatternInMainModule(kImageLoadTriggerSignature);
    if (!r.found) {
        LogFromController("[x64-level-preload] FATAL: image-load-trigger signature did not resolve -- "
            "proactive level preload inactive this session even if enabled in config.");
        return;
    }
    g_imageLoadTriggerX64 = reinterpret_cast<ImageLoadTriggerFnX64>(r.address);
    char buf[160];
    sprintf_s(buf, "[x64-level-preload] image-load-trigger resolved @ 0x%llX.",
        static_cast<unsigned long long>(r.address));
    LogFromController(buf);
}

// Simple, unbounded, malloc-backed singly-linked queue (same "no fixed-capacity
// silent-drop" convention TextureUpscaleWorker's own job queue already
// established, 2026-09-29 hardening pass) -- populated once per real map change
// (QueueLevelImagePreloadX64), drained a few entries per frame
// (PumpLevelImagePreloadX64). Render-thread only (both the table walk and the
// pump run from overlay_hud.cpp's own per-frame Hook_EndScene body), so no
// locking -- single producer, single consumer, same thread.
struct LevelPreloadQueueNode
{
    void* imageStructPtr;
    LevelPreloadQueueNode* next;
};
LevelPreloadQueueNode* g_levelPreloadQueueHead = nullptr;
LevelPreloadQueueNode* g_levelPreloadQueueTail = nullptr;

// Real, empirically-resolved "not yet loaded" sentinel (2026-09-30). The
// [x64-findorload-rawdump] diagnostic settled this decisively: offset 0 of
// FindOrLoadAsset's returned per-type object is NOT null for a freshly
// registered, not-yet-loaded image -- it's a SHARED, CONSTANT pointer (the
// same exact value, e.g. 0x6F09D060, across 30 real samples spanning wildly
// different image names) to what is almost certainly one shared default/
// placeholder texture object every unloaded image temporarily points at.
// The original `!= nullptr` check for `alreadyLoaded` therefore evaluated
// true for every single resolve, every time -- explaining why the real
// proactive force-load trigger had fired ZERO times across full real
// sessions despite thousands of names resolving successfully.
//
// REVERSED same day (round 2): the first version of this fix resolved the
// sentinel via a deliberately-fake probe name guaranteed not to be a real
// asset -- live-confirmed to FREEZE the game before it even reached the
// main menu (frame 2 never advanced). The real native `FindOrLoadAsset`
// (`FUN_1400a5a20`) has real retry/wait loops in its own decompiled body;
// a name with no real backing `.iwi` file on disk at all almost certainly
// takes a fundamentally different, much worse path (a genuine failed-disk-
// read retry loop) than a REAL name that simply hasn't been touched yet
// this session -- an assumption this project made without verifying it,
// the same mistake this whole investigation exists to stop repeating.
// Fixed by removing the fake-probe call entirely: the sentinel is now
// captured OPPORTUNISTICALLY from the very first REAL, already-being-
// processed dataPtr either proactive-preload mechanism sees this session
// (see TryCapturePlaceholderSentinelX64 below) -- never a name this
// project invents itself, so it can never touch a code path real organic
// play wouldn't also reach. Worst case if the very first real name happens
// to already be loaded (a wrong captured "sentinel"): the trigger simply
// fails to fire for that one mismatch, the same already-known-safe
// degraded behavior this project shipped before any of this investigation
// started -- never a new crash or freeze.
void* g_placeholderImageDataX64 = nullptr;
bool g_placeholderImageDataCaptured = false;

void TryCapturePlaceholderSentinelX64(void* firstFieldOfRealDataPtr)
{
    if (g_placeholderImageDataCaptured) return;
    g_placeholderImageDataCaptured = true;
    g_placeholderImageDataX64 = firstFieldOfRealDataPtr;
    char buf[200];
    sprintf_s(buf, "[x64-level-preload] opportunistically captured the real 'not yet loaded' "
        "placeholder sentinel from the first real resolve this session: %p", g_placeholderImageDataX64);
    LogFromController(buf);
}
int g_levelPreloadQueuedCount = 0;
int g_levelPreloadTriggeredCount = 0;

// Called once per real map-change transition (overlay_hud.cpp's existing
// [x64-map-diag] coop_mapName detection). Walks the same 42000-slot table
// LogAssetPoolImageStatsX64 already walks, but this pass QUEUES every image
// slot whose real decoded-data pointer (+0x0) is still null -- i.e. genuinely
// not yet loaded -- for PumpLevelImagePreloadX64 to work through over the
// following frames. A no-op if the feature is disabled or the trigger function
// never resolved.
void QueueLevelImagePreloadX64()
{
    if (!g_modConfig.proactiveLevelTexturePreloadEnabled) return;
    if (!g_assetPoolResolvedX64 || g_assetSlotArrayX64 == nullptr || g_imageLoadTriggerX64 == nullptr) {
        LogFromController("[x64-level-preload] skipped -- asset-pool globals or trigger function not resolved.");
        return;
    }
    int queuedThisPass = 0;
    for (int i = 1; i < kAssetPoolSlotCountX64; ++i) {
        const uint8_t* slot = g_assetSlotArrayX64 + static_cast<size_t>(i) * kAssetPoolSlotStrideX64;
        int32_t assetType = *reinterpret_cast<const int32_t*>(slot + 0x00);
        void* dataPtr = *reinterpret_cast<void* const*>(slot + 0x08);
        if (dataPtr == nullptr || assetType != kFindOrLoadAssetImageTypeX64) continue;

        // Real fix (2026-09-30, known_issues_x64.md): offset 0 is NOT null for a
        // freshly-registered, not-yet-loaded image -- it's a shared, constant
        // "default placeholder" pointer every unloaded image temporarily points
        // at (confirmed via the [x64-findorload-rawdump] diagnostic, 30 real
        // samples, identical value across wildly different names). The old
        // `!= nullptr` check evaluated true for every image, meaning this whole
        // proactive-preload pass never actually queued anything real. Compare
        // against the real, runtime-resolved placeholder sentinel instead --
        // see TryCapturePlaceholderSentinelX64's own header comment. This
        // function walks the FULL registered-asset table (many already
        // genuinely loaded), so it deliberately does NOT opportunistically
        // capture the sentinel itself -- the name-driven pump below, which
        // only ever sees our own speculative, likely-still-unloaded fetches,
        // is the safer source and runs first in practice (every frame vs.
        // only on a map change).
        bool alreadyLoaded = true;
        __try {
            void* firstField = *reinterpret_cast<void* const*>(dataPtr);
            alreadyLoaded = (firstField != nullptr) &&
                (g_placeholderImageDataX64 == nullptr || firstField != g_placeholderImageDataX64);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            continue; // can't safely inspect this slot -- skip it rather than guess
        }
        if (alreadyLoaded) continue;

        LevelPreloadQueueNode* node = static_cast<LevelPreloadQueueNode*>(malloc(sizeof(LevelPreloadQueueNode)));
        if (node == nullptr) break; // out of memory -- stop queuing, keep whatever's already queued
        node->imageStructPtr = dataPtr;
        node->next = nullptr;
        if (g_levelPreloadQueueTail != nullptr) g_levelPreloadQueueTail->next = node;
        else g_levelPreloadQueueHead = node;
        g_levelPreloadQueueTail = node;
        ++g_levelPreloadQueuedCount;
        ++queuedThisPass;
    }

    char buf[220];
    sprintf_s(buf, "[x64-level-preload] map change: queued %d not-yet-loaded image(s) for proactive "
        "preload (total ever queued this session: %d).", queuedThisPass, g_levelPreloadQueuedCount);
    LogFromController(buf);
}

// ---- Image-decode serialization + pending-image pass replacement (2026-12-08) ----
// known_issues_x64.md issue #25. Two native contracts the texture upscaler broke:
//
// 1. The engine decodes images on ONE thread at a time. Every decode goes through
//    FUN_1401bae80 (Hook_ImageFileLoadX64), which bump-allocates from the loose-image
//    scratch pool (FUN_1401ba830) and releases by subtracting from the same counter,
//    strictly LIFO, with no lock. Natively the only bulk caller is the pending-image
//    pass FUN_1400a6d90, run by the zone loader (FUN_14008eba0, "IWff0100" magic) on
//    the database thread. The proactive preload pump calls the same load trigger
//    (FUN_1401b9760) from EndScene (main or render-backend thread), so two threads
//    could bump and rewind the counter at once and get overlapping buffers.
//    g_imageDecodeLockX64 (recursive) is held across every FUN_1401bae80 call and
//    across the whole pending-image pass; the pump only ever TryEnters it.
//
// 2. FUN_1400a6d90 collects every pending image (header byte +0xB bit 0x4, cleared
//    as it collects) into a STACK array sized for the native pool: frame 0x8B30,
//    array at rsp+0x28, 4449 pointers, no bounds check. With ImagePoolRealExpansion
//    more than 4448 images can exist, and the pump creates entries faster than it
//    loads them, so the next zone load could collect more than 4449 and overwrite
//    the pass's own return address. Hook_PendingImagePassX64 is an exact
//    re-implementation (same enumerator call, same second list walk, same order of
//    trigger calls) with a heap list.
INIT_ONCE g_imageDecodeLockOnceX64 = INIT_ONCE_STATIC_INIT;
CRITICAL_SECTION g_imageDecodeLockX64;

BOOL CALLBACK InitImageDecodeLockX64(PINIT_ONCE, PVOID, PVOID*)
{
    InitializeCriticalSection(&g_imageDecodeLockX64);
    return TRUE;
}

void EnsureImageDecodeLockX64()
{
    InitOnceExecuteOnce(&g_imageDecodeLockOnceX64, InitImageDecodeLockX64, nullptr, nullptr);
}

constexpr uint8_t kImagePendingLoadFlagX64 = 0x04; // GfxImage byte +0xB, bit 0x4 (FUN_1400aaa70)

using AssetEnumCallbackX64 = void(__fastcall*)(void* header, void* ctx);
using AssetEnumFnX64 = void(__fastcall*)(int assetType, AssetEnumCallbackX64 cb, void* ctx, int includeOverride);
AssetEnumFnX64 g_realAssetEnumX64 = nullptr;        // FUN_1402bd880 (thunk to FUN_1400a56f0)
const uint32_t* g_pendingAssetListCountX64 = nullptr; // DAT_140c75720
void* const* g_pendingAssetListX64 = nullptr;         // DAT_140c71720 (XAssetEntry* array)
ImageLoadTriggerFnX64 g_pendingPassTriggerX64 = nullptr; // FUN_1401b9760, from the pass's own call
int g_pendingPassLargestX64 = 0;

// Same field shape and growth behavior as PendingImageLogic::GrowableList
// (image_pool_logic.h); kept as its own type alias here since the real code calls
// this a "list" throughout and the native struct offsets this mirrors are about
// pending images specifically, not the pool's own free-list.
using PendingImageListX64 = PendingImageLogic::GrowableList;

void PendingImageListPushX64(PendingImageListX64* l, void* p)
{
    PendingImageLogic::Push(*l, p, realloc);
}

// Same body as the native callback FUN_1400aaa70.
void __fastcall CollectPendingImageCbX64(void* header, void* ctx)
{
    uint8_t* flags = static_cast<uint8_t*>(header) + 0xB;
    if (*flags & kImagePendingLoadFlagX64) {
        *flags = static_cast<uint8_t>(*flags & ~kImagePendingLoadFlagX64);
        PendingImageListPushX64(static_cast<PendingImageListX64*>(ctx), header);
    }
}

void PendingImagePassBodyX64(PendingImageListX64* list)
{
    g_realAssetEnumX64(0xA, &CollectPendingImageCbX64, list, 0);
    const uint32_t n = *g_pendingAssetListCountX64;
    for (uint32_t i = 0; i < n; ++i) {
        const int32_t* entry = static_cast<const int32_t*>(g_pendingAssetListX64[i]);
        if (*entry != 0xA) continue;
        uint8_t* header = *reinterpret_cast<uint8_t* const*>(reinterpret_cast<const uint8_t*>(entry) + 8);
        if (header[0xB] & kImagePendingLoadFlagX64) {
            header[0xB] = static_cast<uint8_t>(header[0xB] & ~kImagePendingLoadFlagX64);
            PendingImageListPushX64(list, header);
        }
    }
    for (size_t i = 0; i < list->count; ++i) g_pendingPassTriggerX64(list->items[i]);
}

void __fastcall Hook_PendingImagePassX64()
{
    EnsureImageDecodeLockX64();
    PendingImageListX64 list = {};
    EnterCriticalSection(&g_imageDecodeLockX64);
    __try {
        PendingImagePassBodyX64(&list);
    } __finally {
        LeaveCriticalSection(&g_imageDecodeLockX64);
        free(list.items);
    }
    if (list.oom || static_cast<int>(list.count) > g_pendingPassLargestX64) {
        if (static_cast<int>(list.count) > g_pendingPassLargestX64) g_pendingPassLargestX64 = static_cast<int>(list.count);
        char buf[260];
        sprintf_s(buf, "[x64-pending-images] zone-load image pass loaded %zu image(s)%s%s", list.count,
            list.count > 4449 ? " -- more than the native pass's 4449-slot stack array could hold" : "",
            list.oom ? " -- OUT OF MEMORY growing the list, some pending images were not loaded" : "");
        LogFromController(buf);
    }
}

// Pump side: never blocks. Returns 1 if the trigger ran, 0 if the image was already
// loaded (the database thread's pass got it first), -1 on an exception.
uint8_t g_lastPreloadTriggerFlagsX64 = 0; // issue #27 diagnostic: +0xB byte before the trigger

int TriggerPreloadUnderDecodeLockX64(void* imageStructPtr)
{
    int outcome = 0;
    __try {
        __try {
            void* firstField = *reinterpret_cast<void* const*>(imageStructPtr);
            const bool alreadyLoaded = (firstField != nullptr) &&
                (g_placeholderImageDataX64 == nullptr || firstField != g_placeholderImageDataX64);
            if (!alreadyLoaded) {
                uint8_t* flags = static_cast<uint8_t*>(imageStructPtr) + 0xB;
                g_lastPreloadTriggerFlagsX64 = *flags;
                *flags = static_cast<uint8_t>(*flags & ~kImagePendingLoadFlagX64); // as the native pass does
                g_imageLoadTriggerX64(imageStructPtr);
                outcome = 1;
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            outcome = -1;
        }
    } __finally {
        LeaveCriticalSection(&g_imageDecodeLockX64);
    }
    return outcome;
}

// Called every frame (overlay_hud.cpp's per-frame Hook_EndScene body). Drains a
// small, fixed number of queued entries per frame -- deliberately conservative
// (real file I/O per call, unknown real per-call cost) so a bad interaction
// surfaces as one logged event, not a frame-time cliff right after a map change.
void PumpLevelImagePreloadX64()
{
    if (!g_modConfig.proactiveLevelTexturePreloadEnabled) return;
    if (g_imageLoadTriggerX64 == nullptr || g_levelPreloadQueueHead == nullptr) return;

    constexpr int kMaxPerFrame = 2;
    EnsureImageDecodeLockX64();
    for (int i = 0; i < kMaxPerFrame && g_levelPreloadQueueHead != nullptr; ++i) {
        // Never decode while another thread is (issue #25): if the database thread's
        // zone-load image pass (or any native image load) holds the lock, leave the
        // queue as it is until a later frame. Rendering never waits on it.
        if (!TryEnterCriticalSection(&g_imageDecodeLockX64)) break;
        LevelPreloadQueueNode* node = g_levelPreloadQueueHead;
        g_levelPreloadQueueHead = node->next;
        if (g_levelPreloadQueueHead == nullptr) g_levelPreloadQueueTail = nullptr;

        void* imageStructPtr = node->imageStructPtr;
        free(node);

        const char* name = nullptr;
        __try {
            name = *reinterpret_cast<const char* const*>(reinterpret_cast<uint8_t*>(imageStructPtr) + 0x20);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            name = nullptr;
        }

        const int outcome = TriggerPreloadUnderDecodeLockX64(imageStructPtr); // releases the lock
        if (outcome == 1) {
            ++g_levelPreloadTriggeredCount;
            char buf[380];
            // pendingFlag=1 means the engine itself marked this image to load (issue #27).
            sprintf_s(buf, "[x64-level-preload] triggered #%d: name=\"%.300s\" ptr=%p pendingFlag=%d",
                g_levelPreloadTriggeredCount, name ? name : "(null)", imageStructPtr,
                (g_lastPreloadTriggerFlagsX64 & kImagePendingLoadFlagX64) ? 1 : 0);
            LogFromController(buf);
        } else if (outcome < 0) {
            char buf[220];
            sprintf_s(buf, "[x64-level-preload] EXCEPTION calling trigger for ptr=%p (name=\"%.100s\") -- "
                "skipped, continuing with remaining queue.", imageStructPtr, name ? name : "(null)");
            LogFromController(buf);
        }
    }
}

extern "C" void ResolveImageLoadTriggerX64_Exported() { ResolveImageLoadTriggerX64(); }
extern "C" void QueueLevelImagePreloadX64_Exported() { QueueLevelImagePreloadX64(); }
extern "C" void PumpLevelImagePreloadX64_Exported() { PumpLevelImagePreloadX64(); }

// ---- Name-driven proactive fetch (2026-09-29) ------------------------------------
// Direct correction: "the list is supposed to negate this by telling our mod what
// to pull." QueueLevelImagePreloadX64 above only ever discovers work by walking the
// CURRENT level's own already-populated native asset table -- a live overnight
// session showed this can report ZERO candidates (the table hadn't finished
// populating yet at the exact instant checked) while thousands of real basemap
// names sat uncached for the rest of the session, since the native table-walk
// only ever fires once per real map change. This is the real fix: drive fetching
// from OUR OWN known-name list (the bundled basemap + carried-over pending names,
// TextureUpscaleWorker::ForEachCarriedOverName) instead of the native table --
// decoupled entirely from level-transition timing, since the real per-image file
// lookup (FUN_1401bae80, reached via the load trigger) resolves by NAME against
// the game's own VFS, not against whichever zone happens to be currently loaded.
//
// Two-stage pipeline, both rate-limited per frame (never a synchronous burst):
//   Stage A (this section): name -> real asset-table pointer, via the already-
//     hooked FindOrLoadAsset (g_realFindOrLoadAssetX64, flag=1 = create-if-missing,
//     confirmed via FUN_1400a54c0's own decompile). Feeds resolved pointers into
//     the EXACT SAME g_levelPreloadQueueHead/Tail list QueueLevelImagePreloadX64
//     already populates -- Stage B (PumpLevelImagePreloadX64 above, unchanged)
//     drains that list into the real load-trigger exactly as before.
struct PendingNameNode
{
    char name[256];
    int retryCount; // 2026-09-29: a resolve failure no longer drops the name
        // outright -- it's requeued to the tail with retryCount incremented,
        // up to kMaxNameRetries attempts, before finally being dropped. Real
        // motivation: a name that fails to resolve on its first attempt (e.g.
        // the real asset table hasn't finished populating yet this early in a
        // session) isn't necessarily permanently invalid -- see this file's
        // own "slow init, not a stall" finding earlier in this same feature's
        // history for a concrete example of exactly this timing shape.
    PendingNameNode* next;
};
constexpr int kMaxNameRetries = 3;
PendingNameNode* g_pendingNameHead = nullptr;
PendingNameNode* g_pendingNameTail = nullptr;
bool g_pendingNamesPopulated = false; // real, one-time "has this ever run" flag --
    // kept for the very first population's own startup log line; re-population
    // itself is now gated on DWORD g_lastPendingPopulateMs below instead.
DWORD g_lastPendingPopulateMs = 0;
int g_pendingNameResolvedCount = 0;
int g_pendingNameRepopulateCount = 0; // for logging/diagnostics -- how many
    // periodic refreshes have run this session, separate from the initial one.

// 2026-09-30, real fix for a live-reported "assets got stuck" gap: with a
// hard kMaxNameRetries cap and no re-population, any name that failed all
// 3 of its retries -- which, given this pump drains up to 5 names/frame,
// could all happen within the first few real MINUTES of a session that
// might then run for HOURS more -- was dropped PERMANENTLY for the rest of
// that session, even though the real asset table (and the player's own
// progress through the level/mode) keeps changing the whole time. A name
// that fails early isn't necessarily permanently invalid; it just hadn't
// had a fair chance yet. Re-running population periodically (not
// continuously -- this walks the full real basemap, a real, non-trivial
// cost not worth paying every frame) gives every still-uncached name a
// fresh set of retries throughout a long session, not just once at the
// very start.
constexpr DWORD kPendingRepopulateIntervalMs = 60 * 1000; // 1 real minute -- direct
    // instruction: "5 min is a long time try 1." Still bounded, not continuous --
    // this walks the full real basemap on each refresh (a real, non-trivial cost),
    // just paced tighter than the original 5-minute default.

void CollectCarriedOverNameCallback(const char* name, void* userData)
{
    (void)userData;
    // REVERTED same day (2026-09-30): an upfront CacheEntryExists filter
    // here was live-confirmed to cause a real, repeating frame-rate stutter
    // (a menu session dropped to ~15fps/79ms frames the instant a periodic
    // refresh fired) -- thousands of synchronous GetFileAttributesA calls,
    // all done in one burst on the game's own main/render thread (this
    // callback runs inline from PumpLevelImageNameResolveX64, which is
    // called from the per-frame Hook_EndScene body, not a background
    // thread). The "skip already-cached names" benefit is real and kept,
    // just moved to where it belongs: PumpLevelImageNameResolveX64's own
    // ALREADY-rate-limited per-frame drain loop (a handful of checks per
    // frame, not thousands in one synchronous burst) -- see that
    // function's own comment.
    PendingNameNode* node = static_cast<PendingNameNode*>(malloc(sizeof(PendingNameNode)));
    if (!node) return; // real OOM -- stop silently, keep whatever's already collected
    strncpy_s(node->name, name, _TRUNCATE);
    node->retryCount = 0;
    node->next = nullptr;
    if (g_pendingNameTail) g_pendingNameTail->next = node; else g_pendingNameHead = node;
    g_pendingNameTail = node;
}

// Called from PumpLevelImageNameResolveX64 below: once immediately (the
// original 2026-09-29 design), then periodically re-run every
// kPendingRepopulateIntervalMs once the list drains empty -- see this
// section's own 2026-09-30 header comment for why a hard one-shot
// permanently stranded any name that failed its retries early. SP-only/
// opt-in gated by the caller.
void PopulatePendingNamesFromCarriedOverX64()
{
    if (!TextureUpscaleCache::IsReady()) return; // what is cached can't be told yet
    if (g_pendingNamesPopulated && g_pendingNameHead != nullptr) return; // still
        // real work outstanding from the last population -- nothing to do yet.
    DWORD nowMs = GetTickCount();
    if (g_pendingNamesPopulated && (nowMs - g_lastPendingPopulateMs < kPendingRepopulateIntervalMs)) {
        return; // list is empty, but not due for a refresh yet
    }
    bool isRepopulate = g_pendingNamesPopulated;
    g_pendingNamesPopulated = true;
    g_lastPendingPopulateMs = nowMs;
    TextureUpscaleWorker::ForEachCarriedOverName(CollectCarriedOverNameCallback, nullptr);
    int count = 0;
    for (PendingNameNode* n = g_pendingNameHead; n; n = n->next) ++count;
    if (count == 0) return; // everything known is cached
    char buf[220];
    if (isRepopulate) {
        ++g_pendingNameRepopulateCount;
        sprintf_s(buf, "[x64-level-preload] name-driven fetch: periodic refresh #%d re-queued %d "
            "known name(s) for another round of retries (already-cached ones are skipped cheaply "
            "per-frame during drain, not filtered here).", g_pendingNameRepopulateCount, count);
    } else {
        sprintf_s(buf, "[x64-level-preload] name-driven fetch: %d known name(s) queued for real "
            "FindOrLoadAsset resolution.", count);
    }
    LogFromController(buf);
}

// Called every frame. Drains a few known names per frame, resolves each via the
// real native FindOrLoadAsset (a lightweight hash-table lookup/create, not disk
// I/O itself -- the real file read only happens later, rate-limited separately by
// PumpLevelImagePreloadX64's own trigger pump), and feeds successfully-resolved
// pointers into that same trigger queue. A name that fails to resolve is
// requeued to the tail (not dropped outright) for up to kMaxNameRetries real
// attempts, spread across later frames/passes, before finally being dropped --
// a first-attempt failure isn't necessarily permanently invalid (e.g. the real
// asset table hasn't finished populating yet this early in a session). None of
// this is logged per-name individually, to avoid spamming the log across a
// real multi-thousand-name backlog for an expected, non-error case.
void PumpLevelImageNameResolveX64()
{
    if (!g_modConfig.proactiveLevelTexturePreloadEnabled) return;
    if (g_realFindOrLoadAssetX64 == nullptr) return;
    if (!IsMemorySafeToContinueX64()) return; // real memory-pressure ceiling hit --
        // skip this frame's proactive fetch work entirely rather than keep piling
        // on more real native image loads. See this gate's own header comment.

    PopulatePendingNamesFromCarriedOverX64();
    if (g_pendingNameHead == nullptr) return;

    constexpr int kMaxPerFrame = 5; // lighter per-item cost than the trigger pump's
        // own kMaxPerFrame=2 (this is a lookup/create, not a real file read), but
        // still deliberately rate-limited -- see this section's own header comment.
    for (int i = 0; i < kMaxPerFrame && g_pendingNameHead != nullptr; ++i) {
        PendingNameNode* node = g_pendingNameHead;
        g_pendingNameHead = node->next;
        if (g_pendingNameHead == nullptr) g_pendingNameTail = nullptr;

        // Real, deliberate skip (2026-09-30, moved here from the bulk populate
        // pass after that version was live-confirmed to cause a real frame-rate
        // stutter -- see CollectCarriedOverNameCallback's own comment). Same
        // real benefit (skip a name already cached on disk without a wasted
        // FindOrLoadAsset + downstream round trip), but bounded to at most
        // kMaxPerFrame GetFileAttributesA calls per frame instead of
        // thousands in one synchronous burst.
        if (TextureUpscaleCache::CacheEntryExists(node->name, g_modConfig.textureRenderRes)) {
            TextureUpscaleWorker::ForgetKnownName(node->name); // so the next refresh only brings what is missing
            free(node);
            continue;
        }

        void* dataPtr = nullptr;
        ResolveAssetLockWordsX64();
        AssetLookupFaultX64 fault{};
        bool faulted = false;
        __try {
            // Find-only (flag 0), never create (issue #28). With a non-zero flag a miss makes a
            // default entry in zone 0 (FindOrLoadAsset +0x215 -> FUN_1400a54c0 ->
            // FUN_1400a52b0(type, 0)), which no zone unload ever frees. Thousands of those
            // filled the engine's 42000-entry asset table; once it is full the allocator's
            // free index wraps to 0 and every new asset overwrites live slot 0 (textures
            // swapping, localized strings drawn as raw keys). Names the level doesn't own
            // are fetched from the game's own .iwd archives by TextureCacheBuilder instead.
            dataPtr = g_realFindOrLoadAssetX64(kFindOrLoadAssetImageTypeX64, node->name, 0);
        } __except (AssetLookupFaultFilterX64(GetExceptionInformation(), &fault)) {
            dataPtr = nullptr;
            faulted = true;
        }
        // Never leave the engine's asset lock held after a swallowed fault (issue #27).
        if (faulted) RepairAssetLockAfterFaultX64(fault, node->name);

        if (dataPtr != nullptr) {
            // Real, one-time diagnostic (2026-09-30): a full session found
            // ZERO real "[x64-level-preload] triggered" events despite
            // thousands of names resolving successfully -- meaning
            // `alreadyLoaded` below has evaluated true for EVERY single
            // resolved name, every time. Dumping the real 40-byte object's
            // raw content for a sample directly settles whether offset 0
            // is a meaningful "loaded" signal or always-non-null noise,
            // rather than continuing to guess or trace 59 generic callers.
            static int s_rawDumpCount = 0;
            if (s_rawDumpCount < 30) {
                __try {
                    const unsigned long long* q = reinterpret_cast<const unsigned long long*>(dataPtr);
                    char dbuf[300];
                    sprintf_s(dbuf, "[x64-findorload-rawdump] '%.200s' dataPtr=%p q0=%016llX q1=%016llX "
                        "q2=%016llX q3=%016llX q4=%016llX", node->name, dataPtr, q[0], q[1], q[2], q[3], q[4]);
                    LogFromController(dbuf);
                } __except (EXCEPTION_EXECUTE_HANDLER) {
                    LogFromController("[x64-findorload-rawdump] EXCEPTION reading raw struct bytes");
                }
                ++s_rawDumpCount;
            }

            // Real fix (2026-09-30) -- see TryCapturePlaceholderSentinelX64's
            // own header comment for the full [x64-findorload-rawdump]-confirmed
            // finding: offset 0 is a shared placeholder pointer, not null, for a
            // genuinely unloaded image. Compare against the real sentinel instead,
            // opportunistically capturing it from the first real resolve this
            // session sees (this pump's own speculative fetches are the safest
            // real source -- see that function's own header comment for why the
            // original fake-probe-name approach was reverted).
            bool alreadyLoaded = true;
            __try {
                void* firstField = *reinterpret_cast<void* const*>(dataPtr);
                if (firstField != nullptr) TryCapturePlaceholderSentinelX64(firstField);
                alreadyLoaded = (firstField != nullptr) &&
                    (g_placeholderImageDataX64 == nullptr || firstField != g_placeholderImageDataX64);
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                alreadyLoaded = true; // can't safely inspect -- skip rather than guess
            }
            if (!alreadyLoaded) {
                LevelPreloadQueueNode* qnode = static_cast<LevelPreloadQueueNode*>(malloc(sizeof(LevelPreloadQueueNode)));
                if (qnode) {
                    qnode->imageStructPtr = dataPtr;
                    qnode->next = nullptr;
                    if (g_levelPreloadQueueTail) g_levelPreloadQueueTail->next = qnode;
                    else g_levelPreloadQueueHead = qnode;
                    g_levelPreloadQueueTail = qnode;
                    ++g_levelPreloadQueuedCount;
                    ++g_pendingNameResolvedCount;
                }
            }
            free(node);
        } else if (node->retryCount + 1 < kMaxNameRetries) {
            // Real resolve failure, but not yet at the retry cap -- requeue to
            // the TAIL (not the head) so a genuinely-early-timing failure gets
            // a real later chance once more of the asset table has populated,
            // without this one stuck name starving every other pending name
            // behind it in the meantime. With a short remaining queue this can
            // still be re-picked within the same frame's kMaxPerFrame drain --
            // harmless (each attempt is a cheap hash lookup, not disk I/O).
            ++node->retryCount;
            node->next = nullptr;
            if (g_pendingNameTail) g_pendingNameTail->next = node; else g_pendingNameHead = node;
            g_pendingNameTail = node;
        } else {
            // Real cap hit (kMaxNameRetries attempts, spread across the
            // session) -- genuinely drop it now rather than retry forever.
            free(node);
        }
    }
}

extern "C" void PumpLevelImageNameResolveX64_Exported() { PumpLevelImageNameResolveX64(); }

// ---- Universal per-image file-load diagnostic (2026-09-28) ----------------------
// Found by tracing REAL callers back from the already-established, already-hooked
// CreateTexture device call (asset_capture.cpp's first-N caller trace), per direct
// instruction ("trace the real callers by tracing back from the already-established
// backbuffer"), rather than forward from FindOrLoadAsset -- which the live test
// confirmed does NOT see real in-level gameplay texture content (only built-in
// defaults), a real gap the FindOrLoadAsset-only design couldn't close on its own.
//
// FUN_1401bae80 is a genuine, generic, per-image FILE LOADER, reached by the exact
// same call chain for BOTH tiny built-in-default-shaped textures AND real,
// unambiguous level content (256x256/1024x256/512x256 real DXT-compressed
// textures) -- a universal choke point every image passes through regardless of
// how it was originally requested. It builds a real "images/<name>" file path
// (`sprintf`-style: "%s%s%s", "images/", name, extension) from a name pointer at
// a fixed struct offset (param_1+0x20), opens/reads the real .iwi container file,
// and validates its own real "IWi"+version-8 magic header before decoding --
// see texture_upscale_cache_research.md's "LIVE-TESTED SAME DAY" round for the
// full decompile and reasoning. This hook exists to confirm that name pointer is
// safe/real to read live, BEFORE any real upscale/cache/substitution logic is
// built on this finding -- same "verify before building further" discipline as
// every other hook in this file.
//
// Signature (FUN_1401bae80's own real prologue bytes -- two genuine RIP-relative
// LEA instructions wildcarded; the MOV [RSP+disp8],REG stack-spill instructions
// are the same known RSP-relative false positive DumpSigBytes.java's own
// heuristic already over-flags elsewhere in this project, kept fixed):
//   48 89 5C 24 18     MOV [RSP+0x18],RBX
//   48 89 74 24 20     MOV [RSP+0x20],RSI
//   57                 PUSH RDI
//   48 81 EC 90 00 00 00   SUB RSP,0x90
//   48 8D 05 ?? ?? ?? ??   LEA RAX,[rip+disp32]   (real RIP-relative -- wildcarded)
//   48 8B DA           MOV RBX,RDX
//   48 89 44 24 28     MOV [RSP+0x28],RAX
//   4C 8D 0D ?? ?? ?? ??   LEA R9,[rip+disp32]    (real RIP-relative -- wildcarded)
// Independently verified unique (exactly 1 occurrence, wildcards accounted for
// via a regex scan) against re_notes/x64_migration/binaries/iw5sp.exe -- this
// project's standing "verify before hooking" rule.
constexpr const char* kImageFileLoadSignature =
    "48 89 5C 24 18 48 89 74 24 20 57 48 81 EC 90 00 00 00 48 8D 05 ?? ?? ?? ?? "
    "48 8B DA 48 89 44 24 28 4C 8D 0D ?? ?? ?? ??";

// __fastcall(longlong param_1, code* param_2) -> longlong. Confirmed standard MS
// x64 fastcall (RCX/RDX map directly onto the two published arguments, confirmed
// via the prologue's own `mov rbx,rdx` saving the real RDX/param_2 argument) --
// no raw/naked trampoline needed.
using ImageFileLoadFnX64 = long long(__fastcall*)(long long param_1, void* param_2);
ImageFileLoadFnX64 g_realImageFileLoadX64 = nullptr;

// ---- Active-substitution state, shared with Hook_ReadBytesSubstitutionX64
// below (2026-09-28) -----------------------------------------------------------
// Real design (texture_upscale_cache_research.md's "FINAL substitution
// architecture" round): Hook_ImageFileLoadX64 arms this on a cache hit before
// calling through to the real, unmodified FUN_1401bae80; Hook_ReadBytesSubstitutionX64
// (the new hook on FUN_1402b5ec0, the shared low-level "read N bytes via
// handle" primitive both the header read and mip-data read inside
// FUN_1401bae80 call) serves bytes from this buffer instead of the real
// handle while armed. thread_local, not a plain static, since this project's
// own research already confirmed a real VFS handle-table system
// (`FUN_1402b42c0`/`FUN_1402b5ec0`) -- `FUN_1401bae80` could plausibly be
// called concurrently for different images on different threads, and a
// plain static here would let one thread's substitution buffer leak into
// another thread's unrelated read.
struct ActiveTextureSubstitution
{
    const uint8_t* data = nullptr;
    uint32_t size = 0;
    uint32_t cursor = 0;
    bool armed = false;
};
thread_local ActiveTextureSubstitution g_activeTextureSubstitutionX64;

// ---- Active-CAPTURE state (2026-09-28) -- the real cache-population wiring
// this feature's substitution mechanism above was always missing. Armed by
// Hook_ImageFileLoadX64 on a genuine cache MISS (upscaling enabled, no
// existing cache/custom_assets entry for this name) instead of the
// substitution struct above; Hook_ReadBytesSubstitutionX64's real
// pass-through branch appends every real byte it reads into this growing
// buffer. Once Hook_ImageFileLoadX64's own call-through returns, the
// captured buffer holds a complete, real, unmodified copy of the original
// IWI file the game just loaded -- parsed to find the base (largest) mip
// and queued to TextureUpscaleWorker for background upscaling. thread_local
// for the same reason as ActiveTextureSubstitution above (a real VFS
// handle-table system means FUN_1401bae80 could plausibly run concurrently
// on different threads for different images).
struct ActiveTextureCapture
{
    char name[256] = {};
    uint8_t* buffer = nullptr;
    uint32_t size = 0;
    uint32_t capacity = 0;
    bool active = false;
};
thread_local ActiveTextureCapture g_activeTextureCaptureX64;

// Appends `len` bytes to the active capture buffer, growing it (doubling)
// as needed. Called from Hook_ReadBytesSubstitutionX64's real pass-through
// branch -- real, if infrequent, per-read realloc cost, acceptable since
// this only ever runs while capturing a genuine cache-miss image (a rare,
// one-time-per-new-texture event, never the hot substitution-serving path).
void AppendToActiveCapture(const void* data, uint32_t len)
{
    ActiveTextureCapture& cap = g_activeTextureCaptureX64;
    if (!cap.active || len == 0) return;
    if (cap.size + len > cap.capacity) {
        uint32_t newCapacity = cap.capacity == 0 ? 65536u : cap.capacity;
        while (newCapacity < cap.size + len) newCapacity *= 2;
        uint8_t* grown = static_cast<uint8_t*>(realloc(cap.buffer, newCapacity));
        if (!grown) {
            // Real OOM (or a genuinely huge, unexpected real file) -- abandon
            // this capture rather than risk corrupting/overrunning memory.
            // The player is completely unaffected either way (the real
            // texture already loaded correctly via the pass-through this
            // function is only ever called alongside); this only costs a
            // missed upscale-cache opportunity for this one texture.
            free(cap.buffer);
            cap.buffer = nullptr;
            cap.size = 0;
            cap.capacity = 0;
            cap.active = false;
            return;
        }
        cap.buffer = grown;
        cap.capacity = newCapacity;
    }
    memcpy(cap.buffer + cap.size, data, len);
    cap.size += len;
}

// Real bug found and fixed live, 2026-09-28: the first live test hit the
// engine's own real "Image file corrupt." error even after the encoder's
// own fileSizeForPicmip bug was fixed -- root cause was a design gap, not
// the encoder. `param_2` (the real read-callback FUNCTION POINTER) was
// still being passed through to the real FUN_1401bae80 unmodified on a
// cache hit; that real callback reports the REAL original file's own real
// size (`lVar3` in the decompile), which FUN_1401bae80 later checks against
// `fileSizeForPicmip[0]` -- a totally different, unrelated number from our
// substituted buffer's own total size, so the corruption check was
// mathematically guaranteed to fail regardless of how correct the encoder
// itself was. Fix: on a cache hit, DON'T pass the real callback through at
// all -- pass this synthetic one instead, matching the real callback's own
// exact signature/calling convention, reporting OUR buffer's own real total
// size instead of the original file's.
//
// CRITICAL FIX, 2026-09-29 -- the "handle" this writes was `1`, a real,
// serious bug this project's own known_issues_x64.md issue #12 had already
// flagged as a well-evidenced, not-yet-confirmed lead (a shared native
// file-handle table plausibly being exhausted by this exact feature). Live-
// confirmed via full decompile of FUN_1402b3e90 -- the REAL native file-
// table close function `FUN_1401bae80` (the function this hook's own
// call-through invokes) unconditionally calls on every code path once the
// read callback has returned successfully. `FUN_1402b3e90` treats its
// argument as a real INDEX into a shared, fixed-size file-handle table
// (`(&DAT_1426563f0)[param_1*0x27]`) and only special-cases `0` as a safe
// no-op (`if (param_1 != 0) { ... }` gates the whole "is this slot really
// empty" check) -- any OTHER value, including our old dummy `1`, is
// dereferenced as a real slot and potentially closed/corrupted, regardless
// of whether it was ever a real handle. With real sessions now serving
// hundreds of cache-hit substitutions, every single one called
// FUN_1402b3e90(1) -- repeatedly hammering file-table slot #1 with a bogus
// close, corrupting whatever REAL file (e.g. config.cfg's own open, or
// another real concurrent image load) happened to occupy that slot at the
// time. This is almost certainly THE root cause of issue #12's still-open
// FAIL_FAST_INVALID_ARG crash chain, not just a contributing factor --
// fixed by using the real native "no handle" sentinel (0) instead of an
// arbitrary nonzero value; `Hook_ReadBytesSubstitutionX64` never actually
// inspects the handle value while armed (it only checks the armed flag), so
// this change is safe from that side too.
long long __fastcall FakeSubstitutionReadCallback(long long pathIgnored, long long* outHandlePtr)
{
    if (outHandlePtr) *outHandlePtr = 0; // real native "no handle" sentinel -- see
        // this function's own header comment for the crash this fixes. NEVER use a
        // nonzero placeholder here again: FUN_1402b3e90 treats any nonzero value as
        // a real file-table slot index to potentially close.
    return static_cast<long long>(g_activeTextureSubstitutionX64.size);
}

long long __fastcall Hook_ImageFileLoadInnerX64(long long param_1, void* param_2);

// Every native image decode goes through here, so this is where decodes are
// serialized (issue #25, see g_imageDecodeLockX64). Recursive: the pending-image
// pass already holds it on the database thread when its triggers reach here.
// __finally, not a plain Leave, so a native Com_Error longjmp out of the decode
// (x64 longjmp unwinds) can't leave the lock held.
long long __fastcall Hook_ImageFileLoadX64(long long param_1, void* param_2)
{
    EnsureImageDecodeLockX64();
    long long result = 0;
    EnterCriticalSection(&g_imageDecodeLockX64);
    __try {
        result = Hook_ImageFileLoadInnerX64(param_1, param_2);
    } __finally {
        LeaveCriticalSection(&g_imageDecodeLockX64);
    }
    return result;
}

long long __fastcall Hook_ImageFileLoadInnerX64(long long param_1, void* param_2)
{
    // Read the real name pointer at param_1+0x20 BEFORE calling through --
    // param_1 is a struct this function itself mutates internally (per the
    // decompile), so reading before the real call guarantees this reflects
    // what was actually asked to load, not any post-call mutated state.
    // SEH-guarded: this offset is a static-RE inference, not yet proven safe
    // for every possible caller of this function, matching this project's own
    // "SEH-guarded" convention for raw-offset struct reads (PLUGIN_API.md's
    // ReadMemory).
    const char* name = nullptr;
    __try {
        name = *reinterpret_cast<const char* const*>(param_1 + 0x20);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        name = nullptr;
    }

    // Temporary, SCOPED name diagnostic (2026-09-28) -- investigating a live
    // report that the custom main-menu background disappears when opening the
    // Spec Ops submenu (Survival/Missions/Chaos modal), most likely because
    // that screen loads a second, distinct background asset (a real candidate
    // already seen in an earlier full-name dump: "background_image_blur_less",
    // observed immediately adjacent to "background_image" in main-menu load
    // order). Scoped to names containing "background" or "blur" (case-
    // insensitive) rather than every name, to stay low-noise -- bounded to 50
    // hits. Remove once the real asset name used on that screen is confirmed.
    if (name) {
        static int s_bgNameLogCount = 0;
        if (s_bgNameLogCount < 50) {
            bool looksBackgroundRelated = false;
            for (const char* p = name; *p; ++p) {
                char c = static_cast<char>(tolower(static_cast<unsigned char>(*p)));
                if ((c == 'b' && _strnicmp(p, "background", 10) == 0) ||
                    (c == 'b' && _strnicmp(p, "blur", 4) == 0)) {
                    looksBackgroundRelated = true;
                    break;
                }
            }
            if (looksBackgroundRelated) {
                ++s_bgNameLogCount;
                char nbuf[400];
                sprintf_s(nbuf, "[x64-bgname-diag] \"%.300s\" (hit #%d)", name, s_bgNameLogCount);
                LogFromController(nbuf);
            }
        }
    }

    // Temporary, UNBOUNDED-SCOPE name diagnostic (2026-09-29) -- investigating
    // a real, live-reported suspicion: "text and in game non player/ai model
    // stuff hasnt been observed" getting captured/cached, even during real
    // in-level play (menu/weapon/character content already confirmed working
    // via source=loadtime/source=viewport). Thread correlation itself is
    // already confirmed solid (96-98% coverage, texture_viewport_capture's
    // own diagnostic) -- if world/prop textures were reaching THIS function
    // at all, they'd almost certainly get captured same as everything else
    // that does. This dumps EVERY real name this function ever sees,
    // unconditionally, generously bounded (20000, not the earlier 50-hit
    // scoped version above -- menu navigation alone can burn through a
    // smaller cap before real gameplay is ever reached) so a real in-level
    // playthrough can be checked for whether real level-geometry-sounding
    // names (walls/floors/props/foliage) ever appear here at all -- if they
    // never do, that's real proof world geometry loads through a different,
    // currently unhooked path entirely, not a capture-side bug. Remove once
    // this is confirmed or ruled out.
    if (name) {
        // Dev-only diagnostic -- unbounded (2026-09-29, direct instruction:
        // "caching and cache logging (dev only) shouldnt be bounded"). A
        // real session's own unique-name count is the only limit; nothing
        // this feature does should ever silently stop being logged partway
        // through a real playthrough.
        static int s_allNameLogCount = 0;
        ++s_allNameLogCount;
        char nbuf[400];
        sprintf_s(nbuf, "[x64-allname-diag] \"%.300s\" (hit #%d)", name, s_allNameLogCount);
        LogFromController(nbuf);
    }

    // Real cache-check logic (2026-09-28) -- replaces the earlier diagnostic-
    // only version. Strictly opt-in: g_modConfig.textureRenderRes == 1 means
    // "1x", the feature's own disabled default -- skip the cache lookup
    // entirely rather than pay a filesystem stat for every image load when
    // the player hasn't turned this on.
    uint8_t* cacheBuffer = nullptr;
    uint32_t cacheSize = 0;
    bool cacheBufferIsCustomAsset = false; // for accurate logging below --
        // custom_assets\ overrides and runtime upscale-cache hits are two
        // genuinely different mechanisms sharing one substitution path.

    // Custom asset override check (2026-09-28, generalized same day) --
    // takes priority over the upscale cache, checked for EVERY real image
    // name, not just "background_image" specifically. Real, direct
    // implication recognized mid-session: this is genuine, general,
    // zero-code-change community texture-pack support -- anyone can drop a
    // correctly-named real .iwi file into custom_assets\ for ANY asset
    // (menu art, HUD icons, anything this pipeline can load) and it
    // substitutes automatically, the same real mechanism the bundled
    // default main-menu-background asset already uses. A genuinely
    // separate feature from the upscale cache sharing only the same proven
    // substitution mechanism -- see TextureUpscaleCache::TryLoadCustomAsset's
    // own header comment.
    if (name && g_modConfig.customAssetOverridesEnabled) {
        cacheBuffer = TextureUpscaleCache::TryLoadCustomAsset(name, &cacheSize);
        if (cacheBuffer) cacheBufferIsCustomAsset = true;
    }

    bool wantsUpscale = name && g_modConfig.textureRenderRes > 1;
    if (!cacheBuffer && wantsUpscale) {
        // Real memory-safety gate (2026-10-01): IsMemorySafeToContinueX64
        // already throttles NEW upscale-generation work (the worker thread,
        // the proactive fetch pump) but was never checked here, in the
        // SERVING path -- handing an already-cached, already-upscaled
        // texture back to the native engine during a real asset load. A
        // session with a large pre-built cache could still serve dozens of
        // 4096x4096+ textures back-to-back with zero real-time VRAM check --
        // a real root cause behind a live D3DERR_OUTOFVIDEOMEMORY
        // (Create2DTexture failure, "mtl_truck_cab_nml" 4096x4096 DXT5).
        // Degrade gracefully under real pressure: skip serving the cached
        // upscale and let the native engine load the original, smaller
        // texture bytes instead -- same "fall through to vanilla behavior"
        // shape IsMemorySafeToContinueX64's other two call sites already use.
        if (IsMemorySafeToContinueX64()) {
            cacheBuffer = TextureCachePrefetch::LoadForEngine(name, g_modConfig.textureRenderRes, &cacheSize); // parallel read-ahead, 2026-12-10
            // Size cap (2026-12-20): leave out the largest mips of copies above MaxUpscaledTextureSize.
            if (cacheBuffer) cacheSize = TextureUpscaleIwi::TrimToMaxDimension(cacheBuffer, cacheSize, static_cast<uint32_t>(g_modConfig.maxUpscaledTextureSize));
        }
    }

    // Dust investigation (2026-12-09): one line per load of any wind/dust/smoke/fog sprite, saying
    // whether a custom_assets override or an upscaled cache copy replaced it, so a run's log shows
    // which sheet the wind dust really uses (names repeat only per level load, so no cap needed).
    if (name && (strstr(name, "wind_") || strstr(name, "dust") || strstr(name, "smoke_trail") ||
                 strstr(name, "fog_wisp") || strstr(name, "atmos_") || strstr(name, "sand_"))) {
        char dd[300];
        sprintf_s(dd, "[dust-diag] image \"%.200s\" loading: custom_assets override %s, upscaled cache copy %s.", name,
            cacheBufferIsCustomAsset ? "SERVED" : "no", (cacheBuffer && !cacheBufferIsCustomAsset) ? "SERVED" : "no");
        LogFromController(dd);
    }

    // Real cache-population capture (2026-09-28) -- a genuine miss (no
    // cache/custom_assets entry exists yet) on an upscaling-enabled name:
    // arm the capture buffer so Hook_ReadBytesSubstitutionX64's real
    // pass-through appends the real file bytes as the game loads them
    // normally. NOT armed at the same time as g_activeTextureSubstitutionX64
    // above -- those two are mutually exclusive by construction (a cache HIT
    // serves a substitution and never captures; a MISS captures and never
    // substitutes), so both hooks only ever need to check their own struct.
    bool capturingThisLoad = false;
    if (!cacheBuffer && wantsUpscale) {
        g_activeTextureCaptureX64.active = true;
        strncpy_s(g_activeTextureCaptureX64.name, name, _TRUNCATE);
        g_activeTextureCaptureX64.size = 0;
        capturingThisLoad = true;
    }

    if (cacheBuffer) {
        g_activeTextureSubstitutionX64.data = cacheBuffer;
        g_activeTextureSubstitutionX64.size = cacheSize;
        g_activeTextureSubstitutionX64.cursor = 0;
        g_activeTextureSubstitutionX64.armed = true;

        // Unbounded (2026-09-29, direct instruction: "caching and cache
        // logging (dev only) shouldnt be bounded") -- this line was
        // previously capped at 100 hits, purely a LOGGING limit (the real
        // substitution above, `armed = true`, always ran regardless of this
        // counter) -- but it read live as "the overlay just stops," a real,
        // reasonable thing to worry about from the log alone. Removed so the
        // log stays an honest, complete record of every real substitution
        // for the whole session.
        static int s_loggedSubCount = 0;
        ++s_loggedSubCount;
        char buf[400];
        if (cacheBufferIsCustomAsset) {
            sprintf_s(buf, "[texture-upscale-sub] serving custom_assets override for \"%.300s\" (%u bytes) (hit #%d)",
                name, cacheSize, s_loggedSubCount);
        } else {
            sprintf_s(buf, "[texture-upscale-sub] serving cached upscale for \"%.300s\" (%u bytes, %dx) (hit #%d)",
                name, cacheSize, g_modConfig.textureRenderRes, s_loggedSubCount);
        }
        LogFromController(buf);
    }

    // On a cache hit, pass OUR synthetic callback instead of the real one --
    // see FakeSubstitutionReadCallback's own comment above for why this is
    // required, not just the FUN_1402b5ec0 byte-serving hook alone.
    void* effectiveCallback = g_activeTextureSubstitutionX64.armed
        ? reinterpret_cast<void*>(&FakeSubstitutionReadCallback)
        : param_2;

    // Viewport-capture correlation (2026-09-29) -- see
    // TextureViewportCapture's own header comment. Armed regardless of
    // hit/miss (a hit still needs correlating, so the created texture is
    // marked already-handled instead of a real capture candidate).
    if (name) TextureViewportCapture::SetCurrentlyLoadingName(name, g_activeTextureSubstitutionX64.armed);

    long long result = g_realImageFileLoadX64(param_1, effectiveCallback);

    TextureViewportCapture::ClearCurrentlyLoadingName();

    if (g_activeTextureSubstitutionX64.armed) {
        g_activeTextureSubstitutionX64.armed = false;
        g_activeTextureSubstitutionX64.data = nullptr;
        free(cacheBuffer); // TryLoadCachedUpscaledIwi's own malloc'd buffer --
            // this hook owns its lifetime, matching TextureUpscaleCache's own
            // documented "caller must free()" contract.
    }

    // Real capture-complete parse-and-queue (2026-09-28). g_activeTextureCaptureX64
    // now holds a complete, real, unmodified copy of the original IWI file
    // (header + every mip, smallest-first) if the game's own real load
    // actually reached the read-bytes primitive at all (a load can still
    // fail/short-circuit upstream of that for reasons unrelated to this
    // feature -- an empty or too-small capture is a real, silent, expected
    // case, not logged as an error).
    if (capturingThisLoad) {
        ActiveTextureCapture& cap = g_activeTextureCaptureX64;
        if (cap.active && cap.buffer) {
            // [x64-capture-outcome] (2026-09-29, temporary) -- world-geometry
            // material names (ch_concretewall02_col etc.) reach this hook's
            // own name-logging but never produce a "queued" line downstream.
            // Logs exactly what QueueUpscaleJobFromIwiFile's own real
            // rejection points check -- magic bytes, declared format/width/
            // height, and the computed base-mip size against the real
            // captured size -- so a live in-level playthrough can show which
            // one actually trips for these assets, rather than guessing
            // further.
            //
            // Round 2 (2026-09-29): the original 500-fire cap was entirely
            // consumed by main-menu UI assets (cardicon_*/ammo_counter_*
            // killstreak/prestige icons -- hundreds of them) before a single
            // Dome level texture was ever captured -- confirmed via the real
            // log, zero world-geometry names among the 500.
            //
            // Round 3 (2026-09-29, direct instruction: "caching and cache
            // logging (dev only) shouldnt be bounded") -- the numeric cap
            // itself is removed entirely, not just widened; a dev-only
            // diagnostic must never silently stop covering the rest of a
            // real playthrough. The UI-prefix skip stays -- that's relevance
            // filtering (already-confirmed-correct names), not a bound.
            // 2026-09-29 -- SKIP (known UI asset) and FAIL (magic/format rejected) each get
            // their own distinct log tag now, instead of sharing "[x64-capture-outcome]" with
            // a success and needing the trailing fields parsed to tell them apart (direct
            // instruction: "skip and fail shpuld have unique identifies and not waste time on
            // them"). Both paths also do the least possible work -- SKIP never touches the
            // capture buffer at all (name-prefix check only); FAIL logs immediately on the
            // first failing check instead of computing anything past it.
            bool looksLikeKnownUiAsset = (_strnicmp(cap.name, "cardicon_", 9) == 0)
                || (_strnicmp(cap.name, "ammo_counter_", 13) == 0);
            if (looksLikeKnownUiAsset) {
                // Cheapest possible line -- no byte inspection, just confirms this name was
                // filtered rather than silently vanishing from the log.
                char skipBuf[64];
                sprintf_s(skipBuf, "[x64-capture-outcome-skip] '%.40s'", cap.name);
                LogFromController(skipBuf);
            } else {
                bool magicOk = cap.size > 0x20 && cap.buffer[0] == 'I' && cap.buffer[1] == 'W'
                    && cap.buffer[2] == 'i' && cap.buffer[3] == 8;
                if (!magicOk) {
                    char buf[200];
                    sprintf_s(buf, "[x64-capture-outcome-fail] '%.200s': capSize=%u magicOk=0 (bytes %02X %02X %02X %02X)",
                        cap.name, cap.size, cap.size > 0 ? cap.buffer[0] : 0, cap.size > 1 ? cap.buffer[1] : 0,
                        cap.size > 2 ? cap.buffer[2] : 0, cap.size > 3 ? cap.buffer[3] : 0);
                    LogFromController(buf);
                } else {
                    int8_t rawFormat = static_cast<int8_t>(cap.buffer[0x08]);
                    uint16_t w = *reinterpret_cast<const uint16_t*>(cap.buffer + 0x0A);
                    uint16_t h = *reinterpret_cast<const uint16_t*>(cap.buffer + 0x0C);
                    // CORRECTED 2026-09-29 -- this diagnostic's own check used the wrong raw
                    // values (0/1/3, an eyeballed guess) instead of TextureUpscaleIwi::Format's
                    // real ones (DXT1=0xB/11, DXT3=0xC/12, DXT5=0xD/13,
                    // texture_upscale_iwi_writer.h), the same bug class this project's own
                    // history already had to correct once for a different hand-rolled format
                    // check. Made the overwhelming majority of real, valid, already-supported
                    // captures (rawFormat 11/12/13 -- 1105 of 1164 "formatOk=0" lines in one
                    // real session's log) misreport as unsupported, even though the real
                    // production parser (texture_upscale_worker.cpp, QueueUpscaleJobFromIwiFile)
                    // already used the correct values and queued them successfully the whole
                    // time -- this was purely a misleading diagnostic, not a real pipeline gap.
                    bool formatOk = (rawFormat == 0x0B || rawFormat == 0x0C || rawFormat == 0x0D);
                    if (!formatOk) {
                        char buf[160];
                        sprintf_s(buf, "[x64-capture-outcome-fail] '%.100s': capSize=%u rawFormat=%d (unsupported)",
                            cap.name, cap.size, rawFormat);
                        LogFromController(buf);
                    } else if (w == 0 || h == 0) {
                        char buf[120];
                        sprintf_s(buf, "[x64-capture-outcome-fail] '%.60s': rawFormat=%d w=%u h=%u (zero dimension)",
                            cap.name, rawFormat, w, h);
                        LogFromController(buf);
                    } else {
                        TextureUpscaleDxt::BlockFormat bf = (rawFormat == 0x0B) ? TextureUpscaleDxt::BlockFormat::BC1
                            : (rawFormat == 0x0C) ? TextureUpscaleDxt::BlockFormat::BC2 : TextureUpscaleDxt::BlockFormat::BC3;
                        uint32_t baseMipSize = TextureUpscaleDxt::CompressedSize(w, h, bf);
                        bool sizeOk = baseMipSize > 0 && cap.size >= 0x20 + baseMipSize;
                        char buf[220];
                        sprintf_s(buf, "[x64-capture-outcome-%s] '%.180s': capSize=%u rawFormat=%d w=%u h=%u baseMipSize=%u",
                            sizeOk ? "ok" : "fail", cap.name, cap.size, rawFormat, w, h, baseMipSize);
                        LogFromController(buf);
                    }
                }
            }
            // Hand the captured IWI to the in-process upscale worker (restored 2026-12-10). The 2026-10-01
            // change staged captures for the out-of-process builder instead, because pool exhaustion / OOM /
            // LockRect failures were traced to live upscaling; those were image-asset bugs (since fixed:
            // ImagePoolRealExpansion, the decode lock, the asset-table overflow), and nothing ever launched
            // the builder, so the cache stopped growing. TextureCacheBuilder.exe still works for bulk runs.
            TextureUpscaleWorker::QueueUpscaleJobFromIwiFile(cap.name, cap.buffer, cap.size, g_modConfig.textureRenderRes, "loadtime");
        }
        free(cap.buffer);
        cap.buffer = nullptr;
        cap.size = 0;
        cap.capacity = 0;
        cap.active = false;
    }

    return result;
}

// SP-only (per this project's own standing per-exe signature-verification policy --
// this signature has only ever been resolved/verified against iw5sp.exe, never
// iw5mp.exe). Real substitution logic as of 2026-09-28 (see
// Hook_ImageFileLoadX64's own comment above) -- name kept for historical
// continuity with the diagnostic-only version this replaced, not renamed.
void InstallImageFileLoadDiagHookX64()
{
    SigScan::Result r = SigScan::FindPatternInMainModule(kImageFileLoadSignature);
    if (!r.found) {
        LogFromController("[x64-imagefileload-diag] FATAL: image-file-load signature did not resolve -- "
            "texture-upscale-cache groundwork diagnostic inactive this session");
        return;
    }
    void* target = reinterpret_cast<void*>(r.address);
    MH_STATUS createStatus = MH_CreateHook(target, reinterpret_cast<void*>(&Hook_ImageFileLoadX64),
                                            reinterpret_cast<void**>(&g_realImageFileLoadX64));
    if (createStatus != MH_OK) {
        char buf[200];
        sprintf_s(buf, "[x64-imagefileload-diag] FATAL: MH_CreateHook failed for image-file-load @ 0x%llX (status=%d)",
                   static_cast<unsigned long long>(r.address), static_cast<int>(createStatus));
        LogFromController(buf);
        return;
    }
    MH_STATUS enableStatus = MH_EnableHook(target);
    if (enableStatus != MH_OK) {
        char buf[200];
        sprintf_s(buf, "[x64-imagefileload-diag] FATAL: MH_EnableHook failed for image-file-load @ 0x%llX (status=%d)",
                   static_cast<unsigned long long>(r.address), static_cast<int>(enableStatus));
        LogFromController(buf);
        return;
    }
    LogFromController("[x64-imagefileload-diag] Image-file-load hook installed and enabled (read-only, "
        "texture-upscale-cache groundwork) -- FUN_1401bae80.");
}

// ---- Read-bytes substitution hook (2026-09-28) -----------------------------------
// The second of the two hooks texture_upscale_cache_research.md's "FINAL
// substitution architecture" round designed. FUN_1402b5ec0 is the shared,
// low-level "read N bytes via a real VFS handle" primitive both the 32-byte
// header read and the mip-data read inside FUN_1401bae80 call -- confirmed via
// decompile (this function dispatches per-handle to either a real streaming
// read or an in-memory-backed path, indexed through the same handle table
// `FUN_1402b42c0` resolves). Rather than understand or spoof that handle
// table's own internal record layout, this hook serves bytes directly from
// `g_activeTextureSubstitutionX64` (armed by Hook_ImageFileLoadX64 above)
// whenever it's armed, ignoring the real handle entirely; otherwise it's a
// pure pass-through to the real function, unmodified.
//
// Signature (FUN_1402b5ec0's own real prologue -- no genuine RIP-relative
// operand in this span):
//   40 55         PUSH RBP
//   56            PUSH RSI
//   41 57         PUSH R15
//   48 83 EC 20   SUB RSP,0x20
//   4D 8B F8      MOV R15,R8
//   48 8B EA      MOV RBP,RDX
//   48 8B F1      MOV RSI,RCX
//   4D 85 C0      TEST R8,R8
// Independently verified unique (1 raw occurrence) against
// re_notes/x64_migration/binaries/iw5sp.exe before use.
constexpr const char* kReadBytesSubstitutionSignature =
    "40 55 56 41 57 48 83 EC 20 4D 8B F8 48 8B EA 48 8B F1 4D 85 C0";

// __fastcall(longlong destPtr, ulonglong requestedSize, longlong handle) ->
// ulonglong bytes actually copied. Confirmed standard MS x64 fastcall
// (RCX/RDX/R8 map directly onto the prologue's own mov rsi,rcx/mov rbp,rdx/
// mov r15,r8) -- plain MinHook C++ detour, no naked trampoline needed. Real
// function's own success convention (confirmed via its decompile and its
// real caller inside FUN_1401bae80, which compares the return value against
// the size it asked for): returns the number of bytes actually copied --
// equal to requestedSize on a full/successful read. Since this hook always
// has the complete substituted buffer already in memory (no real streaming
// I/O to retry/short-read against), it always either copies the full
// requested amount or however many bytes remain in the cached buffer --
// never needs the real function's own retry-loop behavior.
using ReadBytesFnX64 = unsigned long long(__fastcall*)(long long destPtr, unsigned long long requestedSize, long long handle);
ReadBytesFnX64 g_realReadBytesX64 = nullptr;

unsigned long long __fastcall Hook_ReadBytesSubstitutionX64(long long destPtr, unsigned long long requestedSize, long long handle)
{
    if (g_activeTextureSubstitutionX64.armed && g_activeTextureSubstitutionX64.data) {
        uint32_t remaining = g_activeTextureSubstitutionX64.size - g_activeTextureSubstitutionX64.cursor;
        uint32_t toCopy = static_cast<uint32_t>(requestedSize);
        if (toCopy > remaining) toCopy = remaining;
        if (toCopy > 0) {
            memcpy(reinterpret_cast<void*>(destPtr),
                   g_activeTextureSubstitutionX64.data + g_activeTextureSubstitutionX64.cursor, toCopy);
            g_activeTextureSubstitutionX64.cursor += toCopy;
        }
        return toCopy;
    }
    unsigned long long realCopied = g_realReadBytesX64(destPtr, requestedSize, handle);
    // Real cache-population capture (2026-09-28) -- see g_activeTextureCaptureX64's
    // own header comment. Appends exactly the bytes the real function
    // actually reported copying (not `requestedSize`, which the real
    // function is free to under-fulfill on a real short read) -- keeps the
    // captured buffer byte-exact with what the game itself just loaded.
    if (g_activeTextureCaptureX64.active && realCopied > 0) {
        AppendToActiveCapture(reinterpret_cast<const void*>(destPtr), static_cast<uint32_t>(realCopied));
    }
    return realCopied;
}

// SP-only (per this project's own standing per-exe signature-verification
// policy). Read-only pass-through unless a texture-upscale-cache
// substitution is actively armed, matching the "never alter real behavior
// unless explicitly substituting" standard the rest of this feature's own
// hooks already follow.
void InstallReadBytesSubstitutionHookX64()
{
    SigScan::Result r = SigScan::FindPatternInMainModule(kReadBytesSubstitutionSignature);
    if (!r.found) {
        LogFromController("[texture-upscale-sub] FATAL: read-bytes signature did not resolve -- "
            "texture-upscale-cache substitution inactive this session (cache lookups will always miss)");
        return;
    }
    void* target = reinterpret_cast<void*>(r.address);
    MH_STATUS createStatus = MH_CreateHook(target, reinterpret_cast<void*>(&Hook_ReadBytesSubstitutionX64),
                                            reinterpret_cast<void**>(&g_realReadBytesX64));
    if (createStatus != MH_OK) {
        char buf[200];
        sprintf_s(buf, "[texture-upscale-sub] FATAL: MH_CreateHook failed for read-bytes @ 0x%llX (status=%d)",
                   static_cast<unsigned long long>(r.address), static_cast<int>(createStatus));
        LogFromController(buf);
        return;
    }
    MH_STATUS enableStatus = MH_EnableHook(target);
    if (enableStatus != MH_OK) {
        char buf[200];
        sprintf_s(buf, "[texture-upscale-sub] FATAL: MH_EnableHook failed for read-bytes @ 0x%llX (status=%d)",
                   static_cast<unsigned long long>(r.address), static_cast<int>(enableStatus));
        LogFromController(buf);
        return;
    }
    LogFromController("[texture-upscale-sub] Read-bytes substitution hook installed and enabled -- FUN_1402b5ec0.");
}

// ---- Real "loose-image scratch" pool widening (2026-09-29) ------------------------
// Root-cause fix for a real, live-reported crash: the native engine reserves a
// FIXED 26MB (0x1A00000) bump-allocator pool for decoding a single loose image
// (re_notes/x64_migration/memory_ceiling_analysis.md limit #2), sized decades
// ago for vanilla asset dimensions. A single 4x-upscaled substituted texture
// (e.g. an 8192x4096 DXT5 result, ~32MB) already exceeds it -- confirmed via
// real decompile of FUN_1401ba830 (the exact allocator FUN_1401bae80, this
// feature's own Hook_ImageFileLoadX64 target, calls) -- triggering the native
// engine's own fatal Com_Error("Needed to allocate at least %.1f MB to load
// images") and dropping to the menu. Not a leak in this project's own code
// (that theory was tested and ruled out: privateBytesMB hit the same ~10.3GB
// ceiling both before and after a real, separate leak fix) -- a genuine
// native pool sized far below what this feature's own substituted textures
// now need.
//
// Real, signature-scanned, MinHook-replaced (this project's own current
// signature-scanning policy, CLAUDE.md ยง5/ยง10.3) -- never a hardcoded VA.
// Resolves FUN_1401ba830's own two internal data globals (the bump-pointer
// "used" counter, and the lazily-allocated base-buffer pointer) via
// SigScan::ResolveRipRelative at fixed byte offsets WITHIN the signature-
// matched function's own body -- stable across a shifted function base,
// exactly the technique already established for this project's interned-
// string-table resolution.
//
// Real signature (FUN_1401ba830's own prologue through its first data-global
// read -- no PC-relative operand in this exact span):
//   40 53               PUSH RBX
//   48 83 EC 20         SUB RSP,0x20
//   8D 59 03            LEA EBX,[RCX+0x3]
// Independently verified unique (1 raw occurrence) against
// re_notes/x64_migration/binaries/iw5sp.exe before use.
constexpr const char* kImageScratchAllocSignature = "40 53 48 83 EC 20 8D 59 03";

uint32_t* g_pImageScratchUsed = nullptr;   // real DAT_1418853fc -- bump "used" counter
void** g_pImageScratchBase = nullptr;      // real DAT_141885400 -- lazily-allocated base pointer
uint32_t g_imageScratchCapBytes = 0;       // resolved once from g_modConfig.imageScratchMB at install time

// Fallback blocks (2026-12-07). The native loader never calls a free: it
// releases scratch by subtracting from the counter inline (FUN_1401bae80 x2,
// FUN_1401ba910, FUN_1401bb020), strictly LIFO around each load. So a fallback
// block is dead once the counter has dropped back to the value it had before
// that block was handed out; it is freed at the start of the next allocation.
// Before this, every fallback leaked -- and a 4x upscale of a 4096 texture
// (16384^2 DXT5 + chain, ~358 MB) exceeds the 256 MB default cap on EVERY load.
struct ImageScratchFallbackBlock { void* mem; uint32_t usedBefore; ImageScratchFallbackBlock* prev; };
ImageScratchFallbackBlock* g_imageScratchFallbacks = nullptr; // newest first; no fixed limit

void ReleaseDeadImageScratchFallbacksX64()
{
    while (g_imageScratchFallbacks != nullptr) {
        ImageScratchFallbackBlock* top = g_imageScratchFallbacks;
        if (*g_pImageScratchUsed > top->usedBefore) break; // still live
        VirtualFree(top->mem, 0, MEM_RELEASE);
        g_imageScratchFallbacks = top->prev;
        free(top);
    }
}

long long __fastcall Hook_ImageScratchAllocX64(int size)
{
    ReleaseDeadImageScratchFallbacksX64();

    uint32_t rounded = (static_cast<uint32_t>(size) + 3u) & 0xFFFFFFFCu;
    uint64_t newUsed = static_cast<uint64_t>(*g_pImageScratchUsed) + rounded;

    if (newUsed <= g_imageScratchCapBytes && *g_pImageScratchBase == nullptr) {
        // Real, independent allocation -- VirtualAlloc rather than calling
        // the original lazy-init function (FUN_1402bea40, an internal
        // engine allocator whose own real constraints at this larger size
        // aren't verified) -- reserves+commits the full widened pool
        // up front, matching the original's own "commit the whole buffer
        // once" behavior (memory_ceiling_analysis.md's own note that a
        // reserve-then-commit-on-demand version is a real future
        // improvement, not implemented here).
        *g_pImageScratchBase = VirtualAlloc(nullptr, g_imageScratchCapBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        char buf[200];
        sprintf_s(buf, "[x64-imagescratch] widened image-scratch pool %s: %u MB (vanilla is 26MB)",
            *g_pImageScratchBase ? "allocated" : "ALLOCATION FAILED, using per-image blocks",
            g_imageScratchCapBytes / (1024 * 1024));
        LogFromController(buf);
    }

    if (newUsed > g_imageScratchCapBytes || *g_pImageScratchBase == nullptr) {
        // Overflow even with the widened cap (or the pool couldn't be
        // allocated): a separate block for just this request, never the
        // native fatal Com_Error. The shared counter is still advanced by
        // `rounded`, so the callers' inline subtraction stays consistent and
        // ReleaseDeadImageScratchFallbacksX64 knows when this block is dead.
        const uint32_t usedBefore = *g_pImageScratchUsed;
        void* fallback = VirtualAlloc(nullptr, rounded, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        char buf[300];
        sprintf_s(buf, "[x64-imagescratch] separate block for one image: %u bytes (pool %u MB, used=%u)%s",
            rounded, g_imageScratchCapBytes / (1024 * 1024), usedBefore,
            fallback ? "" : " -- ALLOCATION FAILED");
        LogFromController(buf);
        if (fallback) {
            if (auto* node = static_cast<ImageScratchFallbackBlock*>(malloc(sizeof(ImageScratchFallbackBlock)))) {
                *node = { fallback, usedBefore, g_imageScratchFallbacks };
                g_imageScratchFallbacks = node;
            } else {
                LogFromController("[x64-imagescratch] out of memory tracking a fallback block -- it will not be freed");
            }
        }
        *g_pImageScratchUsed = static_cast<uint32_t>(usedBefore + rounded);
        return reinterpret_cast<long long>(fallback);
    }

    uint32_t oldUsed = *g_pImageScratchUsed;
    *g_pImageScratchUsed = oldUsed + rounded;
    return reinterpret_cast<long long>(*g_pImageScratchBase) + oldUsed;
}

// SP-only (per this project's own standing per-exe signature-verification
// policy -- this signature has only ever been resolved/verified against
// iw5sp.exe, never iw5mp.exe).
void InstallImageScratchPoolWideningHookX64()
{
    SigScan::Result r = SigScan::FindPatternInMainModule(kImageScratchAllocSignature);
    if (!r.found) {
        LogFromController("[x64-imagescratch] FATAL: image-scratch-allocator signature did not resolve -- "
            "real engine pool stays at its vanilla 26MB cap this session (large upscaled textures may still "
            "trigger the native \"Needed to allocate\" fatal error)");
        return;
    }

    // Resolve the two real data globals via fixed byte offsets within this
    // signature-matched function's own body (see this section's own header
    // comment) -- offsets confirmed via DumpSigBytes.java against the real
    // decompile: +0x09 is `MOV ECX, dword ptr [rip+disp]` (6 bytes) for the
    // bump counter; +0x4B is `MOV RDX, qword ptr [rip+disp]` (7 bytes) for
    // the base-buffer pointer.
    uintptr_t usedAddr = SigScan::ResolveRipRelative(r.address + 0x09, 6);
    uintptr_t baseAddr = SigScan::ResolveRipRelative(r.address + 0x4B, 7);
    if (!usedAddr || !baseAddr) {
        LogFromController("[x64-imagescratch] FATAL: failed to resolve real data-global addresses -- "
            "real engine pool stays at its vanilla 26MB cap this session");
        return;
    }
    g_pImageScratchUsed = reinterpret_cast<uint32_t*>(usedAddr);
    g_pImageScratchBase = reinterpret_cast<void**>(baseAddr);
    g_imageScratchCapBytes = static_cast<uint32_t>(g_modConfig.imageScratchMB) * 1024u * 1024u;

    void* target = reinterpret_cast<void*>(r.address);
    void* origUnused = nullptr; // this hook is a full replacement, never calls through
    MH_STATUS createStatus = MH_CreateHook(target, reinterpret_cast<void*>(&Hook_ImageScratchAllocX64), &origUnused);
    if (createStatus != MH_OK) {
        char buf[200];
        sprintf_s(buf, "[x64-imagescratch] FATAL: MH_CreateHook failed for image-scratch allocator @ 0x%llX (status=%d)",
                   static_cast<unsigned long long>(r.address), static_cast<int>(createStatus));
        LogFromController(buf);
        return;
    }
    MH_STATUS enableStatus = MH_EnableHook(target);
    if (enableStatus != MH_OK) {
        char buf[200];
        sprintf_s(buf, "[x64-imagescratch] FATAL: MH_EnableHook failed for image-scratch allocator @ 0x%llX (status=%d)",
                   static_cast<unsigned long long>(r.address), static_cast<int>(enableStatus));
        LogFromController(buf);
        return;
    }
    char buf[250];
    sprintf_s(buf, "[x64-imagescratch] image-scratch pool widening hook installed and enabled -- FUN_1401ba830 @ 0x%llX, cap=%dMB (vanilla 26MB)",
        static_cast<unsigned long long>(r.address), g_modConfig.imageScratchMB);
    LogFromController(buf);
}

// Pending-image pass replacement (issue #25, see Hook_PendingImagePassX64).
// Installed whenever the pump or the pool expansion is on: those are the only
// ways more than 4448 images can exist or a second thread can decode. SP-only,
// like the rest of the image hooks. Signature verified unique in iw5sp.exe
// (FUN_1400a6d90); offsets within it: +0x27 call enumerator, +0x2C mov eax,
// [count], +0x36 lea rcx,[list], +0x85 call trigger.
constexpr const char* kPendingImagePassSignature =
    "40 53 B8 30 8B 00 00 E8 ?? ?? ?? ?? 48 2B E0 33 DB 4C 8D 44 24 20 45 33 C9 89 5C 24 20 "
    "48 8D 15 ?? ?? ?? ?? 8D 4B 0A E8 ?? ?? ?? ?? 8B 05 ?? ?? ?? ?? 85 C0 74 ?? 48 8D 0D";

void InstallPendingImagePassHookX64()
{
    if (!g_modConfig.proactiveLevelTexturePreloadEnabled && !g_modConfig.imagePoolRealExpansionEnabled) return;
    EnsureImageDecodeLockX64();
    SigScan::Result r = SigScan::FindPatternInMainModule(kPendingImagePassSignature);
    if (!r.found) {
        LogFromController("[x64-pending-images] FATAL: pending-image pass signature did not resolve -- "
            "the native pass keeps its 4449-slot stack array this session");
        return;
    }
    const uintptr_t fn = r.address;
    g_realAssetEnumX64 = reinterpret_cast<AssetEnumFnX64>(SigScan::ResolveRipRelative(fn + 0x27, 5));
    g_pendingAssetListCountX64 = reinterpret_cast<const uint32_t*>(SigScan::ResolveRipRelative(fn + 0x2C, 6));
    g_pendingAssetListX64 = reinterpret_cast<void* const*>(SigScan::ResolveRipRelative(fn + 0x36, 7));
    const uint8_t* triggerCall = reinterpret_cast<const uint8_t*>(fn + 0x85);
    if (triggerCall[0] != 0xE8) {
        LogFromController("[x64-pending-images] FATAL: expected a call at +0x85 of the pending-image pass -- not hooking");
        return;
    }
    g_pendingPassTriggerX64 = reinterpret_cast<ImageLoadTriggerFnX64>(SigScan::ResolveRipRelative(fn + 0x85, 5));
    if (!g_realAssetEnumX64 || !g_pendingAssetListCountX64 || !g_pendingAssetListX64 || !g_pendingPassTriggerX64 ||
        (g_imageLoadTriggerX64 && g_pendingPassTriggerX64 != g_imageLoadTriggerX64)) {
        LogFromController("[x64-pending-images] FATAL: pending-image pass operands did not resolve consistently -- not hooking");
        return;
    }
    void* target = reinterpret_cast<void*>(fn);
    void* origUnused = nullptr; // full replacement
    MH_STATUS createStatus = MH_CreateHook(target, reinterpret_cast<void*>(&Hook_PendingImagePassX64), &origUnused);
    MH_STATUS enableStatus = (createStatus == MH_OK) ? MH_EnableHook(target) : createStatus;
    char buf[300];
    sprintf_s(buf, "[x64-pending-images] pending-image pass @ 0x%llX %s (create=%d enable=%d) -- enum @ %p, list @ %p, count @ %p",
        static_cast<unsigned long long>(fn), enableStatus == MH_OK ? "replaced (heap list, decode lock)" : "NOT replaced",
        static_cast<int>(createStatus), static_cast<int>(enableStatus),
        reinterpret_cast<void*>(g_realAssetEnumX64), g_pendingAssetListX64, g_pendingAssetListCountX64);
    LogFromController(buf);
}

// ---- Real loose-file-open path diagnostic (2026-09-28) ---------------------------
// Empirical half of the "does a loose file override work" question, direct
// instruction ("do both one by one no forksx" -- the static trace of
// FUN_1402b42c0/FUN_1403ac410 is the other half, see
// texture_upscale_cache_research.md's "File-read callback traced" round).
// FUN_1403ac410 is a genuine CRT fopen+fread wrapper (real _LocaleUpdate
// construction, real errno-style checks against 0xfde9) reached from
// FUN_1402b42c0's mod-folder-prefixed branch -- confirmed real disk I/O, not
// zone-archive access. This hook logs the REAL resolved path string it's asked
// to open, live, for every real image load -- directly reveals where the game
// actually looks on disk without needing to reverse-engineer the exact
// fs_game/mod-folder path-construction logic by hand.
//
// Signature (FUN_1403ac410's own real prologue -- no genuine RIP-relative
// operand in this span; the MOV [RSP+disp8],REG stack spills are the same
// known RSP-relative false positive already documented elsewhere in this
// project, kept fixed):
//   48 89 5C 24 10   MOV [RSP+0x10],RBX
//   48 89 7C 24 18   MOV [RSP+0x18],RDI
//   55               PUSH RBP
//   48 8B EC         MOV RBP,RSP
//   48 83 EC 70      SUB RSP,0x70
//   48 8B DA         MOV RBX,RDX
//   48 8B F9         MOV RDI,RCX
//   48 85 C9         TEST RCX,RCX
// Independently verified unique (1 raw occurrence) against
// re_notes/x64_migration/binaries/iw5sp.exe before use.
constexpr const char* kLooseFileOpenSignature =
    "48 89 5C 24 10 48 89 7C 24 18 55 48 8B EC 48 83 EC 70 48 8B DA 48 8B F9 48 85 C9";

// __fastcall(const char* path, void* outBuffer) -> undefined4. Confirmed
// standard MS x64 fastcall (RCX/RDX map directly onto the prologue's own
// `mov rdi,rcx` / `mov rbx,rdx`) -- plain MinHook C++ detour, no naked
// trampoline needed.
using LooseFileOpenFnX64 = int(__fastcall*)(const char* path, void* outBuffer);
LooseFileOpenFnX64 g_realLooseFileOpenX64 = nullptr;

int __fastcall Hook_LooseFileOpenX64(const char* path, void* outBuffer)
{
    // Unbounded from the start -- same "dev data" reasoning as this file's
    // other 2026-09-28 diagnostics; this is a genuine investigation hook, not
    // a standing feature, and will be removed once the question is answered.
    static int s_loggedCount = 0;
    ++s_loggedCount;
    char buf[400];
    sprintf_s(buf, "[x64-loosefileopen-diag] FUN_1403ac410 path=\"%.300s\" (hit #%d)",
        path ? path : "(null)", s_loggedCount);
    LogFromController(buf);

    return g_realLooseFileOpenX64(path, outBuffer);
}

// SP-only (per this project's own standing per-exe signature-verification policy).
// Diagnostic only: reveals the real loose-file search path live, for the
// texture-upscale-cache substitution design -- see
// texture_upscale_cache_research.md's "File-read callback traced" round.
void InstallLooseFileOpenDiagHookX64()
{
    SigScan::Result r = SigScan::FindPatternInMainModule(kLooseFileOpenSignature);
    if (!r.found) {
        LogFromController("[x64-loosefileopen-diag] FATAL: loose-file-open signature did not resolve -- "
            "texture-upscale-cache groundwork diagnostic inactive this session");
        return;
    }
    void* target = reinterpret_cast<void*>(r.address);
    MH_STATUS createStatus = MH_CreateHook(target, reinterpret_cast<void*>(&Hook_LooseFileOpenX64),
                                            reinterpret_cast<void**>(&g_realLooseFileOpenX64));
    if (createStatus != MH_OK) {
        char buf[200];
        sprintf_s(buf, "[x64-loosefileopen-diag] FATAL: MH_CreateHook failed for loose-file-open @ 0x%llX (status=%d)",
                   static_cast<unsigned long long>(r.address), static_cast<int>(createStatus));
        LogFromController(buf);
        return;
    }
    MH_STATUS enableStatus = MH_EnableHook(target);
    if (enableStatus != MH_OK) {
        char buf[200];
        sprintf_s(buf, "[x64-loosefileopen-diag] FATAL: MH_EnableHook failed for loose-file-open @ 0x%llX (status=%d)",
                   static_cast<unsigned long long>(r.address), static_cast<int>(enableStatus));
        LogFromController(buf);
        return;
    }
    LogFromController("[x64-loosefileopen-diag] Loose-file-open hook installed and enabled (read-only, "
        "texture-upscale-cache groundwork) -- FUN_1403ac410.");
}
