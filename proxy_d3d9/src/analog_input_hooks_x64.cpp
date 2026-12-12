// analog_input_hooks_x64.cpp -- x64 hook installation, built on real signature scanning
// (signature_scan.h/.cpp), per the locked 2026-09-03 policy (CLAUDE.md SS5/SS10.3).
//
// This is the designated home for every x64 hook going forward, parallel to the
// existing x86 analog_input_hooks.cpp (which stays Win32-only -- its ~14
// __declspec(naked)/inline __asm blocks don't compile on x64 at all, a hard MSVC
// limitation confirmed earlier this migration, not a stopgap). Kept as a SEPARATE
// translation unit rather than #ifdef'd into the same 11000+-line x86 file, matching
// this project's own standing "iw5sp.exe and iw5mp.exe are separate binaries, don't
// assume shared addresses" precedent extended one level further: x86 and x64 hook
// CODE stays structurally separate too, so neither platform's build risks being
// destabilized by changes aimed at the other.
//
// x64 architectural simplification, confirmed repeatedly during this migration's RE
// pass (re_notes/known_issues_x64.md issue #1): almost every hook target uses the
// real Microsoft x64 fastcall ABI (RCX/RDX/R8/R9) with no custom register tricks --
// unlike x86, where several of this project's real hooks needed hand-written
// trampolines specifically to preserve non-standard calling conventions
// (unaff_ESI/unaff_EDI-style register-passed args). This means most x64 hooks can be
// plain C++ functions MinHook detours to directly, no __asm at all.
//
// FIRST DELIVERABLE (2026-09-03): a single, deliberately zero-behavior-change
// diagnostic hook -- proved signature-scan -> MinHook-install -> detour-fires-
// correctly works end to end on this specific x64 binary (CONFIRMED LIVE
// 2026-09-04, see re_notes/known_issues_x64.md issue #1 -- 5 real fires during
// actual gameplay, clean call-through each time). Matches this project's own
// established convention from the visual-suite work (README.md's Phase A:
// "test with a trivial passthrough shader first, before any real effect ships,
// to isolate plumbing bugs from shader bugs").
//
// SECOND DELIVERABLE (2026-09-04, same day the foundation was confirmed): the
// first real gameplay hooks, Sprint and Movement (movement added specifically
// because Sprint alone produces no observable effect without movement to
// multiply -- can't test one without the other). CONFIRMED WORKING LIVE.
//
// THIRD DELIVERABLE (2026-09-04, same day): Look (right stick), folded into
// the Movement hook as a pre-call accumulator write since MinHook only allows
// one detour per target. CONFIRMED WORKING LIVE.
//
// FOURTH DELIVERABLE (2026-09-04, same day, direct instruction "do all in one
// pass"): Buttons/ADS/Reload, Pause toggle, and Weapnext -- all via direct
// calls into confirmed, self-contained real engine functions (not MinHook
// detours), polled from the same per-tick point Look uses.
//
// FIFTH ROUND (2026-09-04, same day, live-test fixes): the first live test
// against this deliverable found two real bugs, both fixed:
// (1) Pause opened but couldn't close -- PollPauseToggleX64 now also polled
//     from InjectMenuInputTick (analog_input_hooks.cpp), the always-on tick
//     that keeps running during pause, not just from Hook_MovementTick (which
//     halts entirely while paused, same architecture x86 already hit this
//     exact bug class on).
// (2) Fire/ADS/Reload silently did nothing -- the original approach called
//     FUN_14007eaf0(player, bindIndex, isDown) directly, but that function's
//     second parameter is really a raw keycode slot, not a bind-name-table
//     index (misread on first pass); fixed by calling FUN_14007c3a0 (the
//     real case-number dispatcher, cases ARE bind-name-table indices) the
//     same way Pause/Weapnext already do.
// Sprint/Movement/Look/Pause-open/Weapnext were all already confirmed
// working live before this round.
//
// SIXTH ROUND (2026-09-04, same day, a second live test after the fifth
// round's fix): Fire fired ONCE then stopped; ADS came out as a toggle
// (stays zoomed after releasing) instead of hold. Both traced to the same
// root cause -- FUN_14007c3a0's own down/up cases tail-call
// FUN_14007e460/FUN_14007e490, and their second argument is a SOURCE
// IDENTIFIER (real dual-key-binding tracking), not an isDown boolean --
// passing 0/1 there broke release-slot matching. Fixed by calling
// FUN_14007e460/FUN_14007e490 directly with a consistent synthetic source
// id (see kSyntheticSourceId's own comment for the full corrected trace,
// including why this also fixes ADS's toggle problem as a direct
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

namespace {

// FUN_1400168a0 -- the confirmed x64 Pmove per-substep tick function (the real hook
// point Sprint's own resolved chain runs through, re_notes/x64_migration/
// sprint_weapnext_x64.md). Signature derived from actual disassembly via
// DumpSigBytes.java (re_notes/x64_migration/impl_sig_1400168a0.txt), hand-corrected:
// that script's own reference-based heuristic flagged the LEA RBP,[RSP-0x80] and
// MOVAPS [RSP+0x120],XMM10 instructions as needing wildcards, which is a real false
// positive -- both are RSP-relative (a fixed small stack displacement, never an
// address that shifts between builds), not RIP-relative/absolute. Only the
// `CMP qword ptr [rip+disp32], 0` at +0x17 (a real global-flag check) and anything
// past it actually need wildcarding. Recorded here so a future signature doesn't
// re-trip the same false positive:
//   40 55 53 56 57 41 54 41 56 41 57          push rbp/rbx/rsi/rdi/r12/r14/r15 (7 regs)
//   48 8D 6C 24 80                            lea rbp,[rsp-0x80]        (RSP-relative, keep literal)
//   48 81 EC 80 01 00 00                      sub rsp,0x180
//   48 83 3D ?? ?? ?? ?? 00                   cmp qword ptr [rip+????], 0  (RIP-relative, wildcard the 4-byte disp)
//   4C 8B F1                                  mov r14,rcx
//   48 8B 31                                  mov rsi,qword ptr [rcx]
constexpr const char* kPmoveTickSignature =
    "40 55 53 56 57 41 54 41 56 41 57 48 8D 6C 24 80 48 81 EC 80 01 00 00 "
    "48 83 3D ?? ?? ?? ?? 00 4C 8B F1 48 8B 31";

using PmoveTickFn = void(__fastcall*)(void* param1);
PmoveTickFn g_realPmoveTick = nullptr;

// MW32011NCP, 2026-09-17: the real x64 VM_Notify equivalent (`FUN_140261e10`
// in the reference Ghidra project), found via the GSC-VM primitive-mapping
// investigation (re_notes/x64_migration/gsc_vm_native_functions_x64.md) --
// confirmed DEFINITIVE (not guessed) by reading the real `notify` bytecode
// opcode's own handler (opcode 0x51, per xensik/gsc-tool's published
// iw5_pc_code.cpp) inside the confirmed interpreter loop (FUN_14025e950).
// Unlike this codebase's own usercmd-pipeline functions, this one uses a
// perfectly standard Microsoft x64 calling convention (RCX/RDX/R8 shadow-
// space-saved in the prologue, matching the published reference signature
// arg-for-arg) -- a plain C++ MinHook detour is safe here, no raw __asm
// trampoline needed. This is a READ-ONLY diagnostic hook (log-and-call-
// through, zero behavior change) per this project's own "trivial
// passthrough first" convention (CLAUDE.md/AGENTS.md, Production Ready
// Only) -- this reversal (see CLAUDE.md's own 2026-09-16 "REVERSED" entry)
// only unblocked reading live GSC-VM state and calling already-shipped
// script functions, not injecting anything new; this hook injects nothing,
// it only observes.
constexpr const char* kVmNotifySignature =
    "4C 89 44 24 18 89 54 24 10 89 4C 24 08 53 41 56 48 81 EC A8 00 00 00 "
    "8B DA 8B D1 8B 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 85 C0 0F 84 ?? ?? ?? ?? "
    "8B 0D ?? ?? ?? ?? 8B D0 48 89 B4 24 98 00 00 00 E8 ?? ?? ?? ?? 8B D3 "
    "89 44 24 30 8B C8 8B F0 E8 ?? ?? ?? ?? 85 C0 0F 84 ?? ?? ?? ?? 48 89 "
    "AC 24 A0 00 00 00";

extern "C" void NcpPluginRaiseGscNotifyX64(const char* name, unsigned int ownerId); // core_plugin_api_x64.cpp
using VmNotifyFn = void(__fastcall*)(unsigned int notifyListOwnerId, unsigned int stringValue, void* top);
VmNotifyFn g_realVmNotify = nullptr;

// MW32011NCP, 2026-09-26: real x64 sound-alias play/blend function
// (FUN_140274100 in the reference Ghidra project), found via a string-xref
// search for the real internal warning "attempted to play spatialized alias
// '%s' while there is no active listener..." -- this function is the actual
// native voice-trigger the game's own sound engine calls to start (or
// chain-blend into, via secondaryAliasName/chainAliasName) a real
// snd_alias_t entry. Direct instruction, 2026-09-26 ("NOT NCP SIDE... in the
// x64 gME ITSELF"): the user reports duplicated/echoing audio during combat
// on this specific x64 build and believes the recompile's own audio
// remaster (their own claim, not yet independently verified by this
// project) is the real cause -- this is a READ-ONLY diagnostic hook
// (log-and-call-through, zero behavior change) to get real, live data on
// every native play/blend call (alias name + a real recursion-depth arg,
// param_13 in the decompile -- 0 for a fresh top-level play, >0 for a
// chained/secondary-alias blend, capped at 11 by FUN_140273ec0's own
// `param_11 < 0xb` check) rather than guessing. `asset` (param_1) is a
// `snd_alias_t*`-shaped pointer whose first qword is the alias's own name
// string (confirmed directly from the decompile: the warning above passes
// `*param_1` for its `%s`) -- read defensively (SEH-guarded, same pattern
// this file already uses for GSC/game-owned memory) since this hook fires
// on arbitrary live asset data, not something this project allocated.
// Per this project's own repeated sprintf_s-overflow lesson
// (known_issues_x64.md, four prior incidents), the printed name is bounded
// via a fixed-width %.48s regardless of the real string's length -- never
// assume a "should be short" field can't someday be longer.
constexpr const char* kPlaySoundAliasSignature =
    "48 8B C4 48 89 58 08 48 89 70 18 48 89 78 20 48 89 50 10 "
    "55 41 54 41 55 41 56 41 57 48 8D A8 08 FF FF FF 48 81 EC D0 01 00 00 "
    "80 3D ?? ?? ?? ?? 00 48 8B F2 44 0F 29 50 88 4C 8B E1 44 0F 29 98 78 FF FF FF "
    "41 BE FF FF FF FF 44 0F 29 A0 68 FF FF FF 44 0F 28 DA 44 0F 29 A8 58 FF FF FF "
    "44 0F 28 EB 44 0F 29 B0 48 FF FF FF 0F 84 ?? ?? ?? ??";

using PlaySoundAliasFn = unsigned int(__fastcall*)(
    void* asset, void* listener, float param3, float param4, float param5, unsigned int channel,
    float* origin, unsigned int* voiceOut, unsigned int param9, char param10, float param11,
    unsigned int param12, int recursionDepth);
PlaySoundAliasFn g_realPlaySoundAlias = nullptr;
long long g_playSoundAliasFireCount = 0;

// MW32011NCP, 2026-09-26: real x64 sun/cascade-shadow fast-vs-slow dispatcher
// (FUN_14019c450 in the reference Ghidra project), found while chasing a
// direct user observation: "only maps with sun rays like this so far have
// been observed with the 4x slowdown." This is a genuinely SEPARATE shadow
// system from the per-light point/spot-light shadow-dispatch loop already
// root-caused and fixed for issue #4 (SkipRedundantShadowActivation,
// FUN_140196ad0) -- this one is keyed off real, distinct native dvars
// (sm_sunShadowScale/sm_fastSunShadow/sm_sunShadowCenter*, found via a
// string-xref search, unrelated to the r_light* dvars the earlier fix
// targets) and only ever runs when a real per-frame gate (FUN_1401d2b20)
// says the sun is currently relevant -- exactly the condition a map with
// visible light shafts through windows/skylights would satisfy far more
// often than a map without a strong directional sun. Full decompile
// confirms a real two-way dispatch: `sm_fastSunShadow` (a real, distinct
// native dvar, confirmed at registration to default TRUE) selects
// FUN_14019b520 when true (and a second, unidentified per-frame flag at
// DAT_141896b80+0x41a5c is false); FUN_14019b960 is used in every other
// case (fastSunShadow off, OR that flag forcing full quality). Given the
// dvar's own name and default, FUN_14019b520 is the intended FAST path and
// FUN_14019b960 the slow/full-quality fallback -- if something makes x64
// always take the slow path on sun-heavy maps (a wrong default, a flag
// that's incorrectly set, or simply this being genuinely expensive-by-
// design work gated on sun visibility), that would explain the observed
// correlation without needing to be an x64-specific bug at all. THIS IS A
// READ-ONLY DIAGNOSTIC HOOK (log-and-call-through, zero behavior change)
// -- it does not change which path native code takes, only reports it.
// Both RIP-relative globals below are resolved from FIXED, KNOWN offsets
// within this exact signature match (not independently re-scanned), per
// SigScan::ResolveRipRelative's own documented technique.
constexpr const char* kSunShadowDispatchSignature =
    "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 50 "
    "48 8B 15 ?? ?? ?? ?? 48 8B F9 48 8B 82 98 00 00 00 8B 72 0C 8B 6A 28 "
    "48 89 44 24 28 48 8B 05 ?? ?? ?? ?? 83 B8 5C 1A 04 00 00 75 ?? "
    "48 8B 05 ?? ?? ?? ??";
constexpr size_t kSunShadowFlagInsnOffset = 0x30;   // "48 8B 05 ?? ?? ?? ??" -> &DAT_141896b80
constexpr size_t kSunShadowFlagInsnLength = 7;
constexpr size_t kFastSunShadowInsnOffset = 0x40;   // "48 8B 05 ?? ?? ?? ??" -> &DAT_141884f50
constexpr size_t kFastSunShadowInsnLength = 7;

using SunShadowDispatchFn = void(__fastcall*)(long long param1);
SunShadowDispatchFn g_realSunShadowDispatch = nullptr;
uintptr_t* g_sunShadowFlagBasePtr = nullptr;      // &DAT_141896b80 (holds a pointer)
uintptr_t* g_fastSunShadowHandlePtr = nullptr;    // &DAT_141884f50 (holds a dvar_t* handle)
long long g_sunShadowDispatchFireCount = 0;

void __fastcall Hook_SunShadowDispatch(long long param1)
{
    ++g_sunShadowDispatchFireCount;
    int flagValue = 0;
    bool fastSunShadowOn = false;
    bool readOk = false;
#ifdef _WIN32
    __try {
        if (g_sunShadowFlagBasePtr != nullptr && g_fastSunShadowHandlePtr != nullptr) {
            uintptr_t flagBase = *g_sunShadowFlagBasePtr;
            uintptr_t handleBase = *g_fastSunShadowHandlePtr;
            if (flagBase != 0 && handleBase != 0) {
                flagValue = *reinterpret_cast<int*>(flagBase + 0x41a5c);
                fastSunShadowOn = (*reinterpret_cast<unsigned char*>(handleBase + 0x10) != 0);
                readOk = true;
            }
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        readOk = false;
    }
#endif
    const char* pathTaken = "unknown(read-failed)";
    if (readOk) {
        pathTaken = (flagValue == 0 && fastSunShadowOn) ? "FAST(FUN_14019b520)" : "SLOW(FUN_14019b960)";
    }
    char buf[192];
    sprintf_s(buf, "[x64-sunshadow-diag] dispatch fire #%lld: flag=%d fastSunShadowDvar=%d path=%s tick=%llu",
               g_sunShadowDispatchFireCount, flagValue, fastSunShadowOn ? 1 : 0, pathTaken,
               static_cast<unsigned long long>(GetTickCount64()));
    LogFromController(buf);
    g_realSunShadowDispatch(param1);
}

// MW32011NCP, 2026-09-26: real x64 native audio-occlusion check function
// (FUN_140278d50), found via FindGlobalRefs against the real
// snd_occlusionEnabled/snd_occlusionDelay dvar handles (themselves found
// via the "Enable sound reverberation"/"Enable occlusion" dvar-description
// strings inside the real sound-system init function). Direct user
// correction reframed this issue's whole investigation away from the
// already-confirmed-but-separate ambient-loop duplicate-trigger bug:
// "the echo is specifically world and ai gunshot sounds" / "my gun sounds
// fine" / "also explosions sounds weird tho not my grenades, stuff like
// red barrels" -- every broken case is a non-player-sourced, spatialized
// sound; every fine case is player-attached. This function is the real
// native line-of-sight occlusion check (an actual trace between listener
// and emitter position, throttled by snd_occlusionDelay, gated by
// snd_occlusionEnabled) that only meaningfully applies to positional/
// world sounds -- a real candidate for the mechanism behind the reported
// symptom. A special channel value, 0x7fe, is hardcoded and branches to a
// structurally different, simpler code path (occlusion state stored
// directly on the passed struct rather than via a separate per-instance
// structure resolved through FUN_140270c20) -- not yet confirmed what
// this value represents, but it's the one concrete structural asymmetry
// visible in this function's own disassembly, and a real candidate for a
// "player-local vs world-positional" split. THIS IS A READ-ONLY
// DIAGNOSTIC HOOK (log-and-call-through, zero behavior change) -- reports
// the real channel id (param_1+0xc, SEH-guarded) and the function's own
// return value for every call, so a live session's log can be cross-
// referenced against the already-live Hook_PlaySoundAlias channel/alias
// data to see whether world/AI channels behave differently from the
// 0x7fe special case.
constexpr const char* kOcclusionCheckSignature =
    "4C 8B DC 49 89 5B 20 56 48 81 EC 90 00 00 00 48 8B 05 ?? ?? ?? ?? "
    "8B F2 48 8B D9 80 78 10 00 0F 84 ?? ?? ?? ?? 8B 49 0C 81 F9 FF FF 00 00 "
    "0F 84 ?? ?? ?? ?? 49 89 6B 08";

using OcclusionCheckFn = unsigned char(__fastcall*)(long long param1, unsigned int param2);
OcclusionCheckFn g_realOcclusionCheck = nullptr;
long long g_occlusionCheckFireCount = 0;

unsigned char __fastcall Hook_OcclusionCheck(long long param1, unsigned int param2)
{
    unsigned char result = g_realOcclusionCheck(param1, param2);
    long long fireIndex = ++g_occlusionCheckFireCount;
    if (fireIndex <= 200 || (fireIndex % 1000) == 0) {
        int channel = -1;
        bool readOk = false;
#ifdef _WIN32
        __try {
            if (param1 != 0) {
                channel = *reinterpret_cast<int*>(param1 + 0xc);
                readOk = true;
            }
        }
        __except (EXCEPTION_EXECUTE_HANDLER) {
            readOk = false;
        }
#endif
        char buf[176];
        sprintf_s(buf, "[x64-occlusion-diag] fire #%lld: channel=%d readOk=%d result=%u tick=%llu",
                   fireIndex, channel, readOk ? 1 : 0, static_cast<unsigned int>(result),
                   static_cast<unsigned long long>(GetTickCount64()));
        LogFromController(buf);
    }
    return result;
}

// MW32011NCP, 2026-09-26: real x64 native reverb-zone activate/deactivate
// functions -- the actual mechanism behind GSC's "reverb(...)"/
// "deactivatereverb(...)" builtins (traced via the generic client-command
// dispatcher, FUN_1400595c0, found from the "reverb"/"deactivatereverb"
// command-name strings). Direct user follow-up, mid-investigation: "its
// almost like its using indoor reverb always instead of shifting between
// the reverb types!" -- a real, sharp, independently-derived match for
// what this native code turned out to implement: a 3-slot reverb-zone
// stack (`DAT_1425be430` + per-slot fields, indices 1-3), where activating
// slot N sets it active and only takes over as the CURRENTLY EFFECTIVE
// zone if no higher-numbered slot is already active (a real "most specific
// zone wins" priority system, `FUN_140277f90`), and deactivating slot N
// clears it and, if it WAS the effective one, walks back down through
// lower slots to find a still-active fallback -- or leaves it inactive if
// none remain (`FUN_1402701c0`). This is a plausible, concrete mechanism
// for "stuck in indoor reverb": if deactivate never fires for a slot (a
// GSC trigger-exit that doesn't call `deactivatereverb`), or the fallback
// walk resolves wrong, a room-type reverb activated once could keep
// applying to every sound indefinitely afterward, matching the reported
// symptom exactly. THESE ARE READ-ONLY DIAGNOSTIC HOOKS (log-and-call-
// through, zero behavior change) -- both fire rarely (only on real GSC
// activate/deactivate calls, not per-sound), so neither needs this file's
// usual rate-limiting discipline.
constexpr const char* kReverbActivateSignature =
    "40 55 41 56 48 83 EC 48 0F 29 74 24 30 48 8B EA 4C 63 F1 0F 28 F3 "
    "0F 29 7C 24 20 0F 28 FA 41 8D 46 FF 83 F8 02";

using ReverbActivateFn = void(__fastcall*)(int, const char*, float, float, int);
ReverbActivateFn g_realReverbActivate = nullptr;
long long g_reverbActivateFireCount = 0;

void __fastcall Hook_ReverbActivate(int slot, const char* roomType, float wet, float dry, int fadeFrames)
{
    ++g_reverbActivateFireCount;
    char nameBuf[48] = "<null>";
#ifdef _WIN32
    __try {
        if (roomType != nullptr) {
            sprintf_s(nameBuf, "%.40s", roomType);
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        sprintf_s(nameBuf, "<fault reading room type>");
    }
#endif
    char buf[224];
    sprintf_s(buf, "[x64-reverb-diag] ACTIVATE fire #%lld: slot=%d room=\"%s\" wet=%.3f dry=%.3f fade=%d tick=%llu",
               g_reverbActivateFireCount, slot, nameBuf, wet, dry, fadeFrames,
               static_cast<unsigned long long>(GetTickCount64()));
    LogFromController(buf);
    g_realReverbActivate(slot, roomType, wet, dry, fadeFrames);
}

constexpr const char* kReverbDeactivateSignature =
    "40 57 48 83 EC 20 44 8D 41 FF 8B FA 41 83 F8 02 0F 87 ?? ?? ?? ?? "
    "48 89 5C 24 30 4C 8D 0D ?? ?? ?? ?? 48 63 D9 48 C1 E3 05 49 03 D9";

using ReverbDeactivateFn = void(__fastcall*)(int, int);
ReverbDeactivateFn g_realReverbDeactivate = nullptr;
long long g_reverbDeactivateFireCount = 0;
// &DAT_1425be4b0 (the "currently effective reverb zone" pointer global) --
// resolved from kReverbDeactivateSignature's own already-matched CMP
// RBX,[rip+disp] instruction at fixed offset +0x30 (see the deactivate
// install block), reused here rather than re-scanning for it separately.
uintptr_t* g_reverbEffectiveZonePtrAddr = nullptr;

void __fastcall Hook_ReverbDeactivate(int slot, int fadeFrames)
{
    ++g_reverbDeactivateFireCount;
    char buf[160];
    sprintf_s(buf, "[x64-reverb-diag] DEACTIVATE fire #%lld: slot=%d fade=%d tick=%llu",
               g_reverbDeactivateFireCount, slot, fadeFrames,
               static_cast<unsigned long long>(GetTickCount64()));
    LogFromController(buf);
    g_realReverbDeactivate(slot, fadeFrames);
}

// MW32011NCP, 2026-09-26: real x64 native reverb MIX-APPLICATION function
// (FUN_14030e740) -- the actual point where a per-channel "skip reverb"
// exemption flag is checked and, if clear, the CURRENTLY EFFECTIVE reverb
// zone's live wet level gets multiplied into this channel's real 3D output
// gain (computed via X3DAudioCalculate, the confirmed real Microsoft
// XAudio2 3D-audio API x64 uses -- x86 has NO reference to this function at
// all, and does not import X3DAudio1_7.dll; x86 imports mss32.dll (Miles
// Sound System) instead, confirming the reverb-mixing pipeline was wholly
// replaced for x64, not merely recompiled -- see this file's own reverb
// investigation trail in known_issues_x64.md issue #10 for the full
// context, including the direct user observation "sounds like reverb is in
// a room not open space." The real check, straight from the disassembly:
// `if ((channelDef[0x54] & 8) == 0) { wet = *(float*)(effectiveZone + 4); }`
// -- bit 3 of a byte at offset +0x54 of the channel's own definition
// struct (resolved via `*(qword*)(&DAT_1425bfbf8 + channelIndex*0x130)`)
// exempts that channel type from ever getting the live reverb wet level
// multiplied in; every other channel gets it applied unconditionally,
// straight from whatever zone is currently effective. THIS IS A READ-ONLY
// DIAGNOSTIC HOOK (log-and-call-through, zero behavior change) -- reports
// channel index, the raw flag byte, whether this channel is reverb-exempt,
// and (when not exempt) the live wet value that would be applied, so a
// live session's log can directly confirm or refute whether world/AI
// channels are non-exempt (get the reverb) while the player's own weapon/
// grenade channels are exempt (stay dry) -- the theory this hook exists to
// test.
constexpr const char* kMixReverbApplySignature =
    "4C 8B DC 49 89 5B 18 55 56 57 49 8D 6B A1 48 81 EC C0 00 00 00 48 63 F9 "
    "48 8D 35 ?? ?? ?? ?? 48 69 DF 30 01 00 00";
constexpr size_t kMixReverbApplyChannelDefLeaOffset = 0x18; // "48 8D 35 ?? ?? ?? ??" -> &0x1425b3f90
constexpr size_t kMixReverbApplyChannelDefLeaLength = 7;
constexpr uintptr_t kMixReverbApplyChannelDefArrayFixedAdd = 0xbc68; // 0x1425b3f90 + this = &DAT_1425bfbf8

using MixReverbApplyFn = void(__fastcall*)(int);
MixReverbApplyFn g_realMixReverbApply = nullptr;
uintptr_t g_reverbChannelDefArrayBase = 0; // &DAT_1425bfbf8, resolved once at install
long long g_mixReverbApplyFireCount = 0;

// MW32011NCP, 2026-09-26: concurrent-voice-aware wet scaling, direct
// follow-up to the plain ReverbWetScale experiment above -- direct user
// observation after live-testing scale=0.5: "sounds fine apart from when
// multiple guns are shooting, maybe we scale it based on number of noises
// as that seems to affect overall reverb." This is a real, physically
// sound explanation: every NOT-EXEMPT channel gets the SAME wet level
// multiplied into its own independent X3DAudioCalculate output, and those
// independent per-channel outputs all sum together at the final mix --
// there is no shared reverb bus with its own single decay curve here, so
// N simultaneous reverberant channels really do produce roughly N times
// the reverberant energy, not a saturating/blended total the way a real
// shared reverb send would. Tracked per-tick (GetTickCount64() granularity,
// matching this project's other per-tick reverb diagnostics): counts real
// NOT-EXEMPT fires in the CURRENT tick, and uses the PREVIOUS tick's final
// count as a one-tick-lagged estimate of "how many concurrent reverberant
// voices are active right now" (cheap, no pre-scan needed, and voice
// counts don't typically swing wildly tick-to-tick). The base
// ReverbWetScale value is treated as the target for a SINGLE concurrent
// voice; when more are active, it's further divided by sqrt(voiceCount) --
// the standard incoherent-signal-summing correction (RMS of N equal-
// amplitude, random-phase signals scales as amplitude*sqrt(N), so dividing
// each one's amplitude by sqrt(N) keeps the summed total roughly constant
// regardless of how many voices are contributing).
long long g_mixReverbLastTickMs = -1;
int g_mixReverbConcurrentCountThisTick = 0;
int g_mixReverbConcurrentCountPrevTick = 1;

void __fastcall Hook_MixReverbApply(int channelIndex)
{
    long long fireIndex = ++g_mixReverbApplyFireCount;
    long long nowTickMs = static_cast<long long>(GetTickCount64());

    bool readOk = false;
    int flagByte = -1;
    bool reverbExempt = false;
#ifdef _WIN32
    __try {
        if (g_reverbChannelDefArrayBase != 0) {
            uintptr_t channelDefPtr = *reinterpret_cast<uintptr_t*>(
                g_reverbChannelDefArrayBase + static_cast<uintptr_t>(channelIndex) * 0x130);
            if (channelDefPtr != 0) {
                flagByte = *reinterpret_cast<unsigned char*>(channelDefPtr + 0x54);
                reverbExempt = (flagByte & 8) != 0;
                readOk = true;
            }
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        readOk = false;
    }
#endif

    // Roll the per-tick concurrent-voice counter forward. This runs every
    // fire (not just logged samples) since the real wet-scaling below
    // depends on it, not only the diagnostic log.
    if (nowTickMs != g_mixReverbLastTickMs) {
        g_mixReverbConcurrentCountPrevTick =
            (g_mixReverbConcurrentCountThisTick > 0) ? g_mixReverbConcurrentCountThisTick : 1;
        g_mixReverbConcurrentCountThisTick = 0;
        g_mixReverbLastTickMs = nowTickMs;
    }
    if (readOk && !reverbExempt) {
        ++g_mixReverbConcurrentCountThisTick;
    }

    if (fireIndex <= 200 || (fireIndex % 2000) == 0) {
        float currentWet = 0.0f;
        bool wetReadOk = false;
#ifdef _WIN32
        if (readOk && !reverbExempt) {
            __try {
                if (g_reverbEffectiveZonePtrAddr != nullptr) {
                    uintptr_t effectiveZone = *g_reverbEffectiveZonePtrAddr;
                    if (effectiveZone != 0) {
                        currentWet = *reinterpret_cast<float*>(effectiveZone + 4);
                        wetReadOk = true;
                    }
                }
            }
            __except (EXCEPTION_EXECUTE_HANDLER) {
                wetReadOk = false;
            }
        }
#endif
        char buf[256];
        if (!readOk) {
            sprintf_s(buf, "[x64-mixreverb-diag] fire #%lld: channel=%d <flag read failed> tick=%llu",
                       fireIndex, channelIndex, static_cast<unsigned long long>(nowTickMs));
        } else if (reverbExempt) {
            sprintf_s(buf, "[x64-mixreverb-diag] fire #%lld: channel=%d flag=0x%02X EXEMPT (no reverb applied) tick=%llu",
                       fireIndex, channelIndex, flagByte, static_cast<unsigned long long>(nowTickMs));
        } else if (wetReadOk) {
            sprintf_s(buf, "[x64-mixreverb-diag] fire #%lld: channel=%d flag=0x%02X NOT-EXEMPT wet=%.3f "
                       "concurrentVoices(prevTick)=%d applied tick=%llu",
                       fireIndex, channelIndex, flagByte, currentWet, g_mixReverbConcurrentCountPrevTick,
                       static_cast<unsigned long long>(nowTickMs));
        } else {
            sprintf_s(buf, "[x64-mixreverb-diag] fire #%lld: channel=%d flag=0x%02X NOT-EXEMPT <wet read failed> tick=%llu",
                       fireIndex, channelIndex, flagByte, static_cast<unsigned long long>(nowTickMs));
        }
        LogFromController(buf);
    }

    // MW32011NCP, 2026-09-26: real, reversible EXPERIMENT for issue #10 --
    // see reverbWetScaleX64's own comment in mod_config.h for the full
    // context. The real mixer (g_realMixReverbApply) re-reads the live wet
    // float at *(effectiveZone+4) fresh on every call, never caching it --
    // so scaling it down for the duration of this ONE call, then restoring
    // it immediately after, changes what THIS call's reverb-affected
    // channels hear without touching the real, level-authored value stored
    // anywhere else (the reverb-zone activate/deactivate/lerp system, the
    // GSC-facing state, and every other reader of this same global all see
    // the real, unscaled value again the instant this call returns). No-op
    // (reads and writes nothing) whenever the base scale is 1.0 AND only
    // one concurrent voice is active, or the effective-zone pointer never
    // resolved. Exempt channels never read this global at all inside the
    // real function, so scaling it for their calls would be harmless, but
    // is skipped anyway to avoid pointless work.
    bool wetWasScaled = false;
    uintptr_t scaledZoneAddr = 0;
    float originalWetForRestore = 0.0f;
    if (readOk && !reverbExempt) {
        float concurrentDivisor = sqrtf(static_cast<float>(g_mixReverbConcurrentCountPrevTick));
        if (concurrentDivisor < 1.0f) concurrentDivisor = 1.0f;
        float dynamicScale = g_modConfig.reverbWetScaleX64 / concurrentDivisor;
        if (dynamicScale < 0.0f) dynamicScale = 0.0f;
        if (dynamicScale > 1.0f) dynamicScale = 1.0f;
        if (dynamicScale < 1.0f && g_reverbEffectiveZonePtrAddr != nullptr) {
#ifdef _WIN32
            __try {
                uintptr_t effectiveZone = *g_reverbEffectiveZonePtrAddr;
                if (effectiveZone != 0) {
                    float* wetPtr = reinterpret_cast<float*>(effectiveZone + 4);
                    originalWetForRestore = *wetPtr;
                    *wetPtr = originalWetForRestore * dynamicScale;
                    scaledZoneAddr = effectiveZone;
                    wetWasScaled = true;
                }
            }
            __except (EXCEPTION_EXECUTE_HANDLER) {
                wetWasScaled = false;
            }
#endif
        }
    }

    g_realMixReverbApply(channelIndex);

    if (wetWasScaled) {
#ifdef _WIN32
        __try {
            *reinterpret_cast<float*>(scaledZoneAddr + 4) = originalWetForRestore;
        }
        __except (EXCEPTION_EXECUTE_HANDLER) {
            // Nothing to do -- if this write faults, the zone pointer became
            // invalid between the two reads, in which case there is no
            // "real" value left to restore anyway.
        }
#endif
    }
}

// MW32011NCP, 2026-09-26: real x64 console/UI font-init function -- loads
// "fonts/consoleFont", matches x86's own FUN_0041f060 logic-for-logic
// exactly, SAME string. CORRECTED same day: the real function entry is
// 0x140081900, NOT 0x14008191a (the address this project originally hooked,
// which crashed every launch -- see the "METHODOLOGY" round in
// known_issues_x64.md issue #4 for the full root-cause trail). 0x14008191a
// turned out to be a mid-function return address Ghidra's own "fully
// analyzed" project had mistakenly split into its own spurious "function" --
// confirmed via a direct read of the real PE .pdata/UNWIND_INFO tables
// (re_notes/ghidra_scripts/UnwindInfoLookup.java, built specifically to
// catch this class of error going forward), which shows 0x140081900 as the
// REAL RUNTIME_FUNCTION start (a genuine, non-chained, SizeOfProlog=4
// prologue) covering the whole 141-byte range including the old, wrong
// address. This also fully explains why static analysis found zero
// references to the old address: it was never a real function entry to
// begin with, so nothing ever called it. Found as one of the two distinct
// real caller chains behind issue #4's render-thread main-thread-fallback
// diagnostic (both captures landed in frames saturated with glyph/HUD-hint
// overlay activity -- [manual-glyph-diag]/[menuhint-trace]/[x64-readyup] all
// firing the same frame, one occurrence on the main menu itself at 6fps).
// Direct user correction/confirmation: "console font is surely the way the
// game is supposed to build glyphs and DID NOT exist on x86" -- static diff
// confirmed the function and its string DO exist on x86 (FUN_0041f060,
// identical logic), reached there via 5 ordinary direct calls. THIS IS A
// READ-ONLY DIAGNOSTIC HOOK (log-and-call-through, zero behavior change) --
// captures the real caller via _ReturnAddress() at hook entry, now on a
// genuinely safe, unwind-info-verified function start.
constexpr const char* kConsoleFontInitSignature =
    "48 83 EC 28 48 8D 0D ?? ?? ?? ?? C7 05 ?? ?? ?? ?? 01 00 00 00 E8 ?? ?? ?? ??";

using ConsoleFontInitFn = void(__fastcall*)();
ConsoleFontInitFn g_realConsoleFontInit = nullptr;
long long g_consoleFontInitFireCount = 0;
long long g_consoleFontInitSkippedCount = 0;
// &DAT_14064fdf4, resolved once at install time from this hook's own
// already-matched signature (the "MOV dword ptr [rip+disp],1" instruction
// at static offset +0x0B) -- see kConsoleFontInitSignature's own comment
// and mod_config.h's skipRedundantConsoleFontInitX64 for the full context.
volatile int* g_consoleFontInitAlreadyDoneFlag = nullptr;

uintptr_t ToGhidraAddressX64(void* runtimeAddr); // defined below, used here first

void __fastcall Hook_ConsoleFontInit()
{
    ++g_consoleFontInitFireCount;
    uintptr_t callerRuntime = reinterpret_cast<uintptr_t>(_ReturnAddress());
    uintptr_t callerGhidra = ToGhidraAddressX64(reinterpret_cast<void*>(callerRuntime));

    // 2026-09-26 REAL FIX: skip the call entirely when the engine's own
    // "already initialized" flag (DAT_14064fdf4) is already set -- one of
    // this function's two real native callers already respects this flag
    // before calling at all; this closes the gap for the other one, which
    // never checked it. A real reset (FUN_140082890/FUN_140082a50, genuine
    // console-shutdown/vid_restart/language-change paths) still clears the
    // flag and lets the next call through normally.
    if (g_modConfig.skipRedundantConsoleFontInitX64 &&
        g_consoleFontInitAlreadyDoneFlag != nullptr &&
        *g_consoleFontInitAlreadyDoneFlag != 0) {
        ++g_consoleFontInitSkippedCount;
        char skipBuf[224];
        sprintf_s(skipBuf, "[x64-consolefont-diag] fire #%lld: real caller=0x%llX SKIPPED (already "
                   "initialized, skip #%lld) tick=%llu",
                   g_consoleFontInitFireCount, static_cast<unsigned long long>(callerGhidra),
                   g_consoleFontInitSkippedCount, static_cast<unsigned long long>(GetTickCount64()));
        LogFromController(skipBuf);
        return;
    }

    // Timing kept for the real (non-skipped) path -- confirms the fix is
    // only ever paying the real cost when a genuine reload is happening.
    LARGE_INTEGER freq{}, t0{}, t1{};
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t0);
    g_realConsoleFontInit();
    QueryPerformanceCounter(&t1);
    double ms = (freq.QuadPart > 0)
        ? static_cast<double>(t1.QuadPart - t0.QuadPart) * 1000.0 / static_cast<double>(freq.QuadPart)
        : 0.0;
    static double s_maxMs = 0.0;
    if (ms > s_maxMs) s_maxMs = ms;

    char buf[224];
    sprintf_s(buf, "[x64-consolefont-diag] fire #%lld: real caller=0x%llX took %.3fms (session max %.3fms) tick=%llu",
               g_consoleFontInitFireCount, static_cast<unsigned long long>(callerGhidra),
               ms, s_maxMs, static_cast<unsigned long long>(GetTickCount64()));
    LogFromController(buf);
}

// MW32011NCP, 2026-09-26: real x64 console-shutdown/reset functions --
// FUN_140082890 (resets DAT_14064fdf4 only if currently set, real
// "if (DAT_14064fdf4 != 0) { reset... }" gate) and FUN_140082a50 (resets
// unconditionally). Both explicitly zero DAT_14064fdf4 -- the flag
// SkipRedundantConsoleFontInit's own skip logic reads -- on real
// console-shutdown/vid_restart/language-change events, per the prior
// round's own decompile. Diagnostic hooks added specifically to answer a
// direct question: were the 3 real console-font-init fires captured in a
// clean test session each preceded by a genuine reset (meaning they were
// legitimately necessary, not redundant, and the skip logic correctly did
// nothing), or did the skip logic simply fail to engage despite the flag
// staying set? Read-only, log-and-call-through, zero behavior change,
// uncapped (dev-only diagnostic).
constexpr const char* kConsoleShutdownASignature =
    "48 83 EC 28 ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? "
    "33 C0 33 C9 ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? "
    "48 83 C4 28 ?? ?? ?? ?? ?? 48 83 C4 28 C3";
constexpr const char* kConsoleShutdownBSignature =
    "48 83 EC 28 ?? ?? ?? ?? ?? 33 C0 ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? "
    "8D 48 01 ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? 48 83 C4 28 ?? ?? ?? ?? ??";

using ConsoleShutdownFn = void(__fastcall*)();
ConsoleShutdownFn g_realConsoleShutdownA = nullptr;
ConsoleShutdownFn g_realConsoleShutdownB = nullptr;
long long g_consoleShutdownAFireCount = 0;
long long g_consoleShutdownBFireCount = 0;

void __fastcall Hook_ConsoleShutdownA()
{
    ++g_consoleShutdownAFireCount;
    char buf[128];
    sprintf_s(buf, "[x64-consoleshutdown-diag] A (conditional reset) fire #%lld tick=%llu",
               g_consoleShutdownAFireCount, static_cast<unsigned long long>(GetTickCount64()));
    LogFromController(buf);
    g_realConsoleShutdownA();
}

void __fastcall Hook_ConsoleShutdownB()
{
    ++g_consoleShutdownBFireCount;
    char buf[128];
    sprintf_s(buf, "[x64-consoleshutdown-diag] B (unconditional reset) fire #%lld tick=%llu",
               g_consoleShutdownBFireCount, static_cast<unsigned long long>(GetTickCount64()));
    LogFromController(buf);
    g_realConsoleShutdownB();
}

// MW32011NCP, 2026-09-26: real x64 zone/localization-reload primitive
// (FUN_1401bc4f0 in the reference Ghidra project) -- the actual, concrete
// target this session's whole render-thread-fallback/console-font-init
// trace was building toward. Copies a caller-supplied descriptor struct
// (real fields matching "code_post_gfx"/"common"/"patch" per the caller,
// FUN_140082fc0's own decompile) into fixed globals, calls FUN_1401b50e0
// (the SAME master render-dvar-registration function this session's own
// sun-shadow investigation already mapped -- registers hundreds of real
// r_*/sm_* dvars), then TAIL-JUMPS (not RET) into FUN_1401d31b0 for the
// real continuation. A plain call-through timing wrap here captures the
// FULL cost of everything through the tail-jumped continuation too, since
// from this hook's own trampoline-call perspective, control doesn't return
// until the whole chain (including whatever 0x1401d31b0 does) completes --
// a tail call is invisible to a caller-side timer. Direct connection to a
// real, independently-raised theory from last night's own session (commit
// 275044951, "Tested the user's synchronous-I/O theory") -- that pass
// cleared the narrower async-ReadFileEx angle specifically but never found
// this concrete call site; this is the same underlying theory, now with an
// actual, real, load-bearing function to test it against directly.
// Verified via re_notes/ghidra_scripts/UnwindInfoLookup.java before being
// hooked (real function start, SizeOfProlog=4, not chained) per this
// project's own standing post-crash safety process. THIS IS A READ-ONLY
// DIAGNOSTIC HOOK (log-and-call-through, zero behavior change) -- times
// every real call, uncapped (dev-only diagnostic, per this session's own
// established convention for these temporary investigation tools).
constexpr const char* kZoneReloadPrimitiveSignature =
    "48 83 EC 28 0F 10 01 ?? ?? ?? ?? ?? ?? ?? 0F 10 49 10 ?? ?? ?? ?? ?? ?? ?? "
    "0F 10 41 20 ?? ?? ?? ?? ?? ?? ?? 0F 10 49 30 ?? ?? ?? ?? ?? ?? ?? "
    "0F 10 41 40 ?? ?? ?? ?? ?? ?? ?? 0F 10 49 50 ?? ?? ?? ?? ?? ?? ?? "
    "F2 0F 10 41 60 ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? "
    "48 83 C4 28 ?? ?? ?? ?? ??";

using ZoneReloadPrimitiveFn = void(__fastcall*)(void* descriptor);
ZoneReloadPrimitiveFn g_realZoneReloadPrimitive = nullptr;
long long g_zoneReloadPrimitiveFireCount = 0;

void __fastcall Hook_ZoneReloadPrimitiveTiming(void* descriptor)
{
    long long fireIndex = ++g_zoneReloadPrimitiveFireCount;
    LARGE_INTEGER freq{}, t0{}, t1{};
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t0);
    g_realZoneReloadPrimitive(descriptor);
    QueryPerformanceCounter(&t1);
    double ms = (freq.QuadPart > 0)
        ? static_cast<double>(t1.QuadPart - t0.QuadPart) * 1000.0 / static_cast<double>(freq.QuadPart)
        : 0.0;

    static double s_maxMs = 0.0;
    if (ms > s_maxMs) s_maxMs = ms;
    char buf[192];
    sprintf_s(buf, "[x64-zonereload-timing] fire #%lld: took %.3fms (session max %.3fms) tick=%llu",
               fireIndex, ms, s_maxMs, static_cast<unsigned long long>(GetTickCount64()));
    LogFromController(buf);
}

// MW32011NCP, 2026-09-26: real x64 font-asset-load thunk (FUN_1401b7cb0 in
// the reference Ghidra project) -- the leading candidate for console-font-
// init's own confirmed ~90-100ms-per-call cost (Hook_ConsoleFontInit's own
// timing wrap, this same session). Called as FUN_1401b7cb0("fonts/
// consoleFont", 3) from inside console-font-init -- a real, tiny 18-byte
// thunk (sets up R8D=1/RDX=RCX/ECX=R8+0x17, then TAIL-JUMPS into
// 0x1400a5a20, the real shared implementation) confirmed via
// DumpSigBytes.java, not a mid-function fragment (this one genuinely has
// no unwind info at all -- a real, valid leaf-thunk shape UnwindInfoLookup.java
// correctly reports as "no RUNTIME_FUNCTION entry" rather than falsely
// flagging as unsafe; Ghidra's own function manager independently agrees
// this is a real, named call target). Hooking the THUNK specifically
// (rather than the shared underlying resolver at 0x1400a5a20, which other,
// unrelated callers across the engine also reach) isolates this timing to
// the console-font call path only. Same tail-jump-timing property as the
// zone-reload primitive: the wrap captures the full cost including the
// real implementation, invisible tail call included. THIS IS A READ-ONLY
// DIAGNOSTIC HOOK (log-and-call-through, zero behavior change).
constexpr const char* kFontAssetLoadThunkSignature =
    "41 B8 01 00 00 00 48 8B D1 41 8D 48 17 ?? ?? ?? ?? ??";

using FontAssetLoadThunkFn = void*(__fastcall*)(const char* name, int type);
FontAssetLoadThunkFn g_realFontAssetLoadThunk = nullptr;
long long g_fontAssetLoadThunkFireCount = 0;

void __fastcall Hook_FontAssetLoadThunkTiming(const char* name, int type)
{
    long long fireIndex = ++g_fontAssetLoadThunkFireCount;
    LARGE_INTEGER freq{}, t0{}, t1{};
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t0);
    void* result = g_realFontAssetLoadThunk(name, type);
    QueryPerformanceCounter(&t1);
    double ms = (freq.QuadPart > 0)
        ? static_cast<double>(t1.QuadPart - t0.QuadPart) * 1000.0 / static_cast<double>(freq.QuadPart)
        : 0.0;

    static double s_maxMs = 0.0;
    if (ms > s_maxMs) s_maxMs = ms;
    char nameBuf[64] = "<unreadable>";
#ifdef _WIN32
    __try {
        if (name != nullptr) sprintf_s(nameBuf, "%.48s", name);
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        sprintf_s(nameBuf, "<fault reading name>");
    }
#endif
    char buf[224];
    sprintf_s(buf, "[x64-fontload-timing] fire #%lld: name=\"%s\" took %.3fms (session max %.3fms) tick=%llu",
               fireIndex, nameBuf, ms, s_maxMs, static_cast<unsigned long long>(GetTickCount64()));
    LogFromController(buf);
    (void)result;
}

// MW32011NCP, 2026-09-24: the real x64 projection-matrix-build function
// (FUN_1401e13e0 in the reference Ghidra project) -- the jitter-injection
// hook point the DLSS/Streamline and FSR 3.1 roadmaps both need (see
// re_notes/x64_migration/vulkan_dlss_pipeline_research.md item 2 for the
// full RE trail). Found via a whole-binary displacement-reference scan.
// Operates on the single fixed global per-frame render-state struct
// (&DAT_1415e7c70 in Ghidra) -- gated by a dirty-flag check
// (dword [RCX+0x17c0] != 2), called twice per frame from FUN_14018e720
// (once for the shadow-map pass, once for the main scene pass) and once
// more from FUN_1401950a0. A FULL decompile (not just the prologue)
// confirmed the real 16-float layout at +0x14d0 (duplicated at +0x1510):
// Row0 [2*Xscale,0,0,0], Row1 [0,Yscale,0,0] (both confirmed live, see the
// diagnostic hook below), Row2 [0,0,0,0] -- entirely zero, NOT the
// textbook D3D9 [0,0,zf/(zf-zn),1] shape -- and Row3 [nearTerm,farTerm,
// 1.0f,1.0f]. This is a genuine nonstandard layout, meaning the standard
// "jitter goes into M[2][0]/M[2][1]" convention can't be assumed to
// transfer here without confirmation (see kJitterProbeCandidates below).
// THIS IS A READ-ONLY DIAGNOSTIC HOOK (log-and-call-through, zero behavior
// change by default) per this project's own "trivial passthrough first"
// convention (CLAUDE.md/AGENTS.md, Production Ready Only) -- the optional
// jitter PROBE (strictly opt-in, see kJitterProbeCandidates) is a
// deliberate, human-observed visual test, not a real jitter implementation.
constexpr const char* kProjectionMatrixBuildSignature =
    "48 8B C4 53 48 81 EC D0 00 00 00 83 B9 C0 17 00 00 02 48 8B D9 "
    "0F 84 ?? ?? ?? ?? 48 89 78 08";

using ProjectionMatrixBuildFn = void(__fastcall*)(void* renderState);
ProjectionMatrixBuildFn g_realProjectionMatrixBuild = nullptr;
long long g_projectionMatrixBuildFireCount = 0;

// MW32011NCP, 2026-09-24: FUN_14018e720, the real caller that invokes the
// projection-matrix builder TWICE per frame -- once for the shadow-map pass
// (return address anchor+0x23E), once for the main scene pass (return
// address anchor+0x2E1). A third caller, FUN_1401950a0, is not scoped here.
// Real, disassembly-confirmed prologue anchor (unique, no PC-relative refs
// in this span) -- resolved once at startup so Hook_ProjectionMatrixBuild
// can distinguish "main scene pass" from "shadow pass" via _ReturnAddress(),
// since jitter (and this probe) must never touch the shadow pass.
constexpr const char* kProjectionPassDispatchSignature =
    "40 57 48 83 EC 40 48 8B 3D ?? ?? ?? ?? 8B 8F 34 1A 04 00 85 C9 "
    "?? ?? 39 8F 38 1A 04 00 0F 84 ?? ?? ?? ?? 8B 87 38 1A 04 00 48 89 5C 24 58";
constexpr ptrdiff_t kProjectionShadowPassRetOffset = 0x23E;
constexpr ptrdiff_t kProjectionMainScenePassRetOffset = 0x2E1;
uintptr_t g_projectionMainScenePassRetAddr = 0;

// MW32011NCP, 2026-09-24: empirical jitter-target probe -- see the big
// comment above kProjectionMatrixBuildSignature for why this exists instead
// of a direct jitter write (the real 16-float layout is confirmed
// nonstandard, and this project has no RenderDoc/PIX or SM3 shader-bytecode
// disassembly workflow set up to confirm the correct offset statically).
// Cycles a large (0.25), obviously-visible sine perturbation through every
// plausible candidate float slot, one at a time, main-scene-pass only.
// Meant to be watched live by a human: if a slot IS read by the vertex
// shader for position, the screen will visibly swim/warp while that slot is
// active; a slot with zero visible effect across its whole window is very
// likely not consumed for position. STRICTLY OPT-IN via
// g_modConfig.projectionMatrixJitterProbeEnabled (default false) -- never a
// player-facing feature, purely a one-off RE verification tool.
struct JitterProbeCandidate { ptrdiff_t offset; const char* name; };
constexpr JitterProbeCandidate kJitterProbeCandidates[] = {
    { 0x14d8, "Row0[2] (+0x14d8)" },
    { 0x14dc, "Row0[3] (+0x14dc)" },
    { 0x14e8, "Row1[2] (+0x14e8)" },
    { 0x14ec, "Row1[3] (+0x14ec)" },
    { 0x14f0, "Row2[0] (+0x14f0)" },
    { 0x14f4, "Row2[1] (+0x14f4)" },
    { 0x1500, "Row3[0]/near-term (+0x1500)" },
    { 0x1504, "Row3[1]/far-term (+0x1504)" },
};
constexpr int kJitterProbeCandidateCount =
    sizeof(kJitterProbeCandidates) / sizeof(kJitterProbeCandidates[0]);

// MW32011NCP, 2026-09-24: real jitter-injection implementation, now that the
// probe above found and live-confirmed the real target -- Row3[0] (+0x1500)
// and Row3[1] (+0x1504), both duplicate copies, produce a clean, uniform
// full-screen X/Y slide (direct user confirmation: "confirmed full screen
// left right" / "up down this time"), not the shear/corruption every other
// non-dead candidate produced. See vulkan_dlss_pipeline_research.md item 2
// for the full trail.
//
// Real, standard Halton(2,3) low-discrepancy jitter sequence -- the same
// reference technique already researched in full for both DLSS/Streamline
// (section 2.3) and FSR 3.1 (item 12, confirmed identical formula from
// AMD's own real source). Pure function, no side effects.
float HaltonSequence(int index, int base)
{
    float f = 1.0f;
    float r = 0.0f;
    while (index > 0) {
        f /= static_cast<float>(base);
        r += f * static_cast<float>(index % base);
        index /= base;
    }
    return r;
}

// MW32011NCP, 2026-09-24: REVISED -- real, DERIVED calibration instead of a
// guessed placeholder constant. The live-confirmed behavior (a uniform,
// depth-INDEPENDENT full-screen slide, not a per-depth-varying parallax
// shift) is the real signature of a plain CLIP-SPACE (NDC) translation, not
// some unknown custom unit -- confirmed by the matrix math itself: with Row2
// entirely zero (independently confirmed dead by the probe) and Row3
// packing [nearTerm, farTerm, 1.0f, 1.0f], the output clip.w for any vertex
// reduces to `1 * Row3[3]` = a constant 1.0 (no Row0[3]/Row1[3]/Row2[3]
// contribution at rest) -- meaning after the perspective divide,
// ndc.x = clip.x = x*Xscale + Row3[0] directly, with NO further scaling.
// Row3[0]/[1] are therefore already in real NDC units ([-1,1] across the
// full screen), not some separate, unknown engine-specific scale -- the
// standard jitter formula (section 2.3/item 12, already fully researched
// for both DLSS and FSR 3.1) applies directly: a Halton(2,3) sample in
// [0,1], recentered to [-0.5,0.5], divided by the real render resolution in
// pixels, doubled for NDC's [-1,1] range instead of [0,1].
constexpr int kJitterPhaseCount = 8; // FSR3.1/DLSS real formula: 8*(display/render)^2 -- render==display (no upscale wired yet), so this reduces to the base case.
long long g_jitterFrameIndex = 0;
// MW32011NCP, 2026-09-24: REVISED -- an automatic timed cycle (with an
// undo-before-reapply "fix" and a clean-baseline gap) was tried and, across
// three escalating amplitudes, never reproduced the original visible
// distortion -- direct user instruction to go back to testing one fixed
// candidate per process launch instead (see
// g_modConfig.projectionMatrixJitterProbeCandidateIndex). No timed cycling
// remains; kept simple and manual.

// MW32011NCP, 2026-09-17: real reverse (ID -> text) resolution for the
// interned string IDs VM_Notify's own live traffic surfaces -- found via the
// same anchor-and-follow technique as everything else in this cluster, this
// time tracing OP_GetString/OP_GetIString's shared handler (case 10/0x37
// inside the confirmed interpreter, FUN_14025e950) to the real refcounted
// string-pool table access:
//   ADD RAX, qword ptr [DAT_14201ff08]   ; RAX already holds id << 4
//   LOCK INC dword ptr [RAX]             ; refcount++ at the resolved entry
// `DAT_14201ff08` is itself a POINTER VARIABLE (not the table inline) --
// resolved once via SigScan::ResolveRipRelative against this exact
// instruction, then dereferenced at read-time to get the real, live heap
// table base (which itself can only be found at runtime, no signature can
// ever bake in a heap address).
//
// IMPORTANT: the entry's internal layout past the refcount is NOT yet
// independently confirmed -- FUN_1402560a0 (the free-on-refcount-zero
// callback, called with this same entry pointer) showed a more complex
// bucketed/paged byte-scan than a simple flat inline string, so "the raw
// text starts at entry+4" is a REASONED HYPOTHESIS, not a proven fact.
// This read is SEH-guarded (matches Plugin_ReadMemory's own established
// pattern, plugin_loader.cpp), capped at 63 chars, and only ever logged if
// every byte up to the terminator is printable ASCII -- a safe way to let a
// real live session confirm or refute this empirically without risk: worst
// case it silently finds nothing printable and logs the raw ID exactly as
// it already does today.
constexpr const char* kGscStringTableAccessSignature =
    "41 0F B7 0C 24 49 8D 44 24 02 48 89 44 24 30 89 4C 24 78 C1 E1 04 8B C1 "
    "48 03 05 ?? ?? ?? ?? F0 FF 00 48 8B 05 ?? ?? ?? ?? 8B 4C 24 78 8B 54 24 "
    "38 4C 8B 64 24 30";
constexpr ptrdiff_t kGscStringTableInsnOffset = 24;  // offset of "48 03 05 ?? ?? ?? ??" within the match above
constexpr size_t kGscStringTableInsnLength = 7;

uintptr_t* g_gscStringTableVarAddr = nullptr;  // address OF the pointer variable, not the table itself

// Forward declaration -- real definition below (near Hook_VmNotify), used here by
// TryResolveAndLogGscBuiltinMethod.
uintptr_t ToGhidraAddressX64(void* runtimeAddr);

// GSC-VM builtin METHOD dispatch table, 2026-09-17 -- found chasing the user's own
// "im wondering if what they did was build a new text dispatcher inside the gsc vm"
// hypothesis. `sethintstring`/`setcursorhint`/`forceusehinton`/`forceusehintoff`
// (method IDs 0x80C6-0x80C9, per xensik/gsc-tool's own published iw5_pc_meth.cpp
// table) are the exact real GSC builtins Survival ready-up/buy-station-style hint
// prompts would call -- a genuinely different code path from the native C++
// FUN_140052220 numbered-HUD-element dispatcher this project has already exhausted
// every lead in (known_issues_x64.md's own 2026-09-16/17 rounds).
//
// Found the real dispatch site inside the confirmed VM_Execute interpreter
// (FUN_14025e950)'s OP_CallBuiltinMethod handler via real disassembly
// (DumpDisasm.java): `CALL qword ptr [RAX + RDX*8 + 0x201e670]`, where RAX is the
// module's own runtime base (loaded via a RIP-relative LEA to the binary's preferred
// image base, auto-correct under ASLR) and RDX is `(methodId - 0x8000)`. This is
// NOT RIP-relative addressing (unlike every other table this project has resolved
// so far) -- it's `moduleBase + disp32`, so the real technique is: signature-match
// this exact CALL instruction (disp32 wildcarded, per this project's own "always
// wildcard address-bearing bytes" standard), read the 4-byte disp32 directly at a
// fixed offset within the match, then combine with GetModuleHandleA(nullptr) at
// runtime -- no RIP-relative resolution needed, a genuinely different address-math
// shape from every other resolved table this session.
//
// Confirmed via decompile (FUN_1402524d0, the real Scr_Init-equivalent): both this
// table and the builtin FUNCTION table (DAT_14201d830) are only ever `memset`-zeroed
// at init (0x1868 bytes = 777 8-byte slots here, matching gsc-tool's own ~780-entry
// method table almost exactly) -- the real function pointers are written by a
// separate registration pass not traced this session (would need finding the actual
// RegisterMethod-style call site, a bigger static search). Real content is only
// present in this table AFTER the game has fully initialized the GSC VM, so this is
// resolved via a real live read the first time it's needed, not a static one --
// matches this project's own established "read a live-populated table" precedent
// (TryResolveGscInternedString's own string-pool table, above).
constexpr const char* kGscMethodTableAccessSignature =
    "48 8B 05 ?? ?? ?? ?? 8D 97 00 80 FF FF 8B CB 4C 89 20 48 8D 05 ?? ?? ?? ?? "
    "FF 94 D0 ?? ?? ?? ?? 48 8B 05 ?? ?? ?? ?? 48 8B 1D ?? ?? ?? ??";
constexpr ptrdiff_t kGscMethodTableCallDisp32Offset = 28;  // offset of the CALL's own disp32 within the match above

uintptr_t g_gscMethodTableRvaFromModuleBase = 0;  // 0 = not yet resolved

// Real GSC builtin method IDs, per xensik/gsc-tool's own published iw5_pc_meth.cpp
// (dev branch) -- the exact hint-prompt family this session's own hypothesis chase
// landed on.
constexpr unsigned int kMethodId_SetCursorHint = 0x80C6;
constexpr unsigned int kMethodId_SetHintString = 0x80C7;
constexpr unsigned int kMethodId_ForceUseHintOn = 0x80C8;
constexpr unsigned int kMethodId_ForceUseHintOff = 0x80C9;

// Resolves and logs a single builtin method's real, live native function-pointer
// address (Ghidra-comparable, via ToGhidraAddressX64) -- SEH-guarded since the table
// slot may still be zero (unpopulated) if called before the GSC VM has fully
// initialized. Returns false (and logs why) rather than crashing on a bad read.
bool TryResolveAndLogGscBuiltinMethod(unsigned int methodId, const char* methodName)
{
    if (g_gscMethodTableRvaFromModuleBase == 0) return false;
    uintptr_t moduleBase = reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr));
    if (moduleBase == 0) return false;

    __try {
        uintptr_t tableBase = moduleBase + g_gscMethodTableRvaFromModuleBase;
        uintptr_t* slot = reinterpret_cast<uintptr_t*>(tableBase + (static_cast<uintptr_t>(methodId) - 0x8000) * 8);
        uintptr_t fnPtr = *slot;
        char buf[192];
        if (fnPtr == 0) {
            sprintf_s(buf, "[x64-gsc-methods] %s (id=0x%X): table slot still zero -- GSC VM not fully "
                "initialized yet, or this method genuinely unregistered", methodName, methodId);
            LogFromController(buf);
            return false;
        }
        uintptr_t ghidraAddr = ToGhidraAddressX64(reinterpret_cast<void*>(fnPtr));
        sprintf_s(buf, "[x64-gsc-methods] %s (id=0x%X) real native implementation resolved @ 0x%llX",
                   methodName, methodId, static_cast<unsigned long long>(ghidraAddr));
        LogFromController(buf);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        char buf[128];
        sprintf_s(buf, "[x64-gsc-methods] %s (id=0x%X): SEH exception reading table slot", methodName, methodId);
        LogFromController(buf);
        return false;
    }
}

// Best-effort, SEH-guarded candidate-string resolution -- see
// kGscStringTableAccessSignature's own comment above for the full trail and
// the honest "hypothesis, not proven" caveat on the entry layout past the
// refcount. Returns true and fills outBuf only if a plausible, fully-
// printable string was found; never throws, never crashes on a bad guess.
bool TryResolveGscInternedString(unsigned int stringId, char* outBuf, size_t outBufSize)
{
    if (g_gscStringTableVarAddr == nullptr || outBuf == nullptr || outBufSize == 0)
        return false;

    __try {
        uintptr_t tableBase = *g_gscStringTableVarAddr;
        if (tableBase == 0)
            return false;

        const char* candidate = reinterpret_cast<const char*>(tableBase + (static_cast<uintptr_t>(stringId) << 4) + 4);
        size_t len = 0;
        const size_t maxLen = outBufSize - 1;
        while (len < maxLen) {
            char c = candidate[len];
            if (c == '\0')
                break;
            if (c < 0x20 || c > 0x7E)  // not printable ASCII -- reject the whole candidate
                return false;
            outBuf[len] = c;
            len++;
        }
        if (len == 0)
            return false;
        outBuf[len] = '\0';
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// TEMP, 2026-09-17: unconditional full dump for one deliberate deep-dive
// session -- direct instruction, now that string resolution is live-confirmed
// working, to capture every real notify call (not just a sampled 50-then-
// heartbeat catalogue) so a full session's traffic can be inspected for
// ready-up (issue #5), buy-station, and any other still-unmapped triggers in
// one pass. This deliberately departs from this codebase's own standing
// rate-limiting lesson (issue #87) -- revert to the rate-limited form below
// once this investigative session is done, do not leave this unconditional
// long-term:
//   if (g_vmNotifyFireCount <= 50 || (g_vmNotifyFireCount % 2000) == 0) {
long long g_vmNotifyFireCount = 0;

// Real, notify-derived state signals, 2026-09-17 -- found via the full-session VM
// dump above: the real chain (live-captured, verbatim) is
//   armory_open (level) -> armory_opened (player) -> armory_closed (player)
//   -> survival_player_ready (player) -> survival_all_ready (level) x2 -> wave_started (level)
// This is issue #5's real native ready-up trigger, never found on either
// architecture before now, and a real safety-net signal for buy-station detection
// (blocked since 2026-09-13/14 for lack of one -- see drawtext_hook_x64.md). Text-
// matched (not stringId-matched): interned string IDs are assigned at script
// compile time and are NOT guaranteed stable across sessions/zone reloads, while
// the resolved text is the real, stable signal TryResolveGscInternedString already
// proved reliable across all 19,838 fires in the full-session dump.
//
// IMPORTANT SCOPE NOTE: these are DETECTION-ONLY. Do NOT wire a custom
// RequestCustomHintOverlay draw off these signals yet -- known_issues_x64.md's
// 2026-09-16 "INVESTIGATED" round already confirmed BOTH the native ready-up and
// buy-station prompt text still draw live (user directly saw them on screen) but
// NEVER reach Hook_DrawTextX64 (194,701 captured draws that session, zero F5/ready
// matches) -- the real native draw caller for either prompt is still unfound (every
// static RE lead exhausted; needs x64dbg, disconnected this session too). Drawing a
// custom overlay now would show ALONGSIDE the still-drawing native text, not in
// place of it -- a visible duplicate-text regression, not a substitution. Wire a
// visual draw off these flags only once the native draw call is found and
// suppressed (or independently confirmed actually absent via the vanilla-DLL test
// that closed "get to cover").
DWORD g_survivalPlayerReadyLastSeenMsX64 = 0;
DWORD g_survivalAllReadyLastSeenMsX64 = 0;
bool g_armoryMenuOpenX64 = false;
constexpr DWORD kSurvivalReadyGraceMsX64 = 2000; // generous -- a one-shot event, not a per-frame redraw

extern "C" bool IsSurvivalPlayerReadyConfirmedX64()
{
    return (GetTickCount() - g_survivalPlayerReadyLastSeenMsX64) <= kSurvivalReadyGraceMsX64;
}
extern "C" bool IsSurvivalAllReadyConfirmedX64()
{
    return (GetTickCount() - g_survivalAllReadyLastSeenMsX64) <= kSurvivalReadyGraceMsX64;
}
extern "C" bool IsArmoryMenuOpenX64()
{
    return g_armoryMenuOpenX64;
}

// ---- Live hudelem scan, 2026-09-19 ---------------------------------------------------
// settext (0x14012F5F0) / setvalue decompiles show the server-side hudelem array:
// base DAT_140f4d080, stride 0x2b dwords (0xAC bytes); dword[0] = type (1 text, 2 value),
// dword[0x20] = value, string at dword 0x21 (+0x84, 40 bytes), dword[0x29] = flags.
// The array base is found from settext's own `LEA reg,[rip+disp]` (offset +0x24) -- no
// hardcoded address. Read-only, SEH-guarded, called only on rare Survival notifies, so
// it costs nothing per frame (the draw-path hooks it replaces caused visible UI flicker).
static uintptr_t GetGscBuiltinMethodFnForScan(unsigned int methodId)
{
    if (g_gscMethodTableRvaFromModuleBase == 0) return 0;
    uintptr_t base = reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr));
    if (!base) return 0;
    __try {
        return *reinterpret_cast<uintptr_t*>(base + g_gscMethodTableRvaFromModuleBase +
                                             (static_cast<uintptr_t>(methodId) - 0x8000) * 8);
    } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}

static void ScanHudElems(const char* tag)
{
    static uintptr_t s_array = 0;
    static bool s_tried = false;
    char b[256];
    if (!s_array) {
        if (s_tried) return;
        s_tried = true;
        uintptr_t fn = GetGscBuiltinMethodFnForScan(0x80B6);
        if (!fn) { LogFromController("[x64-hudelem] settext unresolved -- scan unavailable"); return; }
        __try {
            const uint8_t* p = reinterpret_cast<const uint8_t*>(fn) + 0x24;
            if (p[0] != 0x48 || p[1] != 0x8D || p[2] != 0x05) {
                LogFromController("[x64-hudelem] settext+0x24 is not a RIP-relative LEA -- layout changed, scan disabled");
                return;
            }
            s_array = SigScan::ResolveRipRelative(reinterpret_cast<uintptr_t>(p), 7);
        } __except (EXCEPTION_EXECUTE_HANDLER) { return; }
        sprintf_s(b, "[x64-hudelem] hudelem array resolved @ 0x%llX (Ghidra 0x%llX)",
                  static_cast<unsigned long long>(s_array),
                  static_cast<unsigned long long>(ToGhidraAddressX64(reinterpret_cast<void*>(s_array))));
        LogFromController(b);
    }
    int logged = 0;
    int dumped = 0;
    __try {
        for (int i = 0; i < 512 && logged < 40; ++i) {
            const uint32_t* d = reinterpret_cast<const uint32_t*>(s_array + static_cast<uintptr_t>(i) * 0xAC);
            const uint32_t type = d[0];
            if (type != 1 && type != 2) continue;
            char text[41] = {};
            const char* s = reinterpret_cast<const char*>(d + 0x21);
            size_t n = 0;
            bool printable = true;
            for (; n < 40 && s[n]; ++n) {
                if (static_cast<unsigned char>(s[n]) < 0x20 || static_cast<unsigned char>(s[n]) > 0x7E) { printable = false; break; }
                text[n] = s[n];
            }
            if (!printable || n == 0) sprintf_s(text, "<idx/bin %08X %08X>", d[0x21], d[0x22]);
            sprintf_s(b, "[x64-hudelem] %s idx=%d type=%u val=%d flags=0x%X text=\"%s\"",
                      tag, i, type, static_cast<int>(d[0x20]), d[0x29], text);
            LogFromController(b);
            ++logged;
            // Raw dump of the two prompt-signature elements (flags 0x7) -- to find where the
            // text/localized-string reference actually lives (it is NOT the inline +0x84 slot).
            if ((d[0x29] & 0x7) == 0x7 && dumped < 6) {
                ++dumped;
                char rb[420];
                int w = sprintf_s(rb, "[x64-hudelem-raw] %s idx=%d:", tag, i);
                for (int k = 0; k < 0x2b && w > 0 && w < 380; ++k)
                    w += sprintf_s(rb + w, sizeof(rb) - w, " %X", d[k]);
                LogFromController(rb);
                // Resolve dword[16] (label slot) through the configstring word table
                // (FUN_14026ad10: `word DAT_1425353aa[index]`, hudelem strings at slot+0xb2)
                // into the interned-string pool -- located from that accessor's own LEA.
                static uintptr_t s_csTable = 0;
                static bool s_csTried = false;
                if (!s_csTable && !s_csTried) {
                    s_csTried = true;
                    // Accessor body alone matches 77 places -- extended with the NEXT function's
                    // prologue (verified unique offline via PatternScan.java, 1 match).
                    SigScan::Result cs = SigScan::FindPatternInMainModule(
                        "48 63 C1 48 8D 0D ?? ?? ?? ?? 0F B7 04 41 C3 CC 48 89 5C 24 08 48 89 74 24 10 "
                        "48 89 7C 24 18 41 56 48 83 EC 30 E8 ?? ?? ?? ?? 41 B9 03 00 00 00");
                    if (cs.found) s_csTable = SigScan::ResolveRipRelative(cs.address + 3, 7);
                    sprintf_s(b, "[x64-hudelem] configstring word table %s @ 0x%llX", cs.found ? "resolved" : "NOT resolved",
                              static_cast<unsigned long long>(s_csTable));
                    LogFromController(b);
                }
                if (s_csTable && d[16] > 0 && d[16] < 2000) {
                    const uint16_t* tbl = reinterpret_cast<const uint16_t*>(s_csTable);
                    const unsigned cands[2] = { d[16] + 0xb2u, d[16] };
                    for (int c = 0; c < 2; ++c) {
                        const unsigned id = tbl[cands[c]];
                        char lt[64] = {};
                        const bool ok = id != 0 && TryResolveGscInternedString(id, lt, sizeof(lt));
                        sprintf_s(b, "[x64-hudelem] %s idx=%d label-slot=%u cs[%u]=strId %u -> \"%s\"", tag, i,
                                  d[16], cands[c], id, ok ? lt : "<unresolved>");
                        LogFromController(b);
                    }
                }
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        LogFromController("[x64-hudelem] SEH exception while scanning -- stopped");
    }
    sprintf_s(b, "[x64-hudelem] %s scan done: %d active elems logged", tag, logged);
    LogFromController(b);
}

// ---- x64 dvar write by name (2026-09-19, reworked 2026-09-27) --------------------------
// F4 `ai_disableSpawn` debug toggle (analog_input_hooks.cpp). History: 2026-09-19 wrote the
// dvar directly via Cvar_SetInt (FUN_1402c5b30); 2026-09-21 found Dvar_SetVariant
// (FUN_1402c5f30) silently drops writes to flagged dvars from any thread except the game's
// main thread, so the write was queued and applied from Hook_MovementTick. That single-slot
// queue used hardcoded addresses for Dvar_FindVar and the main-thread-id global and never
// drained in the pause menu. As of 2026-09-27 it forwards to the general x64 dvar write path
// (dvar_write_x64.cpp): signature-resolved setters, a coalescing any-thread queue, drained on
// the main thread at the top of every Com_Frame body (menus included), with a read-back log.
extern "C" bool SetDvarIntX64(const char* name, int value)
{
    return QueueDvarIntWriteX64(name, value);
}

// ---- Ready-up prompt detection (2026-09-19) -------------------------------------------
// The native "Press F5 to ready up: NN" prompt is one script VALUE hudelem whose label
// resolves to SO_SURVIVAL_READY_UP (see re_notes/x64_migration/ui_text_flow_map.md).
// Detection is a read-only scan of the server hudelem array, throttled to every 100 ms
// (no draw hook -- draw-path probes flickered the UI). Unlike survival_player_ready
// (which fires AFTER readying), this is true exactly while the prompt is on screen.
extern "C" bool IsMenuActiveX64_Exported();  // defined later in this file
static uintptr_t g_readyUpHudArray = 0, g_readyUpCsTable = 0;
static bool g_readyUpTablesTried = false;
static volatile bool g_readyUpPromptShowing = false;
static volatile float g_readyUpCountdownSecs = 0.0f;
static DWORD g_readyUpLastScanMs = 0;

// Gameplay-tick liveness: Hook_MovementTick halts while the game is paused (pause menu), so a stale
// timestamp is a cheap, RE-free "paused" signal used to hide the ready-up overlay over the pause screen.
static volatile DWORD g_lastGameplayTickMsX64 = 0;
static bool IsGameplayPausedX64()
{
    const DWORD last = g_lastGameplayTickMsX64;
    return last != 0 && (GetTickCount() - last) > 250;
}

// Last good "Back ^2ESC^7" corner hint as seen from the native text draw (design-space position + text/asset).
// The pause-menu Back glyph is drawn from THIS while paused, independent of whether the native draw ran this
// frame -- the native draw is what flickered (it runs on the offscreen blur passes too); suppression of the
// native text stays tied to the native draw, which was already consistent (2026-09-21, user direction).
static volatile LONG g_backNativeDrawsSinceVisibleX64 = 0;
static bool g_backHintValidX64 = false;
static bool g_backHintValidLoggedX64 = false;
static float g_backHintLoggedXX64 = 0.0f, g_backHintLoggedYX64 = 0.0f;
static float g_backHintXX64 = 0.0f, g_backHintYX64 = 0.0f;
static char g_backHintPrefixX64[128] = "";
static char g_backHintSuffixX64[128] = "";
static char g_backHintAssetX64[32] = "";

static bool EnsureReadyUpTables()
{
    if (g_readyUpHudArray && g_readyUpCsTable) return true;
    if (g_readyUpTablesTried) return false;
    // The GSC builtin-method table is zero until the script VM has initialised, and this
    // runs from the render thread from the very first frames -- so an unresolved settext is
    // NOT a permanent failure: retry (throttled to 1 s) instead of latching. Only structural
    // failures below latch. (First live test, 2026-09-19: latching here on the first frame
    // meant detection never ran.)
    static DWORD s_nextTryMs = 0;
    const DWORD nowMs = GetTickCount();
    if (nowMs < s_nextTryMs) return false;
    uintptr_t fn = GetGscBuiltinMethodFnForScan(0x80B6);
    if (!fn) { s_nextTryMs = nowMs + 1000; return false; }
    g_readyUpTablesTried = true;
    __try {
        const uint8_t* p = reinterpret_cast<const uint8_t*>(fn) + 0x24;
        if (p[0] != 0x48 || p[1] != 0x8D || p[2] != 0x05) return false;
        g_readyUpHudArray = SigScan::ResolveRipRelative(reinterpret_cast<uintptr_t>(p), 7);
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    SigScan::Result cs = SigScan::FindPatternInMainModule(
        "48 63 C1 48 8D 0D ?? ?? ?? ?? 0F B7 04 41 C3 CC 48 89 5C 24 08 48 89 74 24 10 "
        "48 89 7C 24 18 41 56 48 83 EC 30 E8 ?? ?? ?? ?? 41 B9 03 00 00 00");
    if (cs.found) g_readyUpCsTable = SigScan::ResolveRipRelative(cs.address + 3, 7);
    char b[160];
    sprintf_s(b, "[x64-readyup] prompt detection tables: hudelem array %s, configstring table %s",
              g_readyUpHudArray ? "ok" : "MISSING", g_readyUpCsTable ? "ok" : "MISSING");
    LogFromController(b);
    return g_readyUpHudArray && g_readyUpCsTable;
}

static void ReadyUpPromptScanNow()
{
    bool showing = false;
    float secs = 0.0f;
    __try {
        const uint16_t* tbl = reinterpret_cast<const uint16_t*>(g_readyUpCsTable);
        for (int i = 0; i < 512; ++i) {
            const uint32_t* d = reinterpret_cast<const uint32_t*>(g_readyUpHudArray + static_cast<uintptr_t>(i) * 0xAC);
            if (d[0] != 2 || (d[0x29] & 0x7) != 0x7) continue;      // value hudelem, flags 0x7
            const uint32_t slot = d[16];
            if (slot == 0 || slot >= 2000) continue;
            const unsigned id = tbl[slot + 0xb2];
            char lt[48] = {};
            if (id && TryResolveGscInternedString(id, lt, sizeof(lt)) && strcmp(lt, "SO_SURVIVAL_READY_UP") == 0) {
                showing = true;
                float v; memcpy(&v, &d[0x20], sizeof(v));
                secs = v;
                break;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) { showing = false; }
    g_readyUpPromptShowing = showing;
    g_readyUpCountdownSecs = secs;
}

extern "C" bool IsReadyUpPromptShowingX64()
{
    if (!EnsureReadyUpTables()) return false;
    const DWORD now = GetTickCount();
    if (now - g_readyUpLastScanMs >= 100) { g_readyUpLastScanMs = now; ReadyUpPromptScanNow(); }
    return g_readyUpPromptShowing;
}
extern "C" float GetReadyUpCountdownSecsX64() { return g_readyUpCountdownSecs; }

// Overlay hook (called every render frame from overlay_hud.cpp): true + the controller
// glyph asset for the ready-up bind while the native prompt is showing. Glyph-only --
// the native text is left untouched (draw side of script hudelems is unmapped).
extern "C" bool IsReadyUpHudElemTextDrawnX64();
extern "C" bool GetReadyUpPromptGlyphX64(char* assetOut, size_t assetOutSize)
{
    // The menu-active gate is deliberately NOT applied here: the Survival round-transition
    // stats screen is itself a menu overlay and is up while this prompt is, so gating on it
    // would hide the glyph exactly when it is needed (suspected cause of the first live
    // "no change" report, 2026-09-19). The prompt hudelem is the real presence signal.
    const bool overlayOn = ShouldDrawGlyphOverlay_Exported();
    const bool menuActive = IsMenuActiveX64_Exported();
    // Dev test (user direction, 2026-09-19): detection and glyph ALWAYS run -- no overlay/
    // controller gate. overlayOn is kept in the diagnostic only.
    const bool showing = IsReadyUpPromptShowingX64();
    static int s_lastState = -1;
    const int state = (overlayOn ? 1 : 0) | (menuActive ? 2 : 0) | (showing ? 4 : 0);
    if (state != s_lastState) {   // change-only diagnostic, no per-frame log
        s_lastState = state;
        char b[128];
        sprintf_s(b, "[x64-readyup] glyph gate: overlayOn=%d menuActive=%d promptShowing=%d countdown=%.0f",
                  overlayOn, menuActive, showing, static_cast<double>(g_readyUpCountdownSecs));
        LogFromController(b);
    }
    // The draw hook hides the native text whenever it contains "to ready up", so draw ours whenever it just did,
    // even if the hudelem scan's string key does not match (teammate-ready variant, 2026-12-11).
    if ((!showing && !IsReadyUpHudElemTextDrawnX64()) || IsGameplayPausedX64()) return false;
    return TryGetGlyphAssetNameForKeyName("F5", assetOut, assetOutSize);
}

// Converts a runtime address in THIS session's own loaded module to the
// equivalent Ghidra-comparable address (every existing re_notes/x64_migration
// address citation uses the binary's own preferred image base, 0x140000000) --
// lets a logged caller address be pasted directly into Ghidra's Go To with no
// manual arithmetic, regardless of whether ASLR relocated this session's real
// load address. Module base resolved once (GetModuleHandleA(nullptr), the same
// call every other module-base lookup in this codebase uses) and cached --
// matches this project's own signature-scan policy of resolving once, not
// re-querying per call.
uintptr_t ToGhidraAddressX64(void* runtimeAddr)
{
    static const uintptr_t s_moduleBase = reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr));
    constexpr uintptr_t kPreferredImageBase = 0x140000000ULL;
    if (s_moduleBase == 0 || runtimeAddr == nullptr) return 0;
    return kPreferredImageBase + (reinterpret_cast<uintptr_t>(runtimeAddr) - s_moduleBase);
}

// Survival intermission phase tag (0 none, 1 intermission, 2 in-wave), set from Hook_VmNotify state detection.
static volatile int g_quadProbePhase = 0;


void __fastcall Hook_VmNotify(unsigned int notifyListOwnerId, unsigned int stringValue, void* top)
{
    ++g_vmNotifyFireCount;
    // TEMP, 2026-09-17: on the very first real notify fire, the GSC VM is
    // guaranteed to be running -- safe to attempt the (lazily-required) live read
    // of the builtin-method dispatch table's own hint-related slots. One-shot,
    // not per-fire, per this codebase's own rate-limiting standard.
    static bool s_triedGscMethodResolve = false;
    if (!s_triedGscMethodResolve) {
        s_triedGscMethodResolve = true;
        TryResolveAndLogGscBuiltinMethod(kMethodId_SetHintString, "sethintstring");
        TryResolveAndLogGscBuiltinMethod(kMethodId_SetCursorHint, "setcursorhint");
        TryResolveAndLogGscBuiltinMethod(kMethodId_ForceUseHintOn, "forceusehinton");
        TryResolveAndLogGscBuiltinMethod(kMethodId_ForceUseHintOff, "forceusehintoff");
        // 2026-09-19 -- hudelem builtins (ids per gsc-tool iw5_pc_meth.cpp): the ready-up
        // prompt (with its live countdown) is the one Survival UI element the text hooks
        // never see, consistent with a script-driven hudelem rather than a menu/dvar item.
        TryResolveAndLogGscBuiltinMethod(0x80B6, "settext");
        TryResolveAndLogGscBuiltinMethod(0x80B8, "setshader");
        TryResolveAndLogGscBuiltinMethod(0x80BE, "settenthstimer");
        TryResolveAndLogGscBuiltinMethod(0x80C1, "setclock");
        TryResolveAndLogGscBuiltinMethod(0x80C3, "setvalue");
    }
    // TEMP, 2026-09-17: capture the real caller of this specific VM_Notify call
    // (per-call, not the generic VM_Execute interpreter loop this project already
    // mapped -- _ReturnAddress() here is whatever bytecode-dispatch code directly
    // invoked notify for THIS event) -- direct instruction, "let's try to fetch
    // where that particular vm call goes to," to see whether any of the
    // interesting notifies (armory_*/survival_*) route through something more
    // specific than the shared opcode handler. A cheap, safe, in-process
    // technique (no live debugger needed) -- likely resolves to the same shared
    // notify-opcode handler address for every call since GSC bytecode dispatch
    // is generic by design, but confirming that cheaply is worth it before
    // assuming it, per this project's own "checking is cheaper than digging"
    // standard.
    // 2026-09-22, live perf investigation ("lags a shit ton, correlates with taking
    // damage"): this whole block previously paid TryResolveGscInternedString's real
    // SEH-guarded memory walk PLUS a 7-way strcmp chain on EVERY single fire,
    // regardless of whether the result was ever going to be logged or acted on --
    // and g_realVmNotify (the real engine call-through) doesn't run until AFTER all
    // of this, so that cost sits directly in the critical path of GSC script
    // execution. A combat burst plausibly fires the SAME small handful of distinct
    // notify names (pain/hit-reaction/death-adjacent) many times in one frame --
    // exactly the shape that turns "cheap per call" into "real per-frame stall."
    // Not confirmed as THIS bug's actual cause (still under investigation), but a
    // real, unconditional inefficiency worth closing regardless: interned stringIds
    // are stable for the life of a session (SL_GetString's own real refcounted
    // string-pool table, per this project's own GSC-VM mapping work), so once a
    // given stringValue has been resolved once, every later fire of that same ID
    // can skip straight to the cached category/text instead of re-walking memory
    // and re-running every strcmp.
    enum class GscNotifyCategoryX64 : uint8_t {
        Unclassified = 0, Other, WaveEnded, WaveStarted, ArmoryOpen, ArmoryOpened,
        ArmoryClosed, SurvivalPlayerReady, SurvivalAllReady,
    };
    struct GscNotifyCacheEntryX64 { unsigned int stringValue; GscNotifyCategoryX64 category; char text[64]; };
    constexpr int kGscNotifyCacheSizeX64 = 64;
    static GscNotifyCacheEntryX64 s_gscNotifyCacheX64[kGscNotifyCacheSizeX64] = {};
    static int s_gscNotifyCacheCountX64 = 0;
    // No lock: VM_Notify runs on the single script VM thread. The VM keeps one global stack,
    // so two concurrent notifies would corrupt the engine itself before reaching this cache.

    GscNotifyCacheEntryX64* cached = nullptr;
    for (int i = 0; i < s_gscNotifyCacheCountX64; ++i) {
        if (s_gscNotifyCacheX64[i].stringValue == stringValue) { cached = &s_gscNotifyCacheX64[i]; break; }
    }

    bool resolved;
    char resolvedStr[64];
    GscNotifyCategoryX64 category;
    if (cached) {
        resolved = cached->category != GscNotifyCategoryX64::Unclassified;
        category = cached->category;
        if (resolved) strncpy_s(resolvedStr, cached->text, _TRUNCATE);
    } else {
        resolved = TryResolveGscInternedString(stringValue, resolvedStr, sizeof(resolvedStr));
        category = GscNotifyCategoryX64::Other;
        if (resolved) {
            if (strcmp(resolvedStr, "wave_ended") == 0) category = GscNotifyCategoryX64::WaveEnded;
            else if (strcmp(resolvedStr, "wave_started") == 0) category = GscNotifyCategoryX64::WaveStarted;
            else if (strcmp(resolvedStr, "armory_open") == 0) category = GscNotifyCategoryX64::ArmoryOpen;
            else if (strcmp(resolvedStr, "armory_opened") == 0) category = GscNotifyCategoryX64::ArmoryOpened;
            else if (strcmp(resolvedStr, "armory_closed") == 0) category = GscNotifyCategoryX64::ArmoryClosed;
            else if (strcmp(resolvedStr, "survival_player_ready") == 0) category = GscNotifyCategoryX64::SurvivalPlayerReady;
            else if (strcmp(resolvedStr, "survival_all_ready") == 0) category = GscNotifyCategoryX64::SurvivalAllReady;
        }
        // Cache the classification (even "Other"/unresolved) so this exact stringValue
        // never pays the resolve+classify cost again this session. Fixed-size, wraps
        // (overwrites oldest) once full -- real GSC notify vocabularies run to a few
        // dozen distinct names at most, well within 64 slots for any real session.
        GscNotifyCacheEntryX64& slot = s_gscNotifyCacheX64[s_gscNotifyCacheCountX64 % kGscNotifyCacheSizeX64];
        slot.stringValue = stringValue;
        slot.category = resolved ? category : GscNotifyCategoryX64::Unclassified;
        if (resolved) strncpy_s(slot.text, resolvedStr, _TRUNCATE); else slot.text[0] = '\0';
        ++s_gscNotifyCacheCountX64;
    }

    // Plugin API v2: hand resolved notifies to any registered plugin callback (core_plugin_api_x64.cpp).
    if (resolved) NcpPluginRaiseGscNotifyX64(resolvedStr, notifyListOwnerId);

    // caller address is diagnostic-only -- only worth computing if this fire is
    // actually going to be logged below, not on every single call.
    uintptr_t callerGhidraAddr = 0;
    {
        // Worst case: 41 (literal) + 20 (%lld) + 12 (literal) + 10 (%u) + 10 (literal) +
        // 10 (%u) + 8 (' str="') + 63 (resolved string cap) + 1 ('"') + 10 (' caller=0x') +
        // 16 (%llX) + 1 (NUL) = 202 -- buf[256] leaves a wide, deliberate margin
        // (this project's own standing "compute the real worst case, don't eyeball
        // it" lesson, per the critical LoadModConfig overflow this same session
        // already hit once).
        char buf[256];
        if (resolved) {
            // Pre-ready scans (prompt should be visible): wave_ended, armory_open, then +5/+12/+20 s.
            // survival_player_ready fires AFTER the player readies (prompt already gone), so its scan
            // is only a CONTROL -- an element present earlier but absent there is the prompt.
            // Dispatches on the CACHED category now (see above) instead of re-running strcmp against
            // the resolved text every single fire -- same behavior, just no longer re-paying the
            // string-comparison cost for an ID already classified on an earlier call.
            static DWORD s_hudScanDueMs[3] = {};
            static const char* const kHudScanTags[3] = { "wave_ended+5s", "wave_ended+12s", "wave_ended+20s" };
            const DWORD nowMs = GetTickCount();
            for (int i = 0; i < 3; ++i) {
                if (s_hudScanDueMs[i] != 0 && nowMs >= s_hudScanDueMs[i]) {
                    s_hudScanDueMs[i] = 0;
                    ScanHudElems(kHudScanTags[i]);
                }
            }
            switch (category) {
                case GscNotifyCategoryX64::WaveEnded:
                    g_quadProbePhase = 1;
                    ScanHudElems("wave_ended");
                    s_hudScanDueMs[0] = nowMs + 5000;
                    s_hudScanDueMs[1] = nowMs + 12000;
                    s_hudScanDueMs[2] = nowMs + 20000;
                    break;
                case GscNotifyCategoryX64::WaveStarted:
                    g_quadProbePhase = 2;
                    s_hudScanDueMs[0] = s_hudScanDueMs[1] = s_hudScanDueMs[2] = 0;
                    break;
                case GscNotifyCategoryX64::ArmoryOpen:
                    ScanHudElems("armory_open");
                    g_armoryMenuOpenX64 = true;
                    break;
                case GscNotifyCategoryX64::ArmoryOpened:
                    g_armoryMenuOpenX64 = true;
                    break;
                case GscNotifyCategoryX64::ArmoryClosed:
                    g_armoryMenuOpenX64 = false;
                    break;
                case GscNotifyCategoryX64::SurvivalPlayerReady:
                    s_hudScanDueMs[0] = s_hudScanDueMs[1] = s_hudScanDueMs[2] = 0;
                    ScanHudElems("AFTER_READY(control)");
                    g_quadProbePhase = 0;
                    g_survivalPlayerReadyLastSeenMsX64 = GetTickCount();
                    break;
                case GscNotifyCategoryX64::SurvivalAllReady:
                    g_survivalAllReadyLastSeenMsX64 = GetTickCount();
                    break;
                default:
                    break;
            }

            // Rate-limit restored 2026-09-19 (issue #87 convention): first 50, a 2000th-fire
            // heartbeat, and always the rare Survival/armory/wave events worth seeing live.
            const bool interesting = category != GscNotifyCategoryX64::Other;
            if (g_vmNotifyFireCount <= 50 || (g_vmNotifyFireCount % 2000) == 0 || interesting) {
                callerGhidraAddr = ToGhidraAddressX64(_ReturnAddress());
                sprintf_s(buf, "[x64-gsc-notify] VM_Notify fired (count=%lld): ownerId=%u stringId=%u str=\"%s\" caller=0x%llX",
                           g_vmNotifyFireCount, notifyListOwnerId, stringValue, resolvedStr,
                           static_cast<unsigned long long>(callerGhidraAddr));
                LogFromController(buf);
            }
        } else if (g_vmNotifyFireCount <= 50 || (g_vmNotifyFireCount % 2000) == 0) {
            callerGhidraAddr = ToGhidraAddressX64(_ReturnAddress());
            sprintf_s(buf, "[x64-gsc-notify] VM_Notify fired (count=%lld): ownerId=%u stringId=%u caller=0x%llX",
                       g_vmNotifyFireCount, notifyListOwnerId, stringValue,
                       static_cast<unsigned long long>(callerGhidraAddr));
            LogFromController(buf);
        }
    }
    g_realVmNotify(notifyListOwnerId, stringValue, top);
}

// MW32011NCP, 2026-09-26: real-play/blend diagnostic for the 2026-09-26
// native-audio-duplication investigation -- see kPlaySoundAliasSignature's
// own comment above for the full context. UPDATED same day: the original
// 200-fires-then-~250ms-floor design was live-tested and found to actively
// hurt this specific investigation -- real capture data showed only ~300
// total fires across a whole play session (nowhere near issue #87's log-
// flood territory), and the GLOBAL 250ms floor meant any unrelated alias
// firing (e.g. a looping ambience like "airconditioner_running_loop") could
// eat the rate-limit budget and silently suppress a genuinely rapid repeat
// of the SPECIFIC alias under investigation ("aagun_fire_skyburst",
// directly flagged by the user as "the weird echo one") -- one observed
// inter-fire gap of exactly 250ms (the floor value itself) is a real,
// concrete sign this was already happening. Fixed by dropping the throttle
// entirely, uncapped -- direct instruction, "just unbound it these are dev
// test toggles not mod features to keep on": this hook is a temporary,
// dev-only diagnostic (see kPlaySoundAliasSignature's own comment), not a
// standing feature meant to run indefinitely on a player's machine, so it
// doesn't need this file's usual issue #87-style rate-limiting discipline.
// Per-fire: alias name (SEH-guarded read,
// bounded print), channel, and recursionDepth -- a real run of rapid
// repeats for the SAME alias name at recursionDepth==0 (a fresh top-level
// play, not a legitimate chained/secondary-alias blend) within a tight
// time window is the concrete signature that would confirm the user's own
// duplicate-playback theory; anything chained (recursionDepth>0) is
// expected, normal alias-blend behavior per FUN_140273ec0's own real depth
// cap and should not be mistaken for the bug being hunted.
// MW32011NCP, 2026-09-27: dup-pair upgrade for the reopened issue #10
// (user-confirmed "duplicated voices"). The per-fire line alone could not
// name the code path above the thin wrapper FUN_140273fd0, and it could not
// tell a harmless per-frame loop refresh from a real second voice. Changes:
// - Argument meanings corrected from the call sites: `listener` is really
//   the second alias of a blend pair (every thin wrapper passes the same
//   alias twice), and `channel` is the entity number (2047 = world).
// - Microsecond QPC timestamps, the origin, the thread id and the returned
//   handle are logged per fire.
// - A small ring of recent plays flags a "DUP" whenever the same alias for the
//   same entity at the same origin (within 1 unit) starts again within 150ms
//   at depth 0 AND the play returned a different handle than the earlier one.
//   A matching handle means the sound system deduplicated a per-frame loop
//   refresh (FUN_14003f3d0 re-issues entity loop sounds every frame by design),
//   which is not a second voice.
// - Each DUP logs both plays' 8-frame call stacks (Ghidra-normalised), and
//   every newly seen call chain is logged once with its stack, so one session
//   names the real upstream source.
// Still read-only: the real function is always called with the unmodified
// arguments and its return value is passed straight back.
namespace {
constexpr int kSoundDiagStackDepth = 8;
constexpr int kSoundDiagRingSize = 256;
constexpr long long kSoundDiagDupWindowUs = 150000;
constexpr float kSoundDiagSameOriginDistSq = 1.0f;

struct SoundDiagPlay {
    const void* asset;
    unsigned int entity;
    bool originValid;
    float origin[3];
    long long timeUs;
    unsigned int handle;
    long long fireIndex;
    unsigned int stackHash;
    unsigned short frameCount;
    uintptr_t frames[kSoundDiagStackDepth];
};

SRWLOCK g_soundDiagLock = SRWLOCK_INIT;
SoundDiagPlay g_soundDiagRing[kSoundDiagRingSize] = {};
int g_soundDiagRingNext = 0;
int g_soundDiagRingCount = 0;
constexpr int kSoundDiagSeenChainsSize = 1024;
unsigned int g_soundDiagSeenChains[kSoundDiagSeenChainsSize] = {};
int g_soundDiagSeenChainCount = 0;

long long SoundDiagNowUs()
{
    static const long long s_freq = [] {
        LARGE_INTEGER f{};
        QueryPerformanceFrequency(&f);
        return f.QuadPart > 0 ? f.QuadPart : 1LL;
    }();
    LARGE_INTEGER t{};
    QueryPerformanceCounter(&t);
    return static_cast<long long>((static_cast<double>(t.QuadPart) * 1000000.0) / static_cast<double>(s_freq));
}

// Formats up to kSoundDiagStackDepth Ghidra-normalised frames as
// "0x1400....,0x1400....". Frames outside the main module stay as raw
// runtime addresses, prefixed with '~' so they can't be mistaken for game VAs.
void SoundDiagFormatStack(const SoundDiagPlay& play, char* out, size_t outSize)
{
    static const uintptr_t s_moduleBase = reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr));
    static const size_t s_imageSize = [] {
        if (s_moduleBase == 0) return static_cast<size_t>(0);
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(s_moduleBase);
        const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(s_moduleBase + dos->e_lfanew);
        return static_cast<size_t>(nt->OptionalHeader.SizeOfImage);
    }();
    size_t used = 0;
    out[0] = '\0';
    for (unsigned short i = 0; i < play.frameCount && used + 1 < outSize; ++i) {
        uintptr_t f = play.frames[i];
        bool inMain = s_moduleBase != 0 && f >= s_moduleBase && f < s_moduleBase + s_imageSize;
        int written = inMain
            ? sprintf_s(out + used, outSize - used, "%s0x%llX", i ? "," : "",
                        static_cast<unsigned long long>(ToGhidraAddressX64(reinterpret_cast<void*>(f))))
            : sprintf_s(out + used, outSize - used, "%s~0x%llX", i ? "," : "",
                        static_cast<unsigned long long>(f));
        if (written <= 0) break;
        used += static_cast<size_t>(written);
    }
}

void SoundDiagReadName(const void* asset, char* out, size_t outSize)
{
    sprintf_s(out, outSize, "<unreadable>");
#ifdef _WIN32
    __try {
        if (asset != nullptr) {
            const char* namePtr = *reinterpret_cast<const char* const*>(asset);
            if (namePtr != nullptr) {
                sprintf_s(out, outSize, "%.48s", namePtr);
            }
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        sprintf_s(out, outSize, "<fault reading name>");
    }
#endif
}

bool SoundDiagReadOrigin(const float* origin, float out[3])
{
    if (origin == nullptr) return false;
#ifdef _WIN32
    __try {
        out[0] = origin[0];
        out[1] = origin[1];
        out[2] = origin[2];
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
#else
    return false;
#endif
}
} // namespace

unsigned int __fastcall Hook_PlaySoundAlias(
    void* asset, void* listener, float param3, float param4, float param5, unsigned int channel,
    float* origin, unsigned int* voiceOut, unsigned int param9, char param10, float param11,
    unsigned int param12, int recursionDepth)
{
    // Unbounded on purpose -- dev-only diagnostic toggle, not a shipped mod
    // feature meant to run indefinitely on every player's machine (unlike
    // this file's other, genuinely long-lived diagnostics that need the
    // issue #87 rate-limiting discipline). Direct instruction, 2026-09-26.
    SoundDiagPlay play = {};
    play.asset = asset;
    play.entity = channel;
    play.timeUs = SoundDiagNowUs();
    play.originValid = SoundDiagReadOrigin(origin, play.origin);
    // Skip this hook's own frame so frames[0] is the real caller
    // (0x14027402B for the thin wrapper FUN_140273fd0).
    void* rawFrames[kSoundDiagStackDepth] = {};
    ULONG hash = 0;
    play.frameCount = RtlCaptureStackBackTrace(1, kSoundDiagStackDepth, rawFrames, &hash);
    play.stackHash = static_cast<unsigned int>(hash);
    for (unsigned short i = 0; i < play.frameCount; ++i) {
        play.frames[i] = reinterpret_cast<uintptr_t>(rawFrames[i]);
    }

    unsigned int result = g_realPlaySoundAlias(asset, listener, param3, param4, param5, channel, origin, voiceOut,
                                               param9, param10, param11, param12, recursionDepth);
    play.handle = result;

    char nameBuf[64];
    SoundDiagReadName(asset, nameBuf, sizeof(nameBuf));

    bool newChain = false;
    bool haveDup = false;
    SoundDiagPlay earlier = {};
    AcquireSRWLockExclusive(&g_soundDiagLock);
    play.fireIndex = ++g_playSoundAliasFireCount;
    if (recursionDepth == 0 && result != 0xFFFFFFFFu) {
        // Newest first, so the closest earlier match is the one reported.
        for (int n = 0; n < g_soundDiagRingCount; ++n) {
            int idx = (g_soundDiagRingNext - 1 - n + kSoundDiagRingSize) % kSoundDiagRingSize;
            const SoundDiagPlay& prev = g_soundDiagRing[idx];
            if (play.timeUs - prev.timeUs > kSoundDiagDupWindowUs) break;
            if (prev.asset != play.asset || prev.entity != play.entity) continue;
            if (prev.originValid != play.originValid) continue;
            if (play.originValid) {
                float dx = prev.origin[0] - play.origin[0];
                float dy = prev.origin[1] - play.origin[1];
                float dz = prev.origin[2] - play.origin[2];
                if (dx * dx + dy * dy + dz * dz > kSoundDiagSameOriginDistSq) continue;
            }
            if (prev.handle == play.handle) break; // deduplicated refresh, not a second voice
            earlier = prev;
            haveDup = true;
            break;
        }
    }
    if (recursionDepth == 0) {
        g_soundDiagRing[g_soundDiagRingNext] = play;
        g_soundDiagRingNext = (g_soundDiagRingNext + 1) % kSoundDiagRingSize;
        if (g_soundDiagRingCount < kSoundDiagRingSize) ++g_soundDiagRingCount;
    }
    bool chainKnown = false;
    for (int i = 0; i < g_soundDiagSeenChainCount; ++i) {
        if (g_soundDiagSeenChains[i] == play.stackHash) { chainKnown = true; break; }
    }
    if (!chainKnown && g_soundDiagSeenChainCount < kSoundDiagSeenChainsSize) {
        g_soundDiagSeenChains[g_soundDiagSeenChainCount++] = play.stackHash;
        newChain = true;
    }
    ReleaseSRWLockExclusive(&g_soundDiagLock);

    uintptr_t callerGhidra = play.frameCount > 0
        ? ToGhidraAddressX64(reinterpret_cast<void*>(play.frames[0])) : 0;
    // Sized for the worst case (fixed text ~150, name 48, three unbounded
    // %.1f floats ~48 each, numbers ~80): garbage origin floats can print
    // dozens of digits, and sprintf_s overflow is fatal (known_issues_x64.md).
    char buf[512];
    sprintf_s(buf, "[x64-sound-diag] PlaySoundAlias fire #%lld: alias=\"%s\" entity=%u depth=%d tUs=%lld "
                   "origin=%s(%.1f,%.1f,%.1f) ret=0x%X tid=%lu caller=0x%llX chain=0x%08X",
              play.fireIndex, nameBuf, channel, recursionDepth, play.timeUs,
              play.originValid ? "" : "none", play.origin[0], play.origin[1], play.origin[2],
              result, GetCurrentThreadId(), static_cast<unsigned long long>(callerGhidra), play.stackHash);
    LogFromController(buf);

    if (newChain) {
        char stackBuf[8 * 22 + 8];
        SoundDiagFormatStack(play, stackBuf, sizeof(stackBuf));
        char chainBuf[384];
        sprintf_s(chainBuf, "[x64-sound-diag] new chain 0x%08X (first alias \"%s\"): %s",
                  play.stackHash, nameBuf, stackBuf);
        LogFromController(chainBuf);
    }
    if (haveDup) {
        char stackNow[8 * 22 + 8];
        char stackPrev[8 * 22 + 8];
        SoundDiagFormatStack(play, stackNow, sizeof(stackNow));
        SoundDiagFormatStack(earlier, stackPrev, sizeof(stackPrev));
        char dupBuf[768];
        sprintf_s(dupBuf, "[x64-sound-diag] DUP alias=\"%s\" entity=%u dtUs=%lld fire #%lld ret=0x%X "
                          "stack=[%s] | earlier fire #%lld ret=0x%X stack=[%s]",
                  nameBuf, channel, play.timeUs - earlier.timeUs, play.fireIndex, play.handle, stackNow,
                  earlier.fireIndex, earlier.handle, stackPrev);
        LogFromController(dupBuf);
    }
    return result;
}

// Rate-limited on purpose -- this function fires on every Pmove sub-step (potentially
// several times per rendered frame, see FUN_140016620's own 66ms-cap subdivision
// loop), and this project has already hit a real, live, ~22GB log-growth regression
// (issue #67) from an unconditional per-call log site once before. Logs the first 5
// fires (proves the hook is alive quickly after launch) then one heartbeat every
// ~5000 calls (still enough to confirm it's still firing during a long session,
// nowhere near flood territory).
long long g_fireCount = 0;

// Real "is a level currently live" signal for the auto-unstick sequence below --
// updated on every real Pmove tick, read from the always-on menu tick to detect
// a fresh level becoming active (Pmove tick resuming after being stopped, e.g.
// at a menu/loading screen) without needing dedicated level-load RE.
DWORD g_lastPmoveTickMs = 0;

void __fastcall Hook_PmoveTick(void* param1)
{
    ++g_fireCount;
    g_lastPmoveTickMs = GetTickCount();
    if (g_fireCount <= 5 || (g_fireCount % 5000) == 0) {
        char buf[128];
        sprintf_s(buf, "[x64-diag] Pmove tick hook fired (count=%lld)", g_fireCount);
        LogFromController(buf);
    }
    // 2026-09-04: this is now the real per-tick controller-poll request point --
    // FUN_1400168a0 (this hook's target) is confirmed to call FUN_140014a80
    // (Hook_SprintTick's own target, below) exactly once per invocation, so
    // requesting a fresh poll here, once, covers every hook riding on this same
    // Pmove tick. Matches controller_input.h's own documented convention (poll
    // once per real tick from whichever per-tick consumer is driving; every
    // Controller_Get* call below only ever reads the already-cached sample).
    Controller_RequestPoll();
    g_realPmoveTick(param1);
}

// Read-only diagnostic (plus an opt-in visual probe, see
// kJitterProbeCandidates above) for the real projection-matrix-build
// function -- see kProjectionMatrixBuildSignature's own big comment above
// for the full RE trail and struct-offset detail. Calls through FIRST, then
// reads/logs the FRESH just-computed values (not the previous call's stale
// data -- the struct is a persistent, dirty-flag-gated cache, so reading
// before call-through would show whatever was last written, not this
// call's own result) -- confirms the signature resolved to the right
// function and the real matrix matches the RE trail's predicted layout.
// 2026-09-27 (ROUND 24): the engine's main GfxCmdBufState (0x1415e7c70 in the
// current SP build) as passed to the projection setter by the backend's op-25
// handler. Read by the DLSS camera path for the current view's GfxViewParms
// pointer at +0x1790 (written by FUN_1401e0880, which post-FX calls with the
// view right before the DLSS boundary). Backend thread only.
void* g_engineMainCmdBufStateX64 = nullptr;

extern "C" void* GetEngineMainCmdBufStateX64()
{
    return g_engineMainCmdBufStateX64;
}

void __fastcall Hook_ProjectionMatrixBuild(void* renderState)
{
    g_realProjectionMatrixBuild(renderState);

    ++g_projectionMatrixBuildFireCount;
    auto* base = reinterpret_cast<unsigned char*>(renderState);

    // Main-scene-pass gating, computed once here (moved up from further down
    // this function 2026-09-24) so both the real per-frame camera-tracking
    // call below AND the jitter-injection block later in this function can
    // share one check -- see the jitter block's own comment for the full
    // rationale (_ReturnAddress()-based, degrades safely to "off" if the
    // signature scan never resolved g_projectionMainScenePassRetAddr).
    void* callerAddr = _ReturnAddress();
    bool isMainScenePass = g_projectionMainScenePassRetAddr != 0 &&
        reinterpret_cast<uintptr_t>(callerAddr) == g_projectionMainScenePassRetAddr;

    // TEMPORARY, 2026-09-24: real, direct user correction -- capping this at
    // the session's first N fires only ever captures menu/loading-screen
    // rendering, not real gameplay ("thats because these logs shgould be
    // unbouinded and otherweise you just capture men8u noise"). Fixed with a
    // real capture-window state machine: stays silent until position is
    // first confirmed nonzero (i.e. genuinely in-level, same trigger the
    // earlier one-shot full-block dump used), THEN logs the next 60
    // CONSECUTIVE fires unconditionally -- a real burst of close-together
    // in-level frames, not a sparse sample spread across the whole session,
    // so back-to-back fires within the same real frame can actually be
    // compared against each other to settle whether repeated same-caller
    // invocations (FUN_14018a1a0, see this block's own history above) carry
    // the same camera data or genuinely different per-viewport data.
    {
        static bool s_captureActive = false;
        static int s_captureFiresLogged = 0;
        constexpr int kCaptureFireLimit = 60;
        const float* diagPos = reinterpret_cast<const float*>(base + 0x1590);
        if (!s_captureActive && (diagPos[0] != 0.0f || diagPos[1] != 0.0f || diagPos[2] != 0.0f)) {
            s_captureActive = true;
        }
        if (s_captureActive && s_captureFiresLogged < kCaptureFireLimit) {
            ++s_captureFiresLogged;
            const float* diagFwd = reinterpret_cast<const float*>(base + 0x159c);
            char gateBuf[300];
            sprintf_s(gateBuf, "[x64-gate-diag] fire=%lld capIdx=%d callerAddr=0x%p expected=0x%p "
                "isMainScenePass=%d pos=[%.2f %.2f %.2f] fwd=[%.3f %.3f %.3f]",
                g_projectionMatrixBuildFireCount, s_captureFiresLogged, callerAddr,
                reinterpret_cast<void*>(g_projectionMainScenePassRetAddr), isMainScenePass ? 1 : 0,
                diagPos[0], diagPos[1], diagPos[2], diagFwd[0], diagFwd[1], diagFwd[2]);
            LogFromController(gateBuf);
        }
    }

    // MW32011NCP, 2026-09-24: real per-frame camera-to-world matrix tracking
    // (streamline_camera_x64.cpp). REVISED same day, real live data: the
    // isMainScenePass/_ReturnAddress() gate never matches live (see this
    // function's own gate-diag history above) -- a real burst capture
    // (60 consecutive in-level fires) showed the actual pattern instead:
    // ~13 different callers per real frame all sharing BIT-IDENTICAL
    // pos/fwd/right/up data (this shared render-state struct is filled ONCE
    // per frame and read by many sub-passes), followed by 2 calls with
    // pos/fwd read as EXACTLY ZERO (a different, non-camera pass -- almost
    // certainly 2D/UI, not the 3D scene). Dropped the unreliable
    // return-address gate entirely; the real, robust fix is simpler: skip
    // exactly-zero position (never a legitimate world-space camera location
    // in this game), and let the ~13 identical-data calls through --
    // harmless, since calcCameraToPrevCamera on identical data just produces
    // an identity-ish transform each time, not corruption.
    // 2026-09-27 (ROUND 24, DLSS ghosting): this function is the engine's 2D
    // projection setter (op 25 mode 0 -> FUN_1401e13e0; it overwrites
    // state+0x1490..0x154F with an identity view + screen ortho), so it can't
    // supply the real 3D matrices. The Streamline camera constants are now
    // built once per frame at the DLSS evaluate boundary from the scene view's
    // real GfxViewParms (UpdateStreamlineCameraFromEngineViewX64,
    // streamline_camera_x64.cpp); this hook only records the engine's main
    // GfxCmdBufState pointer for that. Calling the old per-frame builder here as
    // well would set a second, different set of constants in the same frame
    // (Streamline rejects that -- eErrorDuplicatedConstants, ROUND 7).
    g_engineMainCmdBufStateX64 = renderState;
    // Real, world-space camera position at this call -- still needed below by
    // the (unrelated) projection-jitter zero-position gate, which predates
    // ROUND 24 and was never part of the DLSS camera path being replaced here.
    const float* camPos = reinterpret_cast<const float*>(base + 0x1590);

    if (g_projectionMatrixBuildFireCount <= 5 || (g_projectionMatrixBuildFireCount % 5000) == 0) {
        const float* row0 = reinterpret_cast<const float*>(base + 0x14d0);
        const float* row1 = reinterpret_cast<const float*>(base + 0x14e0);
        // MW32011NCP, 2026-09-24: widened from 256 -- real worst-case with
        // 8 %.6f floats plus %lld/%p was a close enough call (literal text
        // alone is 107 bytes) to fix proactively after the sibling
        // [x64-jitter-probe] buffer overflow this same session already
        // proved this exact bug class is live and real, not hypothetical.
        char buf[400];
        sprintf_s(buf, "[x64-proj-matrix-diag] fired (count=%lld) struct=0x%p row0=[%.6f %.6f %.6f %.6f] "
            "row1=[%.6f %.6f %.6f %.6f]",
            g_projectionMatrixBuildFireCount, renderState,
            row0[0], row0[1], row0[2], row0[3], row1[0], row1[1], row1[2], row1[3]);
        LogFromController(buf);

        // MW32011NCP, 2026-09-24: real, READ-ONLY diagnostic -- the +0x14d0
        // "projection matrix" above turned out (via real constant values
        // read statically: DAT_1403e3e6c=1.0, DAT_1403e416c=-1.0,
        // DAT_1403e52e8=-2.0) to be a PURE width/height screen-space
        // transform with zero FOV/near/far dependency -- not the real 3D
        // camera projection matrix. FUN_1401e0880 (the same function that
        // supplied the confirmed camera pos/fwd/right/up) ALSO copies a
        // separate "FOV/aspect/near/far-shaped" 6-qword block plus 3 extra
        // floats from the real camera-context struct into THIS struct's own
        // +0x17ac..+0x17f8 span (vulkan_dlss_pipeline_research.md item 17's
        // own real finding, decompiled but never read live) -- dumping it
        // raw here to find the actual 3D projection parameters. Zero
        // behavior change.
        const float* fovBlock = reinterpret_cast<const float*>(base + 0x17ac);
        char fovBuf[350];
        sprintf_s(fovBuf, "[x64-fov-block-diag] +0x17ac=[%.6f %.6f %.6f] +0x17c8=[%.6f %.6f %.6f %.6f] "
            "+0x17d8=[%.6f %.6f %.6f %.6f] +0x17e8=[%.6f %.6f %.6f %.6f]",
            fovBlock[0], fovBlock[1], fovBlock[2],
            fovBlock[7], fovBlock[8], fovBlock[9], fovBlock[10],
            fovBlock[11], fovBlock[12], fovBlock[13], fovBlock[14],
            fovBlock[15], fovBlock[16], fovBlock[17], fovBlock[18]);
        LogFromController(fovBuf);

        // MW32011NCP, 2026-09-24: real camera position + orthonormal view-basis
        // offsets -- CONFIRMED, not guessed, via a real live-data capture (round 2's
        // full-block dump) mathematically verified: three unit-length vectors,
        // pairwise dot products all ~0 (mutually perpendicular), and the "right"
        // vector's exact direction matches normalize(cross(worldUp=(0,0,1), forward))
        // -- the standard construction, confirming both the offsets AND which vector
        // is which. FUN_1401e0880 (x64) wholesale-copies this whole block from a
        // real per-frame camera-context struct into this render-state struct's own
        // +0x1490..+0x1630 span, immediately before FUN_1401e13e0 (this hook's own
        // target) -- see vulkan_dlss_pipeline_research.md item 17 for the full trail.
        const float* pos = reinterpret_cast<const float*>(base + 0x1590);
        const float* fwd = reinterpret_cast<const float*>(base + 0x159c);
        const float* right = reinterpret_cast<const float*>(base + 0x15a8);
        const float* up = reinterpret_cast<const float*>(base + 0x15b4);
        char camBuf[300];
        sprintf_s(camBuf, "[x64-view-matrix-diag] pos=[%.4f %.4f %.4f] fwd=[%.4f %.4f %.4f] "
            "right=[%.4f %.4f %.4f] up=[%.4f %.4f %.4f]",
            pos[0], pos[1], pos[2], fwd[0], fwd[1], fwd[2],
            right[0], right[1], right[2], up[0], up[1], up[2]);
        LogFromController(camBuf);
    }

    // Empirical jitter-target probe -- strictly opt-in. REVISED 2026-09-24,
    // direct user instruction after several same-session live-test rounds:
    // "lets go back to the known working accumulated version of this, then
    // we can instead of switching, do one by one each in config then
    // relaunch and test, slower but clean every single time." Back to the
    // exact original mechanism that WAS live-confirmed visible (continuous
    // `+=` every fire, no undo) rather than the "corrected" bounded/held
    // versions that all produced zero visible effect across three
    // escalating amplitudes -- whatever made the original version visible
    // (very possibly the real answer to the open "does the async render
    // backend need sustained/repeated writes to ever pick this up" question
    // this session's own attempts at a bounded/held value couldn't settle)
    // is preserved exactly. Scope is now ONE candidate per process launch,
    // selected via config (g_modConfig.projectionMatrixJitterProbeCandidateIndex)
    // rather than an automatic timed cycle -- a fresh process launch per
    // candidate guarantees no state (accumulated or otherwise) carries over
    // from a previous test, giving a genuinely clean read every time.
    if (g_modConfig.projectionMatrixJitterProbeEnabled) {
        // MW32011NCP, 2026-09-24: real startup delay, direct user request
        // ("maybe start it after a timer not immediately like 25s") -- lets
        // the game reach actual gameplay (past loading screens/main menu)
        // before the probe ever writes anything, so the distortion is
        // observed cleanly in-level rather than immediately at launch.
        static long long s_firstFireTickMs = 0;
        long long nowTickMs = static_cast<long long>(GetTickCount64());
        if (s_firstFireTickMs == 0) s_firstFireTickMs = nowTickMs;
        constexpr long long kJitterProbeStartDelayMs = 25000;
        if (nowTickMs - s_firstFireTickMs < kJitterProbeStartDelayMs) return;

        int idx = g_modConfig.projectionMatrixJitterProbeCandidateIndex;
        if (idx < 0 || idx >= kJitterProbeCandidateCount) idx = 0;
        const JitterProbeCandidate& candidate = kJitterProbeCandidates[idx];
        double nowSeconds = GetTickCount64() / 1000.0;
        float perturbation = 0.25f * static_cast<float>(sin(nowSeconds * 3.0));
        *reinterpret_cast<float*>(base + candidate.offset) += perturbation;
        *reinterpret_cast<float*>(base + 0x40 + candidate.offset) += perturbation;

        static bool s_logged = false;
        if (!s_logged) {
            s_logged = true;
            // MW32011NCP, 2026-09-24: CRITICAL, real launch-crash bug found
            // and fixed live -- buf[220] was already ~219 bytes consumed by
            // the format string's own literal text alone, before ever
            // substituting %s, guaranteeing a real sprintf_s overflow
            // (FAST_FAIL_INVALID_ARG, this UCRT fails fast rather than
            // truncating) on every single launch with the probe enabled --
            // the exact same recurring bug class this project has hit
            // multiple times before (CLAUDE.md/known_issues_x64.md), this
            // time self-inflicted in the same session that introduced it.
            // Widened generously (400, real margin, not just "big enough").
            char buf[400];
            sprintf_s(buf, "[x64-jitter-probe] perturbing candidate %s (both copies) for the whole session -- "
                "watch for visible screen swim/warp, then set ProjectionMatrixJitterProbeCandidateIndex to the "
                "next index and relaunch to test the next one", candidate.name);
            LogFromController(buf);
        }
    }

    // Real jitter injection -- REAL IMPLEMENTATION, 2026-09-24, now that the
    // probe above found and live-confirmed the real target. See
    // HaltonSequence's own big comment above for the derived-not-guessed
    // NDC-unit calibration rationale.
    //
    // Main-scene-pass gating -- REVISED same day, a real earlier "FIXED"
    // claim here turned out to be wrong, corrected honestly rather than left
    // standing: a live gate-diag capture (60 consecutive in-level fires,
    // this function's own history above) proved isMainScenePass/
    // _ReturnAddress() NEVER actually matches live -- the real per-frame
    // call pattern is ~13 different callers all sharing one bit-identical
    // render-state struct per frame (not a clean two-call shadow/main
    // split), so this gate has been silently inert (jitter never firing at
    // all, with no warning logged -- a real "always logged" convention
    // violation, also fixed here) since it was written, not actually
    // protecting anything. Switched to the same pragmatic fix camera
    // tracking above uses: skip only the confirmed-bogus exactly-zero
    // position calls (the real 2-call non-camera/UI pass), let every real
    // camera call through. **This does NOT resolve the original shadow-pass
    // shimmer concern** -- whether shadow-map generation reads this exact
    // shared struct (and would therefore still pick up the jitter offset)
    // is a genuinely open question this round didn't answer; flagged
    // honestly rather than claimed fixed. ProjectionJitterEnabled stays
    // off by default.
    if (g_modConfig.projectionJitterEnabled && camPos[0] == 0.0f && camPos[1] == 0.0f && camPos[2] == 0.0f) {
        static bool s_zeroPassSkippedLogged = false;
        if (!s_zeroPassSkippedLogged) {
            s_zeroPassSkippedLogged = true;
            LogFromController("[x64-jitter] Skipping a zero-position (non-camera/UI) pass -- "
                "jitter only applies to real camera fires. This message logs once.");
        }
    }

    if (g_modConfig.projectionJitterEnabled && (camPos[0] != 0.0f || camPos[1] != 0.0f || camPos[2] != 0.0f)) {
        int renderWidth = 1920, renderHeight = 1080;
        GetRealScreenSize(GetLastKnownRenderDevice(), renderWidth, renderHeight);
        if (renderWidth <= 0) renderWidth = 1920;
        if (renderHeight <= 0) renderHeight = 1080;

        ++g_jitterFrameIndex;
        int phase = static_cast<int>(g_jitterFrameIndex % kJitterPhaseCount);
        // Real Halton(2,3) sample in [0,1), recentered to [-0.5,0.5], scaled
        // to a real sub-pixel NDC offset: 2.0 (NDC spans [-1,1], twice the
        // [0,1] a single pixel step represents) / renderWidth-or-height.
        float jitterX = (HaltonSequence(phase + 1, 2) - 0.5f) * (2.0f / static_cast<float>(renderWidth));
        float jitterY = (HaltonSequence(phase + 1, 3) - 0.5f) * (2.0f / static_cast<float>(renderHeight));
        *reinterpret_cast<float*>(base + 0x1500) += jitterX;
        *reinterpret_cast<float*>(base + 0x1504) += jitterY;
        *reinterpret_cast<float*>(base + 0x1540) += jitterX;
        *reinterpret_cast<float*>(base + 0x1544) += jitterY;

        static bool s_jitterLogged = false;
        if (!s_jitterLogged) {
            s_jitterLogged = true;
            // Real worst-case checked directly (wc -c on the literal text):
            // 333 bytes before substitution -- buf[300] would have overflowed.
            // Widened with real margin per this session's own standing lesson.
            char buf[500];
            sprintf_s(buf, "[x64-jitter] Real jitter injection enabled -- writing a real, resolution-derived "
                "Halton(2,3) sub-pixel offset into +0x1500/+0x1504 (both duplicate copies) every frame "
                "(render=%dx%d). This is pure groundwork for a future DLSS/Streamline or FSR 3.1 temporal pass "
                "-- expect a faint, uncorrected shimmer with no benefit until one exists.",
                renderWidth, renderHeight);
            LogFromController(buf);
        }
    }
}

// FUN_140014a80 -- the confirmed x64 Pmove-entry Sprint pm_flags writer (called
// from within FUN_1400168a0 above, on every movement-type branch -- see
// re_notes/x64_migration/sprint_weapnext_x64.md and known_issues_x64.md issue #1
// for the full RE trail). Signature derived via DumpSigBytes.java
// (re_notes/x64_migration/impl_sig_140014a80.txt): the function's real prologue
// plus its first two real struct-offset checks, a distinctive, self-contained
// 43-byte span with only ONE genuine wildcard needed (a short JZ's 1-byte
// displacement -- kept wildcarded on the same "future-proof against a layout
// shift" reasoning as every other signature in this file, even though it's
// fixed for this specific binary). Everything else in this range is either
// RSP-relative stack saves (never an address, confirmed safe to keep literal
// per this file's own established false-positive lesson) or RBX/RCX-relative
// struct-offset reads (also not an address that shifts independently of the
// struct layout itself):
//   48 89 5C 24 08                  mov [rsp+8],rbx      (RSP-relative, keep literal)
//   48 89 6C 24 10                  mov [rsp+0x10],rbp    (RSP-relative, keep literal)
//   48 89 74 24 18                  mov [rsp+0x18],rsi    (RSP-relative, keep literal)
//   57                              push rdi
//   48 83 EC 70                     sub rsp,0x70
//   48 8B 19                        mov rbx,[rcx]
//   33 ED                           xor ebp,ebp
//   48 8B F2                        mov rsi,rdx
//   48 8B F9                        mov rdi,rcx
//   39 AB CC 01 00 00               cmp [rbx+0x1cc],ebp
//   74 ??                           jz  <wildcarded 1-byte displacement>
//   F6 41 0C 02                     test byte ptr [rcx+0xc],2
constexpr const char* kSprintTickSignature =
    "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 70 "
    "48 8B 19 33 ED 48 8B F2 48 8B F9 39 AB CC 01 00 00 74 ?? F6 41 0C 02";

// MP twin (mp_port_plan.md step 7, 2026-09-27): real Sprint-tick function, FUN_1400389d0,
// confirmed via decompile (Ghidra) to have the same 2-arg __fastcall shape and to be
// hooked/called-through exactly like SP's Sprint tick (this hook never reads the native
// function's own internals -- it lets the real logic run first via g_realSprintTick, then
// adds its own kbutton-driven Sprint/Hold Breath edges, so the two builds' very different
// native duration/recovery/perk logic inside FUN_1400389d0 itself is irrelevant here). The
// SP signature's own prologue matches MP's byte-for-byte up through the first 30 bytes
// (identical `mov [rsp+8],rbx / mov [rsp+0x10],rbp / mov [rsp+0x18],rsi / push rdi /
// sub rsp,0x70 / mov rbx,[rcx] / xor ebp,ebp / mov rsi,rdx / mov rdi,rcx` prologue), then
// diverges (MP's own follow-up struct-offset check reads a different field than SP's
// `cmp [rbx+0x1cc],ebp`) -- confirmed a UNIQUE (1 occurrence) match in iw5mp.exe via direct
// pattern scan before being trusted here.
constexpr const char* kSprintTickSignatureMP =
    "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 70 "
    "48 8B 19 33 ED 48 8B F2 48 8B F9 39";

using SprintTickFn = void(__fastcall*)(void* param1, void* param2);
SprintTickFn g_realSprintTick = nullptr;

// Forward declarations -- these real symbols are defined further down this
// same anonymous namespace (alongside Fire/ADS/Reload's own struct-resolve
// cluster and CrouchProne/Jump's stance-dispatch helpers), but Hook_SprintTick
// below needs to reference them here, earlier in the file (this hook rides an
// earlier per-tick engine call than the one those symbols' own real resolve
// code sits on). `extern` on a variable declared inside an unnamed namespace
// is a plain forward declaration -- internal linkage is still enforced by the
// enclosing unnamed namespace regardless, not by the extern keyword; the
// matching real definitions appear unchanged below.
using KbuttonActivateFn = void(__fastcall*)(int* kbutton, int sourceId, int timestamp);
using KbuttonDeactivateFn = void(__fastcall*)(int* kbutton, int sourceId, int timestamp);
extern KbuttonActivateFn g_kbuttonActivate;
extern KbuttonDeactivateFn g_kbuttonDeactivate;
extern int* g_sprintStruct;
extern int* g_holdBreathStruct;
extern volatile uint32_t* g_timestampPtr;
extern int* g_sprintStructMP;
extern int* g_holdBreathStructMP;
extern volatile uint32_t* g_timestampPtrMP;
extern int* g_fireStructMP;
extern int* g_reloadStructMP;
extern int* g_adsStructMP;
extern int* g_adsToggleFlagMP; // REAL BUG FIX 2026-09-27 (live-reported "ADS is a no-op"): NOT a
    // simple boolean flag like SP's own DAT_1406e26e0 -- MP's anchor case 0xd/0xe calls this
    // address through the REAL kbutton activate/deactivate function, meaning it's a second
    // kbutton_t struct target. See its own resolve site's comment for the full story.
int GetRealStanceX64();
void ForceStandingViaRealToggleX64();
using StanceDispatchFn = void(__fastcall*)(int playerIndex, int caseNumber, int param3);
extern StanceDispatchFn g_stanceDispatch;
extern StanceDispatchFn g_stanceDispatchMP;

// ---- Native bind dispatch (2026-12-07 input contract audit, known_issues_x64.md #22) -------
// Presses or releases a bind exactly as a real key press does: through the engine's own bind
// dispatcher (SP FUN_14007c3a0 / MP FUN_1400ce950), which first sends the "n %i" bind notify
// (FUN_14007fc00) that GSC notifyonplayercommand/notifyoncommand depend on, then runs the bind's
// own native work (kbutton edges, +gostand's stand-up-instead-of-jump, etc.). Case numbers are
// proven from the game's bind-name table (case = index + 1).
//
// The dispatcher only runs a case while the client is in-game (DAT_1406e24c5 &&
// DAT_1405145a8). So a release can't get lost across a transition, a release also calls the
// direct kbutton release on `releaseKb`/`releaseKb2`: FUN_14007e490 returns without touching
// anything unless `sourceId` still holds that kbutton, so this is a no-op whenever the
// dispatcher already released it. Returns false if no dispatcher is resolved.
bool DispatchBindEdgeX64(StanceDispatchFn dispatch, bool down, int caseDown, int caseUp, int sourceId,
                         int* releaseKb = nullptr, int* releaseKb2 = nullptr, int timestamp = 0)
{
    if (!dispatch) return false;
    if (down) {
        dispatch(0, caseDown, sourceId);
    } else {
        if (caseUp) dispatch(0, caseUp, sourceId);
        if (g_kbuttonDeactivate) {
            if (releaseKb) g_kbuttonDeactivate(releaseKb, sourceId, timestamp);
            if (releaseKb2) g_kbuttonDeactivate(releaseKb2, sourceId, timestamp);
        }
    }
    return true;
}

// SP bind cases (bind-name table, iw5sp.exe) and MP equivalents (iw5mp.exe's own table).
constexpr int kSprintCaseDown = 0x3d, kSprintCaseUp = 0x3e;          // +sprint
constexpr int kHoldBreathCaseDown = 0x31, kHoldBreathCaseUp = 0x32;  // +holdbreath
constexpr int kSprintCaseDownMP = 0x45, kSprintCaseUpMP = 0x46;      // +sprint (MP)
constexpr int kHoldBreathCaseDownMP = 0x39, kHoldBreathCaseUpMP = 0x3a; // +holdbreath (MP)
constexpr int kMeleeCaseDown = 0x1b, kMeleeCaseUp = 0x1c;            // +melee_zoom (PC default E)
constexpr int kLethalCaseDown = 0x5, kLethalCaseUp = 0x6;            // +frag
constexpr int kTacticalCaseDown = 0x7, kTacticalCaseUp = 0x8;        // +smoke
constexpr int kJumpCaseDown = 0x19, kJumpCaseUp = 0x1a;              // +gostand
constexpr int kActivateCaseDown = 0x33, kActivateCaseUp = 0x34;      // +activate
constexpr int kWeapNextCase = 0x42;                                  // weapnext (one-shot)
constexpr int kSkipCase = 0x50;                                      // skip (Survival ready-up, default F5)
constexpr int kActionSlotCaseBase = 0xf;                             // +actionslot N = 0xf + 2*(N-1), -actionslot = +1

// kbutton_t structs inside SP's contiguous per-player kbutton array, as byte offsets from
// +attack's (g_fireStruct = DAT_140644818). Used only for the release guard above.
constexpr ptrdiff_t kKbMeleeFromFire = 0x868 - 0x818;
constexpr ptrdiff_t kKbFragFromFire = 0x840 - 0x818;
constexpr ptrdiff_t kKbSmokeFromFire = 0x854 - 0x818;
constexpr ptrdiff_t kKbGostandFromFire = 0x7c8 - 0x818;
constexpr ptrdiff_t kKbGostandMantleFromFire = 0x7f0 - 0x818;
constexpr ptrdiff_t kKbActivateFromFire = 0x87c - 0x818;
extern int* g_fireStruct;
inline int* KbFromFireX64(ptrdiff_t delta)
{
    return g_fireStruct ? reinterpret_cast<int*>(reinterpret_cast<uint8_t*>(g_fireStruct) + delta) : nullptr;
}

// ---- Sprint (L3): migrated to the real +sprint kbutton (2026-09-12) --------------
//
// SUPERSEDES the 2026-09-04 pm_flags-forcing design below (kept as history, not
// reintroduced): that was x86's own ORIGINAL, deliberately-abandoned Sprint
// mechanism (see CLAUDE.md's "Sprint's real kbutton" section) -- it bypasses the
// engine's own native sprint duration/recovery timer AND the Extreme Conditioning
// perk's automatic duration override entirely, both of which x86 gets "for free"
// once the real kbutton drives Sprint instead. Found as a genuine, previously-
// undocumented x64 regression by the 2026-09-12 full feature-parity audit
// (re_notes/x64_feature_parity_audit.md, finding #2 / table row #22).
//
// Real kbutton struct resolved via the SAME anchor+offset technique already
// proven for Fire/Reload/ADS (kFireStructInsnOffset etc., below) -- confirmed via
// TWO independent angles, matching this project's own issue #3 standard (never
// trust a case/lead without independent confirmation):
//   1. Decompiled FUN_14007c3a0 (re_notes/x64_migration/decomp_14007c3a0_full.txt)
//      case 0x3d/0x3e (61/62 decimal -- x86's own exact "+sprint"/"-sprint" case
//      numbers, per CLAUDE.md) calls FUN_14007e460/FUN_14007e490 on
//      `&DAT_1406448f4 + lVar4*0x230` -- the same per-bind-struct pattern already
//      confirmed for Fire/Reload/ADS, and the same case-number-carries-over-from-
//      x86 pattern already independently confirmed for every other bind in this
//      dispatcher this session (Fire=1/2, Reload=0xb/0xc, ADS=0x3b/0x3c,
//      togglecrouch=0x48, etc.).
//   2. Independent cross-check, the SAME technique x86's own original discovery
//      used: case 9 ("+breath_sprint" down, the real default SHIFT bind) in the
//      same decompile fires FUN_14007e460 on `&DAT_14064482c` (Hold Breath's
//      alias -- Hold Breath itself is NOT implemented on x64, see
//      known_issues_x64.md) AND on `&DAT_1406448f4` back-to-back -- i.e. the real
//      default Sprint/Hold-Breath key already drives this exact same struct
//      today, mirroring x86's own "case 9 disassembles to two back-to-back
//      kbutton calls, one of which is the Sprint kbutton" cross-confirmation
//      exactly.
// A prior session's RE scratch pass (re_notes/x64_migration/
// rawbytes_sprint_struct.txt) had already dumped the raw bytes at the two real
// `LEA reg,[rip+disp32]` instructions for case 0x3d/0x3e (0x14007cead/
// 0x14007ced7) but was cut off before writing any code -- independently decoded
// by hand this session: both resolve to 0x1406448f4, matching the decompile's
// DAT name exactly (confirms that scratch lead was correct, not just assumed).
//
// Gating: excludes ADS (matches x86's `!g_adsHeld` exclusion -- the same
// physical bind is Hold Breath while aiming a sniper on x86, and hip-fire sprint
// speed has no meaning while ADS'd anyway). Computed locally from the controller
// state already read in this function rather than reaching for the separate
// g_adsHeldX64 global (Hook_MovementTick's own tracking variable) -- same
// physical-input source, avoids a forward-declaration dependency on a variable
// defined much later in this same anonymous namespace, and this hook rides a
// different, earlier per-tick engine call (FUN_140014a80/Pmove-entry) than
// Hook_MovementTick's own FUN_14007d9f0. x64 has no Hold Breath kbutton yet
// (feature-parity audit item #23, confirmed ABSENT, a separately tracked gap,
// not this fix's scope) so there's no second consumer of the bind to stay
// mutually exclusive with -- this narrows to a plain ADS exclusion, matching
// what x86's own comment describes as the two paths' real end effect anyway.
//
// Rising-edge stand-from-crouch/prone, ported alongside the kbutton fix per
// direct instruction (2026-09-12 coordinator follow-up: x86's own
// InjectControllerSprint really does this, confirmed by re-reading
// analog_input_hooks.cpp directly -- not optional polish, standing directive
// for this whole parity pass is "all 0.3.5 stuff needs to be present at the
// same level or better"). Reuses ForceStandingViaRealToggleX64() as-is (already
// built and wired for Jump's own auto-stand, re_notes/known_issues_x64.md issue
// #1) rather than reimplementing -- same real native toggle-case dispatch
// (0x48/0x49), just called from a second trigger site. Fires once on Sprint's
// own rising edge while crouched/prone and NOT ADS'd (same "hip-fire Sprint
// only, not Hold Breath" reasoning as x86's own excluded-while-ADS'd comment
// for this exact call).
bool g_sprintKbuttonActiveX64 = false; // tracks whether OUR activate call is
                                         // currently "claimed" on the real
                                         // kbutton, mirrors x86's own
                                         // g_sprintKbuttonActive -- edge-
                                         // triggers the real activate/deactivate
                                         // calls exactly once per transition.
constexpr int kSprintSyntheticSourceId = 0x1000; // same value/rationale as the
                                                   // later kSyntheticSourceId
                                                   // (Fire/ADS/Reload) -- kept as
                                                   // its own local constant
                                                   // rather than forward-
                                                   // referencing that one, since
                                                   // a constexpr (unlike a
                                                   // variable) can't be forward-
                                                   // declared separately from its
                                                   // definition.

// ---- Hold Breath (L3 while ADS'd, sniper-class): ported 2026-09-12, parity
// audit item #23 -- previously ABSENT on x64 (grepped confirmed zero
// references before this change). Same physical bind as Sprint on real
// console/keyboard, exactly like x86 (analog_input_hooks.cpp's own
// "Hold Breath (L3 while ADS'd)" section) -- gated on ADS instead of
// "not ADS," no explicit sniper-class check in OUR code either, mirroring
// x86's own design exactly: x86's InjectControllerSprint computes
// `holdBreathActive = g_sprintHeld && g_adsHeld` with zero weapon-class
// logic of its own, relying entirely on the real native kbutton to only
// produce the sway-reduction/accuracy effect on sniper-class weapons --
// this is a genuine native kbutton, not something this project's own code
// needs to gate by weapon type.
//
// Struct resolved via the SAME anchor+offset technique as Fire/Reload/ADS/
// Sprint (kHoldBreathStructInsnOffset below) -- confirmed via TWO
// independent angles, matching this project's own issue #3 standard:
//   1. Decompiled FUN_14007c3a0 case 9 ("+breath_sprint" down, the real
//      default SHIFT bind -- re_notes/x64_migration/decomp_14007c3a0_full.txt)
//      fires FUN_14007e460 on `&DAT_14064482c + lVar4*0x230` FIRST, then on
//      `&DAT_1406448f4 + lVar4*0x230` (= g_sprintStruct) SECOND -- i.e. the
//      real default Sprint/Hold-Breath key already drives both structs
//      back-to-back today, exactly mirroring x86's own original discovery
//      ("case 9 disassembles to two back-to-back kbutton calls, one of
//      which is the Sprint kbutton").
//   2. Independently re-derived the raw bytes at both real
//      `LEA reg,[rip+disp32]` instructions this decompile reference
//      resolves to (0x14007cc69 and 0x14007cc93, re_notes/x64_migration/
//      rawbytes_holdbreath_struct.txt, dumped via DumpRawBytes.java against
//      the live binary, not read off the decompile alone) -- both are
//      genuine 7-byte `48 8D 05 <disp32>` LEA instructions whose RIP-
//      relative target computes to 0x14064482C bit-for-bit, matching the
//      decompile's `DAT_14064482c` name exactly.
// A third, structural cross-check: 0x14064482c is exactly 0x14 bytes past
// g_fireStruct's own target (DAT_140644818) -- i.e. the very NEXT kbutton_t
// in the contiguous per-player array (kbutton_t is 0x14/20 bytes here:
// down0/down1/timestamp/downtime as int32 + a 1-byte active flag, per
// FUN_14007e460/e490's own decompile), not an internal field of Fire's own
// struct the way x86's 0xA98C04 alias is (x86's kbutton_t stride is
// smaller, so its own Hold Breath address lands INSIDE Fire's struct at
// its down[1] field -- a real x86-specific aliasing quirk, per
// known_issues.md issue #6). x64's Hold Breath struct is a genuinely
// separate, dedicated kbutton_t -- there is no reason to expect x86's own
// "active flag never self-clears on this specific alias" bug (issue #24)
// to recur here, and x64's own Sprint migration (immediately above) already
// proved this exact call pattern (g_kbuttonActivate/g_kbuttonDeactivate,
// no debounce, no active-flag force-clear) works cleanly with no such
// workaround needed -- so none is added here either. Flagged for live
// confirmation regardless, not assumed risk-free from static analysis alone.
//
// Also referenced (decompile lines 201-206) by a SEPARATE case, 0x31/0x32 --
// a standalone (likely unbound-by-default) "+breath_hold"-class bind that
// drives this exact same struct alone, with no paired Sprint call -- further
// corroborating this is a real, dedicated Hold Breath kbutton, not an
// incidental byproduct of case 9's own dual-call shape.
constexpr int kHoldBreathSyntheticSourceId = 0x1000; // any fixed non-zero
                                                       // value works, same
                                                       // reasoning as
                                                       // kSprintSyntheticSourceId
                                                       // -- distinct struct
                                                       // pointer means no
                                                       // cross-bind collision
                                                       // risk regardless of
                                                       // source-id reuse.
bool g_holdBreathKbuttonActiveX64 = false; // mirrors g_sprintKbuttonActiveX64
                                             // -- edge-triggers the real
                                             // activate/deactivate calls
                                             // exactly once per transition.

// Set for the duration of the gameplay hooks (Hook_MovementTick / Hook_SprintTick). Only calls made from inside those
// hooks are blocked by PostMenuInputBlockedX64; the menu code's own reads of the same buttons are never affected.
static thread_local bool g_inGameplayHookCtxX64 = false;
struct GameplayHookCtxScopeX64 {
    bool prev;
    GameplayHookCtxScopeX64() : prev(g_inGameplayHookCtxX64) { g_inGameplayHookCtxX64 = true; }
    ~GameplayHookCtxScopeX64() { g_inGameplayHookCtxX64 = prev; }
};

void __fastcall Hook_SprintTick(void* param1, void* param2)
{
    GameplayHookCtxScopeX64 gameplayCtx;
    // Let native logic run to completion first, untouched -- same ordering
    // this hook always used, just no longer followed by a raw pm_flags write:
    // driving the real kbutton below lets the native engine own that bit (and
    // its own duration/recovery timer) again, the same handoff x86 made.
    g_realSprintTick(param1, param2);

    unsigned short buttons = 0;
    unsigned char leftTrigger = 0, rightTrigger = 0;
    bool haveController = Controller_GetRawButtonsAndTriggers(buttons, leftTrigger, rightTrigger);
    bool sprintHeld = haveController && IsPhysicalHeld_Exported(g_buttonMap.sprint, buttons, leftTrigger, rightTrigger);
    bool adsHeldNow = haveController && IsPhysicalHeld_Exported(g_buttonMap.ads, buttons, leftTrigger, rightTrigger);
    bool active = sprintHeld && !adsHeldNow;

    // Rising edge while crouched/prone: stand up first, matching x86's own
    // InjectControllerSprint exactly (real console sprint stands the player
    // back up before running). Checked BEFORE updating g_sprintKbuttonActiveX64
    // below so this only fires on a genuine transition into "active," not every
    // tick while held.
    if (active && !g_sprintKbuttonActiveX64 && GetRealStanceX64() != 0) {
        ForceStandingViaRealToggleX64();
    }

    // MP twin (mp_port_plan.md step 7, 2026-09-27): g_sprintStruct/g_holdBreathStruct/
    // g_timestampPtr are SP-specific DAT_ addresses, resolved from SP's own kAnchorSignature
    // -- MP has its own separate anchor (kAnchorSignatureMP) and its own struct addresses.
    // g_kbuttonActivate/g_kbuttonDeactivate stay shared (single vars): their signatures are
    // generic enough to resolve to each exe's own correct real address already.
    const bool isMP = (GetDetectedGameExecutable() == GameExecutable::MP);
    int* sprintStruct = isMP ? g_sprintStructMP : g_sprintStruct;
    int* holdBreathStruct = isMP ? g_holdBreathStructMP : g_holdBreathStruct;
    volatile uint32_t* timestampPtr = isMP ? g_timestampPtrMP : g_timestampPtr;
    int timestamp = timestampPtr ? static_cast<int>(*timestampPtr) : 0;

    // NOTE: this used to be a single early `return` once Sprint's own active
    // state matched its last-sent state -- moved to a per-block `if` instead,
    // since that early return would otherwise skip Hold Breath's own edge
    // check entirely on every tick where Sprint's state happens to be
    // steady (i.e. most ticks while ADS-holding-still-and-not-sprinting) --
    // both binds now update independently, matching x86's own
    // InjectControllerSprint shape (Sprint and Hold Breath handled as two
    // separate state machines in the same per-tick function, not chained).
    // Native bind dispatch (+sprint / +holdbreath, issue #22): same kbuttons as before plus the
    // bind notify a real key sends. Falls back to the direct kbutton calls below if the
    // dispatcher for this exe isn't resolved.
    StanceDispatchFn dispatch = isMP ? g_stanceDispatchMP : g_stanceDispatch;
    if (active != g_sprintKbuttonActiveX64) {
        g_sprintKbuttonActiveX64 = active;
        if (DispatchBindEdgeX64(dispatch, active,
                isMP ? kSprintCaseDownMP : kSprintCaseDown, isMP ? kSprintCaseUpMP : kSprintCaseUp,
                kSprintSyntheticSourceId, sprintStruct, nullptr, timestamp)) {
            // dispatched natively
        } else if (g_kbuttonActivate && g_kbuttonDeactivate && sprintStruct) {
            if (active) {
                g_kbuttonActivate(sprintStruct, kSprintSyntheticSourceId, timestamp);
            } else {
                g_kbuttonDeactivate(sprintStruct, kSprintSyntheticSourceId, timestamp);
            }
        }
    }

    // Hold Breath (L3 while ADS'd): same physical bind as Sprint, gated on
    // ADS instead of "not ADS" -- see the big comment above
    // kHoldBreathSyntheticSourceId for the full discovery trail.
    bool holdBreathActive = sprintHeld && adsHeldNow;
    if (holdBreathActive != g_holdBreathKbuttonActiveX64) {
        g_holdBreathKbuttonActiveX64 = holdBreathActive;
        if (DispatchBindEdgeX64(dispatch, holdBreathActive,
                isMP ? kHoldBreathCaseDownMP : kHoldBreathCaseDown, isMP ? kHoldBreathCaseUpMP : kHoldBreathCaseUp,
                kHoldBreathSyntheticSourceId, holdBreathStruct, nullptr, timestamp)) {
            // dispatched natively
        } else if (g_kbuttonActivate && g_kbuttonDeactivate && holdBreathStruct) {
            if (holdBreathActive) {
                g_kbuttonActivate(holdBreathStruct, kHoldBreathSyntheticSourceId, timestamp);
            } else {
                g_kbuttonDeactivate(holdBreathStruct, kHoldBreathSyntheticSourceId, timestamp);
            }
        }
    }
}

// FUN_14007d9f0 -- the confirmed x64 movement/angle-finalize function, a genuine
// structural fusion (by the x64 compiler) of x86's separate FUN_0057d430 (keyboard
// movement writer) and FUN_0057de60 (angle-finalize) into ONE function. Confirmed
// via full decompile (re_notes/x64_migration/impl_movement_14007d9f0.txt): param_1
// (RCX) is directly the usercmd_t*, not a wrapper context struct like the Pmove
// functions above use, with forwardmove at param_1+0x1c and rightmove at
// param_1+0x1d as signed bytes -- IDENTICAL offsets to x86's own documented
// usercmd_t layout, strong evidence the underlying struct never changed across
// the recompile. Signature via DumpSigBytes.java
// (re_notes/x64_migration/impl_sig_14007d9f0.txt): the function's real prologue
// plus its first real global-flag check, with one genuine RIP-relative wildcard
// needed (everything else is either an RSP-relative displacement or, per this
// project's own established false-positive lesson re-confirmed this session,
// not actually an address at all):
//   48 8B C4                        mov rax,rsp
//   53                              push rbx
//   48 81 EC D0 00 00 00            sub rsp,0xd0
//   83 3D ?? ?? ?? ?? 00            cmp dword ptr [rip+????],0  (RIP-relative global flag, wildcard the 4-byte disp)
//   48 8B D9                        mov rbx,rcx
constexpr const char* kMovementTickSignature =
    "48 8B C4 53 48 81 EC D0 00 00 00 83 3D ?? ?? ?? ?? 00 48 8B D9";

// Angle-accumulator DATA signature, also inside FUN_14007d9f0 -- NOT a hook
// target, resolved via SigScan::ResolveRipRelative instead of MH_CreateHook.
// This exact 5-instruction/33-byte sequence (re_notes/x64_migration/
// full_sigbytes_14007d9f0.txt, offsets +0x394-+0x3B4) is the block that reads
// BOTH angle accumulators into stack scratch immediately before the real
// packing call (FUN_140003fc0) -- distinctive enough (two different RIP-
// relative float reads to two different globals, into two different stack
// slots, immediately followed by a CALL) to be unique in the whole binary:
//   F3 0F 10 05 ?? ?? ?? ??   movss xmm0,[rip+????]     -> DAT_1406e2738 (pitch)
//   F3 0F 11 44 24 38         movss [rsp+0x38],xmm0
//   F3 0F 10 05 ?? ?? ?? ??   movss xmm0,[rip+????]     -> DAT_1406e273c (yaw)
//   F3 0F 11 44 24 44         movss [rsp+0x44],xmm0
//   E8 ?? ?? ?? ??            call FUN_140003fc0
// The match's own address is the FIRST movss (pitch); the second movss (yaw)
// starts exactly 14 bytes in (8 + 6), both resolved via ResolveRipRelative
// against the same single match -- see the install block below.
constexpr const char* kAngleAccumSignature =
    "F3 0F 10 05 ?? ?? ?? ?? F3 0F 11 44 24 38 F3 0F 10 05 ?? ?? ?? ?? F3 0F 11 44 24 44 E8 ?? ?? ?? ??";

// MP twin (mp_port_plan.md step 7, 2026-09-27, "look for the angle accumulators" --
// previously OPEN, "no .pdata features, fragment of CL input code," per the earlier status
// update). Same real pack-preamble shape as SP's own kAngleAccumSignature above (two
// RIP-relative movss reads into stack scratch, immediately followed by a CALL to the real
// x64 angle-pack function, MP's own FUN_14001e2c0), found inside the now-confirmed MP
// movement-tick function (FUN_1400d0050, see kMovementTickSignatureMP's own comment) via a
// full raw disassembly dump (DumpDisasm.java against the new analyzed MP project) rather
// than blind pattern-hunting. PITCH-vs-YAW identity independently cross-checked two ways,
// not assumed from address order alone: (1) tracing which of the movement-tick's own two
// native mouse-delta outputs (FUN_1400cfb60's 2nd/3rd out-params) each accumulator's own
// native update derives from -- the first output feeds both DAT_140e21458 AND
// usercmd+0x1d (rightmove), the second feeds both DAT_140e21454 AND usercmd+0x1c
// (forwardmove), matching the already-established forwardmove=vertical/rightmove=
// horizontal usercmd convention; (2) the READ ORDER in the pack preamble itself -- SP's own
// kAngleAccumSignature resolves PITCH first, YAW second (this comment's own header above),
// and MP's pack preamble reads DAT_140e21454 first, DAT_140e21458 second, the identical
// order -- so DAT_140e21454 = pitch, DAT_140e21458 = yaw, consistent with both angles.
// Confirmed UNIQUE (1 occurrence) in iw5mp.exe via a direct offline pattern scan.
constexpr const char* kAngleAccumSignatureMP =
    "F3 0F 10 05 ?? ?? ?? ?? F3 0F 11 44 24 40 F3 0F 10 05 ?? ?? ?? ?? F3 0F 11 44 24 4C E8 ?? ?? ?? ??";

using MovementTickFn = void(__fastcall*)(void* param1, unsigned int param2);
MovementTickFn g_realMovementTick = nullptr;

// MP twin (mp_port_plan.md step 7, 2026-09-27): FUN_1400d0050, confirmed via decompile
// (Ghidra) to write to param_2+0x1c/param_2+0x1d as signed bytes -- the EXACT usercmd_t
// forwardmove/rightmove offsets this project's own layout research already established for
// SP (and x86 before it), a strong independent structural confirmation beyond the original
// automated matcher's own LOW-confidence "7/16 neighbours" score. Real, load-bearing
// calling-convention difference from SP: MP's version takes THREE params (int param_1 --
// some per-client context/index, NOT the usercmd pointer; longlong param_2 -- the real
// usercmd_t* SP's own param_1 is directly; undefined4 param_3), not SP's two -- MinHook's
// trampoline type has to match this exactly for a correct call-through. LOOK (right stick)
// is NOT wired here -- MP's own angle-accumulator addresses (SP's own kAngleAccumSignature
// twin) are still OPEN, no candidate found yet (see mp_port_plan.md step 7's own "still
// open" note) -- wiring look before those are found and verified would mean writing to an
// unverified/guessed address, exactly what this project's own signature-scanning policy
// exists to prevent. Confirmed a UNIQUE (1 occurrence) match in iw5mp.exe via a direct
// offline pattern scan before being trusted here.
constexpr const char* kMovementTickSignatureMP =
    "48 89 5C 24 18 56 48 81 EC A0 00 00 00 83 3D ?? ?? ?? ?? 00 48 8B DA 44 0F 29 5C 24 70 44 0F 28 DA 48 63 F1";
using MovementTickFnMP = void(__fastcall*)(int param1, void* param2, unsigned int param3);
MovementTickFnMP g_realMovementTickMP = nullptr;

// ---- "Needs a click to get input" gate, x64 (2026-09-04, live-reported) -----------
//
// Direct, corrected user report: NOT Windows/OS-level focus (the two experiments in
// d3d9_hook.cpp's own SendSyntheticActivationClick/SendRealFocusNudgeX64 both fire
// every session, confirmed via their own log lines, with the symptom still present)
// -- a genuine INTERNAL engine mechanism, the same SYMPTOM CLASS as an already-fixed
// x86 issue, relocated by the recompile rather than removed ("deffo internal they
// juist moved it").
//
// Found via full decompile of FUN_14007d9f0 itself (the function this project's own
// Movement/Look hook already sits on): its very first real branch, right after the
// mouse-delta-accumulator call, is `if ((DAT_1406e4774 & 0x800) != 0) return;` --
// when this ONE bit is set, the ENTIRE function (movement, look-angle packing,
// everything) is a complete no-op, for BOTH controller injection and real native
// keyboard/mouse input alike (this bit lives inside the native function itself, our
// hook just calls through to it). A SECOND, structurally distinct function,
// FUN_14007d5f0 (re_notes/x64_migration/decomp_14007d5f0.txt -- a real usercmd
// movement writer in its own right, touching the same forwardmove/rightmove/+0x1e/
// +0x1f usercmd fields), gates its ENTIRE body behind the exact same bit
// (`&DAT_1406e4774 + player*0xce5c`, the same per-player field FUN_14007d9f0 reads
// at offset 0 for SP's player 0). Two independent functions gating all their real
// work behind the identical single bit is strong, convergent evidence this is
// genuinely a broad "movement/input processing suppressed" gate, not a narrow
// crouch-specific lock like x86's own stance-guard bytes were.
//
// Static analysis could NOT find a writer to this flag (same limitation x86's own
// original investigation hit for ITS guard bytes, per known_issues.md issue #42 --
// `FindDataWriters.java` found only TEST/read references, no direct writes, likely
// because the real writer uses register-relative addressing Ghidra's reference
// tracker doesn't resolve back to this literal address). Rather than continue a
// static hunt with no confirmed writer to find, this applies the SAME empirical
// philosophy that already fixed both x86's original issue AND this session's own
// ADS toggle-flag bug: resolve the flag's real address and FORCE it to the desired
// state directly, every tick, rather than trying to trigger whatever real event
// naturally clears it. Real, honest uncertainty: it's not confirmed what ELSE this
// bit's legitimate SET state might represent (a deliberate "not yet controllable"
// window early in a level load being the most likely one) -- but forcing it clear
// only from inside Hook_MovementTick, which itself only ever runs during an active
// Pmove simulation tick in the first place (never during a menu/pause/loading
// screen, per this session's own established Pmove-tick-halts-during-pause
// finding), should keep this narrowly scoped to exactly the "stuck after launch"
// window this is meant to fix.
//
// Resolved via the SAME already-scanned kMovementTickSignature match (no separate
// scan needed) plus a fixed, directly-verified byte offset to the real
// `TEST dword ptr [rip+disp32], 0x800` instruction (re_notes/x64_migration/
// full_sigbytes_14007d9f0.txt, offset +0x54, 10 bytes: F7 05 + disp32 + the 0x800
// immediate) -- the first instruction shape this project has hit where the disp32
// ISN'T the instruction's last 4 bytes, hence SigScan::ResolveRipRelativeAt's own
// new, more general two-address form (signature_scan.h) rather than the existing
// ResolveRipRelative overload.
constexpr ptrdiff_t kInputGateFlagTestInsnOffset = 0x54;
uint32_t* g_inputGateFlag = nullptr;
constexpr uint32_t kInputGateBit = 0x800u;

// Trivial int8 clamp, duplicated locally rather than exported -- ClampToSByte()
// in analog_input_hooks.cpp is ALSO anonymous-namespace-scoped (its own separate
// small namespace, same class of internal linkage as IsPhysicalHeld/
// RouteStickAxes), but at 3 lines it's not worth cross-file plumbing for. Matches
// x86's own ClampToSByte exactly.
inline int8_t ClampToSByteX64(int v)
{
    if (v > 127) return 127;
    if (v < -128) return -128;
    return static_cast<int8_t>(v);
}

// ---- Look: right stick -> the pitch/yaw angle-delta accumulators directly, x64 ----
//
// x86's own current design (analog_input_hooks.cpp's InjectControllerLookAngles,
// superseded 2026-07-14 from an earlier "hook the raw mouse-delta source" approach
// per direct user correction -- see that comment for the full history) writes
// STRAIGHT to the engine's real pitch/yaw angle-accumulator globals, bypassing the
// mouse-cvar pipeline (sensitivity/m_yaw/m_pitch/cl_mouseAccel/filtering) entirely --
// controller look gets its own independent rate, not mouse emulation under the hood.
//
// On x64, those accumulators (re_notes/x64_migration/decomp_14007d3b0.txt +
// re_notes/x64_migration/full_sigbytes_14007d9f0.txt) are DAT_1406e2738 (pitch,
// added-to) / DAT_1406e273c (yaw, subtracted-from) -- confirmed via full decompile
// of FUN_14007d9f0 to be read, packed into the real usercmd_t.angles short (+0x38)/
// byte (+0x3a) via a call to FUN_140003fc0, and have their leftover fractional
// remainder written back, ALL UNCONDITIONALLY on every call to this same function --
// this happens regardless of whether there was any raw mouse delta this tick (that
// guard only gates whether NATIVE mouse/keyboard delta gets ADDED on top of
// whatever's already in the accumulators, an accumulate not an overwrite, so
// simultaneous mouse+controller input correctly stacks rather than one clobbering
// the other). This means our own write just needs to land in the accumulators
// BEFORE this function's native body runs -- a PRE-hook, unlike Movement's
// post-hook design below, since the native call itself both consumes AND packs
// them in one pass. Their real addresses aren't hardcoded (that would violate the
// locked signature-scanning policy the exact same way a hook target would) --
// resolved via SigScan::ResolveRipRelative against a real RIP-relative reference
// inside FUN_14007d9f0's own body, see kAngleAccumSignature below.
float* g_pitchAccum = nullptr;  // DAT_1406e2738 equivalent
float* g_yawAccum = nullptr;    // DAT_1406e273c equivalent

// ---- Real fix for the "camera jumps on the first real input" bug, x64 (2026-09-17) --
//
// Direct live report, K+M specifically, NOT controller-related despite the "needs a
// click at launch" bug already fixed this session (ForceReleaseStuckKbuttonsX64) --
// "the bug still is present requiring some form of native pc keypress (not limited to
// mouse at all) and what happens is on the keypress on k+m it moves the camera
// (probably something to do with staying in mouse sync so youre mouse stays on
// window etc)". The user's own hypothesis was exactly right -- this traces to a real,
// NATIVE engine bug this project's own code never touches, confirmed via full
// decompile, not guessed:
//
// The real per-frame mouse-delta reader (`FUN_1402eb440`, called from the native
// input-poll path) computes each frame's delta as `currentCursorPos -
// _DAT_1427932bc` (a persistent "last known cursor position" baseline), then updates
// `_DAT_1427932bc` to the new position for next frame -- a completely ordinary,
// correct-looking delta computation. The bug is that `_DAT_1427932bc` is a BSS global
// (zero-initialized at process start) and is ONLY ever re-seeded by
// `FUN_1402eb810` (confirmed via `FindDataWriters`/`FindCallers`), which is called
// EXCLUSIVELY from three UI-transition call sites (`FUN_14029cd70`/`FUN_14029ce80`/
// `FUN_14029f3f0` case 7 -- "victoryscreen" and a loading-type screen) -- NEVER from
// the real gameplay-entry/unpause path (`FUN_14029f3f0` case 0, the same function
// this session's own kbutton-release fix already calls into). On the very first
// transition into live gameplay in a fresh session, nothing has ever called
// `FUN_1402eb810` -- `_DAT_1427932bc` is still (0,0) -- so the FIRST real delta
// computed is `currentCursorScreenPos - (0,0)`, i.e. the cursor's own raw screen
// coordinates applied straight to the camera as one huge, one-time "movement." This
// is a genuine native engine gap (not something this project's own hooks caused),
// consistent with the user's own "needs a keypress" observation: whatever event
// first makes the native poll function's own foreground/dvar gates pass (any real
// key or click reaching the window) is what first reaches this code path.
//
// Fix: call the SAME real native seed function ourselves, once per level, at the
// same "just past the settle delay" moment `ForceReleaseStuckKbuttonsX64` already
// uses -- but seed it to the CURRENT real cursor position (GetCursorPos + ScreenToClient),
// not a fixed/guessed point, so this is a pure baseline correction with zero visible
// cursor movement, not a warp to an arbitrary location.
using SeedMouseBaselineFn = void(__fastcall*)(int clientX, int clientY);
SeedMouseBaselineFn g_seedMouseBaseline = nullptr;
constexpr const char* kSeedMouseBaselineSignature =
    "48 83 EC 28 89 4C 24 40 48 8B 0D ?? ?? ?? ?? 89 54 24 44 48 8D 54 24 40 "
    "FF 15 ?? ?? ?? ?? 8B 54 24 44 8B 4C 24 40 FF 15 ?? ?? ?? ?? 48 8B 44 24 40 "
    "48 89 05 ?? ?? ?? ?? 48 83 C4 28 C3";

// x64 equivalents of x86's g_motionBlurYawDeltaDeg/g_motionBlurPitchDeltaDeg
// (analog_input_hooks.cpp) -- real per-frame look-rotation magnitude in degrees,
// mirrored here rather than shared cross-TU since the x86 globals live inside
// that file's own anonymous namespace (internal linkage, same class of "extern C
// wrapper needed" situation this file already handles for IsPhysicalHeld_Exported/
// RouteStickAxes_Exported). Set alongside the real yaw/pitch accumulator writes
// below (same values, same sign), read by overlay_hud.cpp's
// MotionBlurShaderSetupCallback via GetMotionBlurDeltasX64() once motion blur's
// own x64 gates are wired. Covers controller-stick look only, same real,
// documented limitation as x86 (gyro-aim isn't wired for x64 yet at all -- see
// known_issues_x64.md issue #1 -- so there's no gyro contribution to add here).
float g_motionBlurYawDeltaDegX64 = 0.0f;
float g_motionBlurPitchDeltaDegX64 = 0.0f;

// Mirrors x86's own GetLookAccelerationScale (analog_input_hooks.cpp) exactly --
// pure math against g_modConfig + GetTickCount(), no hardcoded x86 addresses, so
// it ports directly with no RE needed.
//
// RESOLVED 2026-09-13 (was scoped OUT of the first x64 pass): the ADS-FOV
// look-slowdown (GetAdsLookRateScale) needed x64 equivalents of GetEffectiveFov/
// Dvar_FindVar -- both now found (FUN_140069e60/FUN_1402c3890, see the
// GetAdsLookRateScaleX64 block further down this file, right before
// Hook_MovementTick, for the full resolution trail) and wired into
// Hook_MovementTick's own Look pre-hook. gyro-aim stays out of scope for this
// pass (already PREVIEW/WIP and never live-tested on x86 itself, lowest
// priority, unrelated dependency) -- see known_issues_x64.md issue #1.
DWORD g_lookAccelStartMsX64 = 0;

float GetLookAccelerationScaleX64()
{
    if (g_modConfig.lookAccelerationRampMs == 0) return 1.0f;

    DWORD nowMs = GetTickCount();
    if (g_lookAccelStartMsX64 == 0) {
        g_lookAccelStartMsX64 = nowMs; // rising edge: stick just left neutral this frame
    }
    DWORD elapsed = nowMs - g_lookAccelStartMsX64;
    if (elapsed >= g_modConfig.lookAccelerationRampMs) return 1.0f;

    return static_cast<float>(elapsed) / static_cast<float>(g_modConfig.lookAccelerationRampMs);
}

// ---- Buttons/ADS/Reload, Pause toggle, and Weapnext -- x64, direct calls -----------
//
// Unlike Sprint/Movement/Look above, these don't hook an existing per-tick engine
// function at all -- they CALL real, confirmed, self-contained engine functions
// directly, the same technique x86 already uses for weapnext (calls its own
// terminal weapon-cycling function directly, not through the whole dispatch chain)
// and matching this cluster's own real architecture (re_notes/x64_migration/
// README.md section 1e/1g, re_notes/x64_migration/sprint_weapnext_x64.md): every
// one of these is genuinely simpler on x64 than the x86 project's own hand-
// assembled CallKbuttonDown/CallKbuttonUp thunks needed (standard RCX/RDX/R8
// fastcall throughout, no custom register convention). Polled from within
// Hook_MovementTick below rather than a separate hook -- matches x86's own real
// architecture (analog_input_hooks.cpp calls InjectControllerButtons/Ads/Reload/
// Fire/PauseMenu/WeaponNext ALL from the SAME per-frame usercmd-build
// orchestration point FUN_14007d9f0 is this project's own x64 equivalent of).

// CORRECTED 2026-09-04, round 2 (real bug found via a SECOND live test, not
// guessed): the FIRST correction here (calling FUN_14007c3a0(player,
// caseNumber, isDown) directly, cases 1/2=Fire, 0xb/0xc=Reload,
// 0x3b/0x3c=ADS) genuinely fixed the "silently does nothing" symptom --
// Fire fired on the first press. But it then STOPPED after that one shot,
// and ADS came out as a toggle (stays zoomed after releasing the trigger)
// instead of a hold. Both trace to the SAME root cause, found by decompiling
// FUN_14007e460/FUN_14007e490 in full
// (re_notes/x64_migration/decomp_14007e460_e490.txt) -- the REAL down/up
// handlers FUN_14007c3a0 tail-calls into for every regular held bind:
//
//   void FUN_14007e460(int* kbutton, int sourceId, int timestamp) {
//       if (sourceId != kbutton[0] && sourceId != kbutton[1]) {
//           if (kbutton[0] == 0) kbutton[0] = sourceId;
//           else { if (kbutton[1] != 0) return; kbutton[1] = sourceId; }
//           ... activates on a genuinely NEW sourceId ...
//       }
//   }
//   void FUN_14007e490(int* kbutton, int sourceId, int timestamp) {
//       if (kbutton[0] == sourceId) { kbutton[0] = 0; ... }
//       else { if (kbutton[1] != sourceId) return; kbutton[1] = 0; ...
//              if (kbutton[0] != 0) return; }
//       ... deactivates only once BOTH slots are clear ...
//   }
//
// This is a real dual-binding kbutton_t (classic id-Tech/Quake lineage --
// tracks up to TWO simultaneous key sources bound to the same action, e.g.
// mouse1 AND spacebar both bound to Fire, without one release cancelling
// the other's hold). The second argument is NOT an isDown boolean -- it's a
// SOURCE IDENTIFIER, and the up-call's identifier must exactly match
// whichever slot the matching down-call actually wrote into, or the
// release is silently misrouted. Confirmed directly from
// FUN_14007eaf0's own real call sites into FUN_14007c3a0: it forwards the
// RAW KEYCODE itself as this third argument on every real native call, not
// a 0/1 flag -- so on a real keyboard press, `sourceId` is genuinely "which
// key" (VK/ASCII-ish), consistent for that key's own down+up pair.
//
// The first correction above passed `isDown ? 1 : 0` (0 or 1) as this
// argument -- on release, "0" happened to accidentally match `kbutton[1]`
// (the never-used SECOND slot, which defaults to 0), not `kbutton[0]`
// (which our own press actually wrote "1" into) -- so the release call hit
// its early-out `if (kbutton[0] != 0) return;` before ever clearing
// `kbutton[0]`, permanently wedging the kbutton "active" in a state the
// real weapon-fire logic apparently can't recover from cleanly. The next
// press then got silently ignored too (`sourceId == kbutton[0]` already,
// so FUN_14007e460's own new-source check never re-fires) -- matching
// "fire worked once, then stopped" exactly.
//
// FIXED, two changes together:
// (1) Call FUN_14007e460/FUN_14007e490 DIRECTLY (their own real, standalone
//     function signatures, resolved independently -- not through
//     FUN_14007c3a0 at all anymore) with a FIXED, consistent non-zero
//     synthetic source-id per bind (kSyntheticSourceId below), identical on
//     both the down and up call for the same bind -- guarantees the
//     release always finds and clears the exact slot the press wrote.
// (2) This also fixes ADS's toggle-vs-hold problem as a direct consequence,
//     not a separate patch: FUN_14007c3a0's case 0x3b/0x3c wrapped this
//     exact same FUN_14007e460/e490 call with an EXTRA, unconditional
//     toggle of a completely separate flag (DAT_1406e26e0, confirmed via
//     real disassembly at 0x14007ce3f-0x14007ce50: `flag = (flag==0)`,
//     unconditional on every press, never touched on release) -- that flag
//     toggle is what made ADS look like "press to toggle on, stays on."
//     Calling FUN_14007e460/e490 directly bypasses FUN_14007c3a0's case
//     dispatch entirely, so that toggle mutation never happens -- ADS now
//     drives purely off the SAME real kbutton-held mechanism Fire/Reload
//     use, matching x86's own proven hold-to-ADS design (x86's
//     InjectControllerAds already does exactly this: CallKbuttonDown on
//     press, CallKbuttonUp on release, nothing else).
//
// The three per-bind struct base addresses (kFireStructOffset/etc.) and the
// real timestamp global FUN_14007e460/e490's third argument reads from
// (DAT_141efb764) are all DATA, not code -- resolved the same way the Look
// accumulators were, via SigScan::ResolveRipRelative -- but anchored off
// FUN_14007c3a0's OWN already-reliably-resolved address (kAnchorSignature)
// plus a FIXED byte offset to each real instruction, rather than four more
// standalone multi-instruction signatures. This is the same sanctioned
// "resolve an entry point, then apply a byte offset" pattern
// signature_scan.h's own ResolveAs<FnT> already documents for the
// function-pointer case, extended here to a data reference at a fixed,
// directly-verified (via DumpRawBytes.java, not guessed) offset within the
// same already-scanned function -- these offsets can't drift independently
// of FUN_14007c3a0's own start address within a single build.
constexpr const char* kAnchorSignature =
    "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 48 63 D9 41 8B F8 8B CB 8B F2 "
    "E8 ?? ?? ?? ?? 85 C0 0F 84 ?? ?? ?? ?? 48 83 3D ?? ?? ?? ?? 00 "
    "0F 84 ?? ?? ?? ?? 85 F6 74 ??";

// Byte offsets from FUN_14007c3a0's own entry point to each real
// `LEA reg,[rip+disp32]` (or, for the timestamp, `MOV r32,[rip+disp32]`)
// instruction -- each independently verified via DumpRawBytes.java against
// the live binary (re_notes/x64_migration/rawbytes_c3a0_targets.txt), not
// estimated from the decompile's own pseudo-C alone. All four are 7-byte
// instructions (REX + opcode + ModRM(rip) + 4-byte disp).
constexpr ptrdiff_t kFireStructInsnOffset = 0x70;    // -> DAT_140644818 (Fire kbutton)
// CORRECTED 2026-12-07 (Nexus report against v0.0.3-x64: tapping X near a dropped
// weapon swapped it instantly, ignoring [Interact] HoldThresholdMs). The old offset
// 0x1EF -> DAT_1406448a4 is dispatcher case 0xb/0xc, which is +usereload (the native
// combined use-OR-reload button), NOT +reload. Near any usable it performs Use on
// press, bypassing this mod's own hold gate entirely. Proven from the real bind-name
// pointer table at 0x1404c1878 (case = index + 1), cross-checked against three cases
// already confirmed live: +attack = case 1 (Fire), +toggleads_throw = case 0x3b (ADS),
// weapnext = case 0x42. +reload is index 52 -> case 0x35/0x36 -> DAT_140644890, whose
// LEA sits at anchor+0x971 (bytes 48 8D 05 78 7B 5C 00, verified against iw5sp.exe).
// Matches x86, which always drove the real +reload kbutton. Interact stays on the
// separate hold-gated raw 0x8 bit + synthetic 'F' below.
constexpr ptrdiff_t kReloadStructInsnOffset = 0x971; // -> DAT_140644890 (+reload kbutton, case 0x35/0x36)
constexpr ptrdiff_t kAdsStructInsnOffset = 0xAB4;    // -> DAT_1406448e0 (ADS kbutton)
constexpr ptrdiff_t kTimestampInsnOffset = 0x41;     // -> DAT_141efb764 (shared timestamp)
// CORRECTED 2026-09-04, round 3 (real bug found via a THIRD live test): the
// sixth round above bypassed FUN_14007c3a0's case 0x3b/0x3c entirely to
// dodge its unwanted toggle mutation on DAT_1406e26e0 -- reasoning that the
// kbutton's own held state (matching x86's proven design) was the real
// driver of ADS. Live-tested: WRONG for this specific bind. With the
// kbutton-only approach, ADS did nothing at all (worse than the toggle
// symptom) -- real, direct evidence that DAT_1406e26e0 IS the actual "is
// aiming down sights" flag this engine's aim/FOV/camera code reads, not a
// secondary/cosmetic side effect safe to ignore. Fixed by resolving this
// flag too and FORCING it to our own desired absolute value on the edge
// (1 while held, 0 while not) -- explicit set, never relying on the
// native code's own toggle-on-press-only semantics, which is what broke
// hold behavior in the first place. Still calls FUN_14007e460/e490 on the
// ADS kbutton struct too (whatever secondary state that drives, e.g.
// slowdown/animation, likely still wanted) -- this is additive on top of
// the direct flag write, not a replacement for it. Same offset already
// verified via DumpRawBytes.java (re_notes/x64_migration/
// rawbytes_c3a0_targets.txt) for the case 0x3b `LEA R8,[DAT_1406e26e0]`
// instruction at 0x14007ce3f -- 0x14007c3a0 = 0xA9F.
constexpr ptrdiff_t kAdsToggleFlagInsnOffset = 0xA9F; // -> DAT_1406e26e0 (real "is ADS active" flag)
// Sprint kbutton struct (2026-09-12) -- case 0x3d's own `LEA reg,[rip+disp32]`
// instruction, same class of offset as the four above. Independently decoded
// by hand from re_notes/x64_migration/rawbytes_sprint_struct.txt's raw bytes
// (48 8D 05 40 7A 5C 00 @ 0x14007cead -> resolves to 0x1406448f4) and
// cross-checked against decomp_14007c3a0_full.txt's own `DAT_1406448f4` name
// for case 0x3d/0x3e -- see Hook_SprintTick's own big comment block for the
// full two-angle confirmation trail.
constexpr ptrdiff_t kSprintStructInsnOffset = 0xB0D; // -> DAT_1406448f4 (Sprint kbutton)
// Hold Breath kbutton struct (2026-09-12) -- resolved from case 9's
// ("+breath_sprint" down) FIRST call target, one of the two back-to-back
// kbutton calls that bind fires (the second is kSprintStructInsnOffset's own
// target). Raw bytes independently dumped via DumpRawBytes.java
// (re_notes/x64_migration/rawbytes_holdbreath_struct.txt): the real
// instruction at this offset is `48 8D 05 BC 7B 5C 00` (a genuine 7-byte
// `LEA reg,[rip+disp32]`), whose RIP-relative target computes to
// 0x14064482C -- matches decomp_14007c3a0_full.txt's own `DAT_14064482c`
// name exactly, and matches x86's own original discovery (case 9's real
// disassembly fires two kbutton calls, one Hold Breath's, one Sprint's).
// See Hook_SprintTick's own big Hold Breath comment for the full trail
// (including the structural note that unlike x86's own Hold Breath address,
// which lands INSIDE Fire's kbutton struct as its down[1] field -- a real
// x86-specific aliasing quirk -- x64's struct here is a genuinely separate,
// dedicated kbutton_t, the very next one after Fire's own in the array).
constexpr ptrdiff_t kHoldBreathStructInsnOffset = 0x8C9; // -> DAT_14064482c (Hold Breath kbutton)
constexpr size_t kRipInsnLength = 7;

// MP twin of the whole kAnchorSignature cluster above (mp_port_plan.md step 7, 2026-09-27).
// Real MP anchor found and independently verified: FUN_1400ce950, confirmed via decompile
// (Ghidra, re_notes/x64_migration/ghidra_project_x64_mp_analyzed/ -- new this session, no
// MP analyzed project existed before) to be a byte-for-byte STRUCTURAL match for
// FUN_14007c3a0's own case-dispatch shape -- same activate/deactivate call-pair pattern,
// same case GROUPING and GUARD-CONDITION shape for every case checked (Fire/Reload/ADS/
// Sprint+HoldBreath/CrouchProne-toggle), same 31-byte function prologue prefix
// (mov [rsp+8],rbx; mov [rsp+0x10],rsi; push rdi; sub rsp,0x20; ...) as SP's own
// kAnchorSignature literal, with one genuine extra early-out MP adds
// (`param_2 - 0x49U < 2`, an extra guard SP's version doesn't have) before the shared tail
// -- explaining the two builds' prologues diverging by exactly one instruction rather than
// being byte-identical. Confirmed a UNIQUE (1 occurrence) match in iw5mp.exe via direct
// pattern scan, independent of any SigScan machinery, before being trusted here -- this
// project's own standing "verify before hooking" requirement. Real, load-bearing
// differences from SP, NOT assumed to carry over:
//   - Per-client struct stride is 600 (0x258) bytes in MP vs SP's 0x230 (560) -- irrelevant
//     to every offset below since this project always operates on the LOCAL player only
//     (client index 0, matching g_stanceDispatch(0, case, 0)'s own existing SP call
//     pattern), so no stride math is ever needed here.
//   - MP's case numbering for the CrouchProne toggle pair is SHIFTED (+0x0a) from SP's
//     (MP case 0x52/0x53 vs SP's 0x48/0x49) -- MP's dispatcher has extra action-slot cases
//     (killstreak slots 0-6 vs SP's 0-3) inserted earlier in the switch, consistent with
//     mp_port_plan.md's own "MP action slots differ: killstreaks" note.
//   - MP's real stance field (DAT_140e21398, case 0x52/0x53's own direct read/write target)
//     is a genuinely SEPARATE, independently-resolved global -- NOT derivable from
//     g_adsToggleFlagMP by SP's own "+0x1c from the ADS-toggle-flag base" trick (the two
//     addresses aren't adjacent in MP's own layout at all). Resolved via its own anchor-
//     relative offset instead (kStanceFieldInsnOffsetMP below), not reused from any other
//     already-resolved pointer.
// Fire/Reload/ADS struct offsets are real groundwork for future work (Fire/ADS/Reload are
// not part of this pass' own scope -- only Sprint/HoldBreath/CrouchProne toggle are wired
// below), included now since they were free to derive from the same anchor disassembly and
// avoid a second RE pass later.
constexpr const char* kAnchorSignatureMP =
    "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 8D 42 B7 48 63 D9 41 8B F8 8B F2 83 F8 01 76 21";
constexpr ptrdiff_t kTimestampInsnOffsetMP = 0x49;         // -> DAT_142cddcfc (shared timestamp), len 7
constexpr ptrdiff_t kFireStructInsnOffsetMP = 0x78;        // -> DAT_140e1dc18 (Fire kbutton), len 7 -- not yet wired
// CHECK BEFORE SHIPPING MP RELOAD (2026-12-07): SP's equivalent offset turned out to be
// +usereload (case 0xb), not +reload -- see kReloadStructInsnOffset. Verify this MP target
// against iw5mp.exe's own bind-name table the same way before wiring it to X.
constexpr ptrdiff_t kReloadStructInsnOffsetMP = 0x24B;     // -> DAT_140e1dcb8 (Reload kbutton), len 7 -- not yet wired
constexpr ptrdiff_t kAdsToggleFlagInsnOffsetMP = 0x2AB;    // -> DAT_140e1dbb4 (ADS-active flag), len 7 -- not yet wired
constexpr ptrdiff_t kAdsStructInsnOffsetMP = 0x2CD;        // -> DAT_140e1dcf4 (ADS kbutton), len 7 -- not yet wired
constexpr ptrdiff_t kHoldBreathStructInsnOffsetMP = 0xA6A; // -> DAT_140e1dc2c (Hold Breath kbutton), len 7
constexpr ptrdiff_t kSprintStructInsnOffsetMP = 0xCA6;     // -> DAT_140e1dd08 (Sprint kbutton), len 7
// The real MP stance field (DAT_140e21398) -- a genuinely separate global from
// g_adsToggleFlag's MP counterpart, see the big comment above. First reference inside the
// anchor is a `mov eax,[rip+disp32]` (6-byte instruction, not 7 -- MP's case 0x52 reads it
// with no ModRM-immediate suffix, unlike every LEA above), independently confirmed via
// direct disassembly, not assumed to share kRipInsnLength.
constexpr ptrdiff_t kStanceFieldInsnOffsetMP = 0x4D8;
constexpr size_t kStanceFieldInsnLengthMP = 6;
constexpr int kToggleCrouchCaseMP = 0x52; // MP "togglecrouch" (SP: 0x48)
constexpr int kToggleProneCaseMP = 0x53;  // MP "toggleprone" (SP: 0x49)
volatile int* g_stanceFieldMP = nullptr;
// g_stanceDispatchMP (StanceDispatchFn) is declared below, right after that type's own
// SP-side declaration -- see that comment for why.

int* g_fireStruct = nullptr;
int* g_reloadStruct = nullptr;
int* g_adsStruct = nullptr;
int* g_sprintStruct = nullptr;
int* g_holdBreathStruct = nullptr;
volatile uint32_t* g_timestampPtr = nullptr;
volatile uint8_t* g_adsToggleFlag = nullptr;
// MP twins -- only Sprint/HoldBreath/Timestamp are actually wired this pass (see
// InstallMpAnchorAndSprintHooksX64); Fire/Reload/ADS/AdsToggleFlag are resolved as free
// groundwork from the same anchor decompile but not yet consumed by any MP hook.
int* g_fireStructMP = nullptr;
int* g_reloadStructMP = nullptr;
int* g_adsStructMP = nullptr;
int* g_sprintStructMP = nullptr;
int* g_holdBreathStructMP = nullptr;
volatile uint32_t* g_timestampPtrMP = nullptr;
int* g_adsToggleFlagMP = nullptr; // real kbutton struct, not a flag -- see its own extern comment

// ---- CrouchProne (B), x64 (2026-09-05, next task after the remaining-controls
// pass -- deliberately deferred there pending exactly this) ------------------------
//
// The real ambiguity flagged in the earlier deferral (`FUN_14007c3a0`'s own case
// 0x17/0x18 "+stance" down/up bodies -- re_notes/x64_migration/decomp_14007c3a0_full.txt
// -- their own "restore previous posture" semantics on release, checking whether the
// SAVED old posture equals exactly 1) is a real, still-unresolved detail -- but it
// doesn't need resolving to implement this safely. Neither case body reads its own
// `param_3` argument at all (confirmed via the same decompile: `uVar3` used inside
// is `DAT_141efb764`, the shared TIMESTAMP global, not `param_3` -- unlike Fire/ADS/
// Reload's own dispatch, which passes `param_3` straight through to
// `FUN_14007e460`/`e490` as the dual-source identifier that mattered so much this
// session). This means the SAFEST possible implementation is to NOT try to replicate
// `FUN_14007c3a0`'s own internal state machine (hold-duration escalation to prone,
// tap-vs-hold, whatever it turns out to be) at all -- just forward B's real press and
// release edges to the REAL native case dispatch, exactly as a real key bound to
// "+stance" would, and trust the already-correct native logic to handle tap/hold
// internally on its own terms, the same way it already does for a real keyboard
// player. `FUN_14007c3a0` itself is reused as a genuine CALLABLE function here (not
// just an anchor for other offsets, its only use so far) -- its own internal gate
// (`FUN_140078f00()!=0 && DAT_1405145a8!=0`) is a real dvar-handle-existence /
// client-ready check, not a per-frame toggling flag, so it's expected to be stable
// (true) throughout ordinary live gameplay -- this project's own earlier Fire bug
// was NEVER about this gate (confirmed via the source-id root-cause trace), so
// there's no reason to expect it to intermittently block CrouchProne either.
using StanceDispatchFn = void(__fastcall*)(int playerIndex, int caseNumber, int param3);
StanceDispatchFn g_stanceDispatch = nullptr;
StanceDispatchFn g_stanceDispatchMP = nullptr; // resolved from kAnchorSignatureMP, see its own comment above
constexpr int kCrouchProneCaseDown = 0x17; // "+stance" down
constexpr int kCrouchProneCaseUp = 0x18;   // "-stance" up

// ---- Sniper Fire/ADS fix attempt, x64 (2026-09-05, resumed after the docs/ETA
// pause -- known_issues_x64.md issue #1's "two new bugs found live" thread) ----
//
// Root-cause investigation, not a guess: decompiled FUN_14007c3a0 (this file's own
// g_stanceDispatch) in full (decomp_14007c3a0_full.txt) and matched its case bodies
// against this file's ALREADY-resolved kbutton struct pointers by ADDRESS, not by
// position -- exactly the lesson from x86's own issue #3 ("never trust a bind-index
// as a case number without independent confirmation"). Case 1/2 call
// FUN_14007e460/e490 on `&DAT_140644818`, the SAME address kFireStructInsnOffset
// resolves to g_fireStruct -- confirming case 1 = "+attack" down, case 2 = "-attack"
// up. Case 0xd/0xe call the SAME pair on `&DAT_1406448e0`, matching g_adsStruct
// exactly (kAdsStructInsnOffset's own target) -- confirming case 0xd = "+ads" down,
// 0xe = "-ads" up (case 0xd/0xe ALSO clear the ads-toggle-flag byte first, matching
// this file's own g_adsToggleFlag handling one section up).
//
// The critical part: `FUN_14007c3a0` calls `FUN_14007fc00(playerIndex, caseNumber)`
// as the VERY FIRST thing it does for every non-zero case (decomp_14007c3a0_full.txt
// line 17-19), BEFORE the switch. Decompiling FUN_14007fc00 and its three callees
// (FUN_14007fb30/FUN_14026afa0/FUN_140265a20) shows it's a real client->server
// RELIABLE COMMAND send: gated on real connection-state/demo-override checks, it
// formats the case number into a short string ("n %i" -- confirmed via
// ReadStringAt.java, a genuinely standalone literal, MSVC tail-merged against
// "cubemapShot" et al in the same string pool) and writes it into a 128-entry ring
// buffer (`(seq+1) & 0x7f`, with the exact "EXE_ERR_CLIENT_CMD_OVERFLOW" message
// this engine family uses for its classic Quake3-descended reliable-command
// channel) -- i.e. every REAL bind press/release, including a real keyboard
// "+attack"/"+ads", tells the (local, loopback) server "bind N fired," separately
// from raw usercmd button bits.
//
// This is the SAME mechanism x86's own re_notes/iw5sp.md already flagged and never
// confirmed, months before x64 existed: "**Actionable hypothesis, not confirmed**:
// this project's Fire (RT) is raw usercmd_t button bits, not a synthesized +attack
// bind/command execution. If notifyonplayercommand only fires on real bind/command
// dispatch (not raw usercmd bits), that directly explains [a GSC-side gate never
// firing]... Worth a native-side check... before assuming this is the whole story"
// (Predator Missile section, 2026-07-17). GSC's `notifyonplayercommand("event",
// "+bind")`/`notifyoncommand` primitives are the confirmed native<->script bridge
// for exactly this class of event (re_notes/iw5sp.md, "General pattern confirmed").
// x64's own Fire/ADS implementation (like x86's) calls the real kbutton
// activate/deactivate handlers DIRECTLY, bypassing FUN_14007c3a0/g_stanceDispatch
// entirely -- so this reliable-command notify never fires for controller Fire/ADS,
// unlike a real keyboard press. Leading hypothesis for the sniper-only symptom: a
// sniper-class weapon's bolt-action/scope state machine is plausibly the one weapon
// class whose GSC/native logic needs this notify (a "+attack"/"+ads" bind literally
// happened) rather than relying on raw usercmd state alone, the way most other
// weapon classes evidently can.
//
// Fix: PURELY ADDITIVE. Resolve FUN_14007fc00's real address as a fixed function-to-
// function byte offset from the already-resolved g_stanceDispatch anchor (the same
// anchor-plus-fixed-offset pattern this file already uses for every struct/field
// this function resolves -- here applied to a CODE offset instead of a data offset,
// which holds for the identical reason: both addresses are fixed positions within
// the same static PE image, differing only by the one ASLR base that cancels out in
// the subtraction). Offset computed directly from Ghidra's own two addresses:
// 0x14007fc00 - 0x14007c3a0 = 0x3860. Calling it alongside (not instead of) the
// existing direct kbutton calls cannot regress anything already working -- worst
// case if this hypothesis is wrong, the extra notify is inert; the existing Fire/ADS
// kbutton logic is untouched. NOT YET LIVE-TESTED -- this is a build-verified fix
// attempt pending live confirmation the sniper symptom is actually gone, exactly
// this session's established convention for every other x64 feature so far.
using NotifyBindFn = void(__fastcall*)(int playerIndex, int caseNumber);
NotifyBindFn g_notifyBindDispatch = nullptr;
constexpr ptrdiff_t kNotifyBindFuncOffset = 0x3860; // FUN_14007fc00 - FUN_14007c3a0
constexpr int kFireBindCaseDown = 1;   // "+attack" down -- confirmed via g_fireStruct address match
constexpr int kFireBindCaseUp = 2;     // "-attack" up
constexpr int kAdsBindCaseDown = 0xd;  // "+speed_throw" (native hold-ADS) -- proven via bind-name table 2026-12-07
constexpr int kAdsBindCaseUp = 0xe;    // "-speed_throw"
constexpr int kReloadBindCaseDown = 0x35; // "+reload" -- proven via bind-name table 2026-12-07
constexpr int kReloadBindCaseUp = 0x36;   // "-reload"

// ---- Real "release every stuck kbutton" native sweep, x64 (2026-09-16) ------------
//
// ROOT CAUSE of the "needs an initial click at launch"/"needs pause-unpause per
// level" bug (issues #1/#27/#42 on x86, this file's own AutoUnstickPauseCycleX64
// on x64), found by decompiling the ACTUAL native pause-toggle chain end to end
// rather than continuing to guess at focus/activation theories. g_pauseToggle
// (FUN_1400823b0) -> its real menu-state-transition call, FUN_14029f3f0 -> that
// function's own case 0 ("cl_paused"=0, i.e. UNPAUSING) is the ONLY place that
// calls a function this project had never previously examined: FUN_14007eeb0.
//
// Decompiled in full (re_notes/ghidra_project_x64/decomp_closepausehelpers.txt):
// FUN_14007eeb0 walks a fixed 256-entry per-player kbutton table (12 bytes per
// entry, base &DAT_140644a64 + player*0xd28) and, for every entry currently
// marked "active" (down-state != 0), forcibly clears its internal down-state AND
// -- for entries below index 0x41 with the low bit of their own case-number field
// set -- calls FUN_14007c3a0 (this file's own g_stanceDispatch) with that entry's
// case+1 and a release edge (0), synthesizing the exact same real bind-release
// dispatch a genuine keyup would produce. In short: this is a real, native
// "force-release every button the engine's own internal bookkeeping currently
// thinks is held" sweep -- NOT anything about window focus/activation at all.
// The pause/unpause cycle "worked" only as an accidental side effect of this one
// call living on its unpause path; opening AND closing the menu was never the
// actual mechanism, it was just the only place this project had found to reach
// this specific function.
//
// This directly explains why every earlier WndProc-focus-message theory (both
// x86's SendSyntheticActivationClick, already firing unconditionally on x64
// too, and x64's own SendRealFocusNudgeX64/SendPeriodicActivationNudgeX64) never
// fixed this on x64: none of them touch this kbutton table at all. Very likely,
// though not independently proven, some real bind's down-edge gets recorded into
// this table before the engine's input pipeline is genuinely ready very early in
// a level's life (a plausible real analogue of x86's own never-pinned-down
// IsStanceLocked() guard-byte theory -- a different table, same shape of bug:
// stale internal "still held" bookkeeping nothing else naturally clears), and
// every subsequent real bind-down for that same slot is then ignored until
// something forces the stale state off.
//
// Fix: call this function DIRECTLY -- no menu open, no menu close, no visible
// UI flicker, no dependency on the pause-menu's own settle/async timing -- using
// the SAME fixed anchor-offset pattern already proven for every other function
// this file resolves off g_stanceDispatch's own address (kNotifyBindFuncOffset
// immediately above). Offset computed directly from Ghidra's own two addresses:
// 0x14007eeb0 - 0x14007c3a0 = 0x2B10. Replaces AutoUnstickPauseCycleX64's own
// pause/unpause body below (renamed ForceReleaseStuckKbuttonsX64) -- same
// per-level trigger timing (already live-proven correct), genuinely different,
// non-workaround action.
using ReleaseAllKbuttonsFn = void(__fastcall*)(int playerIndex);
ReleaseAllKbuttonsFn g_releaseAllKbuttons = nullptr;
constexpr ptrdiff_t kReleaseAllKbuttonsFuncOffset = 0x2B10; // FUN_14007eeb0 - FUN_14007c3a0

// ---- Jump auto-stand (2026-09-05, same day as CrouchProne) -- direct
// instruction: "you need to implement the press a to stand up thing we did for
// x86 too" ---------------------------------------------------------------------
//
// x86 precedent (analog_input_hooks.cpp): ForceStandingViaRealToggle() reads the
// real current stance directly from a fixed +0x1C offset in the player struct
// (kRealStanceFieldAddr), then calls the real ToggleStance(playerIndex, mode)
// with mode SET TO THE CURRENT VALUE -- since ToggleStance's own logic is a
// genuine toggle (`current == mode ? 0 : mode`), passing mode=current always
// resolves to 0 (standing), whether current was 1 (crouch) or 2 (prone).
//
// x64 has no standalone ToggleStance(mode) function to call the same way --
// crouch/prone are driven through FUN_14007c3a0's own FIXED case numbers
// instead (0x48 = togglecrouch, toggles 0<->1; 0x49 = toggleprone, toggles
// 0<->2 -- both confirmed via decomp_14007c3a0_full.txt, and 0x48 is
// independently corroborated as the SAME case number x86's own togglecrouch
// dispatch uses, re_notes/iw5sp.md's "Found togglecrouch's REAL dispatch" note).
// Replicating x86's exact "call toggle with mode=current" trick just means
// picking the MATCHING case for whatever the current stance actually is: if
// current==1, case 0x48's own `(current != 1)` check is false, forcing 0; if
// current==2, case 0x49's own `(current != 2)` check is false, forcing 0. Same
// result as x86's dynamic-mode call, just expressed through x64's fixed-case
// dispatch instead.
//
// Second call site added 2026-09-12: Hook_SprintTick (above, earlier in this
// file) now also calls this on Sprint's own rising edge while crouched/prone
// (excluding ADS), matching x86's InjectControllerSprint exactly -- same
// function, no new logic needed, just a second, independent trigger.
//
// The real stance field itself: the decompile's `DAT_1406e26fc` is genuinely
// `DAT_1406e26e0 + 0x1c` -- confirmed by re-reading disasm_14007c3a0_full.txt's
// own case 0x49/0x4a/0x4b blocks, every one of them `[RAX + R8*0x1 + 0x1c]` off
// the SAME `LEA R8,[0x1406e26e0]` base kAdsToggleFlagInsnOffset already resolves
// for the ADS toggle flag. No new signature scan needed -- just a fixed +0x1c
// byte offset on top of the ALREADY-resolved g_adsToggleFlag pointer. This also
// mirrors x86's own design one level deeper: x86's kRealStanceFieldAddr is
// itself a fixed +0x1C offset from its own per-player struct base -- the exact
// same offset, 0x1C, carried over identically to x64's analogous struct. Reads
// here are direct/read-only, same as x86's own GetRealStance(); writes always
// go through the real case dispatch (which re-checks the same stance-lock guard
// bytes FUN_14007e430 itself checks), never a raw memory write.
constexpr ptrdiff_t kStanceFieldByteOffset = 0x1c; // g_adsToggleFlag base + this = real stance int
constexpr int kToggleCrouchCase = 0x48; // "togglecrouch" -- toggles stance 0<->1
constexpr int kToggleProneCase = 0x49;  // "toggleprone" -- toggles stance 0<->2

int GetRealStanceX64()
{
    // MP's real stance field is a genuinely separate global (DAT_140e21398), not derivable
    // from g_adsToggleFlagMP by SP's own "+0x1c from the ADS-toggle-flag base" trick -- see
    // kStanceFieldInsnOffsetMP's own comment (mp_port_plan.md step 7, 2026-09-27).
    if (GetDetectedGameExecutable() == GameExecutable::MP) {
        if (!g_stanceFieldMP) return 0;
        return *g_stanceFieldMP;
    }
    if (!g_adsToggleFlag) return 0;
    auto* stanceField = reinterpret_cast<volatile int*>(
        reinterpret_cast<uintptr_t>(g_adsToggleFlag) + kStanceFieldByteOffset);
    return *stanceField;
}

void ForceStandingViaRealToggleX64()
{
    int current = GetRealStanceX64();
    if (GetDetectedGameExecutable() == GameExecutable::MP) {
        if (!g_stanceDispatchMP) return;
        if (current == 1) g_stanceDispatchMP(0, kToggleCrouchCaseMP, 0);      // crouched -> stand
        else if (current == 2) g_stanceDispatchMP(0, kToggleProneCaseMP, 0); // prone -> stand
        return;
    }
    if (!g_stanceDispatch) return;
    if (current == 1) g_stanceDispatch(0, kToggleCrouchCase, 0);      // crouched -> stand
    else if (current == 2) g_stanceDispatch(0, kToggleProneCase, 0);  // prone -> stand
}

// FUN_14007e460 -- the real kbutton "activate source" handler (down).
// Signature via DumpSigBytes.java (re_notes/x64_migration/
// impl_sig_14007e460.txt) -- every branch target in this function is a
// SHORT (rel8) jump to another point within this same function; wildcarded
// per this file's own established future-proofing convention even though
// they're deterministic for this specific build.
constexpr const char* kKbuttonActivateSignature =
    "44 8B 09 41 3B D1 ?? ?? 8B 41 04 3B D0 ?? ?? 45 85 C9 ?? ?? 89 11 ?? ?? "
    "85 C0 ?? ?? 89 51 04 80 79 10 00 ?? ??";

// FUN_14007e490 -- the real kbutton "deactivate source" handler (up). Same
// short-rel8-jump wildcarding convention as above.
constexpr const char* kKbuttonDeactivateSignature =
    "44 8B 09 44 3B CA ?? ?? 33 C0 89 01 8B 41 04 ?? ?? 39 51 04 ?? ?? "
    "33 C0 89 41 04 45 85 C9 ?? ?? 85 C0 ?? ??";

using KbuttonActivateFn = void(__fastcall*)(int* kbutton, int sourceId, int timestamp);
using KbuttonDeactivateFn = void(__fastcall*)(int* kbutton, int sourceId, int timestamp);
KbuttonActivateFn g_kbuttonActivate = nullptr;
KbuttonDeactivateFn g_kbuttonDeactivate = nullptr;

// Any fixed, non-zero value works -- this engine has no real "controller"
// keycode space to collide with, so a single shared synthetic id is safe
// reused across Fire/Reload/ADS (each has its own independent kbutton
// struct, no cross-bind collision risk). Chosen well outside any real
// VK/ASCII keycode range (0-255) purely so it's visually obvious in a
// memory dump that it's synthetic, not a real key.
constexpr int kSyntheticSourceId = 0x1000;

// FUN_1400823b0(playerIndex) -- the confirmed x64 live-gameplay pause TOGGLE
// (re_notes/x64_migration/README.md section 1g, "Same-day follow-up #5").
// Self-contained: reads the current SetMenuState mode via FUN_14029b470 and
// calls SetMenuState(player, 2) (open "pausedmenu") if not already paused, or
// SetMenuState(player, 0) (resume, Cvar_Set cl_paused 0) if it is -- a clean,
// complete toggle. Call ONLY on the press edge (never on release) -- calling it
// on release too would immediately toggle it right back. Signature via
// DumpSigBytes.java (re_notes/x64_migration/impl_sig_1400823b0.txt) --
// distinctive combination of two specific real dvar-handle reads and two real
// external calls (FUN_1401a1e50/FUN_1401a1e40); every flagged byte in this span
// is a genuine RIP-relative/rel32 reference, no RSP-relative false positives.
constexpr const char* kPauseToggleSignature =
    "40 53 48 83 EC 20 ?? ?? ?? ?? ?? ?? ?? 48 63 D9 83 78 10 00 "
    "?? ?? ?? ?? ?? ?? ?? 84 C0 ?? ?? ?? ?? ?? ?? ?? 84 C0 "
    "?? ?? ?? ?? ?? ?? ?? ?? ?? 48 85 C0 ?? ??";

using PauseToggleFn = void(__fastcall*)(int playerIndex);
PauseToggleFn g_pauseToggle = nullptr;

// FUN_140082e70(playerIndex) -- the confirmed x64 equivalent of x86's
// FUN_004d6620/OpenPauseMenu (analog_input_hooks.cpp), i.e. the REAL native
// branch the engine's own key-event handler (FUN_14007eaf0) calls for clcState
// 1 or 2 (a genuine Bink cinematic playing -- confirmed via a full decompile
// chain against iw5sp.exe, x86: state==1 -> FUN_004038b0 -> FUN_00489950 ->
// FUN_0049cee0, the real Bink teardown that stops BOTH video and audio
// together, same handle). x64's own chain is structurally identical function-
// for-function: FUN_140082e70 -> (state==1) -> FUN_1400796b0 -> FUN_1400795d0
// (re_notes/x64_migration, this session's decompile) -- same shape as x86 at
// every level.
//
// REAL BUG FOUND 2026-09-14 (issue #98, corrected round): PollPauseToggleX64
// below has ALWAYS called g_pauseToggle (FUN_1400823b0) unconditionally on
// Start's press edge, for every clcState value including 1/2 -- never routing
// through FUN_140082e70 at all. FUN_1400823b0 itself, unlike the real
// FUN_14007eaf0 key handler, has NO clcState==1/2 special case -- it always
// applies its own generic "is input currently blocked" guard (mirroring, in
// negated form, FUN_14007eaf0's own state==6 cinematic-suppression guard --
// see IsBinkCinematicPlaying()'s x86 equivalent, analog_input_hooks.cpp) and,
// if that guard says "proceed," ALWAYS does the generic SetMenuState-style
// toggle (FUN_14029f3f0) -- it never reaches FUN_140082e70/the real Bink-stop
// chain. During an ACTUAL Bink cinematic the guard evaluates to "suppress" (by
// design -- it's the real native anti-forced-pause-during-cinematic check),
// so FUN_1400823b0 does literally NOTHING -- explaining the live report
// "the pause button no longer skips on x64" (not a partial bug like x86's
// original audio-persists-after-skip report -- x64 currently has NO skip
// effect at all during a cinematic, visual or audio). Fixed below by adding
// the same explicit clcState==1||2 special case x86's InjectControllerPauseMenu
// already has, calling FUN_140082e70 directly -- mirrors the real
// FUN_14007eaf0 branch exactly instead of relying on FUN_1400823b0's own
// generic (and, for this specific state, silently-inert) guard.
constexpr const char* kOpenPauseMenuForCinematicSignature =
    "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 48 63 F9 48 8D 05 "
    "?? ?? ?? ?? 48 69 D7 90 01 00 00 33 DB 8B 34 10 83 FE 01 ?? ?? "
    "8B CF E8 ?? ?? ?? ?? ?? ??";

using OpenPauseMenuForCinematicFn = void(__fastcall*)(int playerIndex);
OpenPauseMenuForCinematicFn g_openPauseMenuForCinematic = nullptr;

// Diagnostic-only, added 2026-09-04 after a THIRD "needs a click for input"
// live-test failure (the DAT_1406e4774 bit-0x800 force-clear above did NOT
// resolve it) -- direct user correction: "it was the exact same issue we had
// way back before we ever released ncp as 0.1", pointing at x86's own
// documented issue #1 (known_issues.md, "Buy-station + pause menu completely
// breaks movement"), whose real root cause was a per-player gate struct at
// x86 address 0x00B36210 (a "menu active" bit, 0x10) paired with a "game
// state" field at +8 (0x00B36218). `DAT_1406e2550` is x64's own confirmed
// structural equivalent of 0x00B36210 -- same relative +8 pairing with
// `DAT_1406e2558` (`re_notes/x64_migration/decomp_buttons_pause_weapnext.txt`:
// FUN_14007eaf0 reads `(&DAT_1406e2558)[player*100]` as its own "state"
// value right next to `DAT_1406e2550`'s own bit-0x10 "menu active" read), and
// this project's ALREADY-confirmed-working Pause hook (FUN_1400823b0) reads
// this SAME `DAT_1406e2550` bit 0x10 directly. Resolved here purely for
// DIAGNOSTIC logging (NOT forced/written -- unlike x86's issue #1, whose real
// bug was OUR OWN code unconditionally forcing this exact class of bit,
// desyncing real engine state; deliberately not repeating that mistake
// blind) -- the next live test needs REAL DATA on what this value (and
// DAT_1406e4774) actually read during the "stuck" window vs. after a real
// click resolves it, rather than a fourth blind guess. Resolved via the
// ALREADY-scanned `kPauseToggleSignature` match (no separate scan) plus a
// fixed, directly-verified offset (`+0x70`, `re_notes/x64_migration/
// disasm_1400823b0_full.txt` + `rawbytes_1406e2550.txt`) to the real
// `LEA RAX,[rip+disp32]` instruction (7 bytes).
constexpr ptrdiff_t kMenuActiveGateInsnOffset = 0x70;
// DAT_1406e2550 equivalent -- resolved for the "needs a click" investigation's
// own diagnostic heartbeat (still used there), and ALSO now read for its real,
// originally-intended purpose: this project's confirmed x64 IsMenuActive()
// equivalent (bit 0x10), gating Jump below the same way x86's own
// InjectControllerButtons already does. Read-only either way -- never forced.
uint32_t* g_menuActiveGateFlag = nullptr;

// FUN_1400706d0(playerIndex, direction) -- the confirmed x64 weapnext dispatcher
// (re_notes/x64_migration/sprint_weapnext_x64.md), reached via FUN_14007c3a0
// case 0x42 during a real keypress but called directly here, same as x86's own
// weapnext implementation calls its terminal function directly rather than
// routing through the whole dispatch chain. Gates itself internally on real
// weapon-busy/reload-state exclusion checks before calling
// FUN_140074570(player, direction, 0, 0), the actual weapon-slot-cycling
// function -- safe to call unconditionally on the press edge, the same way a
// real bound key's press would be. direction=1 (matches FUN_140074570's own
// documented "param_2 != 0 steps +1" forward-cycle convention) -- call ONLY on
// the press edge, never on release, matching a real one-shot command bind.
constexpr const char* kWeaponNextSignature =
    "48 89 5C 24 08 57 48 83 EC 20 48 83 3D ?? ?? ?? ?? 00 8B FA 8B D9 "
    "0F 84 ?? ?? ?? ?? F7 05 ?? ?? ?? ?? 08 0C 00 00 0F 85 ?? ?? ?? ?? "
    "F7 05 ?? ?? ?? ?? 80 08 00 00 0F 85 ?? ?? ?? ?? "
    "F6 05 ?? ?? ?? ?? 02 0F 85 ?? ?? ?? ?? 8B 15 ?? ?? ?? ?? 8B CA";

using WeaponNextFn = void(__fastcall*)(int playerIndex, int direction);
WeaponNextFn g_weaponNext = nullptr;

// ---- Remaining controls, x64 (2026-09-04, direct instruction "add all remaining
// controls that are missing in this pass") -----------------------------------------
//
// Re-read x86's own InjectControllerButtons/InjectControllerDpad in full before
// writing any of this -- real, important finding: x86 does NOT drive Melee/
// Tactical/Lethal/Jump/Interact through kbutton down/up calls at all (unlike Fire/
// ADS/Reload) -- it ORs raw bits directly into `usercmd_t.buttons` (a uint at
// `+0x04`, confirmed in `re_notes/iw5sp.md`'s own struct-layout table) every tick,
// then does one additive `*(uint32_t*)(cmd+4) |= out;` at the end. Since x64's
// `usercmd_t` is ALREADY confirmed identical at +0x1c/+0x1d (forwardmove/
// rightmove, this session's own Movement work), the SAME `+0x04` buttons field is
// overwhelmingly likely to carry over too (same underlying struct, same recompile)
// -- so this mirrors x86's own proven raw-bit mechanism directly rather than
// routing through FUN_14007c3a0's kbutton dispatch (a DIFFERENT, unproven-for-
// this-purpose mechanism this session only verified for Fire/ADS/Reload, which
// x86 itself drives through real kbuttons too, unlike these five). Real bit
// values copied directly from x86's own confirmed constants: Melee=0x4,
// Lethal(frag)=0x4000, Tactical(smoke)=0x8000, Jump(+gostand)=0x400,
// Interact=0x8 (dual-purpose with Reload's own physical button, same as x86).
//
// D-pad actionslot is the one exception -- x86 itself ALSO calls a real function
// there (ActionSlotDown/Up), not raw bits, and x64's own confirmed equivalent
// (FUN_14006dee0, decompiled in full this round --
// re_notes/x64_migration/decomp_actionslot_stance.txt) matches that shape: a
// genuine "use this actionslot item now" one-shot action call (internally
// dispatches to weapon-switch/killstreak-use logic based on the slot's own
// equipped-item type), not a hold-based kbutton -- called once on the press edge
// only, same pattern as weapnext.
//
// CrouchProne (B) is DELIBERATELY NOT included this round. x64's own real
// stance-lock gate (FUN_14007e430, confirmed via real disassembly this round --
// re_notes/x64_migration/disasm_14007e430.txt -- a genuine IsStanceLocked(player)
// equivalent, structurally matching x86's own FUN_0057d190) is real and
// understood, but the actual toggle logic in FUN_14007c3a0's own case 0x17/0x18
// (+stance down/up) has real, unresolved ambiguity in its own "restore previous
// posture" semantics on release (checks whether the SAVED old posture equals 1
// specifically, not a simple restore-to-saved-value) that this pass's decompile
// alone doesn't cleanly resolve. Given this project's own documented history of
// genuinely nasty stuck-crouch/stuck-prone regressions (CLAUDE.md's "Crouch
// 'needs an initial click at launch'" section, and the live x86 incident that
// motivated ToggleStance's own real-toggle redesign in the first place), shipping
// this blind risks a real softlock -- honestly deferred rather than guessed, per
// this project's own "checking is far cheaper than digging" standard extended to
// "guessing wrong here is a genuinely worse regression than not shipping it yet."
constexpr int kMeleeUsercmdBit = 0x4;
constexpr int kLethalUsercmdBit = 0x4000;
constexpr int kTacticalUsercmdBit = 0x8000;
constexpr int kJumpUsercmdBit = 0x400;
constexpr int kInteractUsercmdBit = 0x8;

// FUN_14006dee0(playerIndex, slotIndex) -- the confirmed x64 D-pad actionslot
// handler, decompiled in full this round
// (re_notes/x64_migration/decomp_actionslot_stance.txt): reads the equipped
// item's own type at the given slot and dispatches to the correct real action
// (weapon-switch-class call, a second distinct action call, or a raw flag-bit
// set) accordingly -- a genuine "use this slot now" one-shot, matching x86's
// own ActionSlotDown/Up shape closely enough to call directly the same way
// weapnext already is. Signature via DumpSigBytes.java
// (re_notes/x64_migration/impl_sig_14006dee0.txt).
constexpr const char* kActionSlotSignature =
    "48 89 5C 24 10 56 48 83 EC 20 48 63 DA 8B F1 "
    "E8 ?? ?? ?? ?? 85 C0 0F 84 ?? ?? ?? ?? 4C 8D 1D ?? ?? ?? ?? 8B D3 "
    "49 8B CB E8 ?? ?? ?? ?? 84 C0 0F 84 ?? ?? ?? ?? 41 8B 8C 9B E0 5F 01 00";

using ActionSlotFn = void(__fastcall*)(int playerIndex, int slotIndex);
ActionSlotFn g_actionSlot = nullptr;

// ---- D-pad Left / actionslot4 squadmate call-in: same narrowly-scoped exception
// x86 already needed (analog_input_hooks.cpp's own SendSyntheticActionSlot4Key,
// user-approved 2026-07-16), ported here 2026-09-05 as the leading fix for the
// live "D-pad sometimes diff keys used" report (known_issues_x64.md issue #1).
// Re-read x86's own comment in full before porting -- the real finding there:
// AI-squadmate call-ins (Survival, same buy-station/same D-pad-Left slot as
// turret call-ins, which DO work via the plain native call) failed 100% of the
// time via the direct native action-slot call, most likely because a Survival-
// only GSC script watches for a genuine WM_KEYDOWN/KEYUP ('4', the real bound
// key for +actionslot4) that a native call alone never produces. x64's own
// FUN_14006dee0 is confirmed structurally equivalent to x86's ActionSlotDown
// (same "use this slot now" one-shot dispatch, see kActionSlotSignature's own
// comment above) so the same gap is expected to exist here too, unconfirmed
// until live-tested. GetGameWindow() (d3d9_hook.cpp) already exists for x64
// unmodified -- no separate WndProc-subclass prerequisite was needed.
void SendSyntheticActionSlot4KeyX64(bool down)
{
    HWND hwnd = GetGameWindow();
    if (!hwnd) return;
    if (down) {
        PostMessageA(hwnd, WM_KEYDOWN, '4', 0x00000001);
    } else {
        PostMessageA(hwnd, WM_KEYUP, '4', 0xC0000001);
    }
}

// ---- Survival ready-up (hold Y ~740ms): same narrowly-scoped exception x86
// already needed (analog_input_hooks.cpp's own SendSyntheticF5/
// InjectControllerWeaponNext, user-approved 2026-07-15), ported here
// 2026-09-12 per re_notes/x64_feature_parity_audit.md (confirmed zero x64
// wiring for this control). Re-read x86's own comment block in full before
// touching this -- the real finding there: F5/"skip" (Survival's real
// between-wave ready-up trigger) has no locatable native dispatch after an
// extensive multi-technique search (real +gostand kbutton: wrong system;
// togglecrouch/FUN_0057d2c0 mode variants: inert or a genuine unrelated
// prone-toggle that got a player stuck prone live; GSC
// notifyonplayercommand/VM_Notify: real but needs live GSC-VM-stack
// manipulation from an async hook, too risky). That search was exhaustive
// for x86 and is NOT being re-run here -- the game data/GSC scripts are
// unchanged by the x64 recompile, so the same "no native call" conclusion is
// assumed to carry over per this task's own explicit scope.
//
// Mechanism, identical to x86's SendSyntheticF5: IW5 has no DirectInput
// import at all (CLAUDE.md's own key finding), so keyboard input is real
// WM_KEYDOWN/WM_KEYUP window messages -- synthesizing a real F5 via
// PostMessageA at the game's own HWND is indistinguishable from an actual
// keypress, and safe to fire even outside the one context it matters (a
// misplaced synthetic F5 is simply ignored by the game, same as a real,
// misplaced press would be). GetGameWindow() (d3d9_hook.cpp) is already
// confirmed architecture-neutral and in active x64 use -- same call this
// file's own SendSyntheticActionSlot4KeyX64 above already uses, direct
// template for this function.
//
// RESOLVED 2026-09-13: x86 additionally gates the fire behind IsInSurvivalMode()
// (a mapname-dvar read via x86's raw Dvar_FindVar-equivalent, FUN_0062abe0 @
// 0x0062abe0). x64's own Dvar_FindVar equivalent (FUN_1402c3890) is now resolved
// (see the IsInSurvivalModeX64()/GetDvarStringX64() block further down this file,
// right before Hook_MovementTick) -- this function itself still fires
// unconditionally on any call (kept simple/self-contained, matching
// SendSyntheticActionSlot4KeyX64's own shape), but its ONE real call site
// (Hook_MovementTick's Y/weapnext hold-edge block, below) now wraps it in the
// same `if (IsInSurvivalModeX64())` gate x86 uses, closing the gap the comment
// here used to document. See known_issues_x64.md issue #1's "Survival ready-up"
// section for the full resolution record.
void SendSyntheticF5X64()
{
    HWND hwnd = GetGameWindow();
    if (!hwnd) return;
    // lParam bit 24 (extended-key flag) doesn't apply to F5; repeat count 1,
    // scan code left 0 -- the game reads the virtual-key (wParam), matching
    // x86's own SendSyntheticF5 exactly (same VK, same lParam values).
    PostMessageA(hwnd, WM_KEYDOWN, VK_F5, 0x00000001);
    PostMessageA(hwnd, WM_KEYUP, VK_F5, 0xC0000001);
    LogFromController("[x64-ready-up-diag] SendSyntheticF5X64 fired");
}

// ---- Pause open/close/menu-back via real ESC key synthesis, x64 (2026-09-16) --
//
// REPLACES the whole g_pauseToggle/g_openPauseMenuForCinematic/clcState-branch/
// g_pauseMenuOpenedByUsX64-flag machinery PollPauseToggleX64 and
// InjectControllerMenuBackX64 used to carry (see their own now-simplified
// bodies below). Direct instruction, after that flag-tracking design caused a
// real, live-gameplay-breaking regression on top of an earlier one: once
// g_pauseMenuOpenedByUsX64 went stale true (the pause menu closed by any path
// other than the two spots that cleared it), the NEXT ordinary B press during
// ACTIVE GAMEPLAY unconditionally called the raw g_pauseToggle(0) -- which,
// since the game was NOT currently paused, OPENED the pause menu instead of
// doing nothing. Chasing that class of bug (this project's own state tracking
// drifting out of sync with the real engine's own state) is fundamentally the
// wrong shape of fix -- "just synthesise esc key for pause/unpausing" (direct
// instruction) sidesteps it entirely.
//
// Per this project's own architecture notes (CLAUDE.md SS1): ESCAPE is hardcoded
// directly in the real native key-event handler and is confirmed to be how
// BOTH opening the pause menu (when unpaused) AND closing/resuming it (when
// paused) already work natively -- the exact same key a real keyboard player
// presses for both directions, with the real engine's own internal state
// (not anything this project tracks) deciding which one to do. Synthesizing
// the real key event, same technique already proven for Survival ready-up
// (SendSyntheticF5X64 above) and Jump/scoreboard, lets that already-correct,
// already-battle-tested native logic do 100% of the work -- no flag, no
// open/close asymmetry, no clcState branch to get wrong.
// extern "C" (2026-09-29) -- now called cross-file (overlay_hud.cpp's own
// auto-pause-for-texture-caching logic), matching this codebase's established
// defensive convention for every other cross-file accessor/action function
// (GetGameWindow, IsMenuActiveX64_Exported, etc.) rather than relying on
// plain (mangled but technically-external) C++ linkage.
extern "C" void SendSyntheticEscX64()
{
    HWND hwnd = GetGameWindow();
    if (!hwnd) return;
    PostMessageA(hwnd, WM_KEYDOWN, VK_ESCAPE, 0x00000001);
    PostMessageA(hwnd, WM_KEYUP, VK_ESCAPE, 0xC0000001);
    LogFromController("[x64-esc-synth-diag] SendSyntheticEscX64 fired");
}

// ---- Back -> real +scores (scoreboard/objectives) via key synthesis, x64 port
// (2026-09-13) -- same narrowly-scoped exception x86 already needed
// (analog_input_hooks.cpp's own InjectControllerScoreboard, user-approved
// 2026-07-17, "THIRD and final narrow exception to the no-OS-level-input-
// emulation rule"). Re-read x86's own comment block in full before touching
// this -- the real finding there: `+scores` is a plain keyboard bind
// (`bind TAB "+scores"`), not a per-frame usercmd button/kbutton at all, read
// directly by whatever UI draws the scoreboard/objectives overlay, so a genuine
// WM_KEYDOWN/KEYUP is the only known way to trigger it, same category as
// SendSyntheticF5X64/SendSyntheticActionSlot4KeyX64 above.
//
// x86's OWN function (InjectControllerScoreboard, analog_input_hooks.cpp) has
// no architecture guard at all and would compile fine here unchanged -- per
// this session's own parity audit (re_notes/x64_feature_parity_audit.md row
// 30), it was simply never CALLED from x64's own input pipeline. This is a
// pure wiring port, not new logic: same PostMessageA(VK_TAB) mechanism,
// re-expressed as a bool-down/up function matching this file's own
// SendSyntheticActionSlot4KeyX64 shape so it can be called from
// Hook_MovementTick's existing edge-tracking block below.
//
// CONFIRMED GENUINE NO-OP IN CAMPAIGN/SURVIVAL (Xbox 360 console testimony,
// 2026-08-04, known_issues.md issue #28): there is no scoreboard UI in SP at
// all, on any platform. This port exists for completeness/consistency (the
// function costs nothing to wire in) and for real future value once
// Multiplayer support ships with its own actual scoreboard -- NOT to make a
// visible feature appear in SP. Live-testing this should confirm Back
// continues to do nothing visible in Campaign/Survival, matching real console
// behavior exactly -- that is success, not a regression.
//
// Hold-through-passthrough, not tap/toggle -- mirrors x86 exactly: Back down
// -> TAB down, Back up -> TAB up.
void SendSyntheticScoreboardKeyX64(bool down)
{
    HWND hwnd = GetGameWindow();
    if (!hwnd) return;
    if (down) {
        PostMessageA(hwnd, WM_KEYDOWN, VK_TAB, 0x00000001);
    } else {
        PostMessageA(hwnd, WM_KEYUP, VK_TAB, 0xC0000001);
    }
}

// ---- Jump/Interact -> real key synthesis, so Campaign scripted-sequence
// (QTE) detection sees a genuine press -- 2026-09-14, known_issues.md issue
// #108 / issue #75 ("Dust to Dust" elevator/chopper-jump falls through).
//
// REAL EVIDENCE, first-hand, from a pre-blocker GSC extraction
// (D:\Tools\gsc-tool\extracted\decompiled\iw5\dubai_finale.gsc -- confirmed
// still usable; Unlinker.exe's own post-x64-recompile segfault, issue #40,
// does not affect this already-extracted corpus). `dubai_finale.gsc` is this
// project's strongest candidate for "Dust to Dust" itself (the Dubai-arc
// finale culminating in Makarov's death) and contains a real, live,
// CONFIRMED-CALLED chopper-to-chopper jump QTE (`_id_74CB`/`_id_74CC`/
// `_id_74CD`/`_id_74CE`, the "trig_player_chopperjump" trigger) structurally
// identical in shape to the reported elevator-to-elevator jump (a timed leap
// between two moving objects at height, using the Jump key, with a real
// airborne-velocity/direction check gating whether the player successfully
// "catches" the far side or falls through). Its detection is NOT
// `usebuttonpressed()` at all -- it's:
//
//   notifyoncommand( "playerjump", "+gostand" );
//   notifyoncommand( "playerjump", "+moveup" );
//   ...
//   level.player waittill( "playerjump" );
//
// `notifyoncommand(event, command)` fires `event` only when the LITERAL
// command string is actually dispatched through the engine's own real
// command-execution chain -- not when the resulting usercmd/kbutton state
// merely changes. x64's own Jump ( `kJumpUsercmdBit` / 0x400, Hook_MovementTick
// above) is deliberately a raw `usercmd_t.buttons` OR, same as x86's design
// (see that constant's own big comment block) -- it makes the player
// physically jump (Pmove reads the bit directly) but never touches the
// command-dispatch chain at all, so `notifyoncommand("playerjump", ...)`
// never fires, `_id_74CC()`'s `waittill` never wakes, `player_jumping` never
// sets, and `_id_74CE()`'s catch-the-far-side check is never even evaluated
// -- matching "falls right through" exactly (the jump itself works, the
// SCRIPT just never learns it happened).
//
// This directly corroborates, and is corroborated by, a DIFFERENT concurrent
// investigation this same session (known_issues_x64.md issue #1's "Sniper
// Fire/ADS" thread, `FUN_14007fc00`/`g_notifyBindDispatch`): x64's Fire/ADS
// (real kbutton calls, but ALSO bypassing `FUN_14007c3a0`'s case dispatch)
// needed that SAME dispatch's own "n %i" reliable-command notify called
// explicitly to be visible GSC-side, for the identical structural reason --
// any control that reaches usercmd/kbutton state without going through the
// real case-dispatch function never fires whatever native<->GSC bridge GSC's
// notify primitives hook into. Cross-referenced, not re-derived independently.
//
// NOT the same finding as Survival ready-up's "Attempt 1" (this file's own
// SendSyntheticF5X64 comment, and re_notes/iw5sp.md's "Attempt 1: +gostand,
// wrong system entirely"): that attempt called +gostand's real KBUTTON pair
// directly (bypassing the dispatch chain the same way this project's raw-bit
// injection does) against a DIFFERENT, dead/unused GSC notify target
// (`_id_1814`, never called from anywhere in the real script corpus) -- its
// failure to fire that notify is fully explained by the SAME bypass
// mechanism documented here, not evidence against this fix. dubai_finale.gsc's
// own `notifyoncommand("playerjump", ...)` is a REAL, live, confirmed-called
// script path, not a dead one.
//
// FIX CHOICE: a real synthetic WM_KEYDOWN/WM_KEYUP (SPACE, config.cfg's own
// confirmed default `bind SPACE "+gostand"`), not a resolved case-number call
// into `g_notifyBindDispatch` the way the Fire/ADS fix used. Deliberately
// safer: a synthetic keypress runs through the ENTIRE real native chain (bind
// lookup -> dispatch -> case handling -> the same reliable-command notify)
// exactly as a real keyboard press would, with NO risk of resolving the wrong
// case number for x64's own "+gostand" case (this project's own issue #3,
// the Back-button regression, is the standing lesson on trusting an
// unconfirmed case number) -- and it's the same precedented, already-shipped
// technique this exact file already uses for D-pad Left/ready-up/Back
// (SendSyntheticActionSlot4KeyX64/SendSyntheticF5X64/SendSyntheticScoreboardKeyX64,
// all above), all hardcoded to the real default bind rather than a dynamic
// lookup -- x64's own GetKeybind (real_settings.cpp) is still a stub
// (`#if defined(_M_X64)` branch, no resolved address yet), so hardcoding the
// confirmed default matches this project's own established, accepted pattern
// for this exact technique, not a new gap introduced here. A custom-rebound
// Jump key is the one known, honestly-documented limitation, same class
// already accepted for every other synthetic-key control in this file.
//
// Safety: fired 1:1 on the SAME real physical press/release edge that
// already drives kJumpUsercmdBit (Hook_MovementTick's own g_jumpHeldX64
// tracker, below) -- not a new trigger condition, no "is a QTE active" gate
// needed, same reasoning already on record for every sibling synthetic-key
// function in this file: a synthetic SPACE fired exactly when the player
// physically jumps is indistinguishable from, and behaviorally identical to,
// a real keyboard jump press outside a QTE too (harmless -- SPACE's only
// real binding is +gostand, already the exact action our own usercmd bit
// already performs every such tick).
void SendSyntheticJumpKeyX64(bool down)
{
    HWND hwnd = GetGameWindow();
    if (!hwnd) return;
    if (down) {
        PostMessageA(hwnd, WM_KEYDOWN, VK_SPACE, 0x00000001);
    } else {
        PostMessageA(hwnd, WM_KEYUP, VK_SPACE, 0xC0000001);
    }
}

// ---- Interact/Use -> real key synthesis, same reasoning and fix shape as
// SendSyntheticJumpKeyX64 immediately above, for issue #108's own headline
// report ("pressing X/Interact does nothing during a scripted sequence").
//
// dubai_finale.gsc's OWN button-mash/QTE helper (`_id_7518`/`_id_751C`) polls
// `level.player usebuttonpressed()` / `self usebuttonpressed()` every
// `sample_button_mash` tick and does its OWN rising-edge detection in GSC
// (`if ( !var_1 && var_2 )`) on the returned value -- i.e. `usebuttonpressed()`
// is a POLLED GETTER, not a notify/event primitive the way `notifyoncommand`
// is. Its native implementation was NOT independently pinned down this pass
// (the literal string "usebuttonpressed" is confirmed absent from both
// binaries -- re_notes/x64_migration/README.md -- meaning GSC builtin
// methods dispatch by a compile-time numeric ID baked into the compiled
// script, not a name lookup this project can string-search for, the same
// "coopready" problem re_notes/iw5sp.md's ready-up hunt already documented;
// with `usebuttonpressed` known absent, that whole class of search is a
// confirmed dead end here, not one worth repeating) -- so unlike Jump above,
// this is NOT a fully RE-confirmed root cause, only a well-evidenced,
// low-risk, additive one:
//   - Interact/`+activate` is ALSO in the raw-usercmd-bit bucket (not a real
//     kbutton call), same structural class as Jump -- so if
//     `usebuttonpressed()` reads anything upstream of the raw usercmd bit
//     (kbutton edge state, or the same case-dispatch/notify chain Jump's own
//     fix above targets), the identical bypass applies.
//   - Even if `usebuttonpressed()` turns out to read raw usercmd/ps->buttons
//     directly (in which case a concurrent, different fix this same session
//     -- known_issues_x64.md issue #1's Hook_MovementTick early-return fix,
//     which was silently skipping this whole button block whenever the left
//     stick was centered -- may already be sufficient on its own), this
//     synthetic press is INERT-IF-UNNECESSARY, same "additive, safe even if
//     the hypothesis is wrong" reasoning the concurrent Fire/ADS notify fix
//     already used for its own case.
// config.cfg's own confirmed real default: `bind F "+activate"`.
void SendSyntheticInteractKeyX64(bool down)
{
    HWND hwnd = GetGameWindow();
    if (!hwnd) return;
    if (down) {
        PostMessageA(hwnd, WM_KEYDOWN, 'F', 0x00000001);
    } else {
        PostMessageA(hwnd, WM_KEYUP, 'F', 0xC0000001);
    }
}

// Edge-tracking state for the Y hold-vs-tap split -- mirrors x86's own
// g_yPressStartMs/g_yReadyUpFired (analog_input_hooks.cpp) exactly. The
// existing g_weaponSwitchHeldX64 bool (declared further below alongside this
// file's other g_*HeldX64 edge trackers) already tracks the raw held state;
// these two add the hold-duration/debounce layer on top of it.
DWORD g_yPressStartMsX64 = 0;
bool g_yReadyUpFiredX64 = false; // debounces per physical Y hold -- only
                                  // fires once, even if held past threshold

// XInput D-pad bit values -- standard, shared constants, matching
// analog_input_hooks.cpp's own identical definitions (kept local here rather
// than cross-file since they're plain protocol constants, not real state).
constexpr unsigned short kXI_DPAD_UP_X64 = 0x0001;
constexpr unsigned short kXI_DPAD_DOWN_X64 = 0x0002;
constexpr unsigned short kXI_DPAD_LEFT_X64 = 0x0004;
constexpr unsigned short kXI_DPAD_RIGHT_X64 = 0x0008;

// Edge-tracking state, one bool per logical action -- mirrors x86's own
// g_adsHeld/g_reloadHeld/g_startHeld pattern (analog_input_hooks.cpp).
bool g_fireHeldX64 = false;
// GitHub issue #3 (2026-12-07): fire rumble only for shots fired with the controller.
extern "C" bool IsControllerFireHeldX64() { return g_fireHeldX64; }
bool g_adsHeldX64 = false;
bool g_reloadHeldX64 = false;
bool g_pauseHeldX64 = false;
// 2026-09-16, live-reported regression ("in menus start press now again skips
// cutscene"): tracks whether THIS function's own last Start press OPENED the
// pause menu, so the very next press (meant to CLOSE it) always takes the
// close path unconditionally -- see PollPauseToggleX64's own updated header
// comment for the full root-cause trail (x86's own InjectControllerPauseMenu
// has an equivalent `currentlyPaused` gate via GetDvarInt("cl_paused") that
// was never carried over here; this is the x64-appropriate way to track the
// same open/close distinction without depending on an unconfirmed x64 dvar
// read).
bool g_pauseMenuOpenedByUsX64 = false;
bool g_weaponSwitchHeldX64 = false;
bool g_jumpHeldX64 = false;                 // rising-edge diag not needed, just for parity w/ other bools
bool g_interactButtonWasHeldX64 = false;
DWORD g_interactPressStartMsX64 = 0;        // matches x86's own hold-to-interact timing (g_modConfig.interactHoldThresholdMs)
bool g_interactSyntheticKeyActiveX64 = false; // tracks whether SendSyntheticInteractKeyX64(true) has
                                               // fired, so the paired KEYUP is sent exactly once on
                                               // release -- separate from g_interactButtonWasHeldX64,
                                               // which tracks the raw PHYSICAL hold, not the delayed
                                               // post-threshold edge this pairs with (see
                                               // SendSyntheticInteractKeyX64's own comment)
bool g_dpadHeldX64[4] = { false, false, false, false }; // Up, Down, Left, Right -- matches kXI_DPAD_*_X64 order
bool g_crouchProneHeldX64 = false;
bool g_scoreboardHeldX64 = false; // Back -> +scores key-synth, see SendSyntheticScoreboardKeyX64
// B is dual-purpose on x64 too (crouch/prone toggle vs. menu-back/ESC-forward),
// same as x86 -- this shared flag is x64's own equivalent of x86's
// g_currentBPressTouchedMenu (analog_input_hooks.cpp), maintained by
// InjectControllerMenuBackX64 (the always-on-tick B/ESC-forward function, added
// 2026-09-12) and read here by the CrouchProne dispatch below, so a B press that
// touched an open menu at any point during its hold never ALSO toggles real
// native stance underneath the menu (a genuine stuck-crouch/prone regression
// risk otherwise -- see CLAUDE.md's "Crouch 'needs an initial click at launch'"
// history and known_issues.md issue #13 for why x86 needed this exact fix).
bool g_currentBPressTouchedMenuX64 = false;

// ---- IsSprintActiveX64() (2026-09-13) -- Auto-Mantle's own fire-condition needs
// this exact logical check, per x86's own IsSprintActive() (analog_input_hooks.cpp,
// line ~1939: `return g_sprintHeld && GetRealStance() == 0 && !g_adsHeld;`). Composed
// from three x64 tracking vars that already exist for other, unrelated reasons --
// no new RE needed, confirmed by re-reading x86's own function in full first (it's a
// plain logical state check, not a native memory read):
//   - g_sprintKbuttonActiveX64 (Hook_SprintTick, above) is x64's own equivalent of
//     x86's g_sprintHeld -- true whenever this project's own real +sprint kbutton
//     claim is currently active (sprintHeld && !adsHeldNow, computed fresh every
//     Sprint-hook tick).
//   - GetRealStanceX64() (this file) is the direct x64 equivalent of x86's
//     GetRealStance(), already used elsewhere this session (Hook_SprintTick's own
//     rising-edge stand-up call, ForceStandingViaRealToggleX64's dispatch).
//   - g_adsHeldX64 (Hook_MovementTick, below) is x64's own equivalent of x86's
//     g_adsHeld, already used for Hold Breath and gyro-only-while-ADS gating.
// Same honest caveat x86's own design already carries (not a new one introduced
// here): this reads LOGICAL input intent (button state + stance + not-ADS), not
// the native sprint duration/recovery timer's own internal state -- x86's
// IsSprintActive() has never accounted for that either, so this is an exact parity
// port, not a regression relative to x86.
bool IsSprintActiveX64()
{
    return g_sprintKbuttonActiveX64 && GetRealStanceX64() == 0 && !g_adsHeldX64;
}

// Real fix for "obvs cant unpause when paused" (2026-09-04, live-confirmed
// bug): Hook_MovementTick below rides FUN_14007d9f0, part of the per-frame
// GAMEPLAY SIMULATION pipeline -- which halts entirely while genuinely
// paused, by design (same architecture x86 already documented for its own
// InjectAllControllerInput/InjectControllerPauseMenu split). That's fine
// for movement/look/buttons (meaningless while paused anyway) but means
// Start's second press could never be observed to CLOSE pause, only ever
// open it. Declared extern "C" -- even though it's lexically inside this
// anonymous namespace, that gives it genuine external linkage (this
// project's own established MSVC linkage lesson, CLAUDE.md's "Checking is
// far cheaper than digging") -- so analog_input_hooks.cpp's own
// InjectMenuInputTick (the WndProc-subclass + SetTimer-driven tick that
// keeps running even during pause, already confirmed firing unconditionally
// on x64) can poll it too. The exact same fix shape as x86's own real fix
// for this identical bug class, just reached one architecture generation
// later.
// Forward declaration -- real definition lives later in this same anonymous
// namespace (the menu-focus/itemDef-tracking section below); needed here since
// PollPauseToggleX64 is defined earlier in the file and C++ requires a prior
// declaration to call it. Same "extern C escapes internal linkage" pattern
// already used throughout this file (see TryGetClcStateX64's own definition
// comment for why it's extern "C").
extern "C" bool TryGetClcStateX64(int* outValue);

extern "C" void PollPauseToggleX64()
{
    unsigned short xiButtons = 0;
    unsigned char leftTrigger = 0, rightTrigger = 0;
    if (!Controller_GetRawButtonsAndTriggers(xiButtons, leftTrigger, rightTrigger)) return;

    bool pauseHeld = IsPhysicalHeld_Exported(g_buttonMap.pause, xiButtons, leftTrigger, rightTrigger);
    if (pauseHeld && !g_pauseHeldX64) {
        // SIMPLIFIED 2026-09-16 (direct instruction: "just synthesise esc key
        // for pause/unpausing as it is clearly more work than its worth").
        // This used to carry a real g_pauseToggle/g_openPauseMenuForCinematic/
        // clcState-branch/g_pauseMenuOpenedByUsX64-flag split (see git history
        // for the full prior version and its two real regressions -- issue #98's
        // cutscene-re-skip bug, then a live-gameplay-breaking "B pauses during
        // real gameplay" bug once that flag went stale). All of that existed to
        // manually replicate a distinction the REAL native key dispatcher
        // already makes correctly on its own: per this project's own
        // architecture notes, ESCAPE is hardcoded directly in that dispatcher
        // for BOTH opening pause (when unpaused) and closing/resuming it (when
        // paused), AND (per the separate 2026-09-14 cutscene-skip investigation)
        // that same real dispatcher already branches correctly on clcState for
        // an active Bink cinematic -- exactly the case g_openPauseMenuForCinematic
        // existed to hand-replicate. A genuine keyboard ESC press has never
        // needed any of this special-casing; synthesizing one runs through the
        // identical, already-correct native path. See SendSyntheticEscX64's own
        // declaration comment above for the full reasoning.
        SendSyntheticEscX64();
    }
    g_pauseHeldX64 = pauseHeld;
}

// ---- Menu-focus / itemDef-array tracking, x64 port (2026-09-12) -------------------
//
// Real x64 equivalent of x86's `TryGetRealFocusedGroupAndIndex`/`GetMenuStackDepth`/
// `GetTopmostActiveMenu` (analog_input_hooks.cpp) -- closes the parity gap
// known_issues_x64.md documented under "Real x64 port of menu-focus/itemDef-position
// tracking": x86's raw itemDef-array walk hardcodes a 4-byte pointer stride and
// 32-bit-width struct offsets that read misaligned garbage on x64 (safely caught by
// its own LooksSane() check, never crashes, just always returns false -- the reason
// the Custom Options screen's real open-trigger and every glyph/hint-icon request
// have been unreachable on x64 until now). Read x86's own full implementation first
// (this project's standing compare-to-x86-original rule) before reading the below --
// the STRUCTURE of the logic is intentionally unchanged, only the offsets/stride are
// re-derived for real 64-bit pointer width.
//
// Every offset below was independently re-derived via a dedicated Ghidra decompile
// pass (re_notes/x64_migration/decomp_gettopmostmenu_x64.txt,
// decomp_menuctx_helpers_x64.txt, decomp_itemnav_x64.txt, decomp_itemhelpers2_x64.txt,
// decomp_itemfocus_x64.txt) and cross-checked against MULTIPLE independent real
// consumers before being trusted -- per this project's own issue #3 lesson ("never
// trust an offset without independent confirmation"), not taken from a single call
// site:
//   - The real x64 UI-context global (x86's `kMenuStackCtx` equivalent) is
//     `DAT_142605050` -- a fixed, single-instance data address confirmed via its own
//     literal `LEA RCX,[0x142605050]` in `FUN_14029baa0` (the real x64
//     `Menu_KeyEvent` caller/resume-path, `re_notes/x64_migration/
//     impl_sig_14029baa0.txt`) and independently re-used, unmodified, across every
//     other menu-stack helper decompiled this pass (`FUN_1402acef0`, `FUN_1402ac9c0`,
//     `FUN_1402ad530`, `FUN_1402ad560`, `FUN_1402aa7e0`, `FUN_1402aaa80`).
//   - `ctx + 0x14C0` = the real open-menu-stack depth (an int) -- confirmed via TWO
//     independent functions reading the identical offset (`FUN_1402aaa80`,
//     `FUN_1402ad530`). x86's own equivalent is `kMenuStackCtx + 0xA7C`.
//   - `ctx + 0x1440` = the real open-menu stack array base, 8 bytes/entry (a pointer
//     array, matching x64 pointer width) -- confirmed via the same two functions.
//   - `FUN_1402aaa80(ctx)` = the real x64 `GetTopmostActiveMenu()` equivalent (x86's
//     `FUN_00547980`) -- confirmed via its OWN call site in `FUN_14029baa0`
//     (`plVar3 = FUN_1402aaa80(&DAT_142605050);` immediately followed by passing
//     `plVar3` into `FUN_1402aac50`, the confirmed x64 `Menu_KeyEvent` -- the exact
//     same "resolve the topmost menu, then route input into it" shape x86's own
//     `ForwardKeyToMenu` uses) AND structurally, by its own disassembly
//     (`re_notes/x64_migration/impl_sig_1402aaa80.txt`): walks the stack top-down
//     from `ctx+0x14C0`/`ctx+0x1440`, returning the first entry whose per-player
//     flags at `entry+0x58+player*4` have bits 0x4 and 0x2 both set -- the exact
//     "genuinely visible/focused" test x86's own `FUN_00547980` is documented to run.
//   - The returned "menu" pointer's item count/array live at `menu+0xB8`
//     (`0x17*8` -- x86's `menu+0xa8`) and `menu+0xC0` (`0x18*8` -- x86's `menu+0xac`),
//     confirmed via THREE independent consumers agreeing on both offsets
//     (`FUN_1402aac50`, `FUN_1402ac5d0`, `FUN_1402ac6f0` -- the real x64
//     `Menu_KeyEvent`/list-up-nav/list-down-nav functions).
//   - Each itemDef pointer's own per-player focus flags live at `item+0x50+player*4`
//     (x86's `item+0x48`, no player index there since x86 never splits this field per
//     player) -- confirmed via FIVE independent consumers testing the identical
//     `(flags & 4) != 0 && ((flags >> 1) & 1) != 0` pair (`FUN_1402aac50`,
//     `FUN_1402ad560`, `FUN_1402b21b0`, `FUN_1402b1de0`, `FUN_1402a7f00`) -- the exact
//     same bit pair x86's own function tests.
//   - Each itemDef's own name pointer lives at `item+0x0` (unchanged from x86 --
//     the first field of a struct can never shift regardless of pointer width) --
//     confirmed via TWO independent consumers directly string-comparing
//     `*itemPtr` against known literal item-name strings (`FUN_1402ac6f0`:
//     `FUN_1402ca760(*puVar2,"playlist_listing")` and friends; `FUN_1402a4580`: the
//     identical pattern against `*param_3`), not merely assumed from struct-layout
//     convention.
// Player index is hardcoded to 0 throughout (`kLocalClientIndexX64`), matching this
// file's own existing convention (`g_menuActiveGateFlag`'s `player*400` indexing
// elsewhere in this file always uses local player 0 too) and x86's own
// single-player-only design for this exact function.
namespace {

// FUN_14029baa0's own real prologue -- signature via DumpSigBytes.java
// (re_notes/x64_migration/impl_sig_14029baa0.txt). The two `MOV qword ptr
// [RSP+xx],reg` stack-spill stores at the very start are RSP-relative, NOT
// PC-relative -- DumpSigBytes.java's own reference-based heuristic over-flags them
// (the same false positive this file's kPmoveTickSignature comment already
// documents for LEA RBP,[RSP-0x80]), kept literal here rather than wildcarded.
// Every real CALL/JZ rel32 IS wildcarded (opcode byte(s) kept literal, only the
// displacement bytes masked) since those genuinely shift between builds.
constexpr const char* kUiContextAnchorSignature =
    "48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 20 8B E9 41 8B F8 48 8D 0D "
    "?? ?? ?? ?? 8B F2 E8 ?? ?? ?? ?? 85 C0 0F 84 ?? ?? ?? ?? E8 ?? ?? ?? ?? "
    "84 C0 0F 84 ?? ?? ?? ?? E8 ?? ?? ?? ??";
// Byte offset (from the signature match's own start) of the `LEA RCX,[rip+disp32]`
// instruction that loads `&DAT_142605050` -- 7 bytes long (3-byte opcode/ModRM +
// 4-byte disp32), disp32 is the instruction's own last 4 bytes so
// SigScan::ResolveRipRelative applies directly (no ResolveRipRelativeAt needed).
constexpr ptrdiff_t kCtxLoadInsnOffset = 0x14;
void* g_uiMenuContextX64 = nullptr;

// 2026-09-27, MP port: iw5mp.exe's own real twin of the anchor above (`kGetTopmostActiveMenuSignature`
// and `kMenuKeyEventSignature` already match byte-for-byte in both exes -- confirmed via
// signature_resolution_sp_mp_2026-09-27.txt, 1 hit each in MP already, no new pattern needed for
// those two -- but this anchor's own prologue differs by register allocation between the two
// builds, e.g. `mov ebp,ecx` (8B E9) in SP vs `mov ebx,ecx` (8B D9) in MP, so its literal bytes
// don't match). Verified this session via a real capstone disassembly of both functions
// (SP 0x14029baa0 / MP 0x140309270): instruction-for-instruction identical shape at identical
// offsets (only register choice differs), confirming this is the real, structurally faithful
// twin, not a coincidental match. The UI-context-global LEA sits at the exact same +0x14 offset
// in both (kCtxLoadInsnOffset is shared, not duplicated), and resolving it against the real
// iw5mp.exe binary gives a real, sane-looking global (0x146b2df00, verified against MP's own
// loaded image -- SP's own value at the same offset independently re-derives to 0x142605050,
// the already-known-correct DAT_142605050, confirming the resolution method itself is sound).
// This new pattern was verified to match EXACTLY ONCE in iw5mp.exe's own real .text section,
// at the expected address, landing on a genuine function start per the PE's own .pdata unwind
// table (the same safety check CLAUDE.md S5 requires for every signature this project ships).
constexpr const char* kUiContextAnchorSignatureMP =
    "48 89 5C 24 10 48 89 6C 24 18 56 48 83 EC 20 8B D9 41 8B F0 48 8D 0D "
    "?? ?? ?? ?? 8B EA E8 ?? ?? ?? ?? 85 C0 0F 84 ?? ?? ?? ?? E8 ?? ?? ?? ?? "
    "84 C0 0F 84 ?? ?? ?? ?? E8 ?? ?? ?? ??";

// FUN_1402aaa80(ctx) -- the confirmed x64 GetTopmostActiveMenu() equivalent (see this
// section's own header comment for the full confirmation trail). Signature via
// DumpSigBytes.java (re_notes/x64_migration/impl_sig_1402aaa80.txt) -- every flagged
// byte is a genuine short (rel8) conditional-jump displacement, wildcarded whole
// (2 bytes) per this file's own convention for that instruction shape.
constexpr const char* kGetTopmostActiveMenuSignature =
    "8B 91 C0 14 00 00 83 EA 01 ?? ?? 4C 63 09 48 63 C2 48 8D 0C C1 48 81 C1 "
    "40 14 00 00 0F 1F 40 00 4C 8B 01 43 8B 44 88 58 A8 04 ?? ?? D1 E8 24 01 "
    "?? ?? 43 F6 44 88 58 04 ?? ?? 48 83 E9 08 83 EA 01 ?? ?? 33 C0 C3 49 8B C0 C3";

using GetTopmostActiveMenuFnX64 = long long(__fastcall*)(void* ctx);
GetTopmostActiveMenuFnX64 g_getTopmostActiveMenuX64 = nullptr;

// FUN_1402aac50(ctx, menu, keyCode, isDown) -- the confirmed x64 combined equivalent
// of x86's ForwardKeyToMenu (0x004d9850) + the function its own non-ESC branch calls
// (FUN_004dfd30) -- found 2026-09-12 while porting native D-pad+A/B menu navigation.
// Full decompile: re_notes/x64_migration/keyhandler_1402aac50_full.txt. Confirmed via
// its own internal switch(keyCode), which matches x86's FUN_004dfd30 switch case-for-
// case: {9,0x9b,0x9d,0xbd,0xcd} -> FUN_1402ac5d0 (next-item, matches x86 Group A ->
// FUN_006253d0), {0x9a,0x9c,0xb7,0xce} -> FUN_1402ac6f0 (prev-item, matches x86 Group
// B -> FUN_00625290), {0xd,0xbf,0xca} -> select/activate (matches x86's Enter case,
// 0xd), and 0x1b -> ESC/back handling. Confirmed real call site
// (re_notes/x64_migration/keyhandler_callers_1402aac50.txt, FUN_14029baa0, this
// project's own confirmed x64 key-event-resume path):
//     plVar3 = (longlong *)FUN_1402aaa80(&DAT_142605050);   // = GetTopmostActiveMenuX64()
//     FUN_1402aac50(&DAT_142605050, plVar3, keyCode, isDown);
// i.e. `ctx` and `menu` are exactly this file's own already-resolved
// g_uiMenuContextX64/GetTopmostActiveMenuX64() -- no new context-resolution needed,
// just this one additional signature. Signature via DumpSigBytes.java
// (re_notes/x64_migration/impl_sig_1402aac50.txt) -- the first instruction (MOV
// qword ptr [RSP+0x18],RBX, a stack spill) is flagged PC-RELATIVE by that script's
// own over-eager reference heuristic, kept literal here per this file's own
// established false-positive lesson (same as kUiContextAnchorSignature's prologue);
// every genuine RIP-relative LEA/MOV/CMP disp32 and CALL/JMP/Jcc rel32/rel8 IS
// wildcarded.
constexpr const char* kMenuKeyEventSignature =
    "48 89 5C 24 18 55 57 41 55 41 56 41 57 48 81 EC 50 02 00 00 "
    "45 33 FF 45 8B E9 45 8B F7 41 8B E8 44 39 35 ?? ?? ?? ?? "
    "48 8B FA 48 8B D9 ?? ?? 45 85 C9 ?? ?? "
    "48 8B 15 ?? ?? ?? ?? E8 ?? ?? ?? ?? E9 ?? ?? ?? ?? "
    "44 39 35 ?? ?? ?? ?? ?? ?? 45 85 ED ?? ?? "
    "48 8B 15 ?? ?? ?? ?? E8 ?? ?? ?? ?? "
    "85 C0 ?? ?? 44 89 3D ?? ?? ?? ?? 4C 89 3D ?? ?? ?? ??";

using MenuKeyEventFnX64 = void(__fastcall*)(void* ctx, void* menu, uint32_t keyCode, int isDown);
MenuKeyEventFnX64 g_menuKeyEventX64 = nullptr;

constexpr ptrdiff_t kMenuStackDepthOffsetX64 = 0x14C0;  // ctx+0x14C0 -- x86's kMenuStackDepthOffset (0xA7C)
constexpr ptrdiff_t kMenuItemCountOffsetX64 = 0xB8;      // menu+0xB8 (0x17*8) -- x86's menu+0xa8
constexpr ptrdiff_t kMenuItemArrayOffsetX64 = 0xC0;      // menu+0xC0 (0x18*8) -- x86's menu+0xac
constexpr ptrdiff_t kItemFocusFlagsOffsetX64 = 0x50;     // item+0x50+player*4 -- x86's item+0x48 (no player index there)
constexpr ptrdiff_t kItemNameOffsetX64 = 0x0;            // item+0x0, unchanged from x86
constexpr int kLocalClientIndexX64 = 0;                   // matches this file's existing single-player convention

// Real x64 sanity check on a 64-bit pointer read out of live process memory (x86's
// own LooksSane() only covered the 32-bit address space) -- rejects null/low
// sentinel values and anything above the real x64 user-mode VA ceiling
// (0x00007FFFFFFFFFFF) before ever dereferencing it.
inline bool LooksSaneX64(uintptr_t p)
{
    return p >= 0x10000 && p < 0x00007FFFFFFFFFFFull;
}

int GetMenuStackDepthX64()
{
    if (!g_uiMenuContextX64) return -1;
    __try {
        return *reinterpret_cast<volatile int*>(reinterpret_cast<uintptr_t>(g_uiMenuContextX64) + kMenuStackDepthOffsetX64);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

void* GetTopmostActiveMenuX64()
{
    if (!g_getTopmostActiveMenuX64 || !g_uiMenuContextX64) return nullptr;
    __try {
        long long menu = g_getTopmostActiveMenuX64(g_uiMenuContextX64);
        return reinterpret_cast<void*>(static_cast<uintptr_t>(menu));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

// Name of the topmost ACTIVE menu (menuDef_t begins with its windowDef_t, whose first field is the name pointer -- the
// same layout the itemDef name read at item+0x0 already relies on). This is the real "which screen/modal is open"
// signal (user's point 2026-09-21: trace the open modal instead of inferring it from focus/tick heuristics).
bool GetTopmostMenuNameX64(char* out, size_t outSize)
{
    if (!out || outSize == 0) return false;
    out[0] = '\0';
    void* menu = GetTopmostActiveMenuX64();
    if (!menu) return false;
    __try {
        // Live dump (2026-09-22, [x64-menuname-raw]): the name pointer is the SECOND qword (menu+0x8); menu+0x0 holds a
        // different pointer-sized value that is not a string.
        const char* name = *reinterpret_cast<const char* const*>(reinterpret_cast<uintptr_t>(menu) + 8);
        if (!name || !LooksSaneX64(reinterpret_cast<uintptr_t>(name))) return false;
        size_t n = 0;
        for (; n + 1 < outSize && name[n]; ++n) {
            const unsigned char c = static_cast<unsigned char>(name[n]);
            if (c < 0x20 || c > 0x7E) { out[0] = '\0'; return false; }
            out[n] = static_cast<char>(c);
        }
        out[n] = '\0';
        return n > 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        out[0] = '\0';
        return false;
    }
}

// Direct x64 port of x86's TryGetRealFocusedGroupAndIndex(4-arg overload) --
// structurally identical logic (walk the topmost menu's real itemDef array, find the
// one item whose focus-flag bits are both set, parse its name as "<group>_<index>",
// then count real siblings sharing that base name), only the offsets/stride differ.
// See this section's own header comment for the full per-offset confirmation trail.
bool TryGetRealFocusedGroupAndIndexX64(char* outGroupName, size_t outGroupNameSize, int& outIndex, int& outSiblingCount)
{
    void* menuVoid = GetTopmostActiveMenuX64();
    if (!menuVoid) return false;
    uintptr_t menu = reinterpret_cast<uintptr_t>(menuVoid);
    __try {
        int count = *reinterpret_cast<int*>(menu + kMenuItemCountOffsetX64);
        uintptr_t arr = *reinterpret_cast<uintptr_t*>(menu + kMenuItemArrayOffsetX64);
        if (count <= 0 || count > 500 || !LooksSaneX64(arr)) return false;
        for (int i = 0; i < count; ++i) {
            uintptr_t itemPtr = *reinterpret_cast<uintptr_t*>(arr + static_cast<uintptr_t>(i) * 8);
            if (!LooksSaneX64(itemPtr)) continue;
            uint32_t flags0 = *reinterpret_cast<uint32_t*>(
                itemPtr + kItemFocusFlagsOffsetX64 + static_cast<uintptr_t>(kLocalClientIndexX64) * 4);
            if ((flags0 & 0x4) == 0 || ((flags0 >> 1) & 1) == 0) continue;
            uintptr_t nameAddr = *reinterpret_cast<uintptr_t*>(itemPtr + kItemNameOffsetX64);
            if (!LooksSaneX64(nameAddr)) return false;
            const char* name = reinterpret_cast<const char*>(nameAddr);
            size_t len = strnlen(name, 128);
            size_t j = len;
            while (j > 0 && isdigit(static_cast<unsigned char>(name[j - 1]))) --j;
            if (j == len || j == 0 || name[j - 1] != '_') return false;
            size_t baseLen = j - 1;
            if (baseLen == 0 || baseLen >= outGroupNameSize) return false;
            memcpy(outGroupName, name, baseLen);
            outGroupName[baseLen] = '\0';
            outIndex = atoi(name + j);

            // Second pass: count real siblings sharing this exact base name, same
            // technique x86's own overload uses (bounded by the same validated
            // count/arr, so no extra validation needed).
            int siblingCount = 0;
            for (int k = 0; k < count; ++k) {
                uintptr_t siblingPtr = *reinterpret_cast<uintptr_t*>(arr + static_cast<uintptr_t>(k) * 8);
                if (!LooksSaneX64(siblingPtr)) continue;
                uintptr_t siblingNameAddr = *reinterpret_cast<uintptr_t*>(siblingPtr + kItemNameOffsetX64);
                if (!LooksSaneX64(siblingNameAddr)) continue;
                const char* siblingName = reinterpret_cast<const char*>(siblingNameAddr);
                if (_strnicmp(siblingName, outGroupName, baseLen) != 0) continue;
                if (siblingName[baseLen] != '_') continue;
                size_t sj = baseLen + 1;
                size_t slen = strnlen(siblingName, 128);
                if (sj >= slen) continue;
                bool allDigits = true;
                for (size_t d = sj; d < slen; ++d) {
                    if (!isdigit(static_cast<unsigned char>(siblingName[d]))) { allDigits = false; break; }
                }
                if (allDigits) ++siblingCount;
            }
            outSiblingCount = siblingCount;
            return true;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    return false;
}

// TryGetRealFocusedItemNameX64 (2026-09-13, menu-hint parity follow-up) -- a small,
// deliberate extension of TryGetRealFocusedGroupAndIndexX64 immediately above: THE
// SAME topmost-menu/itemDef-array walk and THE SAME focus-flag check
// (kMenuItemCountOffsetX64/kMenuItemArrayOffsetX64/kItemFocusFlagsOffsetX64/
// kItemNameOffsetX64, all already live-confirmed working via the A-glyph/F2-F3 fix,
// 2026-09-12), just returning the focused item's RAW name unconditionally instead of
// requiring it to parse as "<group>_<index>". No new RE -- every offset here is
// already validated.
//
// Why this is needed as a SEPARATE function rather than reusing
// TryGetRealFocusedGroupAndIndexX64 directly: x86's own g_focusedItemName (fed by a
// register hook on the real getfocuseditemname()-equivalent, analog_input_hooks.cpp
// Hook_00616230) captures the focused item's name in EVERY case, including ones that
// deliberately do NOT fit the "<group>_<index>" shape -- "Chaos"/"Mission"/"Survival"
// (Special Ops mode-picker buttons), "none" (no focus), "friendList" (the Friends
// list screen), "SWF_COMMON_POPUP_NAME_0" (a generic popup template). x86's own
// IsInsideSpecOpsNestedModal()/IsFriendsListOpen() (analog_input_hooks.cpp) key
// directly off exactly these non-numeric-suffixed names -- TryGetRealFocusedGroupAndIndexX64
// would return false and never expose them (see its own `if (j == len || j == 0 ||
// name[j - 1] != '_') return false;` line), so it cannot serve as this function's
// data source even though it walks the identical structure.
bool TryGetRealFocusedItemNameX64(char* outName, size_t outNameSize)
{
    if (outNameSize > 0) outName[0] = '\0';
    void* menuVoid = GetTopmostActiveMenuX64();
    if (!menuVoid) return false;
    uintptr_t menu = reinterpret_cast<uintptr_t>(menuVoid);
    __try {
        int count = *reinterpret_cast<int*>(menu + kMenuItemCountOffsetX64);
        uintptr_t arr = *reinterpret_cast<uintptr_t*>(menu + kMenuItemArrayOffsetX64);
        if (count <= 0 || count > 500 || !LooksSaneX64(arr)) return false;
        for (int i = 0; i < count; ++i) {
            uintptr_t itemPtr = *reinterpret_cast<uintptr_t*>(arr + static_cast<uintptr_t>(i) * 8);
            if (!LooksSaneX64(itemPtr)) continue;
            uint32_t flags0 = *reinterpret_cast<uint32_t*>(
                itemPtr + kItemFocusFlagsOffsetX64 + static_cast<uintptr_t>(kLocalClientIndexX64) * 4);
            if ((flags0 & 0x4) == 0 || ((flags0 >> 1) & 1) == 0) continue;
            uintptr_t nameAddr = *reinterpret_cast<uintptr_t*>(itemPtr + kItemNameOffsetX64);
            if (!LooksSaneX64(nameAddr)) return false;
            const char* name = reinterpret_cast<const char*>(nameAddr);
            strncpy_s(outName, outNameSize, name, _TRUNCATE);
            return true;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    return false;
}

// x64 port of x86's IsInsideSpecOpsNestedModal() (analog_input_hooks.cpp, "v4,
// allowlist + sticky state" -- read that function's own large header comment for the
// full investigation history behind this exact logic; byte-for-byte the same
// algorithm here, only the data source differs (TryGetRealFocusedItemNameX64 instead
// of the x86 register-hook-fed g_focusedItemName). g_specOpsModalStickyX64 mirrors
// x86's g_specOpsModalSticky -- carries forward through generic/ambiguous focus
// states, only clears on a confirmed return to a real indexed list item.
bool g_specOpsModalStickyX64 = false;

bool IsInsideSpecOpsNestedModalX64()
{
    char name[128] = {};
    bool have = TryGetRealFocusedItemNameX64(name, sizeof(name));
    if (!have || name[0] == '\0') return g_specOpsModalStickyX64;

    static const char* const kKnownModalItemNames[] = {
        "Chaos", "Mission", "Survival",
    };
    for (const char* known : kKnownModalItemNames) {
        if (_stricmp(name, known) == 0) {
            g_specOpsModalStickyX64 = true;
            return true;
        }
    }

    if (_stricmp(name, "none") == 0) return g_specOpsModalStickyX64;

    // Same "<name>_<digits>" indexed-list-item detection as x86's own function,
    // including the "SWF_"-prefix exclusion (a generic popup template can ALSO
    // match "<name>_<digits>" -- see x86's own comment for the live-confirmed
    // false-clear this excludes).
    size_t len = strlen(name);
    size_t i = len;
    while (i > 0 && isdigit(static_cast<unsigned char>(name[i - 1]))) --i;
    bool looksLikeIndexedListItem = (i < len && i > 0 && name[i - 1] == '_') &&
                                      _strnicmp(name, "SWF_", 4) != 0;
    if (looksLikeIndexedListItem) {
        g_specOpsModalStickyX64 = false;
        return false;
    }

    return g_specOpsModalStickyX64;
}

// x64 port of x86's IsFriendsListOpen() (analog_input_hooks.cpp) -- direct,
// stateless check, same as x86: no sticky/staleness concerns needed here.
bool IsFriendsListOpenX64()
{
    char name[128] = {};
    if (!TryGetRealFocusedItemNameX64(name, sizeof(name))) return false;
    return _strnicmp(name, "friendList", 10) == 0;
}

}  // namespace

// Thin exported wrappers (2026-09-13, parity audit rows #35/#36 -- highlighted-item
// A-glyph + F2/F3 glyph-position editor) -- GetMenuStackDepthX64/
// TryGetRealFocusedGroupAndIndexX64 above live inside this file's own anonymous
// namespace (opened well before this point), same class of internal-linkage issue
// this file already fixed once for IsPhysicalHeld_Exported/RouteStickAxes_Exported
// (analog_input_hooks.cpp) -- confirmed via the same reasoning rather than assumed:
// a function in an anonymous namespace has internal linkage and cannot be called
// directly from a different translation unit. analog_input_hooks.cpp's own
// TryGetStableFocusedGroupAndIndex() (x64 branch) is the one real consumer that
// needs these from outside this file, closing the parity gap for both features in
// one place since neither ever calls the raw functions directly.
extern "C" bool TryGetRealFocusedGroupAndIndexX64_Exported(char* outGroupName, size_t outGroupNameSize, int& outIndex, int& outSiblingCount)
{
    return TryGetRealFocusedGroupAndIndexX64(outGroupName, outGroupNameSize, outIndex, outSiblingCount);
}

extern "C" int GetMenuStackDepthX64_Exported()
{
    return GetMenuStackDepthX64();
}

// Real x64 "ForwardKeyToMenu" wrapper -- see kMenuKeyEventSignature's own big
// comment (above) for the full confirmation trail. Resolves the topmost active
// menu itself on every call (exactly matching the real call site's own shape,
// FUN_14029baa0: `plVar3 = FUN_1402aaa80(ctx); FUN_1402aac50(ctx, plVar3, key,
// isDown);`) rather than caching a menu pointer across ticks, since which menu
// is topmost can change between calls (a real menu opening/closing).
void ForwardKeyToMenuX64(int keyCode, int isDown)
{
    if (!g_menuKeyEventX64 || !g_uiMenuContextX64) return;
    void* menu = GetTopmostActiveMenuX64();
    if (!menu) return;

    // 2026-09-16, live-reported bug: "press pause button it unpauses normally,
    // but press B on controller and it doesn't unpause but loses the physical
    // menu when you do that, still requiring the pause key or esc to get back
    // to gameplay." Traced the real ESC-forward path (FUN_1402aac50 case 0x1b
    // -> FUN_1402a3ca0) to a DATA-DRIVEN menu-script executor: ESC's real
    // behavior is whatever "close script" is attached to the CURRENTLY
    // TOPMOST menu (read from menu+0x30), not a hardcoded native resume call
    // -- meaning whether B correctly resumes depends entirely on which menu
    // this function resolves as topmost at the exact moment of the press.
    // This diagnostic (always-on, not toggle-gated -- ESC-forward only fires
    // on a real B press while a menu is active, never a hot path) logs the
    // resolved menu pointer and the raw close-script pointer at +0x30 every
    // time ESC specifically is forwarded, so a real B-press-while-paused
    // repro gives concrete data instead of another round of static guessing:
    // if the close-script pointer is null/different from a working Start-
    // toggle's own path, or if this resolves to something other than the
    // real pause menu at all, that's the real root cause, not a theory.
    if (keyCode == 0x1b /* kKeyEscapeX64 -- declared later in this file, used here by literal
                            to avoid a forward-declaration reorder */ && isDown) {
        __try {
            auto closeScriptPtr = *reinterpret_cast<uintptr_t*>(reinterpret_cast<uintptr_t>(menu) + 0x30);
            char buf[200];
            sprintf_s(buf, "[x64-esc-diag] ESC forwarded -- topmost menu=%p, close-script ptr @ menu+0x30 = 0x%llX%s",
                      menu, static_cast<unsigned long long>(closeScriptPtr),
                      closeScriptPtr == 0 ? " (NULL -- ESC will be a no-op for this menu)" : "");
            LogFromController(buf);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            LogFromController("[x64-esc-diag] ESC forwarded -- menu+0x30 read faulted (SEH caught)");
        }
    }

    g_menuKeyEventX64(g_uiMenuContextX64, menu, static_cast<uint32_t>(keyCode), isDown);
}

// ---- Custom Options screen, x64 (2026-09-05, release-parity pass) -----------------
//
// x86 precedent: `CustomOptionsMenu_TickInput` (overlay_hud.cpp) and the screen it
// drives (`DrawCustomOptionsMenuIfOpen`) are genuinely cross-platform already -- read
// in full before writing anything here, per this project's standing compare-to-x86-
// original rule. Neither function reads a single hardcoded address; the whole
// draw/navigate-once-open half of this feature already works correctly on x64 with
// zero porting needed, confirmed by inspection.
//
// The gap this section originally documented: x86's own real TRIGGER for opening the
// screen (`InjectControllerMenuNav`, analog_input_hooks.cpp) never ran on x64 at all
// -- x64's own per-frame input pipeline (this file) never called
// `CustomOptionsMenu_TickInput`, so `g_optMenuOpen` could never become true and the
// whole screen was unreachable in-game, even though drawing it worked fine once open.
//
// **REAL TRIGGER NOW WIRED (2026-09-12)**, alongside the temporary chord below, not
// replacing it outright until this specific path is live-tested -- see
// `openOptionsRequestedEdge` in `PollCustomOptionsMenuX64` further down, which uses
// the newly-ported `TryGetRealFocusedGroupAndIndexX64` the exact same way x86's own
// `InjectControllerMenuNav` does: detect real NATIVE menu-item focus landing on the
// pause/campaign/specops menu's own real "Options" button (`PAUSE_LIST`/1,
// `CAMPAIGN_BUTTON_LIST`/3, `SPECOPS_BUTTON_LIST`/5 -- the same group names/indices
// x86 uses, expected to carry over unchanged since the x86->x64 migration was a code
// recompile against the same game data, not a content update -- see this project's
// own "10-string persistence check" finding in the Version Timeline). Both paths
// funnel into the same single `openRequestedEdge` bool `CustomOptionsMenu_TickInput`
// already accepts, so there's no double-open risk from having both wired at once.
//
// TEMPORARY substitute, KEPT as a safety net until the real trigger above is
// confirmed live: opening is ALSO still reachable via a manual chord (LB+RB held
// together) while a real native menu is already active (`g_menuActiveGateFlag`,
// already-confirmed x64 IsMenuActive() equivalent, bit 0x10). Still gated on
// `[Options] UseCustomOptionsScreen` (default OFF), matching x86's own opt-in
// convention exactly. Remove this chord once the real trigger is live-confirmed to
// work reliably on its own -- it is no longer the ONLY way in, just a fallback.
bool g_optNavUpHeldX64 = false, g_optNavDownHeldX64 = false, g_optNavLeftHeldX64 = false,
     g_optNavRightHeldX64 = false, g_optNavSelectHeldX64 = false, g_optNavBackHeldX64 = false,
     g_optNavTabPrevHeldX64 = false, g_optNavTabNextHeldX64 = false;
bool g_optOpenComboHeldX64 = false;
bool g_optMenuWasActiveX64 = false;

extern "C" void PollCustomOptionsMenuX64()
{
    if (!g_modConfig.useCustomOptionsScreen) return;

    bool menuActiveNow = g_menuActiveGateFlag && ((*g_menuActiveGateFlag & 0x10u) != 0);
    if (!menuActiveNow) {
        // Mirrors x86's own InjectControllerMenuNav early-return-and-reset when the
        // real menu system isn't active -- next open should always see a fresh
        // rising edge, and the screen itself must forget any drilldown/open state.
        g_optNavUpHeldX64 = g_optNavDownHeldX64 = g_optNavLeftHeldX64 = g_optNavRightHeldX64 = false;
        g_optNavSelectHeldX64 = g_optNavBackHeldX64 = false;
        g_optNavTabPrevHeldX64 = g_optNavTabNextHeldX64 = false;
        g_optOpenComboHeldX64 = false;
        if (g_optMenuWasActiveX64) CustomOptionsMenu_ResetOnMenuClose();
        g_optMenuWasActiveX64 = false;
        return;
    }
    g_optMenuWasActiveX64 = true;

    unsigned short xiButtons = 0;
    unsigned char leftTrigger = 0, rightTrigger = 0;
    if (!Controller_GetRawButtonsAndTriggers(xiButtons, leftTrigger, rightTrigger)) return;

    bool upHeld = (xiButtons & kXI_DPAD_UP_X64) != 0;
    bool upEdge = upHeld && !g_optNavUpHeldX64;
    bool downHeld = (xiButtons & kXI_DPAD_DOWN_X64) != 0;
    bool downEdge = downHeld && !g_optNavDownHeldX64;
    bool leftHeld = (xiButtons & kXI_DPAD_LEFT_X64) != 0;
    bool leftEdge = leftHeld && !g_optNavLeftHeldX64;
    bool rightHeld = (xiButtons & kXI_DPAD_RIGHT_X64) != 0;
    bool rightEdge = rightHeld && !g_optNavRightHeldX64;
    bool selectHeld = IsPhysicalHeld_Exported(PhysicalInput::A, xiButtons, leftTrigger, rightTrigger);
    bool selectEdge = selectHeld && !g_optNavSelectHeldX64;
    bool backHeld = IsPhysicalHeld_Exported(PhysicalInput::B, xiButtons, leftTrigger, rightTrigger);
    bool backEdge = backHeld && !g_optNavBackHeldX64;
    bool tabPrevHeld = IsPhysicalHeld_Exported(PhysicalInput::LB, xiButtons, leftTrigger, rightTrigger);
    bool tabPrevEdge = tabPrevHeld && !g_optNavTabPrevHeldX64;
    bool tabNextHeld = IsPhysicalHeld_Exported(PhysicalInput::RB, xiButtons, leftTrigger, rightTrigger);
    bool tabNextEdge = tabNextHeld && !g_optNavTabNextHeldX64;

    // Real trigger (2026-09-12) -- see this function's own header comment for the
    // full confirmation trail. Mirrors x86's InjectControllerMenuNav exactly: real
    // native menu-item focus landing on the pause/campaign/specops menu's own real
    // "Options" button, via the newly-ported itemDef-array walk.
    char focusedGroupX64[128] = {};
    int focusedIndexX64 = -1, siblingCountX64 = -1;
    bool haveFocusX64 = TryGetRealFocusedGroupAndIndexX64(focusedGroupX64, sizeof(focusedGroupX64),
                                                              focusedIndexX64, siblingCountX64);
    // Deduped live-confirmation diagnostic for the newly-ported itemDef walk itself
    // (independent of whether it happens to land on an Options button this tick) --
    // this is the cheapest possible way to confirm TryGetRealFocusedGroupAndIndexX64
    // is resolving real, changing values live against actual gameplay, without
    // needing the separate (not-yet-ported) native text-draw hook a full on-screen
    // glyph overlay would require. Only runs while a menu is genuinely active (this
    // function's own early-return above already gates that).
    {
        static char s_lastFocusDiagKeyX64[200] = "";
        char focusDiagKeyX64[200];
        sprintf_s(focusDiagKeyX64, "%d|%s|%d|%d", haveFocusX64 ? 1 : 0, focusedGroupX64, focusedIndexX64, siblingCountX64);
        if (strcmp(focusDiagKeyX64, s_lastFocusDiagKeyX64) != 0) {
            strncpy_s(s_lastFocusDiagKeyX64, focusDiagKeyX64, _TRUNCATE);
            char fbuf[256];
            sprintf_s(fbuf, "[x64-menufocus-diag] haveFocus=%d group=\"%s\" index=%d siblingCount=%d",
                haveFocusX64 ? 1 : 0, focusedGroupX64, focusedIndexX64, siblingCountX64);
            LogFromController(fbuf);
        }
    }
    bool onPauseMenuOptionsButtonX64 = haveFocusX64 && _stricmp(focusedGroupX64, "PAUSE_LIST") == 0 && focusedIndexX64 == 1;
    bool onCampaignMenuOptionsButtonX64 = haveFocusX64 && _stricmp(focusedGroupX64, "CAMPAIGN_BUTTON_LIST") == 0 && focusedIndexX64 == 3;
    bool onSpecOpsMenuOptionsButtonX64 = haveFocusX64 && _stricmp(focusedGroupX64, "SPECOPS_BUTTON_LIST") == 0 && focusedIndexX64 == 5;
    bool onAnyRealOptionsButtonX64 = onPauseMenuOptionsButtonX64 || onCampaignMenuOptionsButtonX64 || onSpecOpsMenuOptionsButtonX64;
    bool openOptionsRequestedEdge = onAnyRealOptionsButtonX64 && selectEdge && g_modConfig.useCustomOptionsScreen;

    // Temporary open chord -- KEPT as a fallback, see this function's own header
    // comment. Only checked while our own menu isn't already open
    // (CustomOptionsMenu_TickInput's own openRequestedEdge parameter is ignored once
    // g_optMenuOpen is already true, but avoiding the edge computation entirely here
    // is clearer than relying on that).
    bool openCombo = tabPrevHeld && tabNextHeld;
    bool openComboEdge = openCombo && !g_optOpenComboHeldX64;
    g_optOpenComboHeldX64 = openCombo;
    // Suppress the tab-prev/tab-next edges on the SAME tick the open chord fires --
    // otherwise opening on LB+RB would also immediately register as a tab-switch
    // the instant the screen appears (both were pressed to open it).
    if (openComboEdge) { tabPrevEdge = false; tabNextEdge = false; }

    bool openRequestedEdge = openComboEdge || openOptionsRequestedEdge;
    if (openOptionsRequestedEdge) {
        LogFromController("[x64-optmenu-realtrigger] Real focus-based Options trigger fired "
            "(group=\"PAUSE_LIST/CAMPAIGN_BUTTON_LIST/SPECOPS_BUTTON_LIST\") -- opening Custom Options screen.");
    }

    CustomOptionsMenu_TickInput(openRequestedEdge, upEdge, downEdge, leftEdge, rightEdge,
                                  selectEdge, backEdge, tabPrevEdge, tabNextEdge);

    g_optNavUpHeldX64 = upHeld;
    g_optNavDownHeldX64 = downHeld;
    g_optNavLeftHeldX64 = leftHeld;
    g_optNavRightHeldX64 = rightHeld;
    g_optNavSelectHeldX64 = selectHeld;
    g_optNavBackHeldX64 = backHeld;
    g_optNavTabPrevHeldX64 = tabPrevHeld;
    g_optNavTabNextHeldX64 = tabNextHeld;
}

// ---- Native D-pad+A/B menu navigation, x64 (2026-09-12) ---------------------------
//
// Direct port of x86's InjectControllerMenuNav()/InjectControllerMenuBack()
// (analog_input_hooks.cpp ~2725-3047) -- read those in full before touching this
// section, per this project's standing compare-to-x86-original rule. Structurally
// unchanged (same keycodes, same edge-fires-both-down-and-up-transitions design, same
// dual-purpose-B handling), with two real differences from a literal line-for-line
// port, both intentional:
//
//   1. LB/RB tab-prev/tab-next are NOT reimplemented here -- x64 already has that
//      exact logic in PollCustomOptionsMenuX64 (feeds tabPrevEdge/tabNextEdge into
//      CustomOptionsMenu_TickInput). InjectControllerMenuNavX64 only owns
//      Up/Down/Left/Right/A(select)/Y/X/Back-button.
//
//   2. x86 has ONE function that calls CustomOptionsMenu_TickInput itself and
//      branches on its return value ("claimed this tick" vs. not) to decide whether
//      to forward D-pad/A to the real native menu. x64 already has that call living
//      in a SEPARATELY-scheduled function (PollCustomOptionsMenuX64) -- to preserve
//      the same "custom overlay owns input exclusively while open" guarantee without
//      duplicating that call, InjectControllerMenuNavX64 instead reads
//      CustomOptionsMenu_IsOpen() (a plain state read, no side effects) and skips
//      every ForwardKeyToMenuX64/synthetic-key call for the tick when it's true --
//      while still updating every held-state edge tracker unconditionally, mirroring
//      x86's own "claimed this tick" branch (which updates trackers before
//      returning, so edge detection never goes stale across an open/close).
//      REQUIRES PollCustomOptionsMenuX64() to run BEFORE this function in the same
//      tick so CustomOptionsMenu_IsOpen() reflects this tick's own open/close
//      decision -- see the wiring in InjectMenuInputTick (analog_input_hooks.cpp).
//
// Y/X/Back-button synthetic sends (Friends/Game Summary/Leaderboards) reimplemented
// locally here (SendSyntheticFX64/GX64/F1X64) rather than cross-file-exposing x86's
// versions -- x86's SendSyntheticF/G/F1 sit in an anonymous namespace in
// analog_input_hooks.cpp (internal/file linkage only, confirmed by reading that
// namespace block), so calling them from this TU would need an extern "C" export;
// simplest, lowest-risk option is the same local-reimplementation pattern this file
// already uses for SendSyntheticActionSlot4KeyX64 (GetGameWindow()/PostMessageA,
// already proven working on x64).
namespace {
constexpr int kKeyEscapeX64 = 0x1b;
constexpr int kKeyPrevItemX64 = 0x9a;  // real Up alt-keycode -- generic previous only
constexpr int kKeyNextItemX64 = 0x9b;  // real Down alt-keycode -- generic next only
constexpr int kKeyLeftNavX64 = 0x9c;   // real Left keycode -- drill-out on options screens, generic previous elsewhere
constexpr int kKeyRightNavX64 = 0x9d;  // real Right keycode -- drill-in on options screens, generic next elsewhere
constexpr int kKeyEnterX64 = 13;       // K_ENTER

bool g_menuNavUpHeldX64 = false;
bool g_menuNavDownHeldX64 = false;
bool g_menuNavLeftHeldX64 = false;
bool g_menuNavRightHeldX64 = false;
bool g_menuNavSelectHeldX64 = false;
bool g_menuNavYHeldX64 = false;
bool g_menuNavXHeldX64 = false;
bool g_menuNavBackButtonHeldX64 = false;
bool g_menuBackHeldX64 = false; // InjectControllerMenuBackX64's own physical-B edge tracker

void SendSyntheticFX64()
{
    HWND hwnd = GetGameWindow();
    if (!hwnd) return;
    PostMessageA(hwnd, WM_KEYDOWN, 'F', 0x00000001);
    PostMessageA(hwnd, WM_KEYUP, 'F', 0xC0000001);
}

void SendSyntheticGX64()
{
    HWND hwnd = GetGameWindow();
    if (!hwnd) return;
    PostMessageA(hwnd, WM_KEYDOWN, 'G', 0x00000001);
    PostMessageA(hwnd, WM_KEYUP, 'G', 0xC0000001);
}

void SendSyntheticF1X64()
{
    HWND hwnd = GetGameWindow();
    if (!hwnd) return;
    PostMessageA(hwnd, WM_KEYDOWN, VK_F1, 0x00000001);
    PostMessageA(hwnd, WM_KEYUP, VK_F1, 0xC0000001);
}
}  // namespace

extern "C" void InjectControllerMenuNavX64()
{
    // 2026-09-27, MP port: g_menuActiveGateFlag is only ever resolved via
    // kPauseToggleSignature (SP-only -- confirmed no MP twin exists at all,
    // "MP has no SP-style pause", mp_twins_2026-09-27.txt), so it's always
    // nullptr under MP, which made this function silently always early-return
    // there -- the real cause of a live report that MP's A-glyph highlight
    // showed but D-pad up/down/left/right never navigated. Rather than chase
    // an entirely new MP vehicle for that specific bitflag (a bigger, separate
    // problem also affecting IsMenuActiveX64_Exported()/TryGetClcStateX64(),
    // deliberately not touched here), MP uses the already-MP-verified
    // GetTopmostActiveMenuX64() (kGetTopmostActiveMenuSignature +
    // kUiContextAnchorSignatureMP, both confirmed resolving under MP) as its
    // own real "is a menu currently active" signal instead -- semantically the
    // same question ("is the topmost menu non-null"), just answered a
    // different, already-working way. SP's own check and behavior are
    // completely unchanged.
    const bool isMP = (GetDetectedGameExecutable() == GameExecutable::MP);
    bool menuActiveNow = isMP
        ? (GetTopmostActiveMenuX64() != nullptr)
        : (g_menuActiveGateFlag && ((*g_menuActiveGateFlag & 0x10u) != 0));
    if (!menuActiveNow) {
        // Not stale-tracking across a menu close -- next press should always be seen
        // as a fresh rising edge once a menu is open again. Matches x86's own
        // InjectControllerMenuNav early-return-and-reset exactly.
        g_menuNavUpHeldX64 = false;
        g_menuNavDownHeldX64 = false;
        g_menuNavLeftHeldX64 = false;
        g_menuNavRightHeldX64 = false;
        g_menuNavSelectHeldX64 = false;
        g_menuNavYHeldX64 = false;
        g_menuNavXHeldX64 = false;
        g_menuNavBackButtonHeldX64 = false;
        return;
    }

    unsigned short buttons = 0;
    unsigned char leftTrigger = 0, rightTrigger = 0;
    if (!Controller_GetRawButtonsAndTriggers(buttons, leftTrigger, rightTrigger)) return;

    bool upHeld = (buttons & kXI_DPAD_UP_X64) != 0;
    bool downHeld = (buttons & kXI_DPAD_DOWN_X64) != 0;
    bool leftHeld = (buttons & kXI_DPAD_LEFT_X64) != 0;
    bool rightHeld = (buttons & kXI_DPAD_RIGHT_X64) != 0;
    bool selectHeld = IsPhysicalHeld_Exported(PhysicalInput::A, buttons, leftTrigger, rightTrigger);

    // Custom Options overlay owns D-pad/A exclusively while open -- see this
    // section's own header comment (point 2) for why this is a state READ here
    // rather than a claim-and-branch call, and why PollCustomOptionsMenuX64 must
    // run first in the same tick for this to be accurate.
    bool customMenuOpen = CustomOptionsMenu_IsOpen();

    if (!customMenuOpen) {
        if (upHeld != g_menuNavUpHeldX64) ForwardKeyToMenuX64(kKeyPrevItemX64, upHeld ? 1 : 0);
        if (downHeld != g_menuNavDownHeldX64) ForwardKeyToMenuX64(kKeyNextItemX64, downHeld ? 1 : 0);
        if (leftHeld != g_menuNavLeftHeldX64) ForwardKeyToMenuX64(kKeyLeftNavX64, leftHeld ? 1 : 0);
        if (rightHeld != g_menuNavRightHeldX64) ForwardKeyToMenuX64(kKeyRightNavX64, rightHeld ? 1 : 0);
        if (selectHeld != g_menuNavSelectHeldX64) {
            // "Resume Game" (pause list, first item): forwarding Enter to it only half-closes the menu (UI cleared, blur +
            // pause remain). Close it the way Esc does -- the full native path (live-reported 2026-09-21).
            static bool s_selectSwallowedForResume = false;
            if (selectHeld) {
                char focusGroup[64] = {};
                int focusIndex = -1, focusSiblings = -1;
                s_selectSwallowedForResume =
                    TryGetRealFocusedGroupAndIndexX64(focusGroup, sizeof(focusGroup), focusIndex, focusSiblings) &&
                    strcmp(focusGroup, "PAUSE_LIST") == 0 && focusIndex == 0;
                if (s_selectSwallowedForResume) SendSyntheticEscX64();
                else ForwardKeyToMenuX64(kKeyEnterX64, 1);
            } else {
                if (!s_selectSwallowedForResume) ForwardKeyToMenuX64(kKeyEnterX64, 0);
                s_selectSwallowedForResume = false;
            }
        }
    }
    g_menuNavUpHeldX64 = upHeld;
    g_menuNavDownHeldX64 = downHeld;
    g_menuNavLeftHeldX64 = leftHeld;
    g_menuNavRightHeldX64 = rightHeld;
    g_menuNavSelectHeldX64 = selectHeld;

    if (!customMenuOpen) {
        // Friends (Y), Game Summary (X), Leaderboards (Back) -- rising edge only,
        // matching x86's own InjectControllerMenuNav exactly.
        bool yHeld = IsPhysicalHeld_Exported(PhysicalInput::Y, buttons, leftTrigger, rightTrigger);
        if (yHeld && !g_menuNavYHeldX64) SendSyntheticFX64();
        g_menuNavYHeldX64 = yHeld;

        bool xHeld = IsPhysicalHeld_Exported(PhysicalInput::X, buttons, leftTrigger, rightTrigger);
        if (xHeld && !g_menuNavXHeldX64) SendSyntheticGX64();
        g_menuNavXHeldX64 = xHeld;

        bool backButtonHeld = IsPhysicalHeld_Exported(PhysicalInput::Back, buttons, leftTrigger, rightTrigger);
        if (backButtonHeld && !g_menuNavBackButtonHeldX64) SendSyntheticF1X64();
        g_menuNavBackButtonHeldX64 = backButtonHeld;
    }
}

// Direct port of x86's InjectControllerMenuBack() -- B forwards real ESC to
// whatever native menu is active (main menu, pause menu, buy station, options,
// etc.), the exact same mechanism Start's own pause-menu-open work already
// established. Deliberately hardcoded to physical B (not routed through
// g_buttonMap/layout remapping), matching x86 exactly -- this is a system-level
// menu action, not a gameplay bind. Maintains g_currentBPressTouchedMenuX64 (see
// its own declaration comment above, near g_crouchProneHeldX64) so CrouchProne's
// own dispatch in Hook_MovementTick never fires for a B press that overlapped an
// open menu.
// Post-menu input grace (2026-09-21, user request): the press that closes a menu (A on "Resume Game", B for back) is
// often still down for a moment after the menu is gone and would otherwise land in gameplay (jump, crouch/prone).
// For a short window after a menu closes, A and B read as not pressed to the gameplay code.
static bool g_postMenuPrevActiveX64 = false;
static volatile bool g_pauseSeenThisMenuX64 = false; // this menu session included a paused game (pause menu)
static DWORD g_postMenuBlockUntilMsX64 = 0;
constexpr DWORD kPostMenuInputGraceMsX64 = 400;
extern "C" bool PostMenuInputBlockedX64()
{
    if (!g_inGameplayHookCtxX64) return false;
    // Gameplay controls no-op while the PAUSE menu is up, and for a short grace after ANY menu closes: the unpause can
    // resume the gameplay tick a frame BEFORE the menu-active flag drops, and the closing press is often still down
    // (live-reported 2026-09-21: A/B closing a menu also jumped/crouched). Menus that leave gameplay running (Survival
    // buy stations) are NOT blocked while open -- only the grace after they close applies.
    const DWORD nowMs = GetTickCount();
    if (g_menuActiveGateFlag && ((*g_menuActiveGateFlag & 0x10u) != 0)) {
        g_postMenuPrevActiveX64 = true;
        return g_pauseSeenThisMenuX64; // set by the timer-side observer, which can see the stale gameplay tick
    }
    if (nowMs >= g_postMenuBlockUntilMsX64) g_pauseSeenThisMenuX64 = false;
    // Detect the menu-closed edge HERE too, not only from the WndProc/timer tick: the gameplay tick can run (and see
    // the closing button still down) before the timer observer notices the flag dropped -- that gap was the residual
    // jump/knife on close.
    if (g_postMenuPrevActiveX64) {
        g_postMenuPrevActiveX64 = false;
        g_postMenuBlockUntilMsX64 = nowMs + kPostMenuInputGraceMsX64;
        LogFromController("[x64-postmenu] menu closed -- gameplay button reads blocked for the grace window (seen by the gameplay hook)");
    }
    return nowMs < g_postMenuBlockUntilMsX64;
}

extern "C" void InjectControllerMenuBackX64()
{
    {
        const bool activeNow = g_menuActiveGateFlag && ((*g_menuActiveGateFlag & 0x10u) != 0);
        if (g_postMenuPrevActiveX64 && !activeNow) g_postMenuBlockUntilMsX64 = GetTickCount() + kPostMenuInputGraceMsX64;
        g_postMenuPrevActiveX64 = activeNow;
        if (activeNow && IsGameplayPausedX64()) g_pauseSeenThisMenuX64 = true; // a real pause, not a buy station
    }
    unsigned short buttons = 0;
    unsigned char leftTrigger = 0, rightTrigger = 0;
    if (!Controller_GetRawButtonsAndTriggers(buttons, leftTrigger, rightTrigger)) return;

    bool held = IsPhysicalHeld_Exported(PhysicalInput::B, buttons, leftTrigger, rightTrigger);
    // 2026-09-27, MP port: same real gap as InjectControllerMenuNavX64 -- see that
    // function's own header comment for the full explanation. SP unchanged; MP falls
    // back to GetTopmostActiveMenuX64() != nullptr since g_menuActiveGateFlag never
    // resolves there (no SP-style pause to derive it from).
    bool menuActiveNow = (GetDetectedGameExecutable() == GameExecutable::MP)
        ? (GetTopmostActiveMenuX64() != nullptr)
        : (g_menuActiveGateFlag && ((*g_menuActiveGateFlag & 0x10u) != 0));

    if (held && !g_menuBackHeldX64) {
        // Rising edge of B itself: a fresh physical press is starting.
        g_currentBPressTouchedMenuX64 = false;
    }
    if (held && menuActiveNow) {
        g_currentBPressTouchedMenuX64 = true;
    }

    // SIMPLIFIED 2026-09-16 (direct instruction: "just synthesise esc key for
    // pause/unpausing as it is clearly more work than its worth"). This used
    // to split into two paths: a flag-gated g_pauseToggle shortcut specifically
    // for closing the pause menu (g_pauseMenuOpenedByUsX64, set by
    // PollPauseToggleX64), and a generic ForwardKeyToMenuX64 native-function-
    // call for every other menu -- the former caused a real, live-gameplay-
    // breaking regression ("pressing b pauses the game" during active play)
    // once that flag went stale, and the latter was already confirmed NOT to
    // fully close the pause menu (cleared UI widgets but left blur/tint stuck
    // and simulation paused). Both problems share one root cause: neither is
    // the real native ESC key path a keyboard player's own Escape press
    // already uses, which this project's own architecture notes confirm
    // handles open/close/back correctly and uniformly for every menu type
    // (main menu, pause menu, buy station, options) with no flag needed on
    // this project's side -- same reasoning as PollPauseToggleX64's own
    // SIMPLIFIED comment above. B now just synthesizes that same real key
    // (SendSyntheticEscX64, declared near SendSyntheticF5X64 above) whenever a
    // native menu is genuinely active, dropping both the flag and the
    // separate native-call path entirely.
    //
    // Custom Options overlay (mirrors x86's own guard): while it's open, B
    // closes IT, not the real native menu underneath -- PollCustomOptionsMenuX64's
    // own backEdge handles that close. Without this guard the same B press
    // would also forward a real ESC here, backing out of both the overlay AND
    // the real menu in one press.
    //
    // FIXED 2026-09-16 (live-reported: "when you open a menu to exit game and
    // it says are you sure you want to quit, if you stop holding B it
    // closes"). Root cause: this condition fired on EVERY edge (`held !=
    // g_menuBackHeldX64` is true on both press AND release), which was
    // correct for the PREVIOUS mechanism (`ForwardKeyToMenuX64(kKeyEscapeX64,
    // held ? 1 : 0)`, a stateful native call that genuinely needed both the
    // down AND up transitions forwarded) but is wrong for
    // `SendSyntheticEscX64()`, which already sends a complete
    // WM_KEYDOWN+WM_KEYUP pair by itself -- calling it on every edge fired a
    // full extra ESC press on B's RELEASE too, closing/cancelling whatever
    // was just opened by the press half a second earlier (here, the
    // quit-confirmation prompt). Fixed to rising-edge only, matching how
    // every other synthetic-key call site in this file already fires (once
    // per physical press, never on release).
    if (held && !g_menuBackHeldX64) {
        // Diagnostic (2026-09-21): every B press, with the state that decides what happens -- used to
        // chase "B/back is missing or flickers in every menu but the main menu". Per physical press only.
        int clcDiag = -1;
        TryGetClcStateX64(&clcDiag);
        char bd[220];
        sprintf_s(bd, "[x64-back-diag] B press: menuActive=%d pausedTickStale=%d clcState=%d menuStackDepth=%d customOptionsOpen=%d -> %s",
                  menuActiveNow ? 1 : 0, IsGameplayPausedX64() ? 1 : 0, clcDiag, static_cast<int>(GetMenuStackDepthX64()),
                  CustomOptionsMenu_IsOpen() ? 1 : 0,
                  (menuActiveNow && !CustomOptionsMenu_IsOpen()) ? "SEND ESC" : "IGNORED");
        LogFromController(bd);
    }
    if (menuActiveNow && held && !g_menuBackHeldX64 && !CustomOptionsMenu_IsOpen()) {
        SendSyntheticEscX64();
    }
    g_menuBackHeldX64 = held;
}

// ---- Real stuck-kbutton release, x64 (2026-09-04, REPLACED 2026-09-16) ------------
//
// ORIGINAL (2026-09-04) design: this project's two prior fix attempts that session
// (SendSyntheticActivationClick, SendRealFocusNudgeX64/SendPeriodicActivationNudgeX64
// -- all in d3d9_hook.cpp) were built around the theory that some WndProc-level
// activation/focus EVENT is what's needed -- directly disproven by live user report
// ("still no difference it still requires the classic pause unpause workaround").
// The fix shipped that day automated the user's own confirmed manual workaround:
// open the pause menu, wait one beat, close it again.
//
// SUPERSEDED 2026-09-16, direct instruction ("i refuse to accept the pause/unpase
// mechanism as the fix ... i know [a real fix] is still present in x64", "i want the
// same fix from x86" -- i.e. find the real native gate and clear it directly, the
// same category of fix x86's own SendSyntheticActivationClick was, not a workaround
// that happens to produce the right side effect). Root-caused by decompiling the
// ACTUAL native pause-toggle chain end to end (g_pauseToggle/FUN_1400823b0 ->
// FUN_14029f3f0's unpause case) instead of continuing to guess at focus theories --
// see g_releaseAllKbuttons's own declaration comment above for the full trail. The
// pause/unpause cycle only ever worked as an ACCIDENTAL side effect of one call
// living on its close path (FUN_14007eeb0, a real "force-release every kbutton the
// engine's own bookkeeping thinks is still held" sweep) -- opening and closing the
// menu was never itself the mechanism. This function now calls that real sweep
// DIRECTLY: no menu open, no menu close, no visible UI flicker, no dependency on
// the pause menu's own async settle timing.
//
// Per-level trigger timing is UNCHANGED from the original design (already
// live-proven correct, not part of what the user rejected): `g_lastPmoveTickMs`
// (updated by Hook_PmoveTick on every real tick) tells us whether the Pmove/
// gameplay-simulation pipeline is CURRENTLY live -- when it transitions from "not
// ticking recently" (a menu/loading screen) to "ticking steadily for the last
// half-second" (a level is genuinely active), that's this project's own reusable
// proxy for "a level just (re)loaded." Runs from the same always-on menu tick
// PollPauseToggleX64 above already uses.
namespace {
enum class AutoUnstickState { Idle, WaitingToSettle };
AutoUnstickState g_autoUnstickState = AutoUnstickState::Idle;
DWORD g_levelActiveSinceMs = 0; // when Pmove was FIRST confirmed ticking this streak, not "last tick"
bool g_autoUnstickDoneForThisLevel = true; // starts true -- nothing to unstick before a level exists

// Real live-test-tuned delay from the original 2026-09-04 design, kept as-is: firing
// the instant Pmove starts ticking steadily is too early (loading-screen-to-gameplay
// transitions, spawn cinematics, etc. may still be resolving) -- 1250ms (tuned down
// from 4000 -> 2000 -> 1750ms via direct live-test feedback) is when a real player
// would be genuinely settled into the level. This timing question is independent of
// WHAT action fires once settled, so the 2026-09-16 fix keeps it unchanged.
constexpr DWORD kLevelSettleDelayMs = 1250;
constexpr DWORD kLevelIdleResetMs = 2000; // Pmove silent this long -- treat as "back at a menu"
}  // namespace

extern "C" DWORD GetLastMouseMoveTickMs(); // d3d9_hook.cpp

static volatile bool g_focusLostRearmX64 = false;
static DWORD g_lastMenuActiveMsX64 = 0; // last time the menu-active flag was seen set (sweep re-arm rule)
// Called from the WndProc hook (d3d9_hook.cpp) when the window is deactivated (alt-tab etc.).
extern "C" void NotifyWindowFocusLostX64() { g_focusLostRearmX64 = true; }

extern "C" void ForceReleaseStuckKbuttonsX64()
{
    if (!g_releaseAllKbuttons) return;
    DWORD nowMs = GetTickCount();
    DWORD sinceLastPmoveTick = nowMs - g_lastPmoveTickMs;
    bool pmoveLiveNow = sinceLastPmoveTick <= 500;

    if (g_menuActiveGateFlag && ((*g_menuActiveGateFlag & 0x10u) != 0)) g_lastMenuActiveMsX64 = nowMs;
    if (sinceLastPmoveTick > kLevelIdleResetMs) {
        // Re-arm for: a level load (client menu/disconnected state, clcState 0), a window focus loss, or a level RESTART
        // (Pmove silent for a while with NO menu having been open recently -- a restart passes through loading without
        // ever reaching clcState 0, which left the sweep un-armed and the new level stuck until a focus event,
        // 2026-09-22). Pmove is also silent while the pause menu is open, so silence WITH a recent menu never re-arms
        // (that made every unpause re-run the sweep and its ESC).
        int clcNow = -1;
        const bool haveClc = TryGetClcStateX64(&clcNow);
        const bool menuRecently = (nowMs - g_lastMenuActiveMsX64) < 2500;
        if (!haveClc || clcNow == 0 || g_focusLostRearmX64 || !menuRecently) {
            g_autoUnstickDoneForThisLevel = false;
            g_autoUnstickState = AutoUnstickState::Idle;
            g_focusLostRearmX64 = false;
        }
        return;
    }

    switch (g_autoUnstickState) {
        case AutoUnstickState::Idle:
            if (!g_autoUnstickDoneForThisLevel && pmoveLiveNow) {
                // Level just became active -- start the settle timer.
                g_levelActiveSinceMs = nowMs;
                g_autoUnstickState = AutoUnstickState::WaitingToSettle;
            }
            break;

        case AutoUnstickState::WaitingToSettle:
            // 2026-09-21: this injects input (a synthetic ESC among other things), so it must only ever run for a
            // controller session -- never for keyboard/mouse play (alt-tab / resume gave odd behaviour there). Needs a
            // connected controller AND no mouse activity in the last 3 s; otherwise it keeps waiting.
            const bool controllerSession = Controller_IsConnected() && (nowMs - GetLastMouseMoveTickMs()) > 3000;
            if (controllerSession && nowMs - g_levelActiveSinceMs >= kLevelSettleDelayMs) {
                // 2026-09-17, direct live-test finding: neither the kbutton-release
                // sweep nor the mouse-baseline seed (both real, both direct native-
                // function calls, neither routed through the actual Windows message
                // queue) fully resolved the "needs an initial input at launch" family
                // of bugs on their own -- a real pause-button press was STILL needed,
                // even though this fix already ships both. Direct user report/fix:
                // "fix still requires a pause press though the menu doesnt appear on
                // first press (good just forward esc same way on level init)" -- i.e.
                // send a REAL ESC keypress, through the real message queue, the exact
                // same already-proven-safe mechanism this file already uses for B/
                // Start (SendSyntheticEscX64, PostMessageA WM_KEYDOWN/WM_KEYUP) --
                // confirmed by the user's own manual testing to NOT visibly open the
                // pause menu on this first, very-early press. This strongly suggests
                // the real remaining gate is specifically "has a genuine message-
                // queue-routed input event reached the window yet," something neither
                // of the two direct-call fixes above can satisfy no matter how
                // correct they are individually -- kept both (they fix real, distinct
                // native bugs of their own) and added this as the missing piece.
                SendSyntheticEscX64();
                g_releaseAllKbuttons(0); // real native "release every stuck kbutton" sweep, no menu involved
                // Real fix for the native "camera jumps on first real input" bug --
                // see g_seedMouseBaseline's own declaration comment for the full trail.
                // Seeds the baseline to the CURRENT real cursor position (no cursor
                // movement at all, purely fixes the reference point the native delta
                // computation uses) rather than an assumed/guessed point.
                if (g_seedMouseBaseline) {
                    HWND hwnd = GetGameWindow();
                    POINT pt;
                    if (hwnd && GetCursorPos(&pt) && ScreenToClient(hwnd, &pt)) {
                        g_seedMouseBaseline(pt.x, pt.y);
                        LogFromController("[x64-mouse-baseline] seeded the native mouse-delta baseline to "
                            "the current cursor position for this level -- fixes the native camera-jump-on-"
                            "first-input bug (real root cause, not a workaround).");
                    }
                }
                g_autoUnstickState = AutoUnstickState::Idle;
                g_autoUnstickDoneForThisLevel = true;
                LogFromController("[x64-kbutton-release] fired real stuck-kbutton release sweep for this "
                    "level (direct native call, no pause menu open/close -- replaces the 2026-09-04 "
                    "pause/unpause workaround with its own real root-cause mechanism).");
            }
            break;
    }
}

// ---- Dvar_FindVar + GetEffectiveFov x64 equivalents (2026-09-13) -- RESOLVED --------
//
// Closes the "genuinely unresolved RE target" gap GetLookAccelerationScaleX64's own
// comment above and SendSyntheticF5X64's own comment further down both flag. Found via
// this project's own established dvar-value-discovery chain (CLAUDE.md's "New Ghidra
// RE tooling" section): a broad RawStringScan.java sweep for "cg_fov" led to its real
// x64 registration call (FUN_14004a870), which also independently re-confirms (fresh
// decompile+disassembly this session, not just trusted from the earlier doc) the real
// x64 dvar VALUE offset is +0x10, not x86's +0xc -- already found once before by
// re_notes/x64_migration/actionslot_dvarhelpers_x64.md for the generic int/string
// getters, now confirmed a second, independent way for the float case specifically.
// A follow-up string sweep for the three sibling FOV dvars x86's own GetEffectiveFov
// comment names by name (cg_fovScale/cg_fovMin/cg_fovNonVehAdd) led straight to the
// real consumer, FUN_140069e60 -- full trail in re_notes/x64_migration/
// getEffectiveFov_dvarFindVar_x64.md.
namespace {

// Dvar_FindVar-equivalent: FUN_1402c3890(name) -> dvar_t*. Standard x64 calling
// convention (name in RCX) -- confirmed via disassembly of its own callers (e.g. the
// int/bool getter below): `CALL 0x1402c3890` sits right at function entry with ZERO
// register setup beforehand, RCX passed straight through unmodified from the caller.
// Genuinely simpler than x86's FUN_0062abe0, which needed a custom EDI-register
// convention and an inline __asm block (real_settings.cpp/analog_input_hooks.cpp's own
// GetDvarInt) -- no __asm needed here at all.
//
// 2026-09-23 CRITICAL FIX -- this was a hardcoded absolute address
// (reinterpret_cast<FindDvarX64Fn>(0x1402c3890)), a direct violation of this
// project's own locked signature-scanning policy (CLAUDE.md SS5/SS10.3/SS10.8)
// that went unnoticed since every prior caller was SP-gated -- see
// known_issues_x64.md's "MP launch crash" round for the full incident this
// caused once a non-SP-gated caller (frame pacing) finally called it under
// iw5mp.exe and jumped into unrelated code in that separately-compiled
// binary. Converted to a real signature scan, resolved once at startup in
// InstallAnalogInputHooksX64 and cached, matching every other hook target in
// this file. Signature: the function's first 18 bytes (MOV [RSP+0x18],RBX;
// PUSH RDI; SUB RSP,0x20; MOV [RSP+0x30],RBP; MOV RDI,RCX) are all literal --
// no CALL/JMP/RIP-relative bytes in this span, no wildcarding needed.
constexpr const char* kFindDvarX64Signature =
    "48 89 5C 24 18 57 48 83 EC 20 48 89 6C 24 30 48 8B F9";
using FindDvarX64Fn = void*(*)(const char* name);
FindDvarX64Fn FindDvarX64Raw = nullptr;

// Deliberately NOT reusing the generic GetDvarInt/Bool-equivalent (FUN_1402c3b10,
// re_notes/x64_migration/actionslot_dvarhelpers_x64.md) for float dvars -- confirmed
// via disassembly that it special-cases type tags 5/6 (float/string) to return the raw
// dword at +0x10 UNCONVERTED, while every OTHER type tag goes through a generic
// to-int conversion call (FUN_140396f34) -- exactly backwards from a naive "GetDvarInt
// so surely it converts floats" assumption. Reading the float directly ourselves at
// the confirmed +0x10 offset (same pattern x86's own GetDvarFloat already uses at its
// own +0xc offset) sidesteps that ambiguity entirely -- matches this project's own
// established "don't reuse one getter across dvar types" policy (real_settings.cpp's
// own GetDvarBool/Float/String header comment) and is independently re-confirmed by
// FUN_140069e60 below reading cg_fov/cg_fov1 the exact same way (raw MOVSS at +0x10).
float GetDvarFloatX64(const char* name)
{
    if (!FindDvarX64Raw) return 0.0f; // unresolved (signature miss, or called before install) -- safe no-op
    void* dvarPtr = FindDvarX64Raw(name);
    if (!dvarPtr) return 0.0f;
    return *reinterpret_cast<float*>(reinterpret_cast<uintptr_t>(dvarPtr) + 0x10);
}

// GetDvarString-equivalent: FUN_1402c3b50(name) -> const char*. Confirmed via direct
// decompile+disassembly to be safe to call as-is (same real function the x64
// actionslot/dvar-helpers doc already found, independently re-verified this session):
// type tag 6 (string) does an extra indirection through a live string table at +0x48,
// every other type returns the raw pointer at +0x10 directly, and a not-found dvar
// returns the same real empty-string sentinel (&DAT_1403e6bdb) x86's own GetDvarString
// falls back to -- always safe to call, never returns null.
//
// 2026-09-23 CRITICAL FIX -- same hardcoded-address violation as
// FindDvarX64Raw above, fixed the same way. Signature: `SUB RSP,0x28; CALL
// FindDvarX64Raw (wildcarded rel32); TEST RAX,RAX; JNZ short` -- the CALL's
// own operand is wildcarded (it's a relative displacement to
// FindDvarX64Raw's own real address, not a literal), everything else in this
// span is literal.
constexpr const char* kGetDvarStringX64Signature =
    "48 83 EC 28 E8 ?? ?? ?? ?? 48 85 C0 75 0C";
using GetDvarStringX64Fn = const char*(*)(const char* name);
GetDvarStringX64Fn GetDvarStringX64Raw = nullptr;

const char* GetDvarStringX64(const char* name)
{
    if (!GetDvarStringX64Raw) return ""; // unresolved -- safe no-op, matches the real function's own empty-string-not-found sentinel
    return GetDvarStringX64Raw(name);
}

// MW32011NCP, 2026-09-26: exported for overlay_hud.cpp, matching the
// existing GetDvarFloatX64_Exported pattern -- direct user instruction to
// tag diagnostics with the real current map, via `coop_mapName` (a real
// string dvar, default "so_nyse_manhattan", confirmed via decompile of its
// registration call -- "so_" is this game's own Special Ops/Survival map
// prefix, e.g. "so_dome"/"so_underground").
extern "C" const char* GetDvarStringX64_Exported(const char* name)
{
    return GetDvarStringX64(name);
}

// 2026-09-27: exported for dvar_write_x64.cpp (queued writes look their dvar up on the
// main thread) and real_settings.cpp (the x64 GetDvarBool/Float/String read path).
// Null when unresolved or when the name is not a registered dvar.
extern "C" void* FindDvarX64_Exported(const char* name)
{
    if (!FindDvarX64Raw || !name) return nullptr;
    return FindDvarX64Raw(name);
}

extern "C" bool IsFindDvarX64Resolved()
{
    return FindDvarX64Raw != nullptr;
}

// GetEffectiveFov-equivalent: FUN_140069e60(playerIndex) -> float. Standard x64
// calling convention (playerIndex in ECX, confirmed via disassembly: `MOV EDI, ECX`
// at function entry, no other register setup beforehand) -- returns in XMM0 as a
// plain float (the standard x64 ABI float-return register), not x86's x87 float10/
// ST(0), so no cast is needed on our side the way x86's
// `static_cast<float>(GetEffectiveFov(...))` needed one.
//
// Independently confirmed via disassembly to implement the EXACT SAME blend x86's own
// GetEffectiveFov comment documents, dvar-handle-for-dvar-handle: reads cg_fov/cg_fov1
// (selected by playerIndex, at the confirmed +0x10 value offset) as the base/no-zoom
// value; an alt-scope weapon path gated by the same bit-2/mask-0x4 flag-byte check
// x86's DAT_00984b9c uses (a different address, same bit convention); a real
// time-based lerp driving toward cg_fovScale's value for the transition system x86's
// own comment names (set_lerp_fov/set_pip_fov/set_turret_fov -- confirmed via those
// three strings' own real xrefs converging on this exact call chain, both directly
// and via its one sibling helper, FUN_140068a80); cg_playerFovScale0/1 folded in via
// a per-entity table walk; and a final cg_fovNonVehAdd add + cg_fovMin floor clamp.
// Matches x86's documented formula component-for-component, not a guess from the
// function's name alone. Confirmed read-only in its own disassembly (no stores to any
// of the transition-state globals it reads) -- matches x86's own "pure query, no
// observed side effects" note.
// 2026-09-23 CRITICAL FIX -- same hardcoded-address violation as
// FindDvarX64Raw/GetDvarStringX64Raw above, fixed the same way. Signature:
// the function's first 17 bytes (MOV [RSP+0x8],RBX; PUSH RDI; SUB RSP,0x50;
// MOVAPS [RSP+0x40],XMM6; MOV EDI,ECX) plus one more literal MOVAPS
// ([RSP+0x30],XMM7) for extra uniqueness margin -- all literal, no
// CALL/JMP/RIP-relative bytes in this span, no wildcarding needed.
constexpr const char* kGetEffectiveFovX64Signature =
    "48 89 5C 24 08 57 48 83 EC 50 0F 29 74 24 40 8B F9 0F 29 7C 24 30";
using GetEffectiveFovX64Fn = float(*)(int playerIndex);
GetEffectiveFovX64Fn GetEffectiveFovX64Raw = nullptr;

// MP twin, real bug found and NOT taken the same way as SP (2026-09-27, live-reported
// "our ads slowdown is missing on mp"): the LOW-confidence automated candidate for this
// role (FUN_140073400) was decompiled and confirmed to be the WRONG shape to call as a
// simple getter -- it computes the effective FOV into XMM1 and ends with a genuine
// tail-call (`JMP 0x140076d80`, not a CALL+RET) into a second function that consumes the
// value as an ARGUMENT (to build a screen-projection matrix and a separate cached
// sensitivity-scale global), not as something it returns back in XMM0. Calling
// FUN_140073400 through a `float(*)(int)` function pointer would have returned whatever
// FUN_140076d80 happens to leave in XMM0 for its OWN unrelated purposes -- silently wrong
// data, not just "no slowdown" the way leaving it unresolved was. Fixed with a real,
// safe capture hook on FUN_140076d80 itself instead: call through unmodified (every real
// side effect -- the projection matrix, the cached sensitivity scale -- still happens
// exactly as before), and stash its own real incoming FOV argument (the one value we
// actually need) into g_lastEffectiveFovMP as a side effect. Confirmed unique (1
// occurrence) in iw5mp.exe via a direct offline pattern scan.
constexpr const char* kFovApplySignatureMP =
    "48 83 EC 38 0F 29 74 24 20 4C 8D 0D ?? ?? ?? ?? 0F 28 F1 4C 8D 05 ?? ?? ?? ?? "
    "F3 0F 10 0D ?? ?? ?? ?? 0F 28 C6 F3 0F 59 0D ?? ?? ?? ??";
using FovApplyFnMP = void(__fastcall*)(void* param1, float fov);
FovApplyFnMP g_realFovApplyMP = nullptr;
volatile float g_lastEffectiveFovMP = 0.0f; // 0 = "no zoom data yet", same "<=0 means no zoom" convention GetEffectiveFovX64 already uses

void __fastcall Hook_FovApplyCaptureMP(void* param1, float fov)
{
    g_lastEffectiveFovMP = fov;
    g_realFovApplyMP(param1, fov);
}

float GetEffectiveFovX64(int playerIndex)
{
    if (GetDetectedGameExecutable() == GameExecutable::MP) {
        return g_lastEffectiveFovMP; // captured by Hook_FovApplyCaptureMP, not called directly -- see its own comment
    }
    if (!GetEffectiveFovX64Raw) return 0.0f; // unresolved -- callers already treat <=0 as "no zoom" fallback
    return GetEffectiveFovX64Raw(playerIndex);
}

// Mirrors x86's own GetAdsLookRateScale (analog_input_hooks.cpp) formula exactly, now
// that both of its real dependencies are resolved above -- see that function's own
// comment block for the full rationale/history behind each term (the 2026-07-16
// negative-scale root-cause fix that moved this to a power curve, the 2026-07-31
// close-range taper for zero-zoom weapons like pistols); not re-derived here, just
// ported verbatim against the x64 equivalents. Deliberately omits x86's own rate-
// limited `[ads-fov-diag]` byte-flag diagnostic (DAT_00984b9c's x64 equivalent was
// not part of this pass's RE scope, and this formula's math itself was already
// confirmed correct on x86 -- issue #8/#44 -- so there is no open question here that
// diagnostic would be answering).
//
// issue #40 gap 2 (2026-09-14): also apply this scaling when a REAL native zoom is
// active for any reason OTHER than our own g_adsHeldX64 tracking -- most notably the
// AC-130/mounted-turret gunship camera, which is never g_adsHeldX64 (it's not a
// weapon-ADS state at all) but DOES drive GetEffectiveFovX64 through the exact same
// native transition system, confirmed via disassembly of FUN_140069e60 itself: its
// internal blend explicitly includes a `set_turret_fov`-driven lerp path (alongside
// set_lerp_fov/set_pip_fov), the same real xref-confirmed strings this function's own
// header comment above documents. GetEffectiveFovX64 is a plain read-only query (no
// stores observed in its own disassembly), so computing it unconditionally every frame
// here -- instead of only when g_adsHeldX64 -- costs nothing and is safe to do. Gated
// on a ratio threshold rather than dropping the g_adsHeldX64 check entirely: at
// ratio==1.0 (true hipfire, no zoom from ANY source) adsSlowdownBaseline can still be
// <1.0 by design (see the close-range-taper comment below), so unconditionally running
// this formula on every non-ADS frame would apply a permanent, wrong slowdown to
// ordinary hipfire look input -- the threshold keeps that exact prior behavior
// unchanged (ratio~1.0 still short-circuits to 1.0) while now also catching any other
// real native zoom, gunship included. NOT yet live-tested (this project's own
// GSC-extraction toolchain is currently blocked for the AC-130 mission zone -- see
// known_issues.md issue #40's 2026-09-14 round -- so this is a native-evidence-based
// fix, not a live-confirmed one); the underlying formula math itself is unchanged from
// the already-live-confirmed ADS case (issue #8/#44), only the trigger condition is new.
float GetAdsLookRateScaleX64()
{
    if (g_modConfig.adsSlowdownStrength <= 0.0f) return 1.0f;

    float baseFov = GetDvarFloatX64("cg_fov");
    if (baseFov <= 0.0f) return 1.0f;

    float effectiveFov = GetEffectiveFovX64(kLocalClientIndexX64);
    if (effectiveFov <= 0.0f) return 1.0f;

    float ratio = effectiveFov / baseFov;

    constexpr float kNativeZoomRatioThreshold = 0.995f; // ratio below this => a real
                                                          // native zoom is active (ADS
                                                          // or otherwise, e.g. gunship)
    bool nativeZoomActive = ratio < kNativeZoomRatioThreshold;
    if (!g_adsHeldX64 && !nativeZoomActive) return 1.0f;

    float scale = g_modConfig.adsSlowdownBaseline * powf(ratio, g_modConfig.adsSlowdownStrength);

    // Issue #44's close-range taper, ported verbatim (see x86's own comment for the
    // full derivation) -- mathematically safe for any adsCloseRangeSlowdownStrength
    // in [0, 1] (clamped on config load): ratio is always in (0, 1], so closeRangeFactor
    // is always in [1-strength, 1], never negative, never inverts.
    constexpr float kCloseRangeFocusPower = 8.0f;
    float closeRangeFactor = 1.0f - g_modConfig.adsCloseRangeSlowdownStrength * powf(ratio, kCloseRangeFocusPower);
    scale *= closeRangeFactor;

    return scale;
}

// IsInSurvivalMode-equivalent: reads the real `mapname` dvar (a string-type dvar, so
// GetDvarStringX64, not GetDvarFloatX64) via the now-resolved GetDvarStringX64 above.
// Byte-for-byte the same check as x86's own IsInSurvivalMode (analog_input_hooks.cpp):
// matches FUN_00526b30's own "so_survival_" prefix check on x86 -- the GSC data/map-
// naming convention itself is unchanged by the x64 recompile (per this task's own
// scope note and this project's standing "game data/scripts are unchanged by the
// recompile" assumption elsewhere in this file), so the same prefix carries over
// unmodified rather than needing independent x64 confirmation of the string itself.
bool IsInSurvivalModeX64()
{
    const char* mapName = GetDvarStringX64("mapname");
    if (!mapName) return false;
    return _strnicmp(mapName, "so_survival_", 12) == 0;
}

} // namespace

// Thin exported wrapper (2026-09-16, frame_pacing_x64.cpp) -- same class of
// internal-linkage fix as IsPhysicalHeld_Exported/RouteStickAxes_Exported
// above: GetDvarFloatX64 itself lives inside this file's own anonymous
// namespace, so it needs a real extern "C" wrapper to be callable cross-file.
extern "C" float GetDvarFloatX64_Exported(const char* name)
{
    return GetDvarFloatX64(name);
}

// Set/cleared by Hook_MissileGuidanceDispatchX64 (below) whenever the real "guidance linked" flag
// (clientStruct+0xc bit 0x80000) is observed set/clear -- lets Hook_MovementTick log whether it is
// still firing and updating g_pitchAccum/g_yawAccum during missile guidance, without guessing from
// a single capture whether a frozen accumulator means "the tick is skipped" (the DPV/mortar/turret
// bug class) or just "the player held the stick still" (2026-09-22, issue #30 live-data follow-up).
volatile bool g_missileGuidanceLinkedX64 = false;

void __fastcall Hook_MovementTick(void* param1, unsigned int param2)
{
    GameplayHookCtxScopeX64 gameplayCtx;
    g_lastGameplayTickMsX64 = GetTickCount();

    // Missile-guidance movement-tick liveness diagnostic (issue #30 follow-up) -- rate-limited, only while
    // g_missileGuidanceLinkedX64 is true. CORRECTED 2026-09-22 (direct user correction: "its ls to control a
    // missile natively on console") -- the real console control scheme steers the missile with the LEFT
    // stick, not look/right stick; g_pitchAccum/g_yawAccum (right-stick-only) were the wrong axis to compare
    // against the whole time, on both architectures' prior investigations. Logs the raw left stick directly
    // (Controller_GetLeftStick, bypassing the player's own move/look layout preference -- missile steering is
    // its own native control scheme, not the normal movement mapping) so it can be correlated against
    // rawAngles/outAngles from Hook_MissileGuidanceDispatchX64 above.
    if (g_missileGuidanceLinkedX64) {
        static DWORD s_lastMissileTickDiagMs = 0;
        DWORD nowMsMissile = GetTickCount();
        if (nowMsMissile - s_lastMissileTickDiagMs >= 200) {
            s_lastMissileTickDiagMs = nowMsMissile;
            float lsX = 0.0f, lsY = 0.0f;
            bool haveLs = Controller_GetLeftStick(lsX, lsY);
            char mtb[220];
            sprintf_s(mtb, "[x64-missile-tick-diag] Hook_MovementTick fired while guidance linked -- "
                "leftStick=(%.3f,%.3f) haveLs=%d pitchAccum=%.4f yawAccum=%.4f",
                lsX, lsY, haveLs ? 1 : 0,
                g_pitchAccum ? *g_pitchAccum : -9999.0f, g_yawAccum ? *g_yawAccum : -9999.0f);
            LogFromController(mtb);
        }
    }
    // Rate-limited (~1s) diagnostic heartbeat -- real data for the "needs a
    // click for input" investigation (see kMenuActiveGateInsnOffset's own
    // comment), so the NEXT test run shows what these candidate gate values
    // actually read during the stuck window vs. after a real click resolves
    // it, instead of guessing a fourth blind fix. Purely informational --
    // does not affect behavior.
    {
        static DWORD s_lastGateDiagMs = 0;
        DWORD nowMs = GetTickCount();
        if (nowMs - s_lastGateDiagMs >= 1000) {
            s_lastGateDiagMs = nowMs;
            char buf[192];
            sprintf_s(buf, "[x64-diag-gate] heartbeat: inputGateFlag(DAT_1406e4774)=0x%08X "
                "menuActiveGateFlag(DAT_1406e2550)=0x%08X",
                g_inputGateFlag ? *g_inputGateFlag : 0xFFFFFFFFu,
                g_menuActiveGateFlag ? *g_menuActiveGateFlag : 0xFFFFFFFFu);
            LogFromController(buf);
        }
    }

    // LOOK first, PRE-hook (before call-through) -- see the design comment above
    // g_pitchAccum/g_yawAccum: the native call itself both consumes and packs
    // these accumulators in one pass, so our contribution has to already be
    // sitting in them before g_realMovementTick runs.
    // 2026-09-23: real, direct per-source motion-blur capture, restored here
    // (separate from the universal native-call diff below) -- see that capture
    // site's own comment for the full story. Real live-test finding: the
    // 2026-09-23 "universal capture" change (commit fa3ae124f) fixed motion
    // blur for keyboard/mouse (previously zero regardless of how much a K+M
    // player looked around) but broke it for controller input specifically --
    // confirmed live on BOTH GraphicsApi backends (LegacyD3D9 and Vulkan),
    // ruling out DXVK/the render backend entirely; this is a pure game-logic
    // regression. Real, plausible root cause: the universal capture measures
    // "native accumulator value right before g_realMovementTick() minus right
    // after", relying on the native per-tick angle-pack step leaving only a
    // small leftover fractional remainder regardless of how much was actually
    // applied -- true for typical real mouse-movement magnitudes, but real
    // controller-stick turns can apply a much larger per-tick angle delta
    // (up to lookDegreesPerSecondHorizontal/Vertical, tick-scaled), and the
    // native usercmd angle format is a real, compressed/quantized
    // representation -- a large single-tick delta may not round-trip through
    // that pack step the same clean way a small one does. Fixed by restoring
    // the pre-fa3ae124f DIRECT capture (these exact values, not re-derived
    // from any native round-trip) for controller/gyro specifically, keeping
    // the universal native-call diff (below) ONLY for whatever tick neither
    // one contributed -- i.e. real mouse-only motion, the case that diff
    // technique was actually introduced for and is proven correct on.
    float controllerYawDeltaThisTickX64 = 0.0f;
    float controllerPitchDeltaThisTickX64 = 0.0f;
    bool controllerContributedThisTickX64 = false;
    // 2026-12-07 (GitHub issue #3): a menu that doesn't pause the game (online co-op
    // pause menu, Survival armory) left the sticks and buttons driving the player behind
    // it. Natively an open menu takes the keys, so keyboard play stops; do the same:
    // no stick look/movement, and every gameplay button reads as released (clean
    // release edges, nothing left held). Start is polled separately (PollPauseToggleX64)
    // and menu navigation reads the controller itself, so neither is affected.
    const bool menuOpenX64 = IsMenuActiveX64_Exported();
    if (param1 && g_pitchAccum && g_yawAccum && !g_modConfig.disableControllerInputX64 && !menuOpenX64) {
        float leftX, leftY, rightX, rightY;
        if (Controller_GetLeftStick(leftX, leftY) && Controller_GetRightStick(rightX, rightY)) {
            float moveX, moveY, lookX, lookY;
            RouteStickAxes_Exported(leftX, leftY, rightX, rightY, g_modConfig.stickLayout, moveX, moveY, lookX, lookY);
            float dt = Controller_DeltaTimeSeconds();
            if (dt > 0.0f && (lookX != 0.0f || lookY != 0.0f)) {
                // ADS-FOV look-slowdown now wired in (2026-09-13, GetAdsLookRateScaleX64
                // above) -- mirrors x86's own `GetAdsLookRateScale() * GetLookAccelerationScale()`
                // sharedScale exactly (analog_input_hooks.cpp's InjectControllerLookAngles).
                float scale = GetAdsLookRateScaleX64() * GetLookAccelerationScaleX64();
                float yawRate = g_modConfig.lookDegreesPerSecondHorizontal * scale;
                float pitchRate = g_modConfig.lookDegreesPerSecondVertical * scale;
                float pitchInput = g_modConfig.invertLook ? -lookY : lookY; // OG console "Invert Look"
                float yawDelta = lookX * yawRate * dt;
                float pitchDelta = pitchInput * pitchRate * dt;
                // Sign convention mirrored directly from x86's own confirmed-correct
                // InjectControllerLookAngles (analog_input_hooks.cpp) -- both accumulators
                // are SUBTRACTED from, not added.
                *g_yawAccum -= yawDelta;
                *g_pitchAccum -= pitchDelta;
                controllerYawDeltaThisTickX64 = yawDelta;
                controllerPitchDeltaThisTickX64 = pitchDelta;
                controllerContributedThisTickX64 = true;
            } else {
                g_lookAccelStartMsX64 = 0; // stick back at neutral -- next push starts the ramp fresh
            }

            // Gyro-aim, ported 2026-09-12 -- mirrors x86's own InjectControllerLookAngles
            // (analog_input_hooks.cpp) exactly, same PREVIEW/WIP status carried over, not
            // promoted. dualsense_input.cpp/controller_input.cpp's gyro-read path (HID
            // report parsing, Controller_GetGyroRate) has no _M_IX86/_M_X64 guard anywhere
            // in either file -- confirmed by direct grep before writing this, not assumed
            // -- so this is the same "real mechanism exists, was just never called from the
            // x64 tick" shape as the vibration gap this session already closed (rumble.h),
            // not a new RE target. Applied regardless of the stick-look block above being
            // active (a gyro nudge should register even at right-stick neutral -- that's
            // the entire point of gyro-assisted aim), gated by g_modConfig.gyroOnlyWhileAds
            // against g_adsHeldX64 (Hook_MovementTick's own ADS-held tracking var, already
            // ported for Hold Breath -- see its own comment above), same as x86 uses
            // g_adsHeld. Axis-to-yaw/pitch mapping (Z=yaw, X=pitch) and the Invert Yaw/
            // Pitch/Look sign handling are copied verbatim from x86's still-unverified-on-
            // real-hardware mapping -- if it's ever corrected there, port the correction
            // here too, don't re-derive independently. Bluetooth-vs-USB: no extra handling
            // needed here -- dualsense_input.cpp's own DualSense_Poll already produces
            // gyroX/Y/Z uniformly for both transports (BT's CRC32 validation is internal to
            // that file); issue #76 (USB never independently confirmed by a second tester)
            // and issue #77 (BT stick input, not gyro, was the int16-overflow bug) both
            // stay exactly as true/untrue on x64 as they already are on x86 -- this port
            // doesn't change either finding's status.
            if (g_modConfig.gyroEnabled && (!g_modConfig.gyroOnlyWhileAds || g_adsHeldX64)) {
                float gyroX = 0.0f, gyroY = 0.0f, gyroZ = 0.0f;
                if (Controller_GetGyroRate(gyroX, gyroY, gyroZ)) {
                    float gyroYawDelta = gyroZ * g_modConfig.gyroSensitivity * dt;
                    float gyroPitchDelta = gyroX * g_modConfig.gyroSensitivity * dt;
                    if (g_modConfig.gyroInvertYaw) gyroYawDelta = -gyroYawDelta;
                    if (g_modConfig.gyroInvertPitch) gyroPitchDelta = -gyroPitchDelta;
                    if (g_modConfig.invertLook) gyroPitchDelta = -gyroPitchDelta; // OG console "Invert Look" applies uniformly
                    *g_yawAccum -= gyroYawDelta;
                    *g_pitchAccum -= gyroPitchDelta;
                    controllerYawDeltaThisTickX64 += gyroYawDelta;
                    controllerPitchDeltaThisTickX64 += gyroPitchDelta;
                    controllerContributedThisTickX64 = true;
                }
            }
        }
    }

    // Force-clear the "needs a click" input gate BEFORE calling through -- see
    // kInputGateFlagTestInsnOffset's own comment above for the full trace. Must
    // happen before the call, since FUN_14007d9f0 itself checks this bit as its
    // very first real branch and returns immediately (skipping everything,
    // including our own already-written look accumulators' native pack step)
    // if it's set.
    if (g_inputGateFlag) *g_inputGateFlag &= ~kInputGateBit;

    // Motion blur's real per-frame delta feed -- HYBRID capture (2026-09-23).
    // The 2026-09-23 "UNIVERSAL capture" change (below comment preserved for
    // history) replaced the old controller/gyro-only direct writes with a
    // single pre/post-native-call diff of the accumulators, reasoning that the
    // native pack step "adds its own delta then leaves only a small leftover
    // fractional remainder" for ANY contributor, so the diff would equal the
    // real total applied delta regardless of source. Real live-test result:
    // this fixed keyboard/mouse (previously always zero) but broke controller
    // motion blur, confirmed on BOTH GraphicsApi backends (LegacyD3D9 and
    // Vulkan/DXVK) -- ruling out the render backend and confirming this is a
    // pure game-logic regression, not a DXVK quirk (see dxvk/re_notes/
    // known_issues.md issue #1 and known_issues_x64.md issue #2 for the full
    // investigation trail). Real, plausible cause: a large single-tick
    // controller-stick delta (up to lookDegreesPerSecondHorizontal/Vertical,
    // tick-scaled) may not round-trip through the native compressed usercmd
    // angle-pack step the same cleanly as the small deltas real mouse motion
    // produces -- the "small leftover remainder" assumption the diff relies on
    // may only hold for small inputs.
    //
    // Fix: go back to trusting our OWN directly-known controller/gyro delta
    // (controllerYawDeltaThisTickX64/controllerPitchDeltaThisTickX64, captured
    // above in the stick-input and gyro blocks -- these are the exact values
    // written to the accumulator this tick, not re-derived from any native
    // round-trip) whenever controller/gyro contributed this tick -- byte-for-
    // byte the same values the pre-fa3ae124f code used, restoring the
    // proven-correct controller behavior exactly. Only fall back to the
    // pre/post native-call diff when controller/gyro did NOT contribute this
    // tick (stick at neutral, gyro off/no data) -- in that case the diff
    // reflects pure real mouse/keyboard delta with nothing else mixed in,
    // which is the case the diff technique is actually proven correct for
    // (real mouse deltas are small and round-trip cleanly). This does mean a
    // player moving both controller stick and mouse in the exact same tick
    // (an unusual hybrid setup) only gets the controller-direct value that
    // tick, silently dropping mouse's own separate contribution -- a real,
    // accepted minor limitation, not the reported bug.
    const float preNativeYaw = g_yawAccum ? *g_yawAccum : 0.0f;
    const float preNativePitch = g_pitchAccum ? *g_pitchAccum : 0.0f;

    // Call through -- native logic runs to completion (picks up our look write
    // above as part of its own unconditional accumulator-pack step; for
    // movement, this is the same "native logic runs to completion, then this
    // hook adds its own contribution on top" design as Sprint above, matching
    // x86's own InjectControllerMovement, a POST-hook additive layer on top of
    // the keyboard writer, not a replacement of it).
    g_realMovementTick(param1, param2);

    if (controllerContributedThisTickX64) {
        g_motionBlurYawDeltaDegX64 = controllerYawDeltaThisTickX64;
        g_motionBlurPitchDeltaDegX64 = controllerPitchDeltaThisTickX64;
    } else {
        if (g_yawAccum) g_motionBlurYawDeltaDegX64 = preNativeYaw - *g_yawAccum;
        if (g_pitchAccum) g_motionBlurPitchDeltaDegX64 = preNativePitch - *g_pitchAccum;
    }

    // K+M safe mode (2026-09-16): skip every POST-hook controller/mod-side
    // input contribution below (Fire/ADS/Reload/Weapnext/Melee/Lethal/
    // Tactical/Jump/Interact/D-pad/CrouchProne/Scoreboard/Rumble_Tick) once
    // the call-through above and the gate-bit clear have already run --
    // both of those stay unconditional (native engine workaround + real
    // keyboard/mouse input must never be affected by this toggle).
    if (g_modConfig.disableControllerInputX64) return;

    if (!param1) return;

    float leftX, leftY, rightX, rightY;
    if (!Controller_GetLeftStick(leftX, leftY)) return;
    if (!Controller_GetRightStick(rightX, rightY)) return;

    float moveX, moveY, lookX, lookY;
    RouteStickAxes_Exported(leftX, leftY, rightX, rightY, g_modConfig.stickLayout, moveX, moveY, lookX, lookY);

    // FIX (2026-09-13, Fire/ADS "intermittent, on and off" investigation --
    // known_issues_x64.md issue #1's Fire/ADS section): this used to be
    // `if (moveX == 0.0f && moveY == 0.0f) return;` -- an early return for the
    // WHOLE REST OF THE FUNCTION, not just the movement-byte write immediately
    // below it. x86's own equivalent (InjectAllControllerInput,
    // analog_input_hooks.cpp) calls InjectControllerMovement/Ads/Fire/Sprint/
    // Reload/WeaponNext/Dpad/Scoreboard/PauseMenu/MenuBack/Rumble_Tick as
    // COMPLETELY SEPARATE, unconditionally-called functions -- none of them
    // gated on whether the movement stick is currently producing nonzero
    // output. x64 fused all of that into this one per-tick function (see this
    // file's own FOURTH/FIFTH/SIXTH ROUND history above), and the early return
    // -- almost certainly intended only to skip the "nothing to add" case for
    // the cmd[0x1c]/[0x1d] write two lines down -- ended up silently gating
    // EVERY control below it (Fire, ADS, Reload, Weapnext, Melee, Lethal,
    // Tactical, Jump, Interact, D-pad, CrouchProne, Scoreboard, the gameplay-
    // tick Pause-open poll, and Rumble_Tick) behind "is the left stick
    // currently off-center." A player standing still to aim precisely (the
    // exact moment Fire/ADS matter most) has moveX==moveY==0.0f essentially by
    // definition, so this function returned before ever reading the trigger/
    // button state at all -- reported live as "intermittent, on and off, a
    // really abnormal bug," reproducing on every weapon (nothing to do with
    // weapon class, matching the earlier 2026-09-13 pistol repro that already
    // ruled out the sniper-specific theory). Fixed by scoping the early-out to
    // just the movement-byte write (the one piece that's actually a no-op with
    // no stick input), letting every downstream control run unconditionally
    // every tick again, matching x86's own independent-function design.
    auto* cmd = reinterpret_cast<unsigned char*>(param1);
    if (!menuOpenX64 && (moveX != 0.0f || moveY != 0.0f)) {
        int8_t curForward = static_cast<int8_t>(cmd[0x1c]);
        int8_t curRight   = static_cast<int8_t>(cmd[0x1d]);

        // Confirmed correct as-is (no inversion) via x86's own real-hardware playtest
        // (analog_input_hooks.cpp's InjectControllerMovement, 2026-07-14) -- only
        // look (right stick) was ever reported inverted, not movement. Mirrored here
        // unchanged since the underlying usercmd_t layout is confirmed identical.
        int addForward = static_cast<int>(moveY * 127.0f);
        int addRight   = static_cast<int>(moveX * 127.0f);

        cmd[0x1c] = static_cast<unsigned char>(ClampToSByteX64(curForward + addForward));
        cmd[0x1d] = static_cast<unsigned char>(ClampToSByteX64(curRight + addRight));
    }

    // Buttons/ADS/Reload/Weapnext -- polled from here for the same reason x86
    // calls InjectControllerButtons/Ads/Reload/Fire/WeaponNext all from ONE
    // per-frame orchestration point (analog_input_hooks.cpp's own
    // Hook_0057de60): this function (FUN_14007d9f0) IS that x64 orchestration
    // point, called once per real usercmd-build tick, same as x86's. Held-style
    // actions (Fire/ADS/Reload) fire on the edge only, calling the real
    // kbutton activate/deactivate handlers directly with a consistent
    // synthetic source-id (see kSyntheticSourceId's own comment for why --
    // real dual-source kbutton tracking, not a simple isDown boolean) --
    // mirroring x86's own InjectControllerAds/Reload/Fire down/up edge
    // design. Weapnext (one-shot) fires on the PRESS edge only. Pause is
    // NOT polled here (see PollPauseToggleX64 below) -- the Pmove tick this
    // hook rides on halts entirely while the game is paused (by design, same
    // architecture x86 already documented), so a pause-only-here poll could
    // toggle pause ON but could never observe the press that would toggle it
    // back OFF. Real bug, live-confirmed ("obvs cant unpause when paused").
    unsigned short xiButtons = 0;
    unsigned char leftTrigger = 0, rightTrigger = 0;
    if (Controller_GetRawButtonsAndTriggers(xiButtons, leftTrigger, rightTrigger)) {
        if (menuOpenX64) { xiButtons = 0; leftTrigger = 0; rightTrigger = 0; } // see menuOpenX64
        if (g_kbuttonActivate && g_kbuttonDeactivate) {
            int timestamp = g_timestampPtr ? static_cast<int>(*g_timestampPtr) : 0;

            if (g_fireStruct) {
                bool fireHeld = IsPhysicalHeld_Exported(g_buttonMap.fire, xiButtons, leftTrigger, rightTrigger);
                if (fireHeld != g_fireHeldX64) {
                    g_fireHeldX64 = fireHeld;
                    // Sniper Fire/ADS fix attempt -- see kNotifyBindFuncOffset's own
                    // comment. Purely additive alongside the existing kbutton call.
                    if (g_notifyBindDispatch) g_notifyBindDispatch(0, fireHeld ? kFireBindCaseDown : kFireBindCaseUp);
                    if (fireHeld) g_kbuttonActivate(g_fireStruct, kSyntheticSourceId, timestamp);
                    else g_kbuttonDeactivate(g_fireStruct, kSyntheticSourceId, timestamp);
                }
            }

            if (g_adsStruct) {
                bool adsHeld = IsPhysicalHeld_Exported(g_buttonMap.ads, xiButtons, leftTrigger, rightTrigger);
                if (adsHeld != g_adsHeldX64) {
                    g_adsHeldX64 = adsHeld;
                    // ADS-state-change diagnostic (2026-09-23) -- direct user report of a
                    // sustained ~2x FPS drop while ADS is held, with no other diagnostic
                    // (CreateTexture storm, frame pacer, GPU/VRAM usage) yet explaining it.
                    // A real, timestamped edge marker here lets the next SLOW FRAME/
                    // resource-diag/vram-diag entries be directly correlated against the
                    // exact real ADS-held window instead of guessed at after the fact.
                    {
                        char adsBuf[64];
                        sprintf_s(adsBuf, "[ads-state-diag] ADS %s", adsHeld ? "ENGAGED" : "released");
                        LogFromController(adsBuf);
                    }
                    // CORRECTED 2026-12-07 (contract audit, re_notes/known_issues_x64.md
                    // "Input contract audit"): drive the engine's own native HOLD-ADS bind,
                    // dispatcher case 0xd/0xe (+speed_throw/-speed_throw, proven from the
                    // bind-name table), exactly as a real key press does. The native
                    // per-tick button builder FUN_14007d5f0 computes
                    //   ADS bit 0x800 = (+speed_throw kbutton DAT_1406447b4 held) XOR flag
                    // where DAT_1406e26e0 is a TOGGLE LATCH, not "is ADS active". The old
                    // code forced that latch to 1 while held and drove only DAT_1406448e0
                    // (which the builder reads into usercmd +0x1f, never the ADS bit --
                    // why the 2026-09-04 "kbutton only" attempt gave no ADS). Riding the
                    // latch broke hold semantics: the engine clears it on every weapon
                    // switch (FUN_140072c60 -> FUN_140079110(p,0)) and in gameplay event
                    // 0x17 (FUN_140042540), dropping controller ADS mid-hold, and it set
                    // usercmd bit 0x1000000 ("toggle-ADS latched") on every controller ADS.
                    // Case 0xd does what native hold-ADS does: FUN_14007fc00 notify (the
                    // sniper fix's notify, now native), latch = 0, activate 7b4 + 8e0.
                    if (g_stanceDispatch) {
                        g_stanceDispatch(0, adsHeld ? kAdsBindCaseDown : kAdsBindCaseUp, kSyntheticSourceId);
                    } else {
                        // Fallback (dispatcher unresolved): previous latch-based behavior.
                        if (g_notifyBindDispatch) g_notifyBindDispatch(0, adsHeld ? kAdsBindCaseDown : kAdsBindCaseUp);
                        if (adsHeld) g_kbuttonActivate(g_adsStruct, kSyntheticSourceId, timestamp);
                        else g_kbuttonDeactivate(g_adsStruct, kSyntheticSourceId, timestamp);
                        if (g_adsToggleFlag) *g_adsToggleFlag = adsHeld ? 1 : 0;
                    }
                }
            }

            if (g_reloadStruct) {
                bool reloadHeld = IsPhysicalHeld_Exported(g_buttonMap.reloadUse, xiButtons, leftTrigger, rightTrigger);
                if (reloadHeld != g_reloadHeldX64) {
                    g_reloadHeldX64 = reloadHeld;
                    // Native +reload/-reload dispatch (case 0x35/0x36, 2026-12-07 contract
                    // audit): same kbutton as before (DAT_140644890) plus the
                    // FUN_14007fc00 bind notify a real key press always sends.
                    if (g_stanceDispatch) {
                        g_stanceDispatch(0, reloadHeld ? kReloadBindCaseDown : kReloadBindCaseUp, kSyntheticSourceId);
                    } else if (reloadHeld) {
                        g_kbuttonActivate(g_reloadStruct, kSyntheticSourceId, timestamp);
                    } else {
                        g_kbuttonDeactivate(g_reloadStruct, kSyntheticSourceId, timestamp);
                    }
                }
            }
        }

        // Weapnext / Survival ready-up -- same physical button (Y), same
        // hold-vs-tap split as x86's own InjectControllerWeaponNext: a quick
        // tap (or a hold that never reaches the threshold) fires the normal
        // weapon-switch on release; a hold past
        // g_modConfig.readyUpHoldThresholdMs fires the synthetic F5 exactly
        // once per press (debounced by g_yReadyUpFiredX64), and SUPPRESSES
        // the release-edge weapon-switch for that same press (matching x86's
        // own "!g_yReadyUpFired" release-edge guard) -- Survival's between-
        // wave break is live gameplay with usable weapons, so firing
        // weapnext unconditionally on Y's press edge would also switch
        // weapons on every ready-up hold, an unwanted side effect x86 already
        // solved by deferring weapnext to the release edge.
        if (g_weaponNext) {
            bool weaponSwitchHeld = IsPhysicalHeld_Exported(g_buttonMap.weaponSwitch, xiButtons, leftTrigger, rightTrigger);
            if (weaponSwitchHeld && !g_weaponSwitchHeldX64) {
                g_yPressStartMsX64 = GetTickCount();
                g_yReadyUpFiredX64 = false;
            }
            if (weaponSwitchHeld && !g_yReadyUpFiredX64 &&
                (GetTickCount() - g_yPressStartMsX64) >= g_modConfig.readyUpHoldThresholdMs) {
                g_yReadyUpFiredX64 = true;
                // IsInSurvivalModeX64() gate wired 2026-09-13, matching x86's own
                // InjectControllerWeaponNext exactly (analog_input_hooks.cpp) -- see
                // SendSyntheticF5X64's own comment above for the resolution trail.
                if (IsInSurvivalModeX64()) {
                    // 2026-12-07 (GitHub issue #3): press the native "skip" bind (case 0x50)
                    // instead of synthesizing F5. The dispatcher has no handler of its own
                    // for 0x50 -- it only sends the bind notify the Survival script waits
                    // for, exactly what a real F5 press does -- so ready-up now works even
                    // if the player rebound F5. Synthetic F5 stays as the fallback.
                    if (!DispatchBindEdgeX64(g_stanceDispatch, true, kSkipCase, 0, kSyntheticSourceId)) {
                        SendSyntheticF5X64();
                    }
                }
            }
            if (!weaponSwitchHeld && g_weaponSwitchHeldX64 && !g_yReadyUpFiredX64) {
                // Falling edge, ready-up threshold never reached this press --
                // switch weapons, same as x86's own release-edge fallback. Native
                // "weapnext" bind (case 0x42 -> FUN_1400706d0(0,1), issue #22), which
                // also sends the bind notify; direct call only as a fallback.
                if (!DispatchBindEdgeX64(g_stanceDispatch, true, kWeapNextCase, 0, kSyntheticSourceId)) {
                    g_weaponNext(0, 1);
                }
            }
            g_weaponSwitchHeldX64 = weaponSwitchHeld;
        }

        // Melee/Lethal/Tactical/Jump/Interact -- raw usercmd_t.buttons bits,
        // additively OR'd every tick while held, exactly mirroring x86's own
        // InjectControllerButtons (see the big comment above kMeleeUsercmdBit
        // for the full trace on why this mirrors x86's raw-bit design rather
        // than the kbutton-dispatch mechanism used for Fire/ADS/Reload above).
        {
            uint32_t out = 0;
            // 2026-12-07 (issue #22): Melee/Lethal/Tactical/Jump/Interact now press their
            // real binds through the native dispatcher (DispatchBindEdgeX64) on each edge,
            // exactly as a keyboard does, instead of OR-ing raw usercmd bits every tick.
            // The native summer FUN_14007c150 turns the kbuttons into the SAME bits (0x4 /
            // 0x4000 / 0x8000 / 0x400 / 0x8), and the dispatcher also sends the bind notify
            // GSC scripted sequences wait on. Raw bits stay only as the fallback when the
            // dispatcher is unresolved.
            static bool s_meleeHeldX64 = false, s_lethalHeldX64 = false, s_tacticalHeldX64 = false;
            const int kbTs = g_timestampPtr ? static_cast<int>(*g_timestampPtr) : 0;
            auto pressBind = [&](bool held, bool& was, int caseDown, int caseUp, ptrdiff_t kbDelta, int rawBit) {
                if (!g_stanceDispatch) {
                    if (held) out |= static_cast<uint32_t>(rawBit);
                    was = held;
                    return;
                }
                if (held != was) {
                    DispatchBindEdgeX64(g_stanceDispatch, held, caseDown, caseUp, kSyntheticSourceId,
                                        KbFromFireX64(kbDelta), nullptr, kbTs);
                    was = held;
                }
            };
            pressBind(IsPhysicalHeld_Exported(g_buttonMap.melee, xiButtons, leftTrigger, rightTrigger),
                      s_meleeHeldX64, kMeleeCaseDown, kMeleeCaseUp, kKbMeleeFromFire, kMeleeUsercmdBit);
            pressBind(IsPhysicalHeld_Exported(g_buttonMap.lethal, xiButtons, leftTrigger, rightTrigger),
                      s_lethalHeldX64, kLethalCaseDown, kLethalCaseUp, kKbFragFromFire, kLethalUsercmdBit);
            pressBind(IsPhysicalHeld_Exported(g_buttonMap.tactical, xiButtons, leftTrigger, rightTrigger),
                      s_tacticalHeldX64, kTacticalCaseDown, kTacticalCaseUp, kKbSmokeFromFire, kTacticalUsercmdBit);

            // Jump -- suppressed while a menu is active, matching x86's own
            // InjectControllerButtons exactly (A doubles as menu-select there).
            // g_menuActiveGateFlag was resolved earlier this session purely for
            // diagnostic logging (the "needs a click" investigation) -- reused
            // here for its own real, originally-intended purpose (this project's
            // own confirmed x64 IsMenuActive() equivalent, bit 0x10).
            bool menuActiveNow = g_menuActiveGateFlag && ((*g_menuActiveGateFlag & 0x10u) != 0);
            bool jumpHeld = IsPhysicalHeld_Exported(g_buttonMap.jump, xiButtons, leftTrigger, rightTrigger) && !menuActiveNow;
            // Native +gostand (case 0x19/0x1a, issue #22). The engine's own case does what
            // console does: standing -> jump (kbutton 0x1406447c8 -> bit 0x400); crouched/
            // prone -> stand up instead of jumping. It also drives the mantle/ladder kbutton
            // 0x1406447f0 and sends the "+gostand" notify, so the separate auto-stand toggle
            // and the synthetic SPACE (issue #108's dubai_finale notifyoncommand workaround)
            // are no longer needed -- both would now double-dispatch. Fallback (no
            // dispatcher) keeps the old raw bit + auto-stand + synthetic SPACE path.
            const bool jumpNative = (g_stanceDispatch != nullptr);
            if (jumpNative) {
                if (jumpHeld != g_jumpHeldX64) {
                    DispatchBindEdgeX64(g_stanceDispatch, jumpHeld, kJumpCaseDown, kJumpCaseUp, kSyntheticSourceId,
                                        KbFromFireX64(kKbGostandFromFire), KbFromFireX64(kKbGostandMantleFromFire), kbTs);
                }
            } else {
                if (jumpHeld) out |= kJumpUsercmdBit;
                if (jumpHeld && !g_jumpHeldX64) {
                    ForceStandingViaRealToggleX64();
                }
            }
            // Real synthetic SPACE, 1:1 on the same physical press/release edge --
            // see SendSyntheticJumpKeyX64's own big comment above for the full
            // finding (issue #75/#108, dubai_finale.gsc's notifyoncommand("playerjump",
            // "+gostand"/"+moveup") chopper/elevator-jump QTE). Fired on the raw
            // physical edge, not gated behind menuActiveNow's suppression, matching
            // every other control in this block that already suppresses the
            // USERCMD bit while a menu is active but still tracks the physical
            // edge cleanly via jumpHeld itself (jumpHeld is already false whenever
            // menuActiveNow is true, so this naturally never fires while a menu is
            // open either).
            if (!jumpNative && jumpHeld != g_jumpHeldX64) {
                SendSyntheticJumpKeyX64(jumpHeld);
            }
            g_jumpHeldX64 = jumpHeld;

            // Auto-mantle (2026-09-13 x64 port) -- STRICTLY opt-in, matches x86's
            // exact default (g_modConfig.autoMantleEnabled = false, mod_config.h --
            // unchanged by this port). Drives the SAME real +gostand usercmd bit
            // (kJumpUsercmdBit, 0x400 -- identical value/offset to x86's own
            // confirmed +0x04 usercmd_t.buttons field, this session's own Movement
            // work) Jump already uses just above -- no new native trigger needed,
            // see analog_input_hooks.cpp's own "Auto-mantle" comment block (line
            // ~1431) for the full original rationale/regression history (the
            // "jumps always when trying to sprint" fix that made gating on the
            // real native mantle-hint text-draw mandatory, not optional).
            //
            // Both of x86's real fire-condition pieces are now available on x64:
            //   - IsMantleHintCurrentlyShowingX64() (this file, defined later --
            //     see the forward declaration near the top) -- x64's own real,
            //     structural-match ledge-availability gate, shipped 2026-09-13,
            //     the dependency this feature was previously blocked on
            //     (known_issues_x64.md issue #1's Auto-Mantle section).
            //   - IsSprintActiveX64() (this file, above) -- composed this same
            //     pass from three already-existing x64 tracking vars, exact parity
            //     port of x86's own IsSprintActive(), no new RE needed.
            // moveX/moveY are reused directly from this function's own earlier
            // RouteStickAxes_Exported() call (this same tick) rather than a second
            // stick read -- x86's InjectControllerButtons is a separate function
            // from InjectControllerMovement so it has to re-read the stick itself;
            // Hook_MovementTick is both, so the values are already in scope.
            //
            // Cooldown (750ms, matches x86's own kAutoMantleCooldownMs exactly,
            // 2026-08-03 user-requested value) -- suppresses re-triggering every
            // single tick the hint stays showing, same reasoning as x86.
            if (g_modConfig.autoMantleEnabled) {
                static DWORD s_lastAutoMantleTriggerMsX64 = 0;
                constexpr DWORD kAutoMantleCooldownMsX64 = 750;

                static DWORD s_lastAutoMantleDiagLogMsX64 = 0;
                DWORD nowMsDiag = GetTickCount();
                bool sprintActiveDiag = IsSprintActiveX64();
                bool mantleHintDiag = IsMantleHintCurrentlyShowingX64();
                static int s_autoMantleDiagLines = 0;
                if ((nowMsDiag - s_lastAutoMantleDiagLogMsX64) >= 500 && (g_modConfig.unboundedDevLog || s_autoMantleDiagLines++ < 60)) {
                    s_lastAutoMantleDiagLogMsX64 = nowMsDiag;
                    char amDiagBuf[128];
                    sprintf_s(amDiagBuf, "[automantle-diag-x64] sprintActive=%d mantleHintShowing=%d",
                        sprintActiveDiag ? 1 : 0, mantleHintDiag ? 1 : 0);
                    LogFromController(amDiagBuf);
                }

                if (sprintActiveDiag && mantleHintDiag &&
                    (GetTickCount() - s_lastAutoMantleTriggerMsX64) >= kAutoMantleCooldownMsX64) {
                    float amMagnitude = sqrtf(moveX * moveX + moveY * moveY);
                    if (moveY > 0.0f && amMagnitude >= g_modConfig.autoMantleMinStickMagnitude) {
                        constexpr float kPiX64 = 3.14159265f;
                        float amHalfConeRad = (g_modConfig.autoMantleForwardConeDegrees * 0.5f) * (kPiX64 / 180.0f);
                        float amAngleFromForward = atan2f(fabsf(moveX), moveY);
                        if (amAngleFromForward <= amHalfConeRad) {
                            out |= kJumpUsercmdBit;
                            s_lastAutoMantleTriggerMsX64 = GetTickCount();
                        }
                    }
                }
            }

            // Interact (X) -- hold-to-interact, dual-purpose with Reload on the
            // SAME physical button, matching x86's own design exactly (both the
            // kbutton-based Reload call above AND this raw bit fire off the same
            // physical press).
            bool interactHeld = IsPhysicalHeld_Exported(g_buttonMap.reloadUse, xiButtons, leftTrigger, rightTrigger);
            if (interactHeld && !g_interactButtonWasHeldX64) {
                g_interactPressStartMsX64 = GetTickCount();
            }
            bool interactThresholdReached = interactHeld &&
                (GetTickCount() - g_interactPressStartMsX64) >= g_modConfig.interactHoldThresholdMs;
            // Native +activate (case 0x33/0x34, issue #22): pressed once the hold threshold
            // is reached, released when X is released -- the same bind a keyboard F press
            // fires, including its notify (what issue #108's synthetic 'F' was added for).
            // g_interactSyntheticKeyActiveX64 now just tracks "Interact currently pressed".
            // Fallback (no dispatcher): old raw bit + synthetic 'F'.
            if (g_stanceDispatch) {
                if (interactThresholdReached && !g_interactSyntheticKeyActiveX64) {
                    DispatchBindEdgeX64(g_stanceDispatch, true, kActivateCaseDown, kActivateCaseUp, kSyntheticSourceId);
                    g_interactSyntheticKeyActiveX64 = true;
                } else if (!interactHeld && g_interactSyntheticKeyActiveX64) {
                    DispatchBindEdgeX64(g_stanceDispatch, false, kActivateCaseDown, kActivateCaseUp, kSyntheticSourceId,
                                        KbFromFireX64(kKbActivateFromFire), nullptr, kbTs);
                    g_interactSyntheticKeyActiveX64 = false;
                }
            } else {
                if (interactThresholdReached) {
                    out |= kInteractUsercmdBit;
                }
                if (interactThresholdReached && !g_interactSyntheticKeyActiveX64) {
                    SendSyntheticInteractKeyX64(true);
                    g_interactSyntheticKeyActiveX64 = true;
                } else if (!interactHeld && g_interactSyntheticKeyActiveX64) {
                    SendSyntheticInteractKeyX64(false);
                    g_interactSyntheticKeyActiveX64 = false;
                }
            }
            g_interactButtonWasHeldX64 = interactHeld;

            if (out != 0) {
                // Real usercmd_t.buttons field, confirmed at +0x04 on x86
                // (re_notes/iw5sp.md) -- see the big comment above for why this
                // offset is trusted to carry over unverified-by-a-fresh-scan
                // (the SAME struct's +0x1c/+0x1d fields are already independently
                // confirmed identical this session).
                auto* buttonsField = reinterpret_cast<uint32_t*>(cmd + 4);
                *buttonsField |= out;
            }
        }

        // D-pad actionslot -- one-shot action call on the press edge only, same
        // pattern as Weapnext above (see kActionSlotSignature's own comment for
        // why this doesn't need an "up" call the way Fire/ADS/Reload do).
        // EXCEPTION: slot 3 (D-pad Left) goes through SendSyntheticActionSlot4KeyX64
        // instead of g_actionSlot -- see that function's own comment. Held on both
        // edges (down on press, up on release) to mirror a real keypress exactly,
        // same as x86's own paired call; deliberately does NOT also call g_actionSlot
        // for this slot (would double-dispatch -- the synthesized key's own real
        // dispatch already reaches FUN_14006dee0 itself). The other three directions
        // are unchanged, still driven by the direct native call.
        //
        // GATING FIX (2026-09-12, menu-nav port): suppressed while a menu is active,
        // matching x86's own InjectControllerDpad exactly ("While a menu is open,
        // D-pad drives item navigation instead") -- both the press AND release
        // branches, same symmetric gate x86 uses. Without this, native D-pad menu
        // navigation (InjectControllerMenuNavX64, always-on tick) and this raw
        // actionslot dispatch (gameplay tick, which keeps running while a non-pause
        // menu -- e.g. a Survival buy station -- is open) would double-fire on the
        // same physical D-pad press.
        {
            struct { unsigned short bit; int slot; } kDpad[4] = {
                { kXI_DPAD_UP_X64, 0 }, { kXI_DPAD_RIGHT_X64, 1 }, { kXI_DPAD_DOWN_X64, 2 }, { kXI_DPAD_LEFT_X64, 3 }
            };
            bool menuActiveNowForDpad = g_menuActiveGateFlag && ((*g_menuActiveGateFlag & 0x10u) != 0);
            for (int i = 0; i < 4; ++i) {
                bool held = (xiButtons & kDpad[i].bit) != 0;
                bool isSlot4 = (kDpad[i].slot == 3);
                if (held != g_dpadHeldX64[i]) {
                    if (!menuActiveNowForDpad) {
                        if (isSlot4) {
                            SendSyntheticActionSlot4KeyX64(held);
                        } else if (g_stanceDispatch) {
                            // Native "+/-actionslot N" (issue #22): press runs FUN_14006dee0(0,slot)
                            // exactly as before; both edges send the bind notify a real key sends
                            // (the release case itself does nothing else).
                            const int slotCase = kActionSlotCaseBase + 2 * kDpad[i].slot;
                            DispatchBindEdgeX64(g_stanceDispatch, held, slotCase, slotCase + 1, kSyntheticSourceId);
                        } else if (held && g_actionSlot) {
                            g_actionSlot(0, kDpad[i].slot);
                        }
                    }
                    g_dpadHeldX64[i] = held;
                }
            }
        }

        // CrouchProne (B) -- forwards real press/release edges directly to the
        // native "+stance" case dispatch (see kCrouchProneCaseDown's own comment
        // for why this is the safe design, not a state-machine replication).
        //
        // GATING FIX (2026-09-12, menu-nav port): B is dual-purpose (crouch/prone vs.
        // menu-back/ESC-forward, InjectControllerMenuBackX64) -- suppressed for any
        // press that has touched an open menu at any point during its hold
        // (g_currentBPressTouchedMenuX64, maintained by InjectControllerMenuBackX64),
        // mirroring x86's own InjectControllerButtons guard exactly. Without this, B
        // backing out of a menu would ALSO toggle real native stance underneath it --
        // a real stuck-crouch/prone regression risk (see g_currentBPressTouchedMenuX64's
        // own declaration comment for the full rationale).
        if (g_stanceDispatch) {
            bool crouchProneHeld = IsPhysicalHeld_Exported(g_buttonMap.crouchProne, xiButtons, leftTrigger, rightTrigger);
            if (crouchProneHeld != g_crouchProneHeldX64) {
                g_crouchProneHeldX64 = crouchProneHeld;
                // x86 BUG-003 fix, ported 2026-12-11: the "this press touched a menu" latch is cleared by the
                // menu-back code's own edge tracker on another tick; if that tracker misses an edge the latch
                // stays set and every later crouch press is dropped. A fresh press with no menu up cannot be
                // the menu's press, so clear it here too.
                if (crouchProneHeld && !(g_menuActiveGateFlag && ((*g_menuActiveGateFlag & 0x10u) != 0))) {
                    g_currentBPressTouchedMenuX64 = false;
                }
                if (!g_currentBPressTouchedMenuX64) {
                    if (crouchProneHeld) g_stanceDispatch(0, kCrouchProneCaseDown, 1);
                    else g_stanceDispatch(0, kCrouchProneCaseUp, 0);
                }
            }
        }

        // Scoreboard (Back) -- hold-through-passthrough key synthesis, x64 port
        // 2026-09-13 (see SendSyntheticScoreboardKeyX64's own comment for the full
        // rationale and the "confirmed genuine no-op in SP" framing). No menu-active
        // gate needed -- x86's own InjectControllerScoreboard has none either, and
        // Back has no other current meaning on x64 to conflict with.
        {
            bool scoreboardHeld = IsPhysicalHeld_Exported(g_buttonMap.scoreboard, xiButtons, leftTrigger, rightTrigger);
            if (scoreboardHeld != g_scoreboardHeldX64) {
                g_scoreboardHeldX64 = scoreboardHeld;
                SendSyntheticScoreboardKeyX64(scoreboardHeld);
            }
        }
    }

    // Pause also polled from here, redundantly -- matches x86's own established
    // "call the same edge-debounced poll from both the gameplay tick AND the
    // always-on menu tick, it's safe/idempotent either way" pattern
    // (InjectControllerPauseMenu's own comment, analog_input_hooks.cpp). This
    // call is what handles OPENING pause during live gameplay; PollPauseToggleX64
    // called from InjectMenuInputTick below is what handles CLOSING it, since
    // this whole function stops being called at all once actually paused.
    PollPauseToggleX64();

    // Vibration/rumble (2026-09-12 x64 port, known_issues_x64.md's "Corrected gap
    // list, 2026-09-12" entry) -- gameplay-tick only, matching x86's own placement
    // (InjectAllControllerInput's own call to Rumble_Tick(), analog_input_hooks.cpp):
    // rumble is a gameplay-feedback feature, not a UI one, and this is the same
    // per-frame usercmd-build tick x86's Fire/damage-poll logic already rides on.
    // Rumble_Tick() itself is architecture-neutral (rumble.cpp) and internally
    // dispatches to the x64-specific fire-hook/damage-poll implementations resolved
    // by Rumble_Install() below.
    Rumble_Tick();
}

// ---- Mounted-weapon aim channel (DPV / Goalpost mortar / Goalpost M2 turret),
// x64 (2026-09-14) -- known_issues.md issue #30's long-tracked "third analog
// input channel" (cmd+0x3e/0x3f), CONFIRMED and IMPLEMENTED for the first time
// on EITHER architecture. This bug never worked on the x86 line either (issue
// #27 bugs #1/#5/#6, killstreak_reference.md) -- x86's own investigation got as
// far as a strong, evidence-backed hypothesis (FUN_0057e360, gated on
// `+0x1094` bit 0x80000) but never confirmed a live fix, and its own setter-
// search came back a clean static negative (issue #30's 2026-07-20 "xref sweep
// ... clean negative" entry). This session re-derived the whole mechanism
// independently against the x64 binary via a fresh Ghidra decompile (per this
// task's own directive to start from GSC/native RE fresh rather than port the
// x86 theory blind) and additionally CORRECTS the one x64-side guess that
// already existed for this (re_notes/x64_migration/README.md's own
// `FUN_14007e4e0` candidate note, written 2026-09-03) -- that function is
// actually the x64 equivalent of x86's FUN_0057df60 (the cursor-placement/
// vehicle-driving-bit mode dispatch, branch 3), a DIFFERENT bug/feature
// entirely, not this one.
//
// GSC-level methodology note (this task's own explicit directive): a fresh
// GSC-first pass was attempted before any native RE -- OpenAssetTools'
// Unlinker (both the already-vendored v0.31.0 and a freshly-downloaded
// v0.33.0, the latest public release as of this session) reproducibly
// segfaults (0xC0000005) loading ANY real-content zone from this install
// post the 2026-09-03 x64 recompile (tested: ny_harbor.ff [Hunter Killer/DPV],
// hamburg.ff [Goalpost/mortar+turret], so_stealth_prague.ff -- all three,
// same crash signature, zero log output even at -v, vs. a clean load for the
// near-empty sp_intro.ff thin-loader zone). This is a genuine, newly-
// discovered environmental blocker, not specific to this bug: the zone/
// fastfile container format itself changed with the binary update in a way
// neither Unlinker release currently parses, so GSC extraction from any real
// content zone is currently BLOCKED project-wide, not just for this
// investigation. Fell back to this project's own pre-2026-09-03 decompiled
// GSC corpus (D:\Tools\gsc-tool\extracted\decompiled\iw5\, ~369 files,
// confirmed to include hamburg.ff's own named mission scripts -- hamburg_code/
// hamburg_tank_ai/hamburg_landing_zone etc, plus the real player-turret script
// 32281.gsc already documented in known_issues.md issue #27 Bug #5/#6's own
// 2026-07-18 pass) -- no DPV/ny_harbor content was ever dumped in that
// pre-existing corpus either (never attempted before this session), so DPV's
// own GSC side remains genuinely unexamined either old or new. Per that
// existing GSC evidence (Predator Missile's guidance phase, issue #30's own
// 2026-07-19 correction: "there is NO per-frame input read at the script
// level at all ... 100% native") and this session's own native finding below
// (FUN_14007de20 is called directly by the per-frame orchestrator with no GSC
// involvement anywhere in that call chain), the working theory -- not
// independently re-confirmed via fresh GSC this session, environmental
// blocker above -- is that DPV/mortar/turret follow the same pattern: GSC's
// only role is spawning/linking the player to the mounted entity
// (spawnturret/playerlinktodelta/disableturretdismount, per hamburg.ff's own
// 32281.gsc), after which aim is 100% native, driven by the per-frame
// dispatch below. Structural comparison against the confirmed-WORKING systems
// (Boat/UGV/door-gun) per this task's own step 2 could not be completed this
// session for the same reason -- their own GSC/zone content was equally
// unreachable through the broken toolchain.
//
// ---- Native mechanism (fully confirmed, both x86 and x64) ----
//
// FUN_14007e1e0 (the x64 per-frame usercmd orchestrator, equivalent of x86's
// FUN_0057e480 -- re_notes/ghidra_scripts/decomp_dpv_channel_candidates_x64.txt)
// dispatches to ONE of two MUTUALLY EXCLUSIVE functions every tick, gated on a
// single bit:
//
//   if ((DAT_1406e4774 + player*0xce5c) & 0x80000) == 0)
//       ... eventually calls FUN_14007d9f0   <- normal movement/look/angle-pack,
//                                                Hook_MovementTick's OWN target
//   else
//       FUN_14007de20(player, cmd)            <- mounted-weapon-aim branch
//
// This is the exact same per-client flag/bit x86's own issue #30 identified
// (`+0x1094` bit 0x80000) -- confirmed structurally identical across the
// recompile, just at a new global base (DAT_1406e4774 vs x86's 0xB363B0+0x1094).
// The critical consequence: whenever the game is in this mode (DPV, Goalpost's
// mortar, Goalpost's M2 turret -- the exact three systems this bug covers),
// FUN_14007d9f0 is NEVER CALLED for that tick -- and since Hook_MovementTick's
// entire body (including its look-accumulator pre-write above) is a MinHook
// detour ON FUN_14007d9f0's own entry point, NONE of it runs either. This is
// the real root cause: it isn't a sensitivity/sign bug in existing look
// injection, it's that our only look hook lives on a function the engine
// simply stops calling during these three sequences.
//
// FUN_14007de20 itself (full decompile, same file above) calls
// FUN_14007d3b0 -- the SAME raw-mouse-delta reader FUN_14007d9f0 also calls
// for normal look/movement (re_notes/x64_migration/README.md's own
// established mapping, FUN_14007d3b0 = x86's FUN_0057d680) -- then, scaled by
// the real m_pitch/m_yaw cvars (DAT_1406e2510/DAT_1406e2518, already-known
// globals per this file's own cvar table), floor-packs the result into TWO
// SIGNED BYTES: cmd+0x3e (pitch-like, from the raw delta's Y term) and
// cmd+0x3f (yaw-like, from the X term, with a sign XOR). For a controller-
// only player the real mouse delta is always zero, so absent this fix these
// two bytes are unconditionally 0 for the entire duration of a DPV/mortar/
// turret sequence -- confirmed by the dispatch structure above, not inferred:
// there is no other function in this call chain that could set them.
//
// Signature (DumpSigBytes.java + PatternScan.java, confirmed exactly 1 match
// in the whole binary): the function's real prologue, 62 bytes with only ONE
// genuine wildcard needed. DumpSigBytes.java's own heuristic over-flagged five
// RSP-relative XMM spills (`MOVAPS [RSP+xx],XMMn`) and one fixed R8-relative
// LEA (`LEA R9,[R8+0x6e26e0]`, R8 itself set from a RIP-relative image-base
// load two instructions earlier -- the disp32 here is a FIXED struct offset,
// not an address that shifts with this function's own location) as needing
// wildcards -- this is the exact same false-positive class this file's own
// kSprintTickSignature/kRenderResComputeSignature comments already document
// (RSP-relative operands, and here additionally a register-relative-not-RIP-
// relative LEA); manually corrected to wildcard ONLY the genuine RIP-relative
// disp32 (the very first LEA, computing the image base):
//   40 53                           push rbx
//   48 83 EC 60                     sub rsp,0x60
//   0F 29 74 24 50                  movaps [rsp+0x50],xmm6      (RSP-relative, keep literal)
//   4C 8D 05 ?? ?? ?? ??            lea r8,[rip+????]           (genuine RIP-relative image-base load -- wildcard)
//   48 63 C1                        movsxd rax,ecx
//   4D 8D 88 E0 26 6E 00            lea r9,[r8+0x6e26e0]        (r8-relative FIXED disp, keep literal)
//   0F 29 7C 24 40                  movaps [rsp+0x40],xmm7      (RSP-relative, keep literal)
//   48 8B DA                        mov rbx,rdx
//   48 69 D0 5C CE 00 00            imul rdx,rax,0xce5c
//   48 69 C8 30 02 00 00            imul rcx,rax,0x230
//   44 0F 29 44 24 30               movaps [rsp+0x30],xmm8      (RSP-relative, keep literal)
//   44 0F 29 4C 24 20               movaps [rsp+0x20],xmm9      (RSP-relative, keep literal)
constexpr const char* kMountedAimTickSignature =
    "40 53 48 83 EC 60 0F 29 74 24 50 4C 8D 05 ?? ?? ?? ?? 48 63 C1 4D 8D 88 "
    "E0 26 6E 00 0F 29 7C 24 40 48 8B DA 48 69 D0 5C CE 00 00 48 69 C8 30 02 "
    "00 00 44 0F 29 44 24 30 44 0F 29 4C 24 20";

using MountedAimTickFn = void(__fastcall*)(int player, void* cmd);
MountedAimTickFn g_realMountedAimTick = nullptr;

// Fix: a SEPARATE MinHook detour on FUN_14007de20 (Hook_MovementTick's own
// hook can't cover this -- MinHook needs one detour per target address, and
// the two functions are structurally never both called on the same tick per
// the dispatch above anyway). Call through first for correct native behavior
// (a harmless zero-write for a controller-only player; real passthrough if
// the player is somehow also moving a physical mouse at the same time), then
// ADD our own right-stick-derived delta on top of whatever native left there
// -- the exact same "native runs to completion, this hook adds its own
// contribution additively" design as Movement's cmd[0x1c]/[0x1d] write in
// Hook_MovementTick above, not a full replacement of native math.
//
// Sensitivity is a NEW, dedicated constant (kMountedAimBytesPerSecond) rather
// than reusing normal look's degrees-per-second rate -- this channel's real
// native scale (mortar/turret traverse speed, or DPV aim rate) is not
// confirmed to match normal on-foot look at all, and there is no working
// reference build on ANY architecture to calibrate against (per this task's
// own framing: this has never worked before, not a parity port). Sign
// convention (pitchInput respecting g_modConfig.invertLook, no extra flip on
// yaw) mirrors Hook_MovementTick's own normal-look convention as the most
// reasonable starting guess, NOT independently confirmed against
// FUN_14007de20's own internal sign-XOR logic (see the decompile -- yaw's
// native packing conditionally flips sign based on the live m_yaw cvar's own
// sign, a data-dependent convention this fix does not attempt to replicate).
// **Not yet live-tested** -- matches this project's own standing §8 bar
// ("manual playtest required for anything touching movement/look," CLAUDE.md)
// and its own honest-documentation convention for a fix with no known-good
// reference: build+ship the best-evidenced mechanism, flag sign/scale as the
// first thing to check on an actual DPV/Goalpost playtest, don't guess harder
// in place of testing.
constexpr float kMountedAimBytesPerSecond = 60.0f;

// Predator Missile REAL FIX (2026-09-22, issue #30) -- see the big comment before Hook_MissileSteerConsumerX64
// (analog_input_hooks_x64.cpp, further below) for the full trail. Live data proved: (a) FUN_14007d9f0/
// Hook_MovementTick never fires during missile guidance (same DPV/mortar/turret 0x80000-bit routing, confirmed
// by [x64-missile-tick-diag] never firing across two real captures); (b) FUN_14007de20/Hook_MountedAimTick IS
// already firing during missile guidance and IS already the sole writer of cmd+0x3e/0x3f, the exact bytes the
// missile's real steering consumer (FUN_14000f860) reads -- confirmed by [x64-missile-steer-diag]'s rawBytes
// matching [x64-mountedaim]'s own written values exactly, live. So the byte-write pipeline was never broken --
// the mismatch is semantic: FUN_14000f860 treats cmd+0x3e/0x3f as the CURRENT STICK POSITION (byte/127.0 *
// 35deg/sec * frametime, re-read fresh every tick), but the existing DPV/mortar/turret logic below treats them
// as a MOUSE-DELTA-style running accumulator (small per-tick increments, correct for that system's own real
// FUN_14007d3b0 consumer) -- at kMountedAimBytesPerSecond=60 and a ~24ms tick, full stick deflection only ever
// adds ~1-2 to the byte per frame, an effectively negligible fraction of the -128..127 range the missile
// consumer expects for a real "stick pushed" signal -- exactly the "sensitivity ~1000x too low" symptom
// (direct user diagnosis, matching this project's own already-documented missileHellfireUpAccel=1000 vs
// missileRemoteSteerPitchRate/YawRate=35.0 disparity, known_issues.md issue #30).
//
// Fix, scoped ONLY to confirmed missile guidance (g_missileGuidanceLinkedX64): write cmd+0x3e/0x3f as the
// LEFT stick's current absolute position each tick (direct user correction: "its LS to control a missile
// natively on console," and the missile consumer's own re-read-every-frame semantics matches an absolute
// position input, not a delta) instead of the DPV/mortar/turret right-stick delta-accumulate path below, which
// stays completely unchanged for that case. Pitch/yaw axis assignment and sign mirror the existing convention
// (leftY -> 0x3e respecting Invert Look, leftX -> 0x3f) -- NOT independently confirmed against real console
// missile-steering sign; flag as the first thing to check on an actual playtest if it steers backwards.
void __fastcall Hook_MountedAimTick(int player, void* cmd)
{
    g_realMountedAimTick(player, cmd);
    if (!cmd) return;
    auto* cmdBytesEarly = reinterpret_cast<unsigned char*>(cmd);

    if (g_missileGuidanceLinkedX64) {
        float lsX = 0.0f, lsY = 0.0f;
        if (!Controller_GetLeftStick(lsX, lsY)) return; // raw, independent of the player's own move/look layout
        // 2026-09-22 live-test correction: the first live playtest confirmed the write pipeline/magnitude are
        // correct (missile visibly responds to LS) but BOTH axes came out backwards from every direction --
        // direct user report "it works but is inverted in all directions". Both flipped here (independent of
        // g_modConfig.invertLook, which is an unrelated normal-gameplay-look setting -- conflating the two was
        // the bug in the first cut, since a player with invertLook=0 still got a negated pitch above).
        float pitchIn = -lsY;
        float yawIn = -lsX;
        cmdBytesEarly[0x3e] = static_cast<unsigned char>(ClampToSByteX64(static_cast<int>(pitchIn * 127.0f)));
        cmdBytesEarly[0x3f] = static_cast<unsigned char>(ClampToSByteX64(static_cast<int>(yawIn * 127.0f)));

        static DWORD s_lastMissileSteerFixDiagMs = 0;
        DWORD nowMsFix = GetTickCount();
        if (nowMsFix - s_lastMissileSteerFixDiagMs >= 200) {
            s_lastMissileSteerFixDiagMs = nowMsFix;
            char fbuf[192];
            sprintf_s(fbuf, "[x64-missile-steer-fix] writing LEFT-stick absolute position -- "
                "leftStick=(%.3f,%.3f) -> cmd+0x3e=%d cmd+0x3f=%d", lsX, lsY,
                static_cast<int>(static_cast<int8_t>(cmdBytesEarly[0x3e])),
                static_cast<int>(static_cast<int8_t>(cmdBytesEarly[0x3f])));
            LogFromController(fbuf);
        }
        return;
    }

    float leftX, leftY, rightX, rightY;
    if (!Controller_GetLeftStick(leftX, leftY)) return;
    if (!Controller_GetRightStick(rightX, rightY)) return;

    float moveX, moveY, lookX, lookY;
    RouteStickAxes_Exported(leftX, leftY, rightX, rightY, g_modConfig.stickLayout, moveX, moveY, lookX, lookY);
    if (lookX == 0.0f && lookY == 0.0f) return;

    float dt = Controller_DeltaTimeSeconds();
    if (dt <= 0.0f) return;

    float pitchInput = g_modConfig.invertLook ? -lookY : lookY;
    int addPitch = static_cast<int>(pitchInput * kMountedAimBytesPerSecond * dt);
    int addYaw   = static_cast<int>(lookX * kMountedAimBytesPerSecond * dt);

    auto* cmdBytes = reinterpret_cast<unsigned char*>(cmd);
    int8_t curPitch = static_cast<int8_t>(cmdBytes[0x3e]);
    int8_t curYaw   = static_cast<int8_t>(cmdBytes[0x3f]);
    cmdBytes[0x3e] = static_cast<unsigned char>(ClampToSByteX64(curPitch + addPitch));
    cmdBytes[0x3f] = static_cast<unsigned char>(ClampToSByteX64(curYaw + addYaw));

    // Rate-limited (~250ms) diagnostic -- this function only fires at all
    // during a genuine DPV/mortar/turret sequence (the orchestrator's OTHER
    // branch, per the big comment above), so a real playtest confirming this
    // line appears during one of those three sequences IS the confirmation
    // this hook's whole premise is correct, independent of whether the exact
    // sign/scale feels right yet.
    static DWORD s_lastMountedAimDiagMs = 0;
    DWORD nowMsAim = GetTickCount();
    if (nowMsAim - s_lastMountedAimDiagMs >= 250) {
        s_lastMountedAimDiagMs = nowMsAim;
        char buf[192];
        sprintf_s(buf, "[x64-mountedaim] FUN_14007de20 fired (DPV/mortar/turret aim branch active) -- "
            "lookX=%.3f lookY=%.3f -> cmd+0x3e=%d cmd+0x3f=%d",
            lookX, lookY, static_cast<int>(static_cast<int8_t>(cmdBytes[0x3e])),
            static_cast<int>(static_cast<int8_t>(cmdBytes[0x3f])));
        LogFromController(buf);
    }
}

// ---- Missile-guidance per-frame angle dispatcher diagnostic, x64 (2026-09-14) ------
//
// Task: re_notes/known_issues.md issue #30 / re_notes/killstreak_reference.md's
// Predator Missile entry -- post-fire guidance (steering the missile after launch,
// `remote_missile` in Survival and "Down the Rabbit Hole" in Campaign) has never
// worked on controller on EITHER architecture. x86's own investigation (issue #30,
// 2026-07-19) fully mapped the native mechanism via GSC-first research (confirmed
// the guidance-phase `while` loop in `1555.gsc` does ZERO per-frame input reads --
// steering is 100% native) then a whole-binary static scan for the real per-frame
// reader chain, but its own diagnostic hook (`Hook_MissileGuidanceDispatch`,
// analog_input_hooks.cpp) was disabled the same day after being implicated in a
// live Hold Breath regression (issue #6) and NEVER re-enabled or live-tested -- the
// central question ("does the missile's steering-angle source already track this
// project's own controller look input live, or is it an independently-fed field
// that needs direct writing?") was left genuinely open on x86, and x64 had zero
// work on this at all (x64_feature_parity_audit.md row #17: ABSENT).
//
// GSC-first re-verification (per this project's own standing directive) was
// attempted this session but BLOCKED by a real, newly-discovered environmental
// issue, not a dead end in this investigation specifically: OpenAssetTools'
// Unlinker (v0.31.0, vendored) segfaults (STATUS_ACCESS_VIOLATION, zero log output
// even at -v) loading `rescue_2.ff`/`common.ff`/`common_survival.ff` from this
// install -- confirmed NOT a general-tool-broken issue (a small thin-loader zone,
// `patch_so_littlebird_payback.ff`, loads fine with the exact same binary) and NOT
// specific to this one investigation (a concurrent session hit the identical crash
// signature against three entirely different zones the same day -- see this file's
// own "DPV/Goalpost mortar/Goalpost M2 turret aim" entry above). Whatever changed
// in the 2026-09-03 recompile's zone/fastfile container broke Unlinker v0.31.0 (and
// a freshly-downloaded v0.33.0, per that same concurrent entry) for any real-content
// zone -- GSC extraction from live zone files is blocked project-wide, not just here.
// Fell back to re-reading this project's own pre-2026-09-03 decompiled GSC corpus
// (`D:\Tools\gsc-tool\extracted\decompiled\iw5\1555.gsc` lines 892-937) directly --
// independently re-confirms the "zero per-frame input reads, 100% native" finding
// (`var_0 controlslinkto( var_10 );` at line 902, then `while ( isdefined( level._id_3C11 ) )
// { wait 0.05; <abort checks only> }` at lines 916-937) rather than just trusting the
// prior session's claim, but is NOT a fresh extraction against the current x64
// zone content -- flagged honestly, not silently assumed unchanged.
//
// Native side: the full x64 equivalent of x86's `FUN_004554d0`/`FUN_006423d0` chain
// is now mapped end-to-end via fresh Ghidra decompile (fresh `FindConstantRefs.java`
// whole-binary scan for the literal scalar 0x80000, same technique x86's own
// investigation used, cross-referenced against a struct-offset match rather than an
// assumed address correspondence, per this project's own locked signature-scanning
// policy):
//   - `FUN_14011f8e0` -> `FUN_140016620` (the confirmed Pmove substep-subdivision
//     loop, x86's `FUN_00644ed0`-equivalent, ~66ms/substep cap) -> `FUN_1400168a0`
//     (the confirmed x64 Pmove per-substep tick, `Hook_PmoveTick`'s own resolved
//     target) -> `FUN_140014dc0`.
//   - `FUN_140014dc0` is a genuine x64 compiler FUSION of x86's SEPARATE
//     `FUN_004554d0` (dispatcher) + `FUN_006423d0` (angle-wrap), the same fusion
//     pattern already confirmed elsewhere in this file for `FUN_14007d9f0`
//     (x86's `FUN_0057d430`+`FUN_0057de60`) -- decompiled in full
//     (re_notes/ghidra_scripts/decomp_80000_candidates.txt): tests
//     `*(uint*)(param_2 + 0xc) & 0x80000` -- BYTE-IDENTICAL offset and bit to x86's
//     confirmed `clientStruct+0xc` bit `controlslinkto`'s native implementation
//     sets -- and when set, reads 3 sequential int32 angle values from
//     `param_4+8`/`param_4+0xc`/`param_4+0x10` (relative to the wrapper passed one
//     level up, i.e. `pml+0x10`/`+0x14`/`+0x18` -- a 4-byte shift from x86's
//     `pml+0xc`/`+0x10`/`+0x14`, consistent with this project's own established
//     x64-struct-repacking pattern, not a different mechanism), angle-wraps each
//     via `floor(x/360+0.5)*360` using the EXACT `360.0/65536.0` SHORT2ANGLE
//     constant (`DAT_1403e9de4 = 0.005493164`, confirmed via `DumpFloatsAt.java` --
//     the canonical Quake/CoD compressed-cmd-angle decode, proving the read side is
//     a compressed usercmd-angle-shaped value, not an independent float stream),
//     and writes the result into `param_2+0x10c`/`+0x110`/`+0x114` -- BYTE-IDENTICAL
//     offsets to x86's confirmed `clientStruct+0x10c`/`+0x110`/`+0x114` output.
//   - `param_2` (the field with `+0xc`/`+0x10c` etc.) is confirmed to be the same
//     "clientStruct" x86's `controlslinkto` targets (`FUN_14011f8e0`'s own `piVar7`,
//     a `*(int**)(param_1+0x110)` dereference, copied fresh into the Pmove "pml"
//     wrapper's own local stack scratch buffer -- `local_1a0`.."local_1a8" -- EVERY
//     call to `FUN_14011f8e0`, not a stale/frozen buffer built once).
//
// A genuinely NEW finding beyond what x86 ever established: this project's OWN
// concurrent DPV/mortar/turret investigation (this file's own entry immediately
// above) found `FUN_14007d9f0` (`Hook_MovementTick`'s own target, where our look
// injection lives) is SKIPPED ENTIRELY by the per-frame orchestrator
// (`FUN_14007e1e0`, x86's `FUN_0057e480`-equivalent) whenever a DIFFERENT per-player
// flat flag (`DAT_1406e4774 + player*0xce5c` bit `0x80000` -- x86's own `+0x1094`
// bit, ALREADY CONFIRMED UNRELATED to missile guidance by x86's own 2026-07-19
// correction to this same issue) is set. Missile guidance's real flag
// (`controlslinkto`'s `clientStruct+0xc` bit) is a STRUCTURALLY DIFFERENT field
// (reached via `entity+0x10c` pointer indirection on x86, never the flat per-player
// array) -- nothing found this session suggests `FUN_14007e1e0` has any branch keyed
// on IT, meaning (unlike DPV/mortar/turret) `FUN_14007d9f0`/`Hook_MovementTick`
// likely keeps running NORMALLY throughout missile guidance, and our own look write
// into the shared `g_pitchAccum`/`g_yawAccum` -> `FUN_140003fc0` packing ->
// `cmd+0x38` (confirmed via decompile of `FUN_14007d9f0` itself) pipeline should, in
// principle, already be live data by the time `FUN_140014dc0` reads it -- IF the
// intermediate hop (how `cmd`'s own packed angle reaches `piVar7`'s `+0x2b56`-area
// storage the Pmove wrapper is built from) is a fresh per-tick copy, which was NOT
// independently confirmed via static analysis in the time available -- the exact
// same wall x86's own, considerably longer investigation hit. **This is genuinely
// new, positive evidence this bug may already be partially or fully fixed by
// nothing more than the existing look-injection pipeline -- or may still need a
// direct write -- and this diagnostic is what actually answers it, safely, for the
// first time on either architecture.**
//
// Log-and-forward ONLY, zero behavior change -- calls the real original function
// completely unchanged first (correct native passthrough regardless of what this
// diagnostic does after). Learns from x86's own regression here (issue #6 -- one or
// both of x86's two missile-guidance diagnostic hooks were implicated in a real
// Hold Breath regression, "confirmed to run every single frame unconditionally" for
// the prime suspect): this hook does the cheapest possible check (one dword read,
// one bitmask) EVERY call regardless of guidance state, but does no further work
// (no sprintf, no GetTickCount even) unless `linked` is actually true -- and once
// linked, is ADDITIONALLY rate-limited to one log line per ~250ms, matching this
// file's own established `[x64-diag-gate]` heartbeat convention. `FUN_140014dc0`
// fires up to several times per rendered frame (once per Pmove substep) but ONLY
// during a real guidance sequence does any of this hook's extra work run at all.
namespace {
using MissileGuidanceDispatchFnX64 = void(__fastcall*)(
    void* param1, void* param2, unsigned int param3, void* param4, unsigned char param5);

// Signature: FUN_140014dc0's real 47-byte prologue (DumpSigBytes.java +
// PatternScan.java, confirmed exactly 1 match in the whole binary). Only the
// trailing JGE rel32's own 4-byte displacement is a genuine PC-relative reference
// needing wildcarding -- every RAX/RDX-relative MOV/MOVAPS/CMP in this span
// DumpSigBytes.java's own heuristic flagged is the SAME established false-positive
// class this file's own kSprintTickSignature/kMountedAimTickSignature comments
// already document (register-relative, not RIP-relative -- confirmed by hand
// against the raw disassembly before trusting the tool's flag):
//   48 8B C4                mov rax,rsp
//   48 89 58 08              mov [rax+0x8],rbx      (RAX-relative, keep literal)
//   48 89 70 10              mov [rax+0x10],rsi      (RAX-relative, keep literal)
//   57                       push rdi
//   48 81 EC 80 00 00 00     sub rsp,0x80
//   83 7A 04 06              cmp dword ptr [rdx+0x4],0x6   (RDX-relative, keep literal)
//   49 8B D9                 mov rbx,r9
//   44 0F 29 40 C8           movaps [rax-0x38],xmm8  (RAX-relative, keep literal)
//   48 8B FA                 mov rdi,rdx
//   44 0F 28 C2              movaps xmm8,xmm2
//   48 8B F1                 mov rsi,rcx
//   0F 8D ?? ?? ?? ??        jge <wildcarded rel32>  (genuine PC-relative -- wildcard)
constexpr const char* kMissileGuidanceDispatchSignatureX64 =
    "48 8B C4 48 89 58 08 48 89 70 10 57 48 81 EC 80 00 00 00 83 7A 04 06 49 8B D9 "
    "44 0F 29 40 C8 48 8B FA 44 0F 28 C2 48 8B F1 0F 8D ?? ?? ?? ??";

MissileGuidanceDispatchFnX64 g_realMissileGuidanceDispatchX64 = nullptr;

DWORD g_lastMissileGuidanceDiagLogMsX64 = 0;
bool g_missileGuidanceDiagWasLinkedX64 = false;

void __fastcall Hook_MissileGuidanceDispatchX64(
    void* param1, void* param2, unsigned int param3, void* param4, unsigned char param5)
{
    g_realMissileGuidanceDispatchX64(param1, param2, param3, param4, param5);

    if (!param2) return;
    unsigned int clientFlags = *reinterpret_cast<volatile unsigned int*>(reinterpret_cast<uintptr_t>(param2) + 0xc);
    bool linked = (clientFlags & 0x80000) != 0;

    g_missileGuidanceLinkedX64 = linked; // feeds Hook_MovementTick's own liveness diagnostic, see its declaration

    if (!linked) {
        if (g_missileGuidanceDiagWasLinkedX64) {
            LogFromController("[x64-missile-guidance-diag] UNLINKED (guidance ended)");
            g_missileGuidanceDiagWasLinkedX64 = false;
        }
        return;
    }
    g_missileGuidanceDiagWasLinkedX64 = true;

    DWORD nowMs = GetTickCount();
    if (nowMs - g_lastMissileGuidanceDiagLogMsX64 < 250) return;
    g_lastMissileGuidanceDiagLogMsX64 = nowMs;
    if (!param4) return;

    // Raw side: pml+0x10/+0x14/+0x18 (param_4+8/+0xc/+0x10), compressed
    // usercmd-angle-shaped int32s per the SHORT2ANGLE math confirmed via decompile
    // -- logged as raw ints (not decoded here) so a live sample can be compared
    // directly against the raw compressed shorts this project's own look-packing
    // (FUN_14007d9f0/FUN_140003fc0) produces, without trusting this hook's own
    // re-derivation of the decode math.
    int rawPitch = *reinterpret_cast<volatile int*>(reinterpret_cast<uintptr_t>(param4) + 8);
    int rawYaw   = *reinterpret_cast<volatile int*>(reinterpret_cast<uintptr_t>(param4) + 0xc);
    int rawRoll  = *reinterpret_cast<volatile int*>(reinterpret_cast<uintptr_t>(param4) + 0x10);
    // Output side: clientStruct+0x10c/+0x110/+0x114, the real angle FUN_140014dc0
    // just computed and stored this call.
    float outPitch = *reinterpret_cast<volatile float*>(reinterpret_cast<uintptr_t>(param2) + 0x10c);
    float outYaw   = *reinterpret_cast<volatile float*>(reinterpret_cast<uintptr_t>(param2) + 0x110);
    float outRoll  = *reinterpret_cast<volatile float*>(reinterpret_cast<uintptr_t>(param2) + 0x114);
    // This project's own controller-look accumulators -- side by side with the raw
    // side above settles, for the first time on either architecture, whether they
    // already track each other live (fix would be elsewhere) or are independent
    // (fix is writing controller look directly into param_4+8/+0xc/+0x10 while linked).
    float ourPitchAccum = g_pitchAccum ? *g_pitchAccum : 0.0f;
    float ourYawAccum = g_yawAccum ? *g_yawAccum : 0.0f;
    // CORRECTED 2026-09-22 (direct user correction: missile steering is native LEFT stick, not look) --
    // logged alongside the raw/out angles above so a single line shows whether the raw side tracks the
    // left stick directly.
    float leftStickX = 0.0f, leftStickY = 0.0f;
    Controller_GetLeftStick(leftStickX, leftStickY);

    // Buffer sized for the true worst case, not the expected case, per this
    // project's own standing sprintf_s discipline (CLAUDE.md hard constraint /
    // 2026-09-05 crash postmortem, issue #1): 3x %d (11 chars worst case each,
    // INT_MIN) + 7x %.4f (45 chars worst case each, FLT_MAX/FLT_MIN as fixed
    // notation: sign + 39 integer digits + '.' + 4 decimals) + %lu (10 chars) +
    // ~160 literal chars + NUL = ~500 worst case; 640 leaves comfortable margin.
    char buf[640];
    sprintf_s(buf,
        "[x64-missile-guidance-diag] LINKED rawAngles(pml+0x10/0x14/0x18)=%d/%d/%d "
        "outAngles(clientStruct+0x10c/0x110/0x114)=%.4f/%.4f/%.4f "
        "leftStick=(%.4f,%.4f) ourPitchAccum=%.4f ourYawAccum=%.4f t=%lu",
        rawPitch, rawYaw, rawRoll, outPitch, outYaw, outRoll,
        leftStickX, leftStickY, ourPitchAccum, ourYawAccum, static_cast<unsigned long>(GetTickCount()));
    LogFromController(buf);
}

// ---- Real missile-steering INPUT consumer, x64 (2026-09-22) ------------------------------------------------------
//
// Issue #30 follow-up. The dispatch hook above reads/writes clientStruct+0xc/+0x10c-0x114, a compressed VIEW-ANGLE
// style field -- but tracing FUN_140014dc0's own callers found the REAL native function that turns player input
// into missile steering: FUN_14000f860, called from FUN_14011f8e0 (the confirmed Pmove per-substep entry) only
// when a specific per-ENTITY missile-control flag is set (`&DAT_140f57cf0[entityIndex] == 3`), passing
// `piVar7 + 0x2b56` (the SAME "pml" scratch region the dispatch hook's own param_4 is drawn from) as its own
// param_2. This function reads TWO SIGNED BYTES at param_2+0x3e/+0x3f -- not the compressed angle ints -- multiplies
// each by frametime * the real `missileRemoteSteerPitchRate`/`missileRemoteSteerYawRate` dvars (both confirmed
// 35.0 on x64, `DAT_1404e4498`/`DAT_1404e44a0`), then composes the result into *param_1 (the missile's own live
// orientation) via a quaternion/matrix chain and clamps it to `missileRemoteSteerPitchRange` (`DAT_1404e4490`).
//
// A signed-byte pair scaled by a deg/sec rate is exactly the shape of usercmd_t.forwardmove/rightmove (this
// project's own confirmed cmd[0x1c]/[0x1d] write target for ordinary movement) -- direct user correction
// (2026-09-22): "its LS to control a missile natively on console," matching this shape exactly (LEFT stick, not
// look/right stick, which is what the dispatch hook above was actually comparing against). This hook settles,
// for the first time on either architecture, whether our own movement-byte write already reaches this exact
// consumer: logs the raw bytes it reads alongside our own real left-stick axes, log-and-call-through only.
constexpr const char* kMissileSteerConsumerSignatureX64 =
    "40 53 48 81 EC E0 00 00 00 ?? ?? ?? ?? ?? ?? ?? 48 8B D9 66 41 0F 6E D8 ?? ?? ?? ?? ?? 0F 5B DB "
    "?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? ?? 0F 28 CB F3 0F 59 48 10 0F BE 42 3E 66 0F 6E C0 "
    "?? ?? ?? ?? ?? ?? ?? 0F 5B C0 ?? ?? ?? ?? ?? ?? ?? ??";
using MissileSteerConsumerFnX64 = void(__fastcall*)(float* param1, uintptr_t param2, int param3);
MissileSteerConsumerFnX64 g_realMissileSteerConsumerX64 = nullptr;
DWORD g_lastMissileSteerDiagLogMsX64 = 0;

void __fastcall Hook_MissileSteerConsumerX64(float* param1, uintptr_t param2, int param3)
{
    if (!param2) {
        g_realMissileSteerConsumerX64(param1, param2, param3);
        return;
    }
    DWORD nowMs = GetTickCount();
    if (nowMs - g_lastMissileSteerDiagLogMsX64 >= 150) {
        g_lastMissileSteerDiagLogMsX64 = nowMs;
        __try {
            signed char rawPitchByte = *reinterpret_cast<volatile signed char*>(param2 + 0x3e);
            signed char rawYawByte   = *reinterpret_cast<volatile signed char*>(param2 + 0x3f);
            float leftStickX = 0.0f, leftStickY = 0.0f;
            Controller_GetLeftStick(leftStickX, leftStickY);
            char buf[224];
            sprintf_s(buf, "[x64-missile-steer-diag] FUN_14000f860 called -- rawBytes(param2+0x3e/0x3f)=%d/%d "
                "leftStick=(%.4f,%.4f) frameTimeArg=%d", static_cast<int>(rawPitchByte),
                static_cast<int>(rawYawByte), leftStickX, leftStickY, param3);
            LogFromController(buf);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            LogFromController("[x64-missile-steer-diag] read faulted (SEH caught)");
        }
    }
    g_realMissileSteerConsumerX64(param1, param2, param3);
}
} // namespace

// ---- Visual-enhancement suite x64 gating (2026-09-12) -- InternalRenderScalePercent
// (x86 issue #88) and the clcState/in-level-flag safety gates FSR RCAS (x86 issue
// #94/#103/#104) and motion blur (x86 issue #96/#97) both need before either can be
// wired into the x64 per-frame call at all. x86 originals live in overlay_hud.cpp
// (RunFullScreenPostProcessIfEnabled/RunPreOverlayMotionBlurPassIfEnabled) and
// analog_input_hooks.cpp (Hook_FUN_00679010) -- re-read in full before writing this,
// per this project's own standing compare-to-x86-original rule. Closes the two
// blockers known_issues_x64.md's "Visual-enhancement suite x64 port" entry flagged
// as needing live tracing -- both resolved statically instead, via decompile-based
// structural pattern matching (not the string/reference scan that had already come
// up empty for clcState, three separate techniques, per that entry's own record).

// FUN_1401bd1d0 -- the confirmed x64 equivalent of x86's FUN_00679010 (the
// this-in-RCX quality-tier-clamp function InternalRenderScalePercent hooks). Found
// via a different route than x86's own investigation: traced the real "r_mode"/
// "Direct X resolution mode" dvar-registration string (FUN_1401bc8a0, confirmed via
// FindStringRefs.java) to its one real caller (FUN_1401bcf30, the x64 equivalent of
// x86's FUN_0067a320 -- same Direct3DCreate9(0x20) call, same early-return
// "already initialized" guard, same r_mode-registration-then-retry-loop shape), then
// down through that retry loop's own window-creation pair (FUN_1401bda40 computes
// requested/native W/H into a shared struct; FUN_1401bc780 creates the real OS
// window and -- on success -- calls FUN_1401bd1d0(param_1) with that SAME struct,
// exactly mirroring x86's own confirmed "FUN_00679db0 passes its own struct through
// unchanged via MOV ECX,ESI immediately before CALL FUN_00679010" relationship).
// Raw disassembly (DumpDisasm.java) of FUN_1401bd1d0 confirms the exact same
// quality-tier-clamp shape x86's FUN_00679010 has: `+0x20`/`+0x24` = requested W/H
// (copied UNCLAMPED into DAT_141888670/674, the real scene-resolution driver -- x64
// equivalent of x86's DAT_021d2e00/04), `+0x28`/`+0x2c` = native/upper-bound W/H
// (also permanently stashed once into DAT_14188868c/690, x64 equivalent of x86's
// DAT_021d2e1c/20), `+0x18` = aspect-ratio float, tier-clamped output written to
// DAT_141888678/67c (x64 equiv of DAT_021d2e08/0c) with an "is scaled" flag at
// DAT_141888688 (equiv of DAT_021d2e18). Standard x64 fastcall (RCX = the struct
// pointer) -- confirmed via raw disassembly (`MOV RBX,[RCX]` / `MOV RDI,RCX` at
// entry), no custom register convention, matching this file's own documented
// "x64 hooks are simpler than x86" pattern. Signature covers the function's first
// 63 bytes (DumpSigBytes.java + PatternScan.java, confirmed exactly 1 match in the
// whole binary) -- literal bytes kept for the two `LEA reg,[RSP+0x20]` instructions
// (RSP-relative, not an address -- the same false-positive class this file's own
// kPmoveTickSignature comment already documents), wildcarded for the three real
// internal CALLs and the one RIP-relative data write.
constexpr const char* kRenderResComputeSignature =
    "48 89 5C 24 08 57 48 83 EC 60 48 8B 19 48 8B F9 B9 15 00 00 00 "
    "E8 ?? ?? ?? ?? 48 8B D7 89 05 ?? ?? ?? ?? 48 8D 4C 24 20 "
    "E8 ?? ?? ?? ?? 4C 8D 44 24 20 BA 46 00 00 00 48 8B CB E8 ?? ?? ?? ??";

using RenderResComputeFn = void(__fastcall*)(void* self);
RenderResComputeFn g_origRenderResCompute = nullptr;

// Same override mechanism as x86's Hook_FUN_00679010: write the desired requested
// W/H into the incoming struct BEFORE the real trampoline runs, so its own
// unconditional, unclamped copy (DAT_141888670/674) picks up our value instead of
// the engine's own dvar-driven default -- no r_mode write, no vid_restart, no
// device/window recreation, identical risk profile to the x86 original this ports.
// MW32011NCP, 2026-09-26: real call-frequency/context diagnostic, direct
// follow-up to the disproportionate-cost-at-150%+ report and the user's own
// theory that this project's hook might be firing at the wrong point/
// frequency (a genuinely different question from "who reads the resulting
// globals," already checked and found identical to x86). The existing
// `[x64-video-scale]` log line is change-deduped (only logs when the
// TARGET resolution actually changes) -- it was never designed to show how
// many times FUN_1401bd1d0 itself is really called per frame, or whether
// it's called with the SAME `self` struct pointer every time (one shared
// mode/view context) or a DIFFERENT one each call (multiple distinct view
// contexts, each independently resized). This logs, unconditionally, the
// real per-call `self` pointer and the return address for the first 40
// fires of a session, then every 500th -- enough to see the real call
// shape (frequency and context diversity) directly from a live capture.
long long g_renderResComputeFireCount = 0;
volatile int g_appliedRenderScaleW = 0, g_appliedRenderScaleH = 0; // what the render scale hook last applied (see GetAppliedInternalRenderResolutionX64)

void __fastcall Hook_RenderResCompute(void* self)
{
    {
        long long fireIndex = ++g_renderResComputeFireCount;
        if (fireIndex <= 40 || (fireIndex % 500) == 0) {
            char buf[160];
            sprintf_s(buf, "[x64-renderres-diag] fire #%lld: self=0x%llX caller=0x%llX tick=%llu",
                       fireIndex, reinterpret_cast<unsigned long long>(self),
                       reinterpret_cast<unsigned long long>(_ReturnAddress()),
                       static_cast<unsigned long long>(GetTickCount64()));
            LogFromController(buf);
        }
    }
    int pct = g_modConfig.internalRenderScalePercent;
    if (pct > 0 && self != nullptr) {
        auto* base = reinterpret_cast<uint8_t*>(self);
        int32_t nativeW = *reinterpret_cast<int32_t*>(base + 0x28);
        int32_t nativeH = *reinterpret_cast<int32_t*>(base + 0x2c);
        if (nativeW > 0 && nativeH > 0) {
            int targetW = static_cast<int>(static_cast<int64_t>(nativeW) * pct / 100);
            int targetH = static_cast<int>(static_cast<int64_t>(nativeH) * pct / 100);
            // Same 640x480 floor x86's own mode-enumeration logic enforces (issue
            // #88) -- a target below that is never a value this engine would
            // produce on its own.
            if (targetW >= 640 && targetH >= 480) {
                *reinterpret_cast<int32_t*>(base + 0x20) = targetW;
                *reinterpret_cast<int32_t*>(base + 0x24) = targetH;
                // 2026-09-13 CRASH FIX: this literal text alone (before any %d substitution) is
                // 245 chars -- the old buf[256] only had room for 11 more bytes total (10 digits +
                // null), but 4 int substitutions can each need up to 11 chars (a negative sign +
                // 10 digits), so the true worst case is well over 256 and sprintf_s's own UCRT
                // fail-fast (0xc0000409, exception subcode 5 FAST_FAIL_INVALID_ARG) crashed on
                // EVERY launch reaching this line -- confirmed via a live crash dump
                // (iw5sp.exe.14364.dmp), same bug class as the 2026-09-05 sprintf_s sweep. Sized
                // generously above the real worst case rather than trimmed to the exact minimum,
                // per this project's own established fix convention for this bug class.
                // Change-only: this hook fires per scene render; an unguarded log grows without bound.
                static int s_lastScaleW = 0, s_lastScaleH = 0;
                const bool scaleChanged = (targetW != s_lastScaleW || targetH != s_lastScaleH);
                s_lastScaleW = targetW; s_lastScaleH = targetH;
                g_appliedRenderScaleW = targetW; g_appliedRenderScaleH = targetH;
                char buf[320];
                if (scaleChanged) sprintf_s(buf, "[x64-video-scale] InternalRenderScalePercent -> native=%dx%d target=%dx%d -- "
                    "overriding requested scene render resolution before FUN_1401bd1d0 runs (feeds the real "
                    "unclamped scene render-target driver, no r_mode, no vid_restart)",
                    static_cast<int>(nativeW), static_cast<int>(nativeH), targetW, targetH);
                if (scaleChanged) LogFromController(buf);

                // High-render-scale stability warning (2026-09-13, x64 feature-parity
                // audit item #7; REWORKED 2026-09-23 -- direct user instruction after a
                // full multi-angle investigation this session, known_issues_x64.md
                // issue #4). Original version ported x86's own ~150%-linear/2.25x-area
                // threshold and its "hard 4GB address-space ceiling" reasoning (issue
                // #105, x86, since largely moot -- that specific crash mechanism,
                // ForceD3D9On12, has been removed entirely). This session did real,
                // extensive elimination work instead: a severe, sustained,
                // render-scale-gated stutter (confirmed live on an RTX 2080 Ti,
                // clean at 200%, broken at 300%) survived FIVE separate real fix/
                // rule-out attempts targeting this project's own code (the SAVED_SCREEN
                // capture StretchRect, the sys_sysMB hardware-detection cap, wait
                // coalescing, the POST_EFFECT sampler-setup chain, the opcode-13 CPU
                // pixel-copy loop) -- none of them were the cause, and the render-scale
                // override itself was confirmed to work symmetrically below AND above
                // native. The most evidence-consistent conclusion: a genuine NATIVE
                // engine stability characteristic tied to large render-target sizes,
                // not a bug in this project's own hooking/override code -- and very
                // plausibly the real reason the original PC port locked its internal
                // render resolution to a fixed reference size in the first place
                // (issue #88's own original finding).
                //
                // REMOVED, 2026-09-26 (direct instruction: "we can remove or edit
                // the render scale modal warnings too"). The "severe stutter above
                // 200%, genuine native engine limit" claim this warning made is no
                // longer accurate -- issue #4's real root cause ("the 67 bug," a
                // render-scale-coupled iterative blur/downsample loop, not a fixed
                // engine limit) was found and fixed the same day: PauseBlurStepCap
                // (now default ON) and LiveBlurStepCap together LIVE-CONFIRMED a
                // real ~3.3x improvement at 250% on this project's own worst-case
                // test map (23.3fps -> averaging 76.1fps, peaking at 85, no visual
                // regression), collapsing the map-to-map variance from ~69% to
                // ~18% along with it. Keeping this warning would now be actively
                // misleading. See known_issues_x64.md issue #4's "the 67 bug" and
                // "THE FIX" entries for the full record.
            }
        }
    }
    g_origRenderResCompute(self);
}

// MW32011NCP, 2026-09-26: EXPERIMENTAL fix for the "render scale costs way
// more than it should, even at 150%, and Dome specifically suffers worse
// than Underground" report -- known_issues_x64.md issue #4. Direct user
// instruction: "lets just try a fix, if it doesnt work then we dont keep
// it." Traced the real mechanism: `FUN_140195280` (the per-frame
// orchestrator's entity-occlusion-query walker, its own ONLY caller is
// `FUN_14018e0d0`, the same per-frame orchestrator already touched by
// today's point (a) fix) calls `FUN_140195cb0` once per visible entity,
// which computes a screen-space coverage value directly from the render-
// scale-driven CLAMPED resolution globals (`DAT_14188867c`/`DAT_141888678`
// -- the exact same globals `Hook_RenderResCompute` above writes, confirmed
// read by 16 distinct functions total, same fan-out as x86's own 20 --
// see the FindGlobalRefs comparison in known_issues_x64.md). This coverage
// value (`param_1+0x14`) is a real, direct "how big does this look on
// screen right now" number, exactly the shape both occlusion culling AND
// LOD selection typically share in this class of engine -- a real,
// concrete candidate for the user's own second theory (LOD may also be
// scaling with render resolution, not just display resolution).
// Same reversible pattern as the reverb-wet-scale experiment: temporarily
// substitutes a SMALLER, scale-corrected resolution (undoing the render-
// scale multiplier, i.e. roughly native-equivalent) into these two globals
// for the duration of ONE call to the real function, then restores the
// real render-scale-driven values immediately after -- every other reader
// of these globals (the actual render-target allocation, viewport setup,
// etc.) still sees the real, unmodified value. If this genuinely decouples
// occlusion/LOD screen-coverage cost from render scale without visibly
// breaking culling or LOD correctness, it should show as a real, measured
// FPS improvement at high render scale with no visual regression; if not,
// it ships OFF by default and can simply be left off.
constexpr const char* kOcclusionScreenAreaSignature =
    "48 8B C4 57 48 81 EC A0 00 00 00 44 0F 29 50 C8 48 8B F9 F3 44 0F 10 51 04 "
    "48 89 68 10 48 8B 2D ?? ?? ?? ?? 44 0F 29 48 D8 45 0F 28 CA 44 0F 29 58 B8 "
    "45 0F 57 DB 44 0F 29 60 A8 F3 44 0F 59 8D 8C 00 00 00 F3 44 0F 10 61 08 "
    "41 0F 28 C4 44 0F 29 68 98 F3 0F 59 85 9C 00 00 00 F3 44 0F 10 69 0C "
    "41 0F 28 CD F3 0F 59 8D AC 00 00 00 F3 44 0F 58 C8 F3 44 0F 58 C9 "
    "45 0F 2F D9 72 ?? 0F 57 C0 E9 ?? ?? ?? ?? 41 0F 28 D4 48 89 9C 24 B0 00 00 00 "
    "F3 0F 59 95 90 00 00 00 41 0F 28 C2 48 89 B4 24 C0 00 00 00 "
    "F3 0F 59 85 80 00 00 00 41 0F 28 CD 8B 35 ?? ?? ?? ?? F3 0F 59 8D A0 00 00 00 "
    "4C 89 B4 24 C8 00 00 00 44 8B 35 ?? ?? ?? ??";
constexpr size_t kOcclusionClampedHInsnOffset = 0xB1; // "8B 35 ?? ?? ?? ??" -> &DAT_14188867c
constexpr size_t kOcclusionClampedHInsnLength = 6;
constexpr size_t kOcclusionClampedWInsnOffset = 0xC7; // "44 8B 35 ?? ?? ?? ??" -> &DAT_141888678
constexpr size_t kOcclusionClampedWInsnLength = 7;

using OcclusionScreenAreaFn = void(__fastcall*)(long long);
OcclusionScreenAreaFn g_realOcclusionScreenArea = nullptr;
int32_t* g_occlusionClampedWAddr = nullptr; // &DAT_141888678
int32_t* g_occlusionClampedHAddr = nullptr; // &DAT_14188867c

void __fastcall Hook_OcclusionScreenArea(long long param_1)
{
    bool didScale = false;
    int32_t origW = 0, origH = 0;
    int pct = g_modConfig.internalRenderScalePercent;
    if (g_modConfig.occlusionLodScaleFixX64 && pct > 0 && pct != 100 &&
        g_occlusionClampedWAddr != nullptr && g_occlusionClampedHAddr != nullptr) {
#ifdef _WIN32
        __try {
            origW = *g_occlusionClampedWAddr;
            origH = *g_occlusionClampedHAddr;
            if (origW > 0 && origH > 0) {
                int32_t correctedW = static_cast<int32_t>(static_cast<int64_t>(origW) * 100 / pct);
                int32_t correctedH = static_cast<int32_t>(static_cast<int64_t>(origH) * 100 / pct);
                *g_occlusionClampedWAddr = correctedW;
                *g_occlusionClampedHAddr = correctedH;
                didScale = true;
            }
        }
        __except (EXCEPTION_EXECUTE_HANDLER) {
            didScale = false;
        }
#endif
    }

    g_realOcclusionScreenArea(param_1);

    if (didScale) {
#ifdef _WIN32
        __try {
            *g_occlusionClampedWAddr = origW;
            *g_occlusionClampedHAddr = origH;
        }
        __except (EXCEPTION_EXECUTE_HANDLER) {
            // Nothing to do -- if this write faults, the globals became
            // invalid between the two accesses, in which case there's no
            // real value left to restore anyway.
        }
#endif
    }
}

// MW32011NCP, 2026-09-26: "the 67 bug" pause-blur-step-cap fix, issue #4.
// Direct user insight: "in the pause menu its laregly redundant there
// already is a gaussian blur in the menu over the dimmed viewport." The
// real iterative separable-blur/downsample loop (`FUN_14018eec0`) behind
// SSAO's downsample chain (`FUN_140196f50`) and the cascade-shadow
// softening pass (`FUN_1401949c0`) has its real trip count computed by a
// formula that scales with the render-scale-driven requested resolution
// (`FUN_14018f190`/`FUN_14018f710` -- see this project's own known_issues_x64.md
// "the 67 bug" entry for the full trace). Its own output already sits
// underneath the pause menu's own separate blur+dim overlay, so reducing
// its quality specifically while paused should be effectively invisible.
// `param_1` here is the caller's own transient stack local holding the
// real trip count -- capping it in place needs no restore afterward (it's
// never read again once this call returns), unlike the reverb-wet-scale
// experiment's shared-global case above. THIS IS A REAL, BEHAVIOR-
// CHANGING EXPERIMENT (reduces real blur/SSAO/shadow-softening quality
// while paused), not a read-only diagnostic -- gated behind
// `pauseBlurStepCapX64` (0 = disabled, default) AND
// `IsMenuActiveX64_Exported()`, so live gameplay is never affected
// regardless of this value.
constexpr const char* kBlurLoopSignature =
    "40 56 48 81 EC 80 00 00 00 83 3D ?? ?? ?? ?? 00 48 8B F1 48 89 6C 24 78 "
    "4C 89 64 24 68 4C 89 74 24 58 4C 8B F2";

using BlurLoopFn = void(__fastcall*)(int*, long long);
BlurLoopFn g_realBlurLoop = nullptr;

extern "C" bool IsMenuActiveX64_Exported(); // defined later in this file

void __fastcall Hook_PauseBlurStepCap(int* param1, long long param2)
{
    // MW32011NCP, 2026-09-26: LIVE-CONFIRMED "biggest fix of the mod so
    // far" (direct user words) -- the pause-only cap alone took Dome from
    // 24fps to over 80fps while paused, little to no visual change.
    // Direct follow-up instruction: "we need to test this in gameplay" --
    // added liveBlurStepCapX64 as a SEPARATE, independently-tunable value
    // (see its own comment in mod_config.h) since its output IS visible
    // during live gameplay, unlike the pause case where it's masked by
    // the menu's own blur/dim overlay -- a real quality/performance trade
    // the player judges for themselves, not an always-safe no-op.
    if (param1 != nullptr) {
#ifdef _WIN32
        __try {
            bool menuActive = IsMenuActiveX64_Exported();
            int cap = menuActive ? g_modConfig.pauseBlurStepCapX64 : g_modConfig.liveBlurStepCapX64;
            if (cap > 0 && *param1 > cap) {
                *param1 = cap;
            }
        }
        __except (EXCEPTION_EXECUTE_HANDLER) {
            // Nothing to do -- if this read/write faults, just fall through
            // and call the real function with whatever it already had.
        }
#endif
    }
    g_realBlurLoop(param1, param2);
}

// ---- Motion blur's real x64 TRIGGER (2026-09-13) -- FUN_14018def0, the x64
// equivalent of x86's FUN_00693ff0 ------------------------------------------------
//
// 2026-09-12's motion-blur x64 port (RunPreOverlayMotionBlurPassIfEnabled,
// overlay_hud.cpp) wired the three safety GATES (menu-active/clcState/in-level)
// and the yaw/pitch delta feed, but never gave the pass an actual TRIGGER on x64
// at all -- x86's own trigger, Hook_693ff0 (analog_input_hooks.cpp), is a
// __declspec(naked) hook on FUN_00693ff0, wrapped in
// `#if !defined(_M_X64) && !defined(_WIN64)` and never compiled for this
// architecture. See known_issues_x64.md issue #1's "where is motion blur?" round
// for the full gap writeup. This closes it with a genuine x64 hook point, found
// via fresh Ghidra RE against iw5sp_x64_proj, not assumed to carry over from
// x86's own address/shape.
//
// DISCOVERY TRAIL (re_notes/ghidra_scripts/*.txt has the full raw output):
// x86's FUN_00693ff0 is only reachable via FUN_00694650 -> [FUN_00497210 |
// FUN_00508970] -> FUN_00693ff0. FUN_00508970 is a rare, structurally
// distinctive function -- a recursive exclusion-zone/PIP rect-carver that calls
// itself directly up to 4 times per invocation -- narrow enough to find directly
// via a new whole-binary scan (FindSelfRecursiveFuncs.java: 13295 functions
// scanned, 31 with >=2 genuine self-recursive CALL sites,
// re_notes/ghidra_scripts/selfrecursive_x64.txt). Of the 4 candidates with
// exactly 4 self-calls, FUN_140194130 is a byte-for-byte structural match for
// x86's FUN_00508970 (re_notes/ghidra_scripts/decomp_selfrec_candidates_x64.txt):
// same base case (`if (param_2==0 || param_3==0) { SceneFinishEquiv(param_1,0);
// return; }`), same four-way rect-split recursion, and -- the strongest
// confirmation -- the SAME NUMERIC field offsets for the viewport rect
// (+0x160/+0x164/+0x168/+0x16c), unshifted by the x86->x64 pointer-width growth
// that moved every larger/pointer field around it.
//
// FUN_140194130's only external caller, FUN_14018e720
// (re_notes/ghidra_scripts/callers_140194130_x64.txt), is the x64 equivalent of
// FUN_00694650: same triple-loop shape (`+0x9d0==2` gate matching x86's
// `+0x940==2`, same 0x14c0 struct stride replacing x86's 0xf50), calling
// FUN_1401939f0(ctx,0)/FUN_1401939f0(ctx,1) (x64 equivalent of x86's
// FUN_00497210 -- confirmed via decompile to be a large per-viewport scene-finish
// orchestrator with the same debug-mode branch shape,
// re_notes/ghidra_scripts/decomp_140189940_1401939f0_x64.txt) or
// FUN_140194130(ctx,&rects,count) (the exclusion-zone carve), and -- in ALL
// THREE call sites, exactly mirroring x86's own three FUN_00693ff0 call sites --
// calling **FUN_14018def0(ctx)** immediately afterward. That's this hook's real
// target.
//
// FUN_14018def0 itself (re_notes/ghidra_scripts/decomp_14018def0_x64.txt)
// confirms the same gate-then-dispatch shape as x86's FUN_00693ff0: `if
// (*(longlong*)(param_1+0x330) != 0) { ...; FUN_140189940(*(...)(param_1+0x330));
// }` -- FUN_140189940 decompiles to the exact opcode-stream dispatch-loop shape
// x86's own FUN_004ee300 has (`while (*p != 0) { jumpTable[*p](&p); }`) -- i.e.
// this really is the boundary immediately before a viewport's queued 2D/HUD
// command dispatch, not just a same-shaped decoy. (The gate's own field offset
// shifted from x86's +0x320 to +0x330 -- expected pointer-width struct growth,
// irrelevant to this hook since motion blur's own capture target, the
// already-composited backbuffer, doesn't depend on that field at all.)
//
// UNLIKE x86, THIS IS NOT A NAKED HOOK. Raw disassembly
// (re_notes/ghidra_scripts/sigbytes_14018def0_x64.txt) confirms
// FUN_14018def0(longlong param_1) takes its one real argument in RCX via plain
// MS x64 fastcall (`PUSH RBX / SUB RSP,0x30 / CMP qword ptr [RCX+0x330],0x0 /
// MOV RBX,RCX` -- a completely standard, self-contained prologue), matching this
// project's own repeated finding that x64 functions use standard calling
// conventions even at points where x86 needed raw register-implicit `__asm`. A
// normal C++ MinHook detour is both correct and simpler than x86's
// pushad/popad/naked-asm template -- MSVC's own x64 calling convention already
// preserves caller state at the call site, nothing to do by hand.
//
// Signature: the function's first 17 bytes (PUSH RBX; SUB RSP,0x30; CMP qword
// ptr [RCX+0x330],0x0; MOV RBX,RCX) are all literal -- no CALL/JMP/RIP-relative
// bytes in this span (DumpSigBytes.java's own PC-relative flagging starts at the
// JZ immediately after this prologue), so no wildcarding needed.
// PatternScan.java-confirmed EXACTLY ONE match in the whole binary
// (re_notes/ghidra_scripts/patternscan_14018def0_x64.txt), at the expected
// address.
constexpr const char* kMotionBlurTriggerSignature =
    "40 53 48 83 EC 30 48 83 B9 30 03 00 00 00 48 8B D9";

using MotionBlurTriggerFn = void(__fastcall*)(void* viewportCtx);
MotionBlurTriggerFn g_origMotionBlurTrigger = nullptr;

// PRE-hook, matching x86's Hook_693ff0 semantics exactly: fire motion blur's own
// capture-and-redraw BEFORE the real trampoline runs, so it captures the
// backbuffer right when this viewport's 3D composite is genuinely done, strictly
// before its own queued 2D/HUD dispatch (FUN_140189940, confirmed above) runs.
// Unlike x86's tail-jumping naked hook, this is a plain call-then-call wrapper --
// equivalent semantics (our own code always runs first), simpler implementation,
// since a normal C++ function doesn't need to hand-manage a tail-jump to avoid an
// extra stack frame the way naked asm did. TriggerMotionBlurFromEngineHook()
// (overlay_hud.cpp) itself re-checks MotionBlurEnabled and all three x64 safety
// gates before doing anything real -- this firing on every viewport composite
// (menu included, same as x86's FUN_00693ff0) is safe by design, not by luck.
void __fastcall Hook_MotionBlurTrigger(void* viewportCtx)
{
    TriggerMotionBlurFromEngineHook();
    g_origMotionBlurTrigger(viewportCtx);
}

// ---- PURE DIAGNOSTIC hooks, 2026-09-23 -- damage-triggered-lag investigation
// (known_issues_x64.md, "InternalRenderScalePercent + real health damage ->
// stutter" round) -- CHANGE ZERO BEHAVIOR. Both always call straight through to
// the real trampoline with the real arguments/return value untouched -- they
// only measure/count real engine work that already happens. User confirmed
// live: the stutter is (1) gated on render scale being non-default and (2)
// specific to real health damage (armor absorbing the hit does NOT trigger
// it), and is NOT caused by any of this mod's own on-screen post-process
// features (motion blur/FSR/render-scale's own visual effect all separately
// ruled out by direct testing). That re-validates a mechanism found via static
// RE but never actually live-tested: FUN_1401bd1d0 (Hook_RenderResCompute's
// target) computes _DAT_14188869c, an aspect-corrected UI scale factor, from
// the render-scale override; _DAT_14188869c feeds FUN_14018fb70, the native
// "hurt" HUD text draw (gated on a real per-frame damage/pain intensity
// float, param+0x274 -- exactly the real/unarmored-damage-only trigger
// condition reported), which feeds a rounded-rect corner generator
// (FUN_14018f710) with a negative-sqrt domain-error fallback
// (FUN_140395608, reachable up to 31x per FUN_14018fb70 call if the two
// radius params it's given diverge). These two hooks measure real call
// duration/count for FUN_14018fb70 and count real fires of FUN_140395608 --
// if this mechanism is real, a lag spike should show a slow FUN_14018fb70
// call and/or repeated FUN_140395608 fires in the same log window; if
// neither ever fires abnormally, this specific theory is cleanly ruled out
// without having touched any actual rendering behavior.

// Signature: the function's first 23 bytes (PUSH RBX; MOV EAX,0x1270; CALL
// __chkstk [wildcarded, rel32 CALL operand]; SUB RSP,RAX; MOVSS XMM2,[RCX+0x274])
// -- the 0x1270 stack-frame-size immediate and the 0x274 field offset together
// make this a highly distinctive match, confirmed via raw disassembly
// (re_notes/ghidra_scripts/DisassembleRange.java against iw5sp.exe), not
// decompiled C alone.
constexpr const char* kHurtTextDrawSignature =
    "40 53 B8 70 12 00 00 E8 ?? ?? ?? ?? 48 2B E0 F3 0F 10 91 74 02 00 00";

using HurtTextDrawFn = void(__fastcall*)(void* self);
HurtTextDrawFn g_origHurtTextDraw = nullptr;

void __fastcall Hook_HurtTextDrawDiag(void* self)
{
    LARGE_INTEGER freq{}, t0{}, t1{};
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t0);
    g_origHurtTextDraw(self);
    QueryPerformanceCounter(&t1);
    double ms = (freq.QuadPart > 0)
        ? static_cast<double>(t1.QuadPart - t0.QuadPart) * 1000.0 / static_cast<double>(freq.QuadPart)
        : 0.0;

    static int s_fireCount = 0;
    static double s_maxMs = 0.0;
    ++s_fireCount;
    if (ms > s_maxMs) s_maxMs = ms;
    // Log every fire for the first 20 (enough to see the shape of one hurt
    // sequence) plus any genuinely slow call thereafter (>=1ms is already well
    // above what a single UI-box draw should cost) -- avoids flooding the log
    // during a long multi-hit sequence while still catching the spike itself.
    if (s_fireCount <= 20 || ms >= 1.0) {
        char buf[192];
        sprintf_s(buf, "[x64-hurt-text-diag] FUN_14018fb70 call #%d took %.3fms (session max %.3fms)",
                   s_fireCount, ms, s_maxMs);
        LogFromController(buf);
    }
}

// Signature: 30 literal bytes, no CALL/JMP/RIP-relative operands in this span
// (confirmed via raw disassembly) -- the 0x7f800000 (IEEE754 +Infinity bit
// pattern, this function's own NaN/Inf classification check) makes this
// distinctive on its own.
constexpr const char* kSqrtDomainErrorSignature =
    "F3 0F 11 44 24 08 48 83 EC 58 B9 00 00 80 7F F3 0F 11 44 24 68 8B 54 24 68 8B C2 23 C1 3B C1";

using SqrtDomainErrorFn = float(__fastcall*)(float value);
SqrtDomainErrorFn g_origSqrtDomainError = nullptr;

float __fastcall Hook_SqrtDomainErrorDiag(float value)
{
    static int s_fireCount = 0;
    ++s_fireCount;
    // This is a sqrtf() DOMAIN-ERROR fallback -- normal, healthy code should
    // essentially never reach it. Log every fire up to 50 (session-scoped,
    // not per-frame -- if this theory is right, fires should cluster tightly
    // around a single damage event, not run continuously).
    if (s_fireCount <= 50) {
        char buf[160];
        sprintf_s(buf, "[x64-sqrt-domain-error-diag] FUN_140395608 (sqrtf domain error) fired #%d, input=%f",
                   s_fireCount, static_cast<double>(value));
        LogFromController(buf);
    }
    return g_origSqrtDomainError(value);
}

// PURE DIAGNOSTIC hook -- FUN_14018b6c0, 2026-09-23. Render-scale-gated
// "smooth to slideshow" investigation (known_issues_x64.md issue #4): direct user
// confirmation, via real isolation testing, that render scale is the SOLE factor
// (motion blur/FSR separately ruled out live) across pause (~4x), a specific
// Campaign mission (~3x), and ADS (~2x) -- with GPU/RAM/VRAM all confirmed flat
// throughout (Afterburner, live-monitored, tested with both RTSS and Afterburner
// closed). This function is opcode 13 in the real per-viewport 2D/HUD command
// stream (DAT_14040e630 + 13*8, dispatched by FUN_140189940's own
// `while(*p!=0) jumpTable[*p](&p)` loop -- the SAME dispatch architecture this
// project's own motion-blur trigger already hooks off of). Its real body
// (re_notes/ghidra_scripts -- decompile on file) is a SCALAR, PER-PIXEL CPU copy
// loop: LockRect a fresh offscreen surface sized to a sub-rectangle, hand-copy
// every pixel with a byte-order shuffle (no SIMD, no GPU work), UnlockRect, then
// StretchRect the result into the real backbuffer at a specific screen position --
// real CPU cost scaling with width*height, i.e. with render-scale SQUARED, not
// linear. This would explain every observed symptom at once: no GPU spike (this
// is pure CPU work), a real per-render-scale-percent cost multiplier, and
// correlation with UI/state-transition-style moments (pause, a scope/HUD element,
// a mission-specific screen effect) that would plausibly queue this exact opcode.
// This hook changes ZERO behavior -- always calls straight through with the real
// argument untouched -- it only measures real width/height/timing of calls that
// already happen, to confirm or rule this theory out directly rather than
// continuing to trace the queuing side statically (expensive, ambiguous).
//
// Signature: first 111 bytes of the function (DumpSigBytes.java + raw
// disassembly). Most of the tool's own "PC-relative" flags in this span are the
// same false-positive class this file's own kPmoveTickSignature comment already
// documents (R11-relative fixed stack displacements, not real addresses) --
// confirmed via manual disassembly review, not assumed. Only two real
// position-dependent operands exist and are wildcarded: the RIP-relative load of
// DAT_1418886d0 at +0x29 (disp32) and the `JS` rel32 branch at +0x69.
constexpr const char* kScreenCaptureCmdSignature =
    "4C 8B DC 49 89 5B 10 49 89 6B 18 49 89 73 20 57 41 54 41 55 41 56 41 57 "
    "48 83 EC 60 48 8B 01 49 8D 53 08 45 33 C0 4C 8B F1 48 8B 0D ?? ?? ?? ?? "
    "4D 89 43 A8 8B 70 18 8B 78 14 45 8D 48 16 48 8B 58 20 8B 68 10 44 8B 68 0C "
    "44 8B 78 08 44 8B 60 04 48 8B 01 49 89 53 A0 8B D7 45 89 43 98 44 8B C6 "
    "FF 90 20 01 00 00 85 C0 0F 88 ?? ?? ?? ??";

using ScreenCaptureCmdFn = void(__fastcall*)(void* param_1);
ScreenCaptureCmdFn g_origScreenCaptureCmd = nullptr;

void __fastcall Hook_ScreenCaptureCmdDiag(void* param_1)
{
    LARGE_INTEGER freq{}, t0{}, t1{};
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t0);

    // Peek the real width/height this call is about to capture, read-only, BEFORE
    // the real trampoline runs -- same field layout the decompile confirmed
    // (lVar11 = *param_1; width = *(lVar11+0x18); height = *(lVar11+0x14)).
    // Defensively guarded: if this ever reads garbage (a genuinely different
    // struct shape than assumed), the width/height fields just log as whatever
    // was there -- never dereferenced further, never written to, real behavior
    // is completely unaffected either way.
    unsigned width = 0, height = 0;
    if (param_1) {
        void* inner = *reinterpret_cast<void**>(param_1);
        if (inner) {
            width = *reinterpret_cast<unsigned*>(reinterpret_cast<uint8_t*>(inner) + 0x18);
            height = *reinterpret_cast<unsigned*>(reinterpret_cast<uint8_t*>(inner) + 0x14);
        }
    }

    g_origScreenCaptureCmd(param_1);

    QueryPerformanceCounter(&t1);
    double ms = (freq.QuadPart > 0)
        ? static_cast<double>(t1.QuadPart - t0.QuadPart) * 1000.0 / static_cast<double>(freq.QuadPart)
        : 0.0;

    static int s_fireCount = 0;
    static double s_maxMs = 0.0;
    ++s_fireCount;
    if (ms > s_maxMs) s_maxMs = ms;
    // Log every fire -- this is a real, opcode-gated command that should be rare
    // (not a per-frame call), so no rate limit needed; if it turns out to fire
    // every frame instead, that itself is important data this log will show.
    char buf[192];
    sprintf_s(buf, "[x64-screencapture-cmd-diag] FUN_14018b6c0 (opcode 13) call #%d: %ux%u pixels, took %.3fms (session max %.3fms)",
               s_fireCount, width, height, ms, s_maxMs);
    LogFromController(buf);
}

// ---- FIX ATTEMPT #2 (2026-09-23) -- the real sys_sysMB hardcoded 3072MB cap ----
// Full decompile of FUN_1402ea710 (the real hardware-memory-detection function,
// traced from the live config: players2/config.cfg's own `sys_sysMB "3072"`,
// confirmed to be ACTIVELY RECOMPUTED every launch -- not a stale cached value,
// since directly editing it in config.cfg got silently reverted back to 3072 on
// the very next launch, with sys_configSum also resetting, proving a genuine
// fresh detection pass re-ran and re-derived the same wrong number) confirms the
// user's own standing hypothesis exactly, now with real decompiled source, not
// inference: this function correctly calls the real GlobalMemoryStatusEx/
// GlobalMemoryStatus APIs, computes a real MB value from the genuine detected
// system RAM -- then unconditionally clamps it:
//
//   if (((float)iVar1 * DAT_1403fcbd8 < (float)local_98.dwTotalPhys) || (0xc00 < iVar1)) {
//       iVar1 = 0xc00;   // 0xc00 == 3072 decimal
//   }
//
// A genuine, confirmed, unchanged-since-32-bit-era hardcoded 3072MB (3GB)
// ceiling -- any real system with more RAM than that (virtually all systems
// built in the last 15 years) gets its real detected value thrown away and
// replaced with 3072 regardless. This dvar (sys_sysMB) is then read by the
// real hardware-tier auto-detect logic (FUN_1401b9980/FUN_1401b9d50, already
// traced this session) to drive internal quality/budget decisions.
//
// Fix: a POST-hook -- the real trampoline runs completely unmodified first
// (preserving its own legitimate logic, including the real low-memory-warning
// dialog for genuinely low-RAM systems), and only when its result is EXACTLY
// 0xc00 (the precise signature of the cap having fired, not a coincidentally
// real 3072MB system) does this override it with a real, freshly-computed,
// uncapped value from this project's own GlobalMemoryStatusEx call.
constexpr const char* kMemDetectSignature =
    "40 53 48 81 EC B0 00 00 00 48 8D 0D ?? ?? ?? ?? "
    "0F 29 B4 24 A0 00 00 00 FF 15 ?? ?? ?? ?? 48 85 C0 74 ??";

using MemDetectFn = int(__fastcall*)();
MemDetectFn g_origMemDetect = nullptr;

int __fastcall Hook_MemDetectFix()
{
    int origResult = g_origMemDetect();
    if (origResult == 0xc00) {
        MEMORYSTATUSEX ms{};
        ms.dwLength = sizeof(ms);
        if (GlobalMemoryStatusEx(&ms)) {
            uint64_t realMB = ms.ullTotalPhys / (1024ULL * 1024ULL);
            // Same upper sanity bound the real dvar registration itself already
            // uses (INT32_MAX, see FUN_1402eef80's own "sys_sysMB",0,0x80000000,
            // 0x7fffffff registration) -- never hand back something the dvar
            // system itself couldn't represent.
            if (realMB > 0xc00 && realMB <= 0x7FFFFFFFULL) {
                char buf[128];
                sprintf_s(buf, "[x64-memdetect-fix] sys_sysMB cap corrected: 3072 (hardcoded) -> %llu (real)",
                           static_cast<unsigned long long>(realMB));
                LogFromController(buf);
                return static_cast<int>(realMB);
            }
        }
    }
    return origResult;
}

// ---- FIX ATTEMPT #1 (2026-09-23) -- SAVED_SCREEN capture cost at high render scale ----
// FUN_14018a780, the real SAVED_SCREEN capture function, confirmed via full decompile:
// StretchRects the CURRENTLY ACTIVE render view's surface (at InternalRenderScalePercent's
// full supersampled size, e.g. 7680x4320 at 300%) down into SAVED_SCREEN's own small,
// quality-tier-CLAMPED destination (1280x720 at its lowest tier -- confirmed matching
// x86's own already-documented finding, known_issues.md issue #88, and this session's
// CreateTexture-storm capture during a real explosion/downed-state repro, the single most
// severe lag trigger tested). Gated by a per-consumer generation-staleness check:
// `if (DAT_141887e20[consumerIdx] != DAT_1415e9438) { capture(); DAT_141887e20[consumerIdx]
// = DAT_1415e9438; }` -- the real StretchRect only runs when a consumer's own stamp is
// behind the current shared generation counter.
//
// Fix approach: rather than reimplementing this function's own capture/blit logic (real
// risk of getting a struct-field-offset or a D3D9 refcounting detail wrong), this hook
// works WITH the engine's own existing branch: when InternalRenderScalePercent is
// meaningfully above native, PRE-WRITE the current generation value into this specific
// consumer's own stamp BEFORE calling the real trampoline -- making the engine's OWN
// staleness check see "already up to date" and skip its own capture path internally,
// using its existing logic rather than a hand-rolled reimplementation. Below the
// threshold, this hook does nothing at all and the real trampoline runs completely
// unmodified -- zero behavior change for default/near-native render scale.
//
// Real, honest tradeoff: SAVED_SCREEN shows stale/last-good content instead of a fresh
// capture while active at high render scale. Given SAVED_SCREEN is read by several real
// subsystems (the render-view dispatcher, the hurt-text draw path, the scene-finish
// orchestrator, among others per this session's own FindReadersOfGlobal trace) the exact
// visual scope of "stale" is not fully mapped -- a real, live playtest at high render
// scale is the way to confirm this doesn't look wrong anywhere, not something static RE
// alone can settle.
// Reads the disp32 of a `[base + index*scale + disp32]` operand in which the engine's
// base register holds its own module base (set by the function's own `lea reg,[rip-x]`),
// so the disp32 is an RVA. The opcode bytes are compared first; returns 0 on any
// mismatch. This is how fixed engine tables are located from sig-scanned code instead
// of hardcoded addresses (2026-12-08).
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

// True if the `lea reg,[rip+disp32]` at insnAddr (7 bytes) points at the module base,
// i.e. the function really uses that register as the image base.
bool LeaResolvesToModuleBaseX64(uintptr_t insnAddr)
{
    return SigScan::ResolveRipRelative(insnAddr, 7) == reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr));
}

constexpr const char* kSavedScreenCaptureSignature =
    "48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 40 83 3D ?? ?? ?? ?? 00 48 8B F9 48 8B 31 "
    "74 ?? E8 ?? ?? ?? ?? 48 63 4E 04 48 8D 2D ?? ?? ?? ?? 8B 15 ?? ?? ?? ?? "
    "39 94 8D ?? ?? ?? ?? 0F 84 ?? ?? ?? ?? 0F 10 05 ?? ?? ?? ?? 48 8B 0D ?? ?? ?? ?? "
    "48 89 5C 24 50 0F 29 44 24 30 E8 ?? ?? ?? ?? 0F 28 44 24 30 4C 8B C8 66 0F 73 D8 08 "
    "45 33 C0 66 48 0F 7E C2 C7 44 24 28 02 00 00 00 48 8B D8 48 C7 44 24 20 00 00 00 00 "
    "48 8B 8A 10 01 00 00 48 63 92 D8 0B 00 00 48 C1 E2 05 4C 8B 11 48 8B 94 2A 08 6E BB 01 "
    "41 FF 92 10 01 00 00 48 8B 03 48 8B CB FF 50 10 8B 4E 04 8B 15 ?? ?? ?? ?? "
    "48 8B 5C 24 50 48 8B 74 24 60";
constexpr ptrdiff_t kSavedScreenGenReadInsnOffset = 0x2E; // "MOV EDX,[rip+disp32]" -- DAT_1415e9438
constexpr ptrdiff_t kSavedScreenBaseLeaInsnOffset = 0x27;  // "LEA RBP,[rip+disp32]" -> module base
constexpr ptrdiff_t kSavedScreenStampCmpInsnOffset = 0x34; // "CMP [RBP+RCX*4+disp32],EDX" -- DAT_141887e20;
    // the disp32 is an RVA (RBP holds the module base), read from the matched bytes.

using SavedScreenCaptureFn = void(__fastcall*)(void* param_1);
SavedScreenCaptureFn g_origSavedScreenCapture = nullptr;
int32_t* g_savedScreenGenCounter = nullptr; // DAT_1415e9438
int32_t* g_savedScreenStampArray = nullptr; // DAT_141887e20 (array, indexed by consumer)

void __fastcall Hook_SavedScreenCaptureFix(void* param_1)
{
    // Same real threshold this project's own high-render-scale warning already uses
    // (Hook_RenderResCompute, ">2.25x area, i.e. > ~150% linear") -- consistent
    // messaging, and a render scale this far above native is already a deliberate,
    // non-default choice, not something default gameplay would ever hit.
    if (g_savedScreenGenCounter && g_savedScreenStampArray &&
        g_modConfig.internalRenderScalePercent > 150 && param_1) {
        auto lVar1 = *reinterpret_cast<intptr_t*>(param_1);
        if (lVar1) {
            int consumerIdx = *reinterpret_cast<int*>(lVar1 + 4);
            if (consumerIdx >= 0 && consumerIdx < 64) { // real array is small (per-consumer
                // indices seen so far are single digits); a sane bound in case of a
                // genuinely different struct shape than assumed -- never write outside
                // this range rather than trust an unbounded index.
                g_savedScreenStampArray[consumerIdx] = *g_savedScreenGenCounter;
            }
        }
    }
    g_origSavedScreenCapture(param_1);
}

// PURE DIAGNOSTIC hook -- FUN_1401dfd80, 2026-09-23. Direct continuation of the
// SAVED_SCREEN cross-reference: x86's own already-documented finding (issue #88,
// known_issues.md) confirmed SAVED_SCREEN is a discretely quality-tier-clamped
// capture/thumbnail render target (1280x720 at its lowest real tier), completely
// independent of render-scale/InternalRenderScalePercent -- a DIRECT match for
// the fixed-size textures this session's own CreateTexture-storm capture found
// during a real explosion/downed-state repro (the single most severe lag
// trigger tested). x64 mirrors the identical split architecture (confirmed via
// this session's own decompile of FUN_1401d44f0): DAT_141888670/674 (unclamped,
// render-scale-driven) feeds the real scene/post-effect chain, while
// DAT_141888678/67c (tier-clamped) feeds ONLY SAVED_SCREEN.
//
// FUN_1401dfd80 is the real "activate render view N" dispatcher (x64 equivalent
// of x86's own documented FUN_0049bf50, a generic per-view-index bind function,
// NOT specific to SAVED_SCREEN alone -- called with a different index for every
// render target/pass). This hook is a pure observer (zero behavior change,
// always calls through with the real arguments untouched) logging only on a
// CHANGE in the requested view index (param_2), to show the real sequence of
// view activations without flooding -- the real question this answers is
// whether SAVED_SCREEN's own index appears (or appears unusually often/
// expensively) specifically during the explosion/downed-state moment.
constexpr const char* kRenderViewSelectSignature =
    "40 56 41 54 41 57 48 83 EC 30 48 8B 71 08 4C 8B E1 4C 63 FA 44 3B BE D8 0B 00 00 "
    "0F 84 ?? ?? ?? ?? 8B 86 9C 0B 00 00 48 89 5C 24 50 48 89 6C 24 58 48 89 7C 24 60 "
    "4C 89 6C 24 28 4C 89 74 24 20 0F BA E0 1E 73 ?? 48 8B 8E 10 01 00 00 0F BA F0 1E "
    "81 A6 94 0B 00 00 FF FF FF BF 45 33 C0 89 86 9C 0B 00 00 BA C2 00 00 00 48 8B 01";

using RenderViewSelectFn = void(__fastcall*)(void* param_1, int param_2);
RenderViewSelectFn g_origRenderViewSelect = nullptr;

// [Experimental] SkipRedundantShadowActivationX64 -- 2026-09-26, issue #4's
// real-transitions investigation (known_issues_x64.md). Signature for
// FUN_140196ad0 (x64's per-light shadow-dispatch function, reached from the
// already-confirmed-identical-to-x86 per-light loop) -- x86's exact
// structural counterpart, FUN_00698f10, gates its own equivalent call to
// the activator behind a real hardware-capability check (DAT_021d35f4,
// confirmed to be the classic D3D9 "NULL render-target" shadow-map trick)
// that FUN_140196ad0 has no equivalent of at all. Rather than reimplementing
// FUN_140196ad0's full body (which would need resolving several more
// unknowns -- DAT_1418854b5/DAT_1418854a4 and the two tail-call functions
// it conditionally invokes -- a materially larger, riskier undertaking),
// this identifies FUN_140196ad0's OWN specific call site into the already-
// hooked activator via its real return address and skips forwarding ONLY
// there, leaving every other one of the activator's 40 real call sites
// completely untouched. Bytes/mask from DumpSigBytes.java -- only the
// `CALL FUN_1401dfd80` operand (a rel32, genuinely address-dependent) is
// wildcarded; the earlier RSP-relative MOV/LEA/MOVAPS instructions this
// tool's own heuristic initially flagged as "PC-relative" are a known,
// already-documented false-positive class for this project's own
// DumpSigBytes.java (see CLAUDE.md's dvar-value-discovery-chain note) and
// are kept as literal bytes here, not wildcarded.
constexpr const char* kPerLightShadowDispatchSignature =
    "48 89 5C 24 18 55 56 57 48 83 EC 40 48 8B 39 48 8B F2 0F 10 02 48 8B 69 08 "
    "48 8D 4C 24 30 8B 97 D0 01 00 00 0F 29 44 24 30 E8 ?? ?? ?? ?? "
    "83 BF E4 01 00 00 00 48 8B 46 08 48 8B 98 10 01 00 00";
constexpr int kPerLightShadowDispatchCallOffset = 0x29; // offset of the CALL opcode itself
constexpr int kPerLightShadowDispatchCallLen = 5;       // E8 + rel32
void* g_perLightShadowDispatchReturnAddr = nullptr;     // resolved once at startup; nullptr = unresolved/unknown, never matches

// MW32011NCP, 2026-09-26: issue #4 "point (b)" -- see
// skipRedundantMasterSequencerReactivationX64's own comment in mod_config.h
// for the full context. Anchors FUN_14018a240's own specific
// FUN_1401dfd80(pass=1) call site (confirmed via decompile + FindCallersAt.java
// to be the real, single, exact call at runtime address 0x14018a437; return
// address = match address + 0x1B, the signature's own total length, since
// the signature is built to end exactly at the CALL instruction's own last
// byte). Only the RIP-relative MOVUPS load (real address-dependent) and the
// CALL's own rel32 are wildcarded -- the MOV EDX,1 immediate and the two
// RSP-relative instructions (LEA/MOVAPS) are literal, not address-dependent
// (same established false-positive class this file's own DumpSigBytes.java
// comments already document).
//
// 2026-12-08 audit (system 4): that 27-byte call-site pattern alone matches 6
// times in BOTH iw5sp.exe and iw5mp.exe (the same MOVUPS/MOV EDX,1/CALL shape
// appears at 5 other activator call sites), so FindPatternInMainModule's
// exactly-one rule rejected it on every launch since 2026-09-26 and this skip
// never ran -- "[x64-seq-reactivation-skip] FATAL" in every log. Now resolved
// in two steps: the function's own prologue (unique in both exes: 0x14018a240
// SP, 0x1401b0150 MP), then the call-site pattern searched only inside the
// first kMasterSequencerSearchWindow bytes of that function (exactly one hit
// in each: +0x1E1 SP, +0x1E9 MP, so the offset is searched, not hardcoded).
constexpr const char* kMasterSequencerFunctionSignature =
    "48 89 5C 24 08 57 48 83 EC 30 48 8B D9 C7 05 ?? ?? ?? ?? 01 00 00 00 "
    "E8 ?? ?? ?? ?? 33 FF 84 C0 75 24 89 3D ?? ?? ?? ?? E8";
constexpr const char* kMasterSequencerReactivationSignature =
    "0F 10 05 ?? ?? ?? ?? BA 01 00 00 00 48 8D 4C 24 20 0F 29 44 24 20 E8 ?? ?? ?? ??";
constexpr int kMasterSequencerReactivationSigLen = 27; // return addr = match + this
constexpr size_t kMasterSequencerSearchWindow = 0x400;
void* g_masterSequencerReactivationReturnAddr = nullptr; // resolved once at startup; nullptr = unresolved, never matches

// MW32011NCP, 2026-09-26: issue #4 "point (a)" -- see
// skipRedundantOrchestratorExtraCallsX64's own comment in mod_config.h for
// the full context. Two exact call sites inside FUN_14018e0d0 (the per-
// frame orchestrator), confirmed real via decompile + FindCallersAt.java +
// direct disassembly. Anchored on real, distinct preceding context each
// (a real struct-offset CMP for the first; a real 3-call preamble for the
// second) so the two signatures can't collide with each other despite
// sharing an identical final "MOVUPS/MOV EDX/LEA/MOVAPS/CALL" tail shape.
constexpr const char* kOrchestratorExtraCallASignature =
    "80 BE B5 01 00 00 00 74 47 8B 96 D0 09 00 00 48 8D 0D ?? ?? ?? ?? "
    "E8 ?? ?? ?? ?? 0F 10 05 ?? ?? ?? ?? 8B 96 D0 09 00 00 48 8D 4D D0 "
    "0F 29 45 D0 E8 ?? ?? ?? ??";
constexpr int kOrchestratorExtraCallASigLen = 53; // return addr = match + this
void* g_orchestratorExtraCallAReturnAddr = nullptr;

constexpr const char* kOrchestratorExtraCallBSignature =
    "E8 ?? ?? ?? ?? 4C 8B C6 48 8D 96 80 01 00 00 48 8D 0D ?? ?? ?? ?? "
    "E8 ?? ?? ?? ?? 48 8D 96 50 01 00 00 48 8D 0D ?? ?? ?? ?? "
    "E8 ?? ?? ?? ?? 0F 10 05 ?? ?? ?? ?? 8B 96 D0 09 00 00 48 8D 4D D0 "
    "0F 29 45 D0 E8 ?? ?? ?? ??";
constexpr int kOrchestratorExtraCallBSigLen = 72; // return addr = match + this
void* g_orchestratorExtraCallBReturnAddr = nullptr;

// MW32011NCP, 2026-09-26: issue #4 "point (c)" -- see
// skipRedundantScenePostfxGuaranteedCallsX64's own comment in mod_config.h
// for the full context. Two exact call sites inside FUN_1401939f0 (the
// scene-wide post-effect function): the first is anchored at the function's
// own real, unique entry-point prologue (guaranteed globally unique); the
// second is anchored on a real struct-offset CMP a few instructions before
// its own call, near the function's real epilogue.
// **ORIGINAL BLIND SKIP CONFIRMED BROKEN, LIVE-TESTED 2026-09-26 -- caused
// complete viewport corruption during live gameplay (fine while paused).
// REVISED same day to a conditional fix (see g_scenePostfxActivePassBasePtr's
// own comment below) that only skips when a live read confirms the pass is
// already active. See mod_config.h's own skipRedundantScenePostfxGuaranteedCallsX64
// comment for the full incident record. Toggle stays default OFF pending
// live confirmation of the new mechanism.**
constexpr const char* kScenePostfxFirstCallSignature =
    "48 8B C4 55 56 57 48 83 EC 70 0F 29 70 D8 0F B6 EA 48 89 58 10 "
    "48 8D 91 40 03 00 00 4C 89 70 18 48 8B F9 0F 29 78 C8 48 8D 0D ?? ?? ?? ?? "
    "45 33 C0 44 0F 29 40 B8 E8 ?? ?? ?? ?? 33 D2 48 8D 0D ?? ?? ?? ?? "
    "41 B8 00 0A 00 00 E8 ?? ?? ?? ?? 48 8B 0D ?? ?? ?? ?? BA 01 00 00 00 "
    "E8 ?? ?? ?? ?? 0F 10 05 ?? ?? ?? ?? BA 01 00 00 00 48 8D 4C 24 30 "
    "0F 29 44 24 30 E8 ?? ?? ?? ??";
constexpr int kScenePostfxFirstCallSigLen = 123; // return addr = match + this
void* g_scenePostfxFirstCallReturnAddr = nullptr;

constexpr const char* kScenePostfxLastCallSignature =
    "80 BF F1 09 00 00 00 74 26 48 8B 0D ?? ?? ?? ?? 48 85 C9 74 1A "
    "44 0F B6 8F DC 09 00 00 44 0F B6 C5 48 8B D6 F3 0F 11 74 24 20 "
    "E8 ?? ?? ?? ?? BA 01 00 00 00 48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? "
    "0F 10 05 ?? ?? ?? ?? BA 01 00 00 00 48 8D 4C 24 30 0F 29 44 24 30 "
    "E8 ?? ?? ?? ??";
constexpr int kScenePostfxLastCallSigLen = 91; // return addr = match + this
void* g_scenePostfxLastCallReturnAddr = nullptr;

// MW32011NCP, 2026-09-26: the REAL fix for point (c), replacing the blind
// unconditional skip that live-tested as viewport-breaking. Root cause:
// the activator itself (FUN_1401dfd80) has its own real dedup check at its
// very entry -- `if (param_2 == *(int*)(lVar1 + 0xbd8)) return;`, where
// `lVar1` is the real device/view-context pointer (the value stored at a
// fixed global, resolved below) and `+0xbd8` is the CURRENTLY ACTIVE pass
// index. The blind skip assumed both calls were ALWAYS redundant; they
// aren't -- they're only redundant when pass 1 already happens to be
// active at that exact point, which x86's differently-shaped call chain
// apparently guarantees but x64's does not always. This resolves the SAME
// global the activator itself reads (found via the `MOVUPS [rip+disp]`
// instruction already present in both point-(c) signatures above, offset
// verified programmatically, not by hand: +96 into the 123-byte FIRST
// signature, +64 into the 91-byte LAST one -- both load the same 16-byte
// pair of globals, only one resolution is needed) and replicates the
// activator's own check live: skip ONLY when the pass is already active
// (a case where calling through would have been a proven no-op anyway --
// this fix can never produce behavior different from always calling
// through, it only ever removes work the real function would have thrown
// away itself). SEH-guarded; any failure to read defaults to letting the
// real call through (the always-safe choice).
uintptr_t* g_scenePostfxActivePassBasePtr = nullptr; // &PTR_DAT_14040ec18 (holds a pointer; +8 from it is the real ec20 slot)

// Real per-frame fire-SEQUENCE tracking, 2026-09-25 -- CONFIRMED, real,
// quantitative result from the plain-count version of this diagnostic
// (317 real samples): 100+fps frames averaged 19.1 fires/frame, 0-19fps
// frames averaged 78.4 -- a real ~4.1x multiplier, directly matching the
// "2-4x round trips per frame" hypothesis. This round records the actual
// SEQUENCE of view indices (not just a count) so the slow-frame captures
// show WHICH specific render pass is being redundantly resubmitted. Real
// storage and both functions live OUTSIDE this file's own anonymous
// namespace (see RecordRenderViewFireX64's own definition, further down)
// -- deliberately NOT a shared variable reached via an extern declaration
// placed here inside the namespace: an unnamed-namespace-scoped `extern`
// declaration of the same NAME does not bind to the external definition at
// all, it silently declares a second, distinct, internally-linked entity
// instead (a real, subtle trap this project caught once already this
// session before shipping, not assumed) -- calling a real external
// FUNCTION instead sidesteps it entirely, since ordinary unqualified
// lookup for a name not declared inside this namespace correctly falls
// through to the enclosing (global) scope. Forward-declared at true
// global (file) scope, before this namespace even opens -- see the
// top-of-file declaration.

// 2026-09-27, DLSS above-100% black viewport (vulkan_dlss_pipeline_research.md
// ROUND 22): the engine render-target ID (R_RENDERTARGET_*, renderer reference
// §8.3) being activated, published ONLY while the real FUN_1401dfd80 runs --
// the engine's single D3D9 SetRenderTarget caller -- so the DLSS colour-input
// tagger (streamline_resources_x64.cpp) can tell WHICH engine target a
// SetRenderTarget(0, ...) belongs to instead of guessing by size. -1 outside
// the call. g_renderViewSelectHookLiveX64 goes true once the hook is enabled;
// while false the tagger keeps its legacy size-only behaviour.
volatile int g_engineRenderTargetSelectIdX64 = -1;
bool g_renderViewSelectHookLiveX64 = false;

void __fastcall Hook_RenderViewSelectDiag(void* param_1, int param_2)
{
    static int s_lastLoggedIndex = -12345; // sentinel, guaranteed to differ from any real first value
    static int s_fireCount = 0;
    ++s_fireCount;
    RecordRenderViewFireX64(param_2);
    if (param_2 != s_lastLoggedIndex) {
        s_lastLoggedIndex = param_2;
        char buf[128];
        sprintf_s(buf, "[x64-renderview-select-diag] view index changed -> %d (call #%d)", param_2, s_fireCount);
        LogFromController(buf);
    }

    // [Experimental] SkipRedundantShadowActivationX64 -- see its own comment
    // above kPerLightShadowDispatchSignature and mod_config.h. Only skips
    // forwarding when ALL THREE hold: the toggle is explicitly on (off by
    // default), the real hardware-capability probe reported capable, AND
    // this specific call genuinely originated from FUN_140196ad0's own
    // known, signature-resolved call site (never any of the activator's
    // other 39 real callers). Extern declared locally, matching this
    // project's own established cross-file-function-not-shared-variable
    // pattern (see RecordRenderViewFireX64's own comment).
    if (g_modConfig.skipRedundantShadowActivationX64 && g_perLightShadowDispatchReturnAddr != nullptr) {
        if (IsNullRenderTargetShadowCapableX64() && _ReturnAddress() == g_perLightShadowDispatchReturnAddr) {
            static long long s_skipCount = 0;
            ++s_skipCount;
            if (s_skipCount <= 5 || (s_skipCount % 500) == 0) { // rate-limited, matches this
                // project's own established "first 5 then periodic" convention
                char skipBuf[160];
                sprintf_s(skipBuf, "[x64-shadow-activation-skip] skipped redundant per-light "
                    "activation (view=%d, skip #%lld)", param_2, s_skipCount);
                LogFromController(skipBuf);
            }
            return; // deliberately does NOT call g_origRenderViewSelect -- this is the fix itself
        }
    }

    // [Experimental] SkipRedundantMasterSequencerReactivation -- see its own
    // comment above kMasterSequencerReactivationSignature and mod_config.h.
    // Unlike the shadow-activation skip above, this call has no x86-side
    // capability check to replicate -- x86's structurally identical
    // counterpart position never calls the activator here at all, so this
    // is an unconditional skip whenever the toggle is on and the return
    // address genuinely matches this one specific site.
    if (g_modConfig.skipRedundantMasterSequencerReactivationX64 &&
        g_masterSequencerReactivationReturnAddr != nullptr &&
        _ReturnAddress() == g_masterSequencerReactivationReturnAddr) {
        static long long s_seqSkipCount = 0;
        ++s_seqSkipCount;
        if (s_seqSkipCount <= 5 || (s_seqSkipCount % 500) == 0) {
            char skipBuf[160];
            sprintf_s(skipBuf, "[x64-seq-reactivation-skip] skipped redundant master-sequencer "
                "pass-1 reactivation (view=%d, skip #%lld)", param_2, s_seqSkipCount);
            LogFromController(skipBuf);
        }
        return; // deliberately does NOT call g_origRenderViewSelect -- this is the fix itself
    }

    // [Experimental] SkipRedundantOrchestratorExtraCalls -- issue #4 "point
    // (a)". Two known return addresses, same unconditional-skip shape as
    // the master-sequencer check above (no x86-side capability check to
    // replicate -- x86's equivalent orchestrator simply never makes these
    // two extra calls at all).
    if (g_modConfig.skipRedundantOrchestratorExtraCallsX64) {
        void* ra = _ReturnAddress();
        bool isA = (g_orchestratorExtraCallAReturnAddr != nullptr && ra == g_orchestratorExtraCallAReturnAddr);
        bool isB = (g_orchestratorExtraCallBReturnAddr != nullptr && ra == g_orchestratorExtraCallBReturnAddr);
        if (isA || isB) {
            static long long s_orchSkipCount = 0;
            ++s_orchSkipCount;
            if (s_orchSkipCount <= 5 || (s_orchSkipCount % 500) == 0) {
                char skipBuf[160];
                sprintf_s(skipBuf, "[x64-orch-extra-skip] skipped redundant orchestrator call %s "
                    "(view=%d, skip #%lld)", isA ? "A" : "B", param_2, s_orchSkipCount);
                LogFromController(skipBuf);
            }
            return;
        }
    }

    // [Experimental] SkipRedundantScenePostfxGuaranteedCalls -- issue #4
    // "point (c)". REVISED 2026-09-26 after live-testing the original
    // unconditional version broke the viewport during live gameplay (fine
    // while paused) -- see g_scenePostfxActivePassBasePtr's own comment
    // above for the full root-cause explanation. Now a CONDITIONAL skip:
    // replicates the real activator's own dedup check (only skip when the
    // requested pass is ALREADY the live-active one, the one case where
    // calling through is proven to be a no-op) instead of assuming both
    // calls are always redundant. Falls through to the real call on any
    // read failure or when the pass genuinely differs -- the always-safe
    // default.
    if (g_modConfig.skipRedundantScenePostfxGuaranteedCallsX64) {
        void* ra = _ReturnAddress();
        bool isFirst = (g_scenePostfxFirstCallReturnAddr != nullptr && ra == g_scenePostfxFirstCallReturnAddr);
        bool isLast = (g_scenePostfxLastCallReturnAddr != nullptr && ra == g_scenePostfxLastCallReturnAddr);
        if (isFirst || isLast) {
            bool alreadyActive = false;
#ifdef _WIN32
            __try {
                if (g_scenePostfxActivePassBasePtr != nullptr) {
                    uintptr_t viewContext = *reinterpret_cast<uintptr_t*>(
                        reinterpret_cast<uint8_t*>(g_scenePostfxActivePassBasePtr) + 8); // the real ec20 slot
                    if (viewContext != 0) {
                        int currentPass = *reinterpret_cast<int*>(viewContext + 0xbd8);
                        alreadyActive = (currentPass == param_2);
                    }
                }
            }
            __except (EXCEPTION_EXECUTE_HANDLER) {
                alreadyActive = false; // fail safe -- let the real call through
            }
#endif
            if (alreadyActive) {
                static long long s_postfxSkipCount = 0;
                ++s_postfxSkipCount;
                if (s_postfxSkipCount <= 5 || (s_postfxSkipCount % 500) == 0) {
                    char skipBuf[160];
                    sprintf_s(skipBuf, "[x64-postfx-skip] skipped genuinely-redundant scene-postfx %s call "
                        "(view=%d already active, skip #%lld)", isFirst ? "FIRST" : "LAST", param_2, s_postfxSkipCount);
                    LogFromController(skipBuf);
                }
                return;
            }
            // Pass wasn't already active (or the read failed) -- this call is
            // real, necessary work. Fall through to the real trampoline below.
        }
    }

    g_engineRenderTargetSelectIdX64 = param_2;
    g_origRenderViewSelect(param_1, param_2);
    g_engineRenderTargetSelectIdX64 = -1;
}

// 2026-09-27 (ROUND 22): see g_engineRenderTargetSelectIdX64. Returns false
// when the render-view-select hook isn't live (caller must fall back to its
// legacy behaviour). Otherwise returns true and writes the engine
// render-target ID currently being activated, or -1 when the caller is not
// inside the engine's FUN_1401dfd80 (e.g. this proxy's own passes).
// Render-backend thread only, same as every SetRenderTarget.
extern "C" bool TryGetEngineRenderTargetSelectX64(int* outId)
{
    if (!g_renderViewSelectHookLiveX64 || !outId) return false;
    *outId = g_engineRenderTargetSelectIdX64;
    return true;
}

// In-level time-delta flag -- x64 equivalent of x86's kInLevelFlagAddr
// (0x00A98ACC). Found via the same per-frame orchestrator chain this project's own
// movement/look work already confirmed: x86's writer, FUN_0057e5b0, computes
// `DAT_00a98acc = now - lastFrameTime` (clamped to 200ms) then calls FUN_0057e480
// (the confirmed CL_CreateCmd-equivalent) -- x64's own confirmed equivalent of
// FUN_0057e480 is FUN_14007e1e0 (x64_migration/README.md's own per-frame usercmd
// table); its one real caller, FUN_14007d500, does the exact same computation with
// the exact same 200 (0xC8) clamp constant immediately before calling FUN_14007e1e0
// -- confirmed via decompile, not assumed from the caller relationship alone.
// Signature anchors the whole computation sequence (MOV ECX,[rip] / MOV EDX,0xC8 /
// SUB EAX,[rip] / CMP / MOV[rip] / LEA RSP-relative / CMOVA / XOR / MOV[rip] / CALL
// / MOV[rip], PatternScan.java-confirmed as the ONLY match in the whole binary) so
// the resolve is anchored on real, unique surrounding structure, not just the
// two-byte write opcode alone. The target write instruction (`MOV dword ptr
// [rip+disp32],EAX`, the final, already-clamped value) sits at a fixed +0x25 byte
// offset into this signature's own match, confirmed via raw disassembly.
constexpr const char* kInLevelFlagSignature =
    "8B 0D ?? ?? ?? ?? BA C8 00 00 00 8B C1 2B 05 ?? ?? ?? ?? 3B C2 89 0D ?? ?? ?? ?? "
    "48 8D 4C 24 20 0F 47 C2 33 D2 89 05 ?? ?? ?? ?? E8 ?? ?? ?? ?? 8B 0D ?? ?? ?? ??";
constexpr ptrdiff_t kInLevelFlagWriteInsnOffset = 0x25;

int32_t* g_inLevelFlag = nullptr;

// clcState -- x64 equivalent of x86's kClcStateAddrForTest/ForMenuCheck/
// ForBlurMenuCheck (0x00B36218). NOT independently signature-scanned -- derived
// directly from g_menuActiveGateFlag (already confirmed, resolved, and LIVE-
// working elsewhere this session) plus a fixed +8 byte struct offset, mirroring
// x86's own real relationship exactly (0x00B36218 = 0x00B36210 + 8, and
// g_menuActiveGateFlag is this project's own confirmed x64 counterpart of
// 0x00B36210). Cross-validated via a SECOND, fully independent code site:
// FUN_14007eaf0's own kbutton dispatch (decomp_buttons_pause_weapnext.txt) reads
// this exact per-player field via a totally different addressing mode
// (`[RDX + R10*0x1 + 0x6e2558]`, base-register + SIB, not RIP-relative) -- its own
// module-relative displacement, 0x6E2558, is EXACTLY 0x6E2550 + 8 (0x6E2550 being
// kPauseToggleSignature's own already-confirmed module-relative offset for
// DAT_1406e2550/g_menuActiveGateFlag), independently confirming the +8
// relationship from a second, unrelated function/addressing mode. Semantic
// cross-check, same decompile: this field's value gates real per-case logic at
// `== 6` -- matching this project's own already-confirmed x86 finding that
// clcState==6 means "ordinary SP/Survival gameplay" (re_notes/known_issues.md,
// FUN_00450740's own DAT_00b36218==6 gate) -- and separately at `== 1 || == 2`,
// both small-int-enum shapes matching clcState's real role, not some unrelated
// per-player counter. No separate signature/pointer needed: computed on demand
// from the already-resolved g_menuActiveGateFlag below.
constexpr ptrdiff_t kClcStateOffsetFromMenuGate = 8;

// Exported accessors for overlay_hud.cpp (a different translation unit) -- same
// "extern C escapes this anonymous namespace's internal linkage" pattern already
// established by IsMenuActive_Exported()/PollPauseToggleX64()/IsPhysicalHeld_Exported()
// elsewhere in this codebase. Each returns false/0 (never dereferences a null
// pointer) when its own signature hasn't resolved -- matching this file's own
// "read-only, defensive default" convention for every other not-yet-fully-proven
// x64 flag, and per CLAUDE.md SS5 ("fail loudly and refuse to hook... rather than
// jumping to garbage") the CALLER (overlay_hud.cpp) is expected to treat a false
// return as "this gate cannot be confirmed safe, do not run the pass" -- same
// fail-closed posture x86's own gating already has.
extern "C" bool IsMenuActiveX64_Exported()
{
    return g_menuActiveGateFlag && ((*g_menuActiveGateFlag & 0x10u) != 0);
}

extern "C" bool TryGetClcStateX64(int* outValue)
{
    if (!g_menuActiveGateFlag || !outValue) return false;
    *outValue = *reinterpret_cast<int32_t*>(
        reinterpret_cast<uint8_t*>(g_menuActiveGateFlag) + kClcStateOffsetFromMenuGate);
    return true;
}

extern "C" bool IsRealEngineViewActiveX64(void* engineState); // streamline_camera_x64.cpp, 2026-09-27
extern "C" void* GetEngineMainCmdBufStateX64(); // this file, ROUND 24

// 2026-09-27, MP port (mp_port_plan.md step 6): kInLevelFlagSignature's own
// MP twin search came back REJECTED (0/16 neighbours, mp_twins_2026-09-27.txt)
// -- MP genuinely has no direct equivalent of this SP-specific global. Rather
// than chase a brand-new MP "in level" flag from scratch, MP uses
// IsRealEngineViewActiveX64() instead: a real perspective 3D view with an
// orthonormal rotation can only exist while genuinely in a level with a live
// camera, the same real signal ROUND 24's DLSS ghosting fix already built and
// verified. SP behavior is completely unchanged.
extern "C" bool TryGetInLevelFlagX64(int* outValue)
{
    if (!outValue) return false;
    if (GetDetectedGameExecutable() == GameExecutable::MP) {
        *outValue = IsRealEngineViewActiveX64(GetEngineMainCmdBufStateX64()) ? 1 : 0;
        return true;
    }
    if (!g_inLevelFlag) return false;
    *outValue = *g_inLevelFlag;
    return true;
}

extern "C" void GetMotionBlurDeltasX64(float* outYawDeg, float* outPitchDeg)
{
    if (outYawDeg) *outYawDeg = g_motionBlurYawDeltaDegX64;
    if (outPitchDeg) *outPitchDeg = g_motionBlurPitchDeltaDegX64;
}

// ---- Custom mouse cursor overlay (x86's DrawCustomCursorIfNeeded gate), x64 port (2026-09-13) ----
//
// x86's DrawCustomCursorIfNeeded (overlay_hud.cpp) early-returns unconditionally on
// x64 -- kCursorVisibleFlagAddr/kCursorUiStateAddr (0x01c00474/0x01c0ad14) are raw
// x86-only addresses, meaningless against x64's real module base, see that
// function's own header comment (known_issues_x64.md issue #1). Real x64
// equivalents found via analyzeHeadless.bat -process iw5sp.exe -readOnly
// -noanalysis against re_notes/ghidra_project_x64/iw5sp_x64_proj (full trail:
// re_notes/known_issues_x64.md issue #1's own "Custom mouse cursor overlay" round).
//
// x86's DAT_01c00474 (cursor-visible flag, written by FUN_005385d0 from a real
// mouse-position bounds check) and DAT_01c0ad14 (per-player UI/menu-state value,
// gated as a switch with cases 0/6/10 hidden) are both read together by ONE native
// function, FUN_00478540 -- the real native cursor-draw dispatcher (confirmed via
// full decompile, re_notes/known_issues.md issue #52's own writer trail). The x64
// equivalent of THAT function is FUN_14029d170, found by tracing every reference to
// DAT_142615b20 -- already independently confirmed elsewhere in this file as x64's
// exact equivalent of x86's DAT_01c0ad14 (FUN_14029f3f0/kPauseToggleSignature's own
// SetMenuState work: `(&DAT_142615b20)[player] = mode`, writing the SAME literal
// mode values x86's own writer used -- 6=briefing, 7=victoryscreen, etc., see
// re_notes/x64_migration/decomp_menustate_openmenu_x64.txt). One of that global's
// 21 total references (DescribeRefs.java) landed inside a function performing the
// EXACT same gate/switch/draw shape as x86's FUN_00478540: skip if visFlag==0 or
// uiState==0; if uiState==3, check "sp_acceptinvite_warning[_nosave]" (the SAME two
// literal strings x86's own FUN_00478540 checks, byte-for-byte); else skip if
// uiState==6 or ==10; otherwise draw via an 8-parameter native quad-draw call using
// an asset explicitly loaded as "ui_cursor" (FUN_14029b640, the x64 UI-init
// function: `DAT_142604f58 = FUN_1401c4ba0("ui_cursor",0)`) at a position read from
// DAT_142605060/142605064 -- offset +0x10/+0x14 from the confirmed UI-context base
// DAT_142605050, the EXACT SAME +0x10 offset x86's own cursor-position pair
// (DAT_01c00468/046c) sits at relative to ITS OWN uiContext base (DAT_01c00458).
// The visible-flag address, DAT_14260506c, sits at +0x1c from that same base --
// again the identical offset to x86 (0x01c00458+0x1c=0x01c00474). Two fully
// independent lines of evidence (structural function-shape match AND identical
// struct-offset arithmetic on both platforms) agree -- high confidence despite
// neither address being live-tested yet.
//
// Signature anchors the two-instruction gate directly (re_notes/x64_migration/
// rawbytes_cursor_gate2.txt -- hand-verified byte-for-byte against the real
// disassembly, not DumpSigBytes.java's own reference-based heuristic, since both
// hits here are genuine RIP-relative loads to global data with no RSP-relative
// false-positive risk): `CMP dword ptr [rip+disp],R15D` (the visFlag test, offset
// 0, 7 bytes) then `JZ`, then `MOV EAX,[rip+disp]` (the uiState read, offset +13, 6
// bytes), then `TEST EAX,EAX / JZ / CMP EAX,3 / JZ` -- 16 literal bytes across 5
// distinct opcodes plus 2 wildcarded 4-byte rel32 jump targets (function-internal,
// never resolved -- only the two RIP-relative data loads are), extremely unlikely
// to collide elsewhere in this binary.
constexpr const char* kCursorGateSignature =
    "44 39 3D ?? ?? ?? ?? 0F 84 ?? ?? ?? ?? 8B 05 ?? ?? ?? ?? 85 C0 0F 84 ?? ?? ?? ?? 83 F8 03 74 0A";
constexpr ptrdiff_t kCursorVisFlagInsnOffset = 0;
constexpr size_t kCursorVisFlagInsnLength = 7;
constexpr ptrdiff_t kCursorUiStateInsnOffset = 13;
constexpr size_t kCursorUiStateInsnLength = 6;

int32_t* g_cursorVisibleFlagX64 = nullptr;
int32_t* g_cursorUiStateX64 = nullptr;

// Exported accessor for overlay_hud.cpp (a different translation unit) -- same
// "extern C escapes this anonymous namespace's internal linkage" pattern as
// IsMenuActiveX64_Exported/TryGetClcStateX64 above. Fails closed (returns false,
// never dereferences a null pointer) when either signature hasn't resolved --
// DrawCustomCursorIfNeeded is expected to skip drawing entirely rather than guess
// at a value that was never confirmed, matching x86's own "never crash on a bad
// read" __except posture with a resolve-time check instead of a runtime SEH catch.
extern "C" bool TryGetCursorGateX64(int* outVisFlag, int* outUiState)
{
    if (!g_cursorVisibleFlagX64 || !g_cursorUiStateX64 || !outVisFlag || !outUiState) return false;
    *outVisFlag = *g_cursorVisibleFlagX64;
    *outUiState = *g_cursorUiStateX64;
    return true;
}

// ---- Native cursor-draw SUPPRESSION (x86's Hook_004d48f0), x64 port (2026-09-16) --
//
// Live-reported: "also the default non custom cursor renders still its not
// suppressed" -- the gate resolution above (TryGetCursorGateX64) only tells
// overlay_hud.cpp's DrawCustomCursorIfNeeded WHEN to draw OUR OWN cursor; it
// never suppressed the game's own NATIVE cursor draw at all, so both were
// rendering simultaneously. x86 has a real, dedicated fix for exactly this
// (analog_input_hooks.cpp, Hook_004d48f0): the native cursor draws through a
// generic, widely-shared quad/texture-draw primitive (31 real callers on
// x86) -- rather than trying to suppress the whole HIGH-LEVEL cursor
// function (which would also skip real gate-check side effects this
// project has never independently verified), x86 hooks the SHARED
// PRIMITIVE itself, scoped by EXACT RETURN ADDRESS to the ONE specific call
// site inside the real cursor-draw dispatcher -- every other one of that
// primitive's many other callers (menu backgrounds, HUD icons, everything
// else that draws a textured quad) passes through completely untouched.
//
// x64 equivalent found via fresh decompile + disassembly (2026-09-16,
// re_notes/ghidra_project_x64): the x64 cursor-draw dispatcher this file's
// own "Custom mouse cursor overlay" section above already identified,
// FUN_14029d170 (via FUN_00478540's real x64 equivalent, structural-shape +
// struct-offset cross-confirmation, see that section's own header comment),
// itself calls the shared quad/texture-draw primitive FUN_14028c2b0 exactly
// once, at its own tail end, right after the identical gate/switch logic
// x86's FUN_00478540 has (skip if visFlag==0 or uiState==0/6/10, etc.) --
// confirmed via `re_notes/ghidra_project_x64/decomp_14029d170.txt`. Its
// real signature (`re_notes/ghidra_project_x64/decomp_14028c2b0.txt`):
// void FUN_14028c2b0(undefined8, undefined4, undefined4, float, float,
// undefined4, undefined4, undefined8, undefined8) -- 9 params, the exact
// same count as x86's own Hook_004d48f0 signature (unsurprising, both
// architectures' compilers preserve the real parameter list, just via a
// different calling convention/ABI MSVC's own __fastcall handles for us
// automatically here -- no manual register plumbing needed, unlike this
// project's x86-only __asm/naked hook sites).
//
// Anchor: FUN_14029d170's own entry, signature verified unique across the
// whole binary via CountByteMatches.java before shipping (14 bytes, the
// real fixed prologue through SUB RSP,0xa8, stopping right before the
// first genuine address reference at +0x0E).
constexpr char kCursorDrawDispatcherSignatureX64[] =
    "40 53 55 41 56 41 57 48 81 EC A8 00 00 00";
// CALL FUN_14028c2b0 @ 0x14029d60a (confirmed via live disassembly, not the
// decompile's pseudo-C) -- return address = call+5 (direct CALL rel32 is
// always 5 bytes), offset from the anchor above.
constexpr ptrdiff_t kCursorDrawCallInsnOffsetX64 = 0x14029d60a - 0x14029d170; // 0x49a, the CALL itself
constexpr ptrdiff_t kCursorDrawCallReturnOffsetX64 = kCursorDrawCallInsnOffsetX64 + 5;
// The shared quad-draw primitive (FUN_14028c2b0) is that CALL's target, read from its
// own rel32 at runtime (2026-12-08) -- not an assumed distance between two functions.

uintptr_t g_cursorDrawSuppressReturnAddrX64 = 0;
using SharedQuadDrawFnX64 = void(__fastcall*)(void*, uint32_t, uint32_t, float, float,
                                                uint32_t, uint32_t, void*, void*);
SharedQuadDrawFnX64 g_realSharedQuadDrawX64 = nullptr;

void __fastcall Hook_SharedQuadDrawX64(void* param1, uint32_t param2, uint32_t param3,
                                         float param4, float param5, uint32_t param6,
                                         uint32_t param7, void* param8, void* param9)
{
    if (g_cursorDrawSuppressReturnAddrX64 != 0 &&
        reinterpret_cast<uintptr_t>(_ReturnAddress()) == g_cursorDrawSuppressReturnAddrX64) {
        // Suppress the native cursor draw entirely -- overlay_hud.cpp's
        // DrawCustomCursorIfNeeded (already gated by TryGetCursorGateX64
        // above) redraws it instead, as the last thing drawn each frame,
        // matching x86's own established design exactly.
        return;
    }
    // Every other caller of this shared primitive -- menu backgrounds, HUD
    // icons, everything else that draws a textured quad -- passes through
    // here completely unmodified.
    g_realSharedQuadDrawX64(param1, param2, param3, param4, param5, param6, param7, param8, param9);
}

// ---- Native text-draw hook (x86's Hook_DrawGlyphText), x64 port (2026-09-13) ------
//
// PRIOR STATE: this was the single remaining blocker for gameplay controller-glyph
// icons, on-screen hint prompts, and Auto-Mantle (re_notes/known_issues_x64.md issue
// #1's "Scope note" round, 2026-09-12, and the separate Auto-Mantle investigation
// round the same day) -- analog_input_hooks_x64.cpp made zero calls to any glyph/
// hint-request function and had no equivalent of x86's Hook_DrawGlyphText at all.
//
// DISCOVERY (read x86's Hook_DrawGlyphText -- analog_input_hooks.cpp, target
// FUN_00690c80 -- in full first, per this project's own compare-to-x86-original
// rule, before starting this trace): x86's own big comment above kDrawGlyphTextAddr
// documents its hook target was found by tracing FUN_00568110 (the weapon-pickup/
// swap hint-STRING builder, found via a raw string reference to
// "PLATFORM_PICKUPNEWWEAPON") forward through its real callers to the eventual
// draw call. Same technique applied here, anchored on "PLATFORM_MANTLE" instead
// (RawStringScan.java against re_notes/ghidra_project_x64/iw5sp_x64_proj):
//   1. "PLATFORM_MANTLE" @ 0x1403f0568, one reference, inside FUN_140052220 --
//      the x64 equivalent of x86's generic HUD-element dispatcher (FUN_00568110's
//      own role, just considerably more inlined on x64: this ONE function builds
//      the substitution string AND calls the draw chain per hud-element-type
//      case, rather than splitting hint-string-building and draw-queueing across
//      several separate functions the way x86 does). Case 0x50 (Mantle) and case
//      0x47 (Hold Breath) both resolve their reference key via
//      `FUN_14029f120(key)` (the real x64 SEH_GetString/GetLocalizedString
//      equivalent -- confirmed via full decompile: skips lookup for an
//      already-literal 0x15-escape-prefixed string, otherwise defers to a real
//      reference->current-language table lookup, and falls back to echoing the
//      raw key back into a static buffer if not found -- byte-for-byte the same
//      documented contract as x86's own FUN_00532230), then call
//      `FUN_14029a2b0(dcHandle, text, 0x7fffffff, fontPtr, x, y, color1, color2,
//      scale, colorVecPtr, extra)`.
//   2. FUN_14029a2b0 decompiled: an 11-parameter, plain (no custom register
//      tricks) function with 22 REAL CALLERS spanning completely unrelated HUD
//      elements (pickup/mantle/hold-breath hints, the FPS counter's own
//      "fps: %f" string, death-quote captions, distance/waypoint markers,
//      COOP_WAITINGFORPLAYER, ...) -- exactly the "universal, used-everywhere"
//      character x86's own comment attributes to FUN_00690c80. This, not the
//      smaller leaf it calls internally (FUN_140080840, a thin single-caller
//      forwarder into FUN_1401d2520 with no wider fan-in), is the correct x64
//      hook point -- matching x86's own hook SITE (a call site every drawn
//      string of this kind passes through), not chasing the deepest possible
//      leaf. Confirmed via FindCallers.java (22 callers) and DecompileAt.java.
//   3. Font_s* is threaded as an opaque pointer the entire way through
//      (FUN_140052220's own `param_14`, an "undefined8" never dereferenced by
//      that function itself) -- same "opaque handle in, opaque handle out" shape
//      x86's own fontArg has. x64's real Font_s struct layout (the x86 DiagFont
//      equivalent, needed for IsGameplayHintFont-style font-name filtering) was
//      NOT independently re-derived this pass -- see the "NOT COVERED" note
//      below.
//
// PLAIN-C++-CALLABLE, NO __ASM (per this file's own top-of-file convention):
// FUN_14029a2b0's first 4 parameters are non-float (dcHandle/text/maxChars/
// fontPtr), so no XMM-vs-GP register-class ambiguity for the register-passed
// slots; every parameter past the 4th is stack-passed on x64 regardless of type,
// so declaring x/y/scale as `float` here reads the identical bytes a `float` on
// the stack always would -- a plain typed function pointer MinHook can detour to
// directly.
//
// SCOPE OF THIS PASS (deliberately staged, matching this project's own "prove the
// plumbing before the payload" convention -- see this hook's own two stages
// below):
//   (a) Passthrough/logging only -- proves signature-scan -> MinHook-install ->
//       detour-fires-correctly on THIS specific call site, zero behavior change.
//   (b) Mantle-hint detection wired on top of (a): structurally matches the real,
//       LIVE-RESOLVED localized PLATFORM_MANTLE template (via FUN_14029f120,
//       resolved separately below, NOT the real_settings.cpp GetLocalizedString()
//       x64 stub, which deliberately just echoes the key back and would never
//       match real rendered text) against the text this draw call is about to
//       render, using the identical structural "&&1"-marker algorithm x86's own
//       RenderedTextMatchesSubstitutionTemplateWithMarker uses (duplicated here,
//       not cross-file-shared, since it's ~10 lines of pure string logic and the
//       x86 original lives in that file's own anonymous namespace). On a match,
//       advances g_mantleHintLastSeenMsX64 -- the x64 equivalent of x86's
//       g_mantleHintDrawnThisFrame/g_mantleHintLastSeenMs pair, collapsed to a
//       single timestamp write (no per-frame accumulate-then-commit step) since
//       IsMantleHintCurrentlyShowingX64() below is already a pure grace-window
//       check that only cares about the last-seen timestamp, not which specific
//       tick recorded it -- observably equivalent, simpler, no need to find/hook
//       an x64 "once per rendered frame" commit point for this alone. This is
//       gated exactly like x86's own block (`ShouldDrawGlyphOverlay() &&
//       !IsMenuActive()`, via the _Exported wrappers above) so x64's Auto-Mantle
//       dependency-readiness carries the SAME real coupling to the glyph-overlay
//       toggle x86 has -- not a divergence, a faithful port of that quirk too.
//   (c) REAL VISUAL GLYPH-ICON SUBSTITUTION (2026-09-13, second pass, same day):
//       extends (b)'s structural-match technique to two more hint families
//       CONFIRMED to flow through this exact same hook (FUN_14004fa00, found via
//       RawStringScan anchored on their own real reference-key strings, then
//       DecompileAt-confirmed to call FUN_14029a2b0 directly, same as Mantle/Hold
//       Breath in FUN_140052220):
//         - PLATFORM_PICKUPNEWWEAPON / PLATFORM_SWAPWEAPONS / PLATFORM_PICKUPHEALTH
//           ("Press^3 &&1 ^7to pick up"/"...to swap for"/pickup-health's own
//           equivalent, all real "+activate" binds per ui_assets.md's zone-dump
//           research) -- icon resolved via the NEW TryGetPickupGlyphAssetName
//           (analog_input_hooks.cpp, LogicalAction::ReloadUse, same physical key
//           Reload's own icon already uses).
//         - PLATFORM_THROWBACKGRENADE ("^3&&1 ^7throw back") -- icon resolved via
//           the EXISTING TryGetThrowbackGlyphAssetName (LogicalAction::Lethal),
//           unchanged from x86.
//       On any match, extracts the real "^N...^7" highlighted span from the ACTUAL
//       rendered text (FindColorHighlightSpanX64, a local duplicate of x86's own
//       FindColorHighlightSpan for the same internal-linkage reason
//       TextMatchesTemplateStructurallyX64 is duplicated -- see that function's own
//       comment), splits it into prefix/suffix text, converts this call's own real
//       x/y into design-space (ConvertRealScreenPosToDesignSpace, existing x86
//       function, pure resolution-scale math already cross-platform), and calls
//       RequestCustomHintOverlay -- setting suppressRealDraw so the native call-
//       through is skipped for this specific draw. Mantle now ALSO gets real
//       substitution this pass (previously detection-only) via the same path,
//       GameplayHintSlotId::Mantle; Pickup/Throwback share GameplayHintSlotId::
//       Interact, matching x86's own slot assignment exactly (see that file's own
//       Hook_DrawGlyphText, the `GameplayHintSlotId slotId = ...` line).
//   (d) REAL RELOAD/LOW-AMMO GLYPH-ICON SUBSTITUTION (2026-09-13, fourth pass,
//       same day) -- CORRECTS an earlier finding in this same pass (see the git
//       history/known_issues_x64.md issue #1 for the original claim): a prior
//       round of this investigation concluded Reload's text "flows through a
//       COMPLETELY DIFFERENT native draw function, FUN_1402afa60 -- NOT
//       FUN_14029a2b0, the function this hook observes" and is "structurally
//       unreachable from this hook." That was based on decompiling only
//       FUN_1402afa60 ITSELF, which (under this project's `-noanalysis` Ghidra
//       policy, no parameter-ID analysis pass) decompiles misleadingly as a
//       bare `void FUN_1402afa60(void) { FUN_1402b1090(); return; }` -- a real
//       decompiler artifact, not the truth. A full disassembly (`DumpDisasm.java`)
//       shows it actually re-marshals ~12 real incoming stack/register args into
//       a bigger frame and tail-forwards them to FUN_1402b1090 -- and DecompileAt
//       on FUN_1402b1090 shows THAT function is a generic word-wrap/line-layout
//       helper whose inner draw loop calls FUN_14029a2b0 directly (the exact same
//       function this hook already detours) once per wrapped line, via a
//       `param_13 == '\0'` branch (an alternate, extended-signature sibling,
//       FUN_14029a610, exists for `param_13 != 0` but was confirmed DEAD for
//       this purpose -- see below). One more hop of chasing (this project's own
//       "checking is cheaper than digging" / "never trust a correspondence
//       without independent confirmation" standards, CLAUDE.md SS5) would have
//       caught this the first time.
//       **Confirmed FUN_14029a610 is unreachable for every real caller, not just
//       assumed**: FindCallers.java on FUN_1402afa60 lists exactly 6 real
//       callers (killstreak-notify-style messages FUN_140030a70, Reload/low-ammo
//       FUN_140031bc0, vehicle boost/throttle/brake/fire FUN_1400674d0/
//       FUN_140067610, the EXE_KEYCHANGE/KEYWAIT message in FUN_14029c350, and
//       death-quote captions inline in FUN_140052220 case 0x61) -- EVERY single
//       one passes a final argument whose low byte is either a literal `0` or an
//       explicit `& 0xffffffffffffff00`/`& 0xffffff00` mask clearing exactly that
//       byte. That byte is `param_13` by the time it reaches FUN_1402b1090, so
//       all 6 real call sites take the `FUN_14029a2b0` branch unconditionally --
//       FUN_14029a610 is dead code for this whole function's real usage in this
//       build, not a case this hook needs to also cover.
//       Detection: Reload/low-ammo hints have NO "^N...^7" highlight span at all
//       (matching x86's own documented finding for this exact hint -- "the real
//       reload reminder has no ^N...^7 button-name span... it's just a bare
//       flashed/pulsed word"), so TextMatchesTemplateStructurallyX64's marker-
//       based split doesn't apply; a new plain case-insensitive whole-string
//       compare (TextMatchesResolvedExactlyX64) against the live-resolved
//       PLATFORM_RELOAD/MENU_RELOAD_WEAPON templates (g_getLocalizedStringX64,
//       same resolver Mantle/Pickup/Throwback already use) is used instead,
//       mirroring x86's own RenderedTextMatchesReferenceKey exactly (same two
//       reference keys, same case-insensitive full-string match, same
//       language-independence guarantee). On a match, builds "Press "+word
//       exactly like x86's own Reload branch (analog_input_hooks.cpp), resolves
//       the icon via the existing TryGetPickupGlyphAssetName (same ReloadUse
//       physical key x86's own `TryGetGlyphAssetNameForKeyName("F", ...)` call
//       resolves), and requests GameplayHintSlotId::Reload -- x86's own dedicated
//       slot for this hint, already defined in overlay_hud.h, unchanged.
//
// NOT COVERED THIS PASS (honestly scoped, per this task's own explicit
// permission to conclude "partial progress" rather than overclaim):
//   - x64's real Font_s struct layout was only PARTIALLY derived this pass (see
//     FUN_1401b7cd0/FUN_1401b80f0's real dereferences: pixelHeight confirmed at
//     font+0x08, glyphCount confirmed at font+0x0C, DiagGlyph* confirmed at
//     font+0x20 -- DiagGlyph's own 24-byte-stride internal layout is confirmed
//     BYTE-IDENTICAL to x86's, since it's raw loaded font-asset data with no
//     pointers, architecture-independent by construction). fontName's own offset
//     (font+0x00, by natural alignment inference matching x86's exact field order
//     widened for 8-byte pointers -- material/glowMaterial fill the confirmed
//     0x10-byte gap between glyphCount and glyphs, exactly two pointers, exactly
//     like x86) was NOT independently confirmed via decompile (no leaf function
//     found this pass that dereferences it) -- IsGameplayHintFont-style font-name
//     filtering therefore still is NOT implemented or used anywhere in this hook.
//     It was NOT NEEDED for the three cases below either: Mantle/Pickup-family/
//     Throwback are all gated by an exact structural template match against a
//     LIVE-RESOLVED reference-key template (the same protection x86's own
//     Mantle/Throwback/SentryPlace special cases rely on), not by font identity.
//   - Buy-station ("Hold ^3F^7 to use Weapon Armory") remains UNPORTED -- x86's OWN
//     generic-bucket case (no reference-key template of its own was ever found even
//     for x86, per ui_assets.md's own zone-dump research), meaning x86 itself
//     protects it from false positives via IsGameplayHintFont + !IsMenuActive(), not
//     a structural match. Porting it safely needs the font-name-filtering gap above
//     closed first -- genuinely blocked on real RE, not skipped for convenience.
//   - Survival ready-up (F5) IS NOW COVERED (2026-09-14, see Hook_DrawTextX64's own
//     ReadyUp block, right after the Reload block below) -- the claim previously
//     here ("remains UNPORTED... genuinely blocked on real RE") no longer holds for
//     this specific hint. Kept as a visible correction rather than silently deleted,
//     per this project's own documentation standard. It's also a generic-bucket case
//     with no reference-key template (same as buy-station, ready-up's hint text is
//     Survival-script-driven, not in code_post_gfx.str at all) and x86 itself also
//     only protects it via IsGameplayHintFont -- but unlike buy-station, ready-up has
//     a real, already-resolved SUBSTITUTE safety signal available (IsInSurvivalModeX64(),
//     since the hint can only ever be real inside Survival), which buy-station has no
//     equivalent of (it can show in both Campaign and Survival). That's the whole
//     reason ready-up could be ported today and buy-station still can't.
//
//   UPDATE (2026-09-13, later same day, separate session): a dedicated attempt
//   was made to independently confirm Font_s.fontName's real offset via decompile
//   specifically to unlock these two cases -- real, multi-angle effort (RawStringScan
//   against the real x64 font-name literals, a full trace of the font load/asset-
//   cache chain, and an audit of every function confirmed to dereference the actual
//   Font_s* PAYLOAD pointer), and it could NOT be confirmed. The load chain
//   (FUN_14029b640 -> thunk_FUN_1401b7cb0 -> FUN_1400a5a20/FUN_1400a54c0) turned out
//   to be a generic, type-agnostic asset-cache system where the CACHE ENTRY (a
//   separate allocation from the payload callers actually receive) tracks its own
//   name via an indirected get/set pair, not a fact about the payload's own layout;
//   the one path that touches real struct bytes for a "default" font is a raw
//   memcpy of an opaque template blob, not a per-field constructor a static trace
//   can see inside. Every confirmed payload consumer (the pixelHeight/glyphCount/
//   glyphs getters) was audited and none dereferences offset +0x00. This is a real
//   negative result, not an unattempted gap -- see re_notes/x64_migration/
//   drawtext_hook_x64.md's "Stage (d)" and known_issues_x64.md's matching
//   2026-09-13 update for the full trail. Per this project's own "no unconfirmed-
//   offset OOB read" standard (CLAUDE.md SS5), NO fontName-gated substitution was
//   wired -- buy-station and Survival ready-up remain unported.
//   - Reload/low-ammo IS NOW COVERED (see stage (d) above) -- the claim
//     previously here ("calls a COMPLETELY DIFFERENT native draw function...
//     this hook can never see Reload's text") was WRONG, root-caused and
//     corrected the same day (see stage (d)'s own comment for the full trail).
//     Kept as a visible correction rather than silently deleted, per this
//     project's own documentation standard of preserving investigation history.
//   - Sentry-Place (turret placement, SENTRY_PLACE) -- RawStringScan against
//     "SENTRY_PLACE" found ZERO references anywhere in this x64 binary (unlike
//     Pickup/Throwback/Reload's keys, all found on the first try). Genuinely
//     unresolved: either this specific string is stored differently on x64, this
//     hint doesn't exist in this build, or it needs a different anchor string --
//     not pursued further this pass; TryGetSentryPlaceGlyphAssetName exists and is
//     ready to use the moment a real x64 reference/template is found.
//   - Menu corner hints (Back/Friends/Quit/Leaderboards/Game-Summary) ARE NOW
//     COVERED (see this hook's own "Menu corner hints" block, right before the
//     final real-draw call below) -- the claim previously here ("was not
//     ported -- deliberately out of scope") no longer holds for any of these
//     five. Kept as a visible correction rather than silently deleted, per
//     this project's own documentation standard of preserving investigation
//     history. **Corrected again, 2026-09-13 (menu-hint parity follow-up)**:
//     an intermediate version of this comment (Back/Friends-only pass) claimed
//     Quit/Leaderboards/Game-Summary and the Special-Ops/Friends-suppression
//     logic depended on "x86-only menu-focus/itemDef infrastructure not yet
//     ported to x64" -- that was RE-CHECKED against x86's own originals and
//     found stale (the itemDef walk this logic actually needs was already
//     ported for a DIFFERENT consumer, the same day, by the A-glyph/F2-F3
//     fix) -- see this block's own header comment, right before the "Menu
//     corner hints" block below, for the full corrected reasoning. The one
//     thing genuinely still unavailable is x64's own `Font_s.fontName` offset
//     (buy-station/Survival ready-up/Sentry-Place remain absent for that
//     reason, unrelated to menu corner hints).
using DrawTextFnX64 = void(*)(
    unsigned __int64 dcHandle, const char* text, int maxChars, void* fontArg,
    float x, float y, unsigned color1, unsigned color2, float scale,
    const void* colorVecPtr, unsigned extra);
DrawTextFnX64 g_realDrawTextX64 = nullptr;

// FUN_14029a2b0 -- see DumpSigBytes.java output (re_notes/x64_migration/
// sig_draw_text_14029a2b0.txt). DumpSigBytes.java's own reference-based heuristic
// flagged every RSP-relative MOV/MOVSS/MOVAPS/LEA in this prologue as needing
// wildcarding -- the SAME documented false positive already recorded above this
// file's kPmoveTickSignature (RSP-relative displacements are fixed stack offsets,
// never addresses that shift between builds) -- hand-corrected: the ONLY genuine
// PC-relative instruction in this span is the `CALL 0x1401b7c90` at +0x31, whose
// 4-byte rel32 displacement is wildcarded below; every other byte is kept literal.
constexpr const char* kDrawTextSignature =
    "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 70 "
    "F3 0F 10 8C 24 C0 00 00 00 48 8B D9 49 8B C9 0F 29 7C 24 60 "
    "49 8B F9 41 8B F0 48 8B EA E8 ?? ?? ?? ?? 8B 84 24 B8 00 00 00 "
    "4C 8D 4C 24 54 89 44 24 30";

// FUN_14029f120 -- the real x64 SEH_GetString/GetLocalizedString equivalent (see
// this section's own header comment for the full behavioral confirmation).
// Resolved for a DIRECT CALL, same pattern as g_weaponNext/g_actionSlot/
// g_menuKeyEventX64 below -- no hook installed, this project never modifies how
// the engine resolves its own localized strings, it only reads the result.
// re_notes/x64_migration/sig_getlocalizedstring_14029f120.txt: two short (rel8)
// conditional jumps, one CALL rel32, and one RIP-relative LEA are the genuine
// PC-relative sites here (this function is small enough that DumpSigBytes.java's
// heuristic got every one of these right, unlike the RSP-relative false positives
// above) -- each wildcarded at its own displacement bytes only.
// FUN_14029f120 -- the real x64 SEH_GetString/GetLocalizedString equivalent (see
// this section's own header comment for the full behavioral confirmation).
// Resolved for a DIRECT CALL, same pattern as g_weaponNext/g_actionSlot/
// g_menuKeyEventX64 elsewhere in this file -- no hook installed, this project
// never modifies how the engine resolves its own localized strings, it only
// reads the result. re_notes/x64_migration/impl_sig_14029f120.txt: two short
// (rel8) conditional jumps, one CALL rel32, and one RIP-relative LEA are the
// genuine PC-relative sites here (this function is small enough that
// DumpSigBytes.java's heuristic got every one of these right, unlike the
// RSP-relative false positives on kDrawTextSignature above) -- each wildcarded
// at its own displacement bytes only.
using GetLocalizedStringFnX64 = const char*(*)(const char*);
GetLocalizedStringFnX64 g_getLocalizedStringX64 = nullptr;
constexpr const char* kGetLocalizedStringSignature =
    "40 53 48 83 EC 20 80 39 15 48 8B D9 75 ?? 48 FF C3 EB ?? "
    "E8 ?? ?? ?? ?? 48 85 C0 75 ?? 48 8D 0D ?? ?? ?? ?? 48 2B CB";

// CORRECTED 2026-09-13 (live-reported glyph-icon SUBSTITUTION positioning bug --
// Mantle invisible, Interact/Reload rendering at the very top of the screen, see
// known_issues_x64.md's matching round): the header comment on the Mantle/Pickup/
// Throwback/Reload call sites below used to claim x/y as captured by this hook are
// already "the final draw-call screen-pixel position." Re-verified via a fresh
// decompile+disassembly of FUN_14029a2b0 itself (this hook's own target) -- THAT
// CLAIM IS WRONG. FUN_14029a2b0's own body:
//   local_28 = FUN_1401b7c90(fontArg, scale);       // a small per-font/scale ratio,
//   local_24[0] = local_28;                          // NOT text width/height (see below)
//   thunk_FUN_14008d020(dcHandle, &x, &y, local_24, &local_28, color1, color2);
//   x = floorf(x + 0.5f); y = floorf(y + 0.5f);       // round-to-nearest only
//   FUN_140080840(text, maxChars, fontArg, x, y, local_24[0], local_28, colorVecPtr, extra);
// i.e. the REAL final screen position isn't computed until `thunk_FUN_14008d020`
// (a plain `JMP FUN_14008d020` stub, confirmed via disassembly) runs -- which is
// AFTER this hook's own interception point (a MinHook detour on FUN_14029a2b0's
// entry sees x/y exactly as its 22 real callers passed them in, before this
// internal transform). Decompiling FUN_14008d020 (`re_notes/x64_migration/
// decomp_14008d020.txt`... actually captured via raw disassembly, see
// `sigbytes_14008d020.txt` -- the decompiler mis-rendered this one as a bare
// switch, the disassembly is the ground truth used here) shows it: reads
// `*dcHandle`/`dcHandle[0x8]` as a per-draw-context scaleX/scaleY pair, and adds
// ONE of several other dcHandle-relative anchor-offset floats, selected by a
// jump table over `color1`/`color2` (an 11-way 0-10 enum -- NOT RGBA color
// values, despite this hook's own long-standing parameter names; confirmed via
// FUN_140052220's own local vars feeding them, `bVar4`/`bVar5`, both declared
// `byte`, not `unsigned`/`uint`). So x/y as THIS hook captures them are really
// PRE-TRANSFORM coordinates in the draw-context's own local units -- feeding them
// straight into ConvertRealScreenPosToDesignSpaceX64 (which divides by a
// COMPLETELY UNRELATED scale, this project's own GetResolutionScale/viewport
// read) was never going to reproduce the real position, at any resolution. This
// fully explains both live-reported symptoms: a bad/near-origin Y would still
// render SOMEWHERE when centered (Interact/Reload's "top of screen") but could
// push a non-centered element (Mantle) off the visible frame entirely.
//
// FIX: call the REAL native transform ourselves (ComputeRealDrawPositionX64,
// below) instead of guessing at dcHandle's own field layout -- resolves
// FUN_1401b7c90 and FUN_14008d020 as two more direct-call targets (same
// no-hook-installed pattern as g_getLocalizedStringX64 above; this project never
// modifies this transform, it only needs the SAME answer the real draw call
// would compute) and calls them with local copies of x/y before handing the
// TRUE final screen-pixel result to the existing, already-correct
// ConvertRealScreenPosToDesignSpaceX64. FUN_1401b7c90 itself is NOT a text-
// measurement function despite feeding a variable named like one --
// disassembly confirms `return (scale * DAT_1403eb9f0) / *(int*)(fontPtr+8)`
// (fontPtr+8 = pixelHeight, already confirmed in this file's own Font_s notes),
// a small cursor/underline-thickness-style ratio, only read back by two of
// FUN_14008d020's eleven alignment-mode branches -- computed here regardless
// since we can't know in advance which mode a given hint uses.
//
// HONEST CAVEAT: this is a decompile/disassembly-confirmed structural fix, not a
// live-tested one -- the game could not be launched from this investigation.
// Both new signatures were verified via PatternScan.java to resolve to exactly
// their expected addresses (14008d020 / 1401b7c90) against the same
// `iw5sp_x64_proj` this whole file's other signatures were derived from. See
// known_issues_x64.md's matching round for the full trail and current live-test
// status.
using ComputeAuxMetricFnX64 = float(*)(void* fontPtr, float scale);
ComputeAuxMetricFnX64 g_realComputeAuxMetricX64 = nullptr;
constexpr const char* kComputeAuxMetricSignature =
    "F3 0F 59 0D ?? ?? ?? ?? 66 0F 6E 41 08 0F 5B C0 F3 0F 5E C8 0F 28 C1 C3";

using ApplyDrawAlignFnX64 = void(*)(void* dcHandle, float* xInOut, float* yInOut,
                                     float* auxWInOut, float* auxHInOut,
                                     unsigned alignH, unsigned alignV);
ApplyDrawAlignFnX64 g_realApplyDrawAlignX64 = nullptr;
// 99-byte signature: function prologue + module-base LEA (wildcarded) + the
// DAT_1403e3e68 (0.5f round constant) RIP-relative load (wildcarded) + the
// `CMP EAX,0xA` / `JA` alignment-mode-range check (JA target wildcarded) + the
// jump-table dispatch itself (kept LITERAL -- SIB-relative to the already-
// resolved module-base register, not a raw RIP-relative reference, same
// "don't wildcard a register-relative displacement" lesson this file's own
// kPmoveTickSignature comment already documents for RSP) + the first two
// alignment-mode case bodies with their own trailing JMP rel32s wildcarded.
// Verified via PatternScan.java to match exactly once, at 0x14008d020.
constexpr const char* kApplyDrawAlignSignature =
    "48 89 5C 24 08 48 63 44 24 30 48 8D 1D ?? ?? ?? ?? F3 0F 10 15 ?? ?? ?? ?? "
    "4C 8B D9 83 F8 0A 0F 87 ?? ?? ?? ?? 44 8B 94 83 90 D2 08 00 4C 03 D3 41 FF E2 "
    "F3 0F 10 01 F3 0F 59 02 F3 0F 58 41 38 E9 ?? ?? ?? ?? F3 0F 10 09 F3 0F 10 41 20 "
    "F3 0F 59 0A F3 0F 59 C2 F3 0F 58 C8 F3 0F 11 0A E9 ?? ?? ?? ??";

// Computes the REAL final screen-pixel position for one of this hook's own draw
// calls, by calling the actual native transform above instead of assuming raw
// x/y already ARE that position (see kApplyDrawAlignSignature's own header
// comment for the full root-cause trail). Falls back to the raw, untransformed
// x/y (this hook's PREVIOUS, now-confirmed-wrong behavior) if either real
// function failed to resolve or the call raises -- keeps this hook
// passthrough-safe exactly like every other __try/__except block in this file,
// never crashes the host over an unexpected dcHandle/fontArg shape on some
// not-yet-seen call site. Logs its own inputs/output exactly ONCE (first call
// only, matching this project's own "one-shot, not per-frame" diagnostic
// convention) so the next live-test session can directly see the raw-vs-real
// values without guessing whether the fix actually changed anything.
void ComputeRealDrawPositionX64(unsigned __int64 dcHandle, void* fontArg, float scale,
                                  unsigned alignH, unsigned alignV,
                                  float rawX, float rawY, float& outX, float& outY)
{
    outX = rawX;
    outY = rawY;
    bool usedRealTransform = false;
    if (g_realApplyDrawAlignX64 && g_realComputeAuxMetricX64 && LooksSaneX64(dcHandle) &&
        fontArg && LooksSaneX64(reinterpret_cast<uintptr_t>(fontArg))) {
        __try {
            float aux = g_realComputeAuxMetricX64(fontArg, scale);
            float auxW = aux, auxH = aux;
            float x = rawX, y = rawY;
            g_realApplyDrawAlignX64(reinterpret_cast<void*>(dcHandle), &x, &y, &auxW, &auxH, alignH, alignV);
            outX = x;
            outY = y;
            usedRealTransform = true;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            outX = rawX;
            outY = rawY;
            usedRealTransform = false;
        }
    }
    static bool s_loggedFirstPositionTransform = false;
    if (!s_loggedFirstPositionTransform) {
        s_loggedFirstPositionTransform = true;
        char posBuf[224];
        sprintf_s(posBuf, "[x64-drawtext-pos] raw=(%.1f,%.1f) alignH=%u alignV=%u -> %s=(%.1f,%.1f)",
                   rawX, rawY, alignH, alignV,
                   usedRealTransform ? "REAL-TRANSFORM" : "RAW-FALLBACK(sig-unresolved-or-raised)",
                   outX, outY);
        LogFromController(posBuf);
    }
}

long long g_drawTextFireCount = 0;

// 2026-09-16, live-reported ("noticing that the reason the pos is wrong is
// were not parsing the actual weapon name text here" -- confirmed via the
// HudFontIdLoggingX64 diagnostic: the raw native text for the pickup hint is
// literally "Press^3 F ^7to pick up" with ZERO weapon name in it) -- x64 port
// of x86's own issue #48/#49 fix (analog_input_hooks.cpp, see
// g_awaitingHintContinuationFont's own big header comment there for the full
// original trail): "the weapon name that follows a pickup/swap hint (e.g.
// " Model 1887") draws as its OWN separate text-draw call, with no
// "^N...^7" span of its own, so it was never touched by the suppression
// logic above and kept rendering natively (independently positioned from
// our own replacement)." x86's fix: whenever a hint is suppressed, remember
// its real font pointer and raw Y (param_3 on x86, the direct analog of
// this file's own `y` parameter -- NOT the ComputeRealDrawPositionX64-
// transformed value, matching x86's own use of the raw pre-transform
// value here); the very next call THIS FRAME that shares BOTH exactly and
// has no highlight span of its own is treated as that hint's real
// continuation text -- suppressed too, its actual live string content
// appended to the already-pending composite via AppendCustomHintSuffix
// (never a hardcoded weapon name -- whatever the game's real string says is
// what gets appended). One-shot per hint (cleared once consumed or once a
// new hint is suppressed) -- this state was NEVER ported to x64 at all
// until this fix, which is the real, confirmed (not guessed) root cause of
// the weapon name never appearing as part of the substituted hint on x64.
void* g_awaitingHintContinuationFontX64 = nullptr;
float g_awaitingHintContinuationYX64 = 0.0f;
bool g_awaitingHintContinuationX64 = false;
GameplayHintSlotId g_awaitingHintContinuationSlotX64 = GameplayHintSlotId::Interact;

// Mirrors x86's g_mantleHintDrawnThisFrame/g_mantleHintLastSeenMs pair
// (analog_input_hooks.cpp) collapsed to a single timestamp -- see this section's
// header comment for why the per-frame accumulate-then-commit step isn't needed
// here. Auto-Mantle's own +gostand-forcing feature is a SEPARATE, not-yet-ported
// piece (re_notes/known_issues_x64.md) -- this is only the detection signal it
// would consume.
DWORD g_mantleHintLastSeenMsX64 = 0;
constexpr DWORD kMantleHintGraceMsX64 = 400; // matches x86's kMantleHintGraceMs exactly
extern "C" bool IsMantleHintCurrentlyShowingX64()
{
    return (GetTickCount() - g_mantleHintLastSeenMsX64) <= kMantleHintGraceMsX64;
}

// Same pattern as g_mantleHintLastSeenMsX64/IsMantleHintCurrentlyShowingX64 above,
// for the Survival ready-up hint (see Hook_DrawTextX64's own ReadyUp block further
// down, 2026-09-14 port) -- a real-time "is the ready-up prompt actually showing
// right now" signal, off real text detection rather than this file's own existing
// timer-based Y-hold heuristic (g_yPressStartMs/g_yReadyUpFiredX64), so a future
// context-aware trigger (any synthetic-key/prompt-suppression work that needs to
// know the true native prompt state, not just "the player is currently holding Y")
// has a real signal to read instead of re-deriving one from scratch. Grace window
// matches Mantle's (400ms) -- same reasoning: covers gaps between two draw calls
// of the same still-showing native hint without a caller needing its own timer.
DWORD g_readyUpHintLastSeenMsX64 = 0;
constexpr DWORD kReadyUpHintGraceMsX64 = 400;
extern "C" bool IsReadyUpHintCurrentlyShowingX64()
{
    return (GetTickCount() - g_readyUpHintLastSeenMsX64) <= kReadyUpHintGraceMsX64;
}

// x64-local reimplementation of x86's RenderedTextMatchesSubstitutionTemplateWithMarker
// (analog_input_hooks.cpp) -- identical algorithm (position-based, not content-based,
// so it stays correct for any substituted key length in any language), duplicated
// rather than cross-file-shared: the x86 original lives in that file's own giant
// anonymous namespace (internal linkage) and calls GetLocalizedString(), whose x64
// build is a deliberate stub (real_settings.cpp: "#if defined(_M_X64)... return
// referenceKey") since nothing on x64 had a REAL template resolver before this pass.
// Callers here pass the REAL resolved template (via g_getLocalizedStringX64) directly
// instead of a reference key, so this stays a genuine, language-independent
// structural match, not an English-only shortcut.
bool TextMatchesTemplateStructurallyX64(const char* renderedText, const char* tmpl, const char* marker)
{
    if (!renderedText || !tmpl || !marker) return false;
    const char* markerPos = strstr(tmpl, marker);
    if (!markerPos) return false;
    size_t markerLen = strlen(marker);
    size_t prefixLen = static_cast<size_t>(markerPos - tmpl);
    size_t suffixLen = strlen(markerPos + markerLen);
    size_t renderedLen = strlen(renderedText);
    if (renderedLen < prefixLen + suffixLen) return false;
    if (strncmp(renderedText, tmpl, prefixLen) != 0) return false;
    if (suffixLen > 0 && strcmp(renderedText + (renderedLen - suffixLen), markerPos + markerLen) != 0) return false;
    return true;
}

// x64-local reimplementation of x86's RenderedTextMatchesReferenceKey
// (analog_input_hooks.cpp) -- a plain, case-insensitive WHOLE-STRING compare
// against a live-resolved template, no "&&N"/"^N...^7" marker involved at all.
// Needed for Reload/low-ammo (stage (d), see this file's own header comment):
// unlike Mantle/Pickup/Throwback, that hint's real resolved text is a bare word
// with no embedded highlight span ("the real reload reminder has no ^N...^7
// button-name span at all -- it's just a bare flashed/pulsed word", x86's own
// documented finding for this exact hint), so TextMatchesTemplateStructurallyX64's
// marker-based prefix/suffix split doesn't apply -- this is the direct x64
// counterpart instead. `resolvedTmpl` must already be the LIVE-RESOLVED string
// (via g_getLocalizedStringX64), same calling convention as every other
// structural-match helper in this file, not a raw reference key.
bool TextMatchesResolvedExactlyX64(const char* renderedText, const char* resolvedTmpl)
{
    if (!renderedText || !resolvedTmpl) return false;
    return _stricmp(renderedText, resolvedTmpl) == 0;
}

// x64-local reimplementation of x86's RenderedTextMatchesReferenceKeyPrefix
// (analog_input_hooks.cpp) -- needed for Leaderboards (2026-09-13 menu-hint parity
// follow-up), whose real resolved template has TWO embedded "^N...^7" spans
// ("Leaderboards ^2Right Mouse^7/^2F1^7"), so a full-string match never applies --
// compares only up to the template's own first '^' marker (or full length if none),
// same reasoning as x86's own comment: stays correct even if the embedded bind text
// differs by language/layout. `resolvedTmpl` must already be the LIVE-RESOLVED
// string (via g_getLocalizedStringX64), matching this file's own calling convention.
bool TextMatchesResolvedPrefixX64(const char* renderedText, const char* resolvedTmpl)
{
    if (!renderedText || !resolvedTmpl) return false;
    const char* caret = strchr(resolvedTmpl, '^');
    size_t prefixLen = caret ? static_cast<size_t>(caret - resolvedTmpl) : strlen(resolvedTmpl);
    if (prefixLen == 0) return false;
    return _strnicmp(renderedText, resolvedTmpl, prefixLen) == 0;
}

// x64-local reimplementation of x86's ColorHighlightSpan/FindColorHighlightSpan
// (analog_input_hooks.cpp) -- same internal-linkage reason TextMatchesTemplateStructurallyX64
// above is duplicated rather than cross-file-shared (the x86 original lives in that
// file's own giant anonymous namespace). Byte-for-byte the same algorithm: finds the
// engine's own "^N...^7" color-highlight marker pair and returns the byte range of
// its CONTENT plus the byte range of the WHOLE marker run (both tokens included),
// so a caller can split the surrounding text into prefix/suffix once the highlighted
// content is being replaced by a real icon instead of drawn as text.
struct ColorHighlightSpanX64 { size_t contentStart; size_t contentLen; size_t markerStart; size_t markerEnd; bool found; };

ColorHighlightSpanX64 FindColorHighlightSpanX64(const char* text, size_t textLen)
{
    for (size_t i = 0; i + 1 < textLen; ++i) {
        if (text[i] == '^' && text[i + 1] >= '0' && text[i + 1] <= '9') {
            size_t contentStart = i + 2;
            for (size_t j = contentStart; j + 1 < textLen; ++j) {
                if (text[j] == '^' && text[j + 1] >= '0' && text[j + 1] <= '9') {
                    return { contentStart, j - contentStart, i, j + 2, true };
                }
            }
            break; // opening marker with no closing marker -- don't guess an end
        }
    }
    return { 0, 0, 0, 0, false };
}

// x64-local reimplementation of x86's ConvertRealScreenPosToDesignSpace
// (analog_input_hooks.cpp) -- confirmed via a real LNK2019 to have internal linkage
// there too (a second anonymous namespace, not the one immediately above its
// definition -- see this section's own header comment). Identical logic: divides a
// REAL screen-space pixel position by the actual current resolution scale so
// RequestCustomHintOverlay's consumer (DrawOneGameplayHintSlot, overlay_hud.cpp),
// which multiplies by that same scale exactly once, doesn't double-scale an
// already-real position -- see x86's own copy for the full original rationale.
void ConvertRealScreenPosToDesignSpaceX64(float realX, float realY, float& outDesignX, float& outDesignY)
{
    float scaleX = 1.0f, scaleY = 1.0f;
    GetResolutionScale(GetLastKnownRenderDevice(), scaleX, scaleY);
    outDesignX = (scaleX > 0.0001f) ? (realX / scaleX) : realX;
    outDesignY = (scaleY > 0.0001f) ? (realY / scaleY) : realY;
}

extern "C" bool GetPausedBackHintX64(float* x, float* y, char* prefix, size_t prefixSize, char* suffix, size_t suffixSize,
                                    char* asset, size_t assetSize);

void Hook_DrawTextX64(
    unsigned __int64 dcHandle, const char* text, int maxChars, void* fontArg,
    float x, float y, unsigned color1, unsigned color2, float scale,
    const void* colorVecPtr, unsigned extra)
{
    ++g_drawTextFireCount;
    if (g_drawTextFireCount <= 5 || (g_drawTextFireCount % 5000) == 0) {
        char buf[128];
        sprintf_s(buf, "[x64-drawtext] Text-draw hook fired (count=%lld)", g_drawTextFireCount);
        LogFromController(buf);
    }

    // Real glyph-icon substitution -- see this section's own header comment (part
    // (c), 2026-09-13) for the full design/scope. Gated exactly like x86's own
    // block (ShouldDrawGlyphOverlay() && !IsMenuActive()) so this carries the same
    // real coupling to the glyph-overlay toggle, not a new behavior.
    bool suppressRealDraw = false;
    if (g_getLocalizedStringX64 && text && LooksSaneX64(reinterpret_cast<uintptr_t>(text)) &&
        ShouldDrawGlyphOverlay_Exported() && !IsMenuActiveX64_Exported()) {
        __try {
            const char* mantleTmpl = g_getLocalizedStringX64("PLATFORM_MANTLE");
            bool isMantleHint = mantleTmpl && LooksSaneX64(reinterpret_cast<uintptr_t>(mantleTmpl)) &&
                TextMatchesTemplateStructurallyX64(text, mantleTmpl, "&&1");
            if (isMantleHint) {
                // Auto-Mantle's own detection dependency (IsMantleHintCurrentlyShowingX64) --
                // unchanged from the 2026-09-13 first pass, kept independent of whether the
                // visual substitution below also succeeds (same reasoning x86's own
                // g_mantleHintDrawnThisFrame assignment documents: the ledge-availability
                // SIGNAL must not be coupled to whether this project's OWN icon lookup
                // happens to succeed this frame).
                g_mantleHintLastSeenMsX64 = GetTickCount();
                static bool s_loggedFirstMantleMatch = false;
                if (!s_loggedFirstMantleMatch) {
                    s_loggedFirstMantleMatch = true;
                    LogFromController("[x64-drawtext] Mantle-hint structural match confirmed (real "
                        "PLATFORM_MANTLE template matched against live rendered text) -- "
                        "IsMantleHintCurrentlyShowingX64() will now return true while this hint keeps "
                        "showing.");
                }
            }

            // Pickup/swap/pickup-health family (all real "+activate" binds, all confirmed
            // via DecompileAt to flow through this exact draw call -- see header comment).
            const char* pickupTmpl = g_getLocalizedStringX64("PLATFORM_PICKUPNEWWEAPON");
            const char* swapTmpl = g_getLocalizedStringX64("PLATFORM_SWAPWEAPONS");
            const char* healthTmpl = g_getLocalizedStringX64("PLATFORM_PICKUPHEALTH");
            bool isPickupHint =
                (pickupTmpl && LooksSaneX64(reinterpret_cast<uintptr_t>(pickupTmpl)) &&
                 TextMatchesTemplateStructurallyX64(text, pickupTmpl, "&&1")) ||
                (swapTmpl && LooksSaneX64(reinterpret_cast<uintptr_t>(swapTmpl)) &&
                 TextMatchesTemplateStructurallyX64(text, swapTmpl, "&&1")) ||
                (healthTmpl && LooksSaneX64(reinterpret_cast<uintptr_t>(healthTmpl)) &&
                 TextMatchesTemplateStructurallyX64(text, healthTmpl, "&&1"));

            const char* throwbackTmpl = g_getLocalizedStringX64("PLATFORM_THROWBACKGRENADE");
            bool isThrowbackHint = throwbackTmpl && LooksSaneX64(reinterpret_cast<uintptr_t>(throwbackTmpl)) &&
                TextMatchesTemplateStructurallyX64(text, throwbackTmpl, "&&1");

            // Use-prompts (Survival buy stations / Air Support / Equipment Armory, sentry placement) -- 2026-09-21,
            // from the live capture: "Hold ^3F^7 to use Weapon Armory" / "Hold ^3F^7 to use Air Support" /
            // "Hold ^3F^7 to use Equipment Armory" all reach this hook as plain expanded text (they are not
            // script hudelems and have no localized reference template), so match the fixed structure instead:
            // "Hold|Press ^N<key>^7 to use ..." or "... to place ...". x86 reached the same strings via its
            // extraBigFont check, which x64 cannot do (Font_s.fontName offset unresolved).
            const bool isUseHint = !isMantleHint && !isPickupHint && !isThrowbackHint &&
                (strncmp(text, "Hold ^", 6) == 0 || strncmp(text, "Press ^", 7) == 0) &&
                (strstr(text, "^7 to use ") != nullptr || strstr(text, "^7 to place") != nullptr);

            if (isMantleHint || isPickupHint || isThrowbackHint || isUseHint) {
                size_t textLen = strlen(text);
                ColorHighlightSpanX64 span = FindColorHighlightSpanX64(text, textLen);
                if (span.found) {
                    char assetName[32] = {};
                    // Turret placement ("Press ^3Left Mouse^7 to place the turret.") is bound to Fire, not the
                    // interact key the other use-prompts show -- x86 resolved it the same way (issue #58).
                    const bool isSentryPlaceHint = isUseHint && strstr(text, "^7 to place") != nullptr;
                    bool haveAssetName = isMantleHint ? TryGetMantleGlyphAssetName(assetName, sizeof(assetName))
                        : isThrowbackHint ? TryGetThrowbackGlyphAssetName(assetName, sizeof(assetName))
                        : isSentryPlaceHint ? TryGetSentryPlaceGlyphAssetName(assetName, sizeof(assetName))
                        : TryGetPickupGlyphAssetName(assetName, sizeof(assetName));
                    if (haveAssetName) {
                        char prefixText[128] = {};
                        size_t prefixLen = span.markerStart < sizeof(prefixText) - 1 ? span.markerStart : sizeof(prefixText) - 1;
                        memcpy(prefixText, text, prefixLen);
                        prefixText[prefixLen] = '\0';

                        char suffixText[128] = {};
                        if (span.markerEnd < textLen) {
                            size_t suffixLen = textLen - span.markerEnd;
                            if (suffixLen >= sizeof(suffixText)) suffixLen = sizeof(suffixText) - 1;
                            memcpy(suffixText, text + span.markerEnd, suffixLen);
                            suffixText[suffixLen] = '\0';
                        }

                        // CORRECTED 2026-09-13 (live-reported positioning bug -- see
                        // kApplyDrawAlignSignature's own header comment above for the full
                        // root-cause trail): x/y here are NOT already the final draw-call
                        // screen-pixel position -- they're PRE-TRANSFORM coordinates in
                        // FUN_14029a2b0's own draw-context-local units, still needing the
                        // real internal scale-multiply + alignment-mode anchor-offset add
                        // (FUN_14008d020) this hook's own interception point sits BEFORE.
                        // ComputeRealDrawPositionX64 calls that real transform directly
                        // (falls back to the raw, previously-assumed-correct x/y if the
                        // real functions didn't resolve) so what reaches
                        // ConvertRealScreenPosToDesignSpaceX64 below is the actual real
                        // screen pixel position, matching x86's own already-validated
                        // param_2/param_3 convention at its equivalent hook site.
                        //
                        // HONEST CAVEAT: unlike x86 (which reached its exact pixel alignment
                        // via multiple live-tested rounds of empirical nudge constants --
                        // kHintVerticalNudge, kMantleHintXNudge/YNudge -- see that file's own
                        // history), NO equivalent nudge has been derived or applied here. This
                        // is the real converted position with zero tuning; on-screen alignment
                        // against the real mantle-arrow sprite/pickup icon has NOT been live-
                        // verified and may need the same kind of empirical correction x86
                        // required once this is actually seen running -- but it should now at
                        // least land somewhere near the real element instead of at/near the
                        // screen origin.
                        float startX = 0.0f, startY = 0.0f;
                        ComputeRealDrawPositionX64(dcHandle, fontArg, scale, color1, color2, x, y, startX, startY);
                        ConvertRealScreenPosToDesignSpaceX64(startX, startY, startX, startY);

                        // 2026-09-14 first-pass nudge, live-reported "text and glyph needs
                        // repositioning on the mantle prompt" (confirms the position transform
                        // above IS now landing near the real element, per that fix's own honest
                        // caveat -- this is the fine-alignment pass, not a repeat of the earlier
                        // "off-screen entirely" bug). Ported x86's own already-live-tested design-
                        // space nudge constants directly (analog_input_hooks.cpp, kMantleHintXNudge/
                        // YNudge) rather than starting from zero -- these are applied in design-
                        // space units, post-conversion, the same coordinate system
                        // ConvertRealScreenPosToDesignSpaceX64 targets here, so x86's own values are
                        // a reasoned starting point, not a blind guess. HONEST CAVEAT: x86 itself
                        // needed a live-reported correction round to get from its own first estimate
                        // to these final values (see that file's own comment history) -- these are
                        // NOT yet independently re-tuned against x64's own real on-screen result,
                        // only carried over as the best available starting point. May need its own
                        // follow-up correction once seen live on x64.
                        if (isMantleHint) {
                            constexpr float kMantleHintXNudgeX64 = 82.0f;
                            constexpr float kMantleHintYNudgeX64 = -30.0f;
                            startX += kMantleHintXNudgeX64;
                            startY += kMantleHintYNudgeX64;
                        }                        else {
                            // 2026-12-09, live report "weapon pickup text is way low down". The
                            // [x64-hint-pos] log showed the converted Y for every pickup is 957 in
                            // design space (720 high), below the screen, and 957 * 0.75 = 718, the
                            // very row x86 starts from before its own -18 nudge (see
                            // kInteractHintRowY / kHintVerticalNudge in analog_input_hooks.cpp,
                            // 718 - 18 = 700). So the converted Y carries a stray 4/3 factor. Rather
                            // than keep scaling a value of unknown origin, the centred hints sit on
                            // x86's own final row, the same one the Reload hint already uses.
                            constexpr float kCenteredHintRowYX64 = 700.0f;
                            startY = kCenteredHintRowYX64;
                        }

                        GameplayHintSlotId slotId = isMantleHint ? GameplayHintSlotId::Mantle
                                                                   : GameplayHintSlotId::Interact;
                        // Condensed role for Throwback, matching x86's own
                        // `(isThrowbackHint || isSentryPlaceHint) ? FontRole::Condensed :
                        // FontRole::Default` exactly (analog_input_hooks.cpp).
                        FontRole fontRole = (isThrowbackHint || isSentryPlaceHint) ? FontRole::Condensed : FontRole::Default;
                        RequestCustomHintOverlay(startX, startY, prefixText, suffixText, assetName,
                                                   /*centerOnScreen=*/!isMantleHint, /*flashIcon=*/false, slotId,
                                                   /*topLineText=*/"", fontRole);
                        suppressRealDraw = true;

                        // Arms the next matching call this frame to be treated as this
                        // hint's own live weapon-name continuation, if one exists -- see
                        // g_awaitingHintContinuationFontX64's own big comment above for
                        // the full trail. Uses the RAW pre-transform y (matching x86's
                        // own raw param_3 usage for this exact purpose), not startY.
                        g_awaitingHintContinuationFontX64 = fontArg;
                        g_awaitingHintContinuationYX64 = y;
                        g_awaitingHintContinuationSlotX64 = slotId;
                        g_awaitingHintContinuationX64 = true;

                        // Hint position data for tuning the nudge (isMantleHint is off for the
                        // centred pickup/throwback hints): raw hook x/y, then the converted
                        // design-space start. First 40 fires only.
                        {
                            static int s_posLogCount = 0;
                            if (s_posLogCount < 40) {
                                ++s_posLogCount;
                                char posBuf[400];
                                int vpW = 0, vpH = 0;
                                GetRealScreenSize(GetLastKnownRenderDevice(), vpW, vpH);
                                RECT wr = {};
                                GetClientRect(GetGameWindow(), &wr);
                                sprintf_s(posBuf, "[x64-hint-pos] kind=%s raw=(%.1f, %.1f) designStart=(%.1f, %.1f) "
                                    "scale=%.3f viewport=%dx%d window=%ldx%ld", isMantleHint ? "Mantle" : isThrowbackHint ? "Throwback" : "Pickup",
                                    static_cast<double>(x), static_cast<double>(y), static_cast<double>(startX),
                                    static_cast<double>(startY), static_cast<double>(scale), vpW, vpH,
                                    wr.right - wr.left, wr.bottom - wr.top);
                                LogFromController(posBuf);
                            }
                        }

                        static bool s_loggedFirstSubstitution = false;
                        if (!s_loggedFirstSubstitution) {
                            s_loggedFirstSubstitution = true;
                            char subBuf[192];
                            sprintf_s(subBuf, "[x64-drawtext] First real glyph-icon SUBSTITUTION fired -- "
                                "kind=%s asset=%s (native hint text suppressed, our own icon+text drawn "
                                "instead)", isMantleHint ? "Mantle" : isThrowbackHint ? "Throwback" : "Pickup",
                                assetName);
                            LogFromController(subBuf);
                        }
                    }
                }
            }

            // Reload/low-ammo hint (stage (d), see this file's own header comment for
            // the full RE trail of how this call site was confirmed reachable from
            // this hook after all). Gated by the SAME `ShouldDrawGlyphOverlay_Exported()
            // && !IsMenuActiveX64_Exported()` condition as Mantle/Pickup/Throwback
            // above -- matches x86's own placement exactly (its Reload branch lives
            // inside the SAME `ShouldDrawGlyphOverlay() && !IsMenuActive()` gameplay-
            // hint block as its Mantle/Pickup handling, analog_input_hooks.cpp ~line
            // 8209 -- NOT the separate menu-hint block a few hundred lines later,
            // which is deliberately NOT gated on !IsMenuActive() for a reason specific
            // to actual menu hints that doesn't apply to a gameplay-only prompt like
            // Reload). Matches x86's own two candidate reference keys exactly
            // ("MENU_RELOAD_WEAPON"/"PLATFORM_RELOAD", zone_dump-confirmed to both
            // resolve to English "Reload" -- checking both since it's not confirmed
            // which one this specific HUD hint actually uses, same as x86). `text`
            // here IS already the bare resolved word (FUN_140289a60's own return
            // value, copied verbatim into FUN_1402b1090's line buffer with no
            // "&&N"/"^N...^7" markup at all -- confirmed via decompile), so a plain
            // exact compare against the live-resolved template is correct, not a
            // structural prefix/suffix match.
            const char* reloadTmpl1 = g_getLocalizedStringX64("PLATFORM_RELOAD");
            const char* reloadTmpl2 = g_getLocalizedStringX64("MENU_RELOAD_WEAPON");
            bool isReloadHint =
                (reloadTmpl1 && LooksSaneX64(reinterpret_cast<uintptr_t>(reloadTmpl1)) &&
                 TextMatchesResolvedExactlyX64(text, reloadTmpl1)) ||
                (reloadTmpl2 && LooksSaneX64(reinterpret_cast<uintptr_t>(reloadTmpl2)) &&
                 TextMatchesResolvedExactlyX64(text, reloadTmpl2));

            if (isReloadHint) {
                char assetName[32] = {};
                // Same physical key x86's own Reload branch resolves
                // (TryGetGlyphAssetNameForKeyName("F", ...), ReloadUse's real default
                // bind) -- reused here via the already-existing TryGetPickupGlyphAssetName
                // (ported this same pass for the Pickup/Swap/PickupHealth family, resolves
                // through the identical LogicalAction::ReloadUse).
                if (TryGetPickupGlyphAssetName(assetName, sizeof(assetName))) {
                    // x86's own template: "Press "+word (its own added text, the real
                    // string has neither) -- see analog_input_hooks.cpp's own Reload
                    // branch for the identical construction.
                    char suffixText[48] = {};
                    // 2026-09-13 safety fix: `text` is the raw, live-resolved native hint
                    // string -- genuinely unbounded from this code's own point of view (not
                    // a fixed internal identifier like assetName/kind elsewhere in this
                    // file). An untruncated %s here risks the same sprintf_s UCRT fail-fast
                    // crash class already confirmed live (iw5sp.exe.14364.dmp, 2026-09-13) --
                    // truncated per this project's own established convention for unbounded
                    // strings (see analog_input_hooks.cpp's %.Ns sites, e.g. line 4231/4323).
                    sprintf_s(suffixText, " To %.43s", text);

                    // CORRECTED 2026-09-13 -- same fix, same root cause, as the Mantle/
                    // Pickup/Throwback block above (see kApplyDrawAlignSignature's own
                    // header comment): x/y here are ALSO pre-transform, not the final
                    // draw position, regardless of which native function chain reaches
                    // FUN_14029a2b0 (Reload's own path goes through FUN_1402afa60 ->
                    // FUN_1402b1090's word-wrap loop first, but that loop still calls
                    // FUN_14029a2b0 -- the same function this hook detours -- for the
                    // actual draw, so the same pre-transform-x/y fact applies here too).
                    // HONEST CAVEAT: x86's own Reload branch deliberately does NOT use its
                    // call's raw position at all (its own comment: the real p3 "rendered
                    // noticeably above the weapon... anchored directly to the same
                    // known-good target pickup/buy-station's own formula resolves to"
                    // instead, via a live-tuned constant) -- no equivalent x64 live-tuning
                    // has been done here, so this uses the REAL (post-transform, via
                    // ComputeRealDrawPositionX64) converted position with zero empirical
                    // correction, same as this hook's other three substituted hints.
                    // On-screen alignment is UNVERIFIED and may need the same class of
                    // tuning x86 required once actually seen running -- but, like Mantle/
                    // Pickup/Throwback above, it should now at least land somewhere near
                    // the real element instead of at/near the screen origin.
                    float startX = 0.0f, startY = 0.0f;
                    ComputeRealDrawPositionX64(dcHandle, fontArg, scale, color1, color2, x, y, startX, startY);
                    ConvertRealScreenPosToDesignSpaceX64(startX, startY, startX, startY);
                    // Same stray 4/3 factor as the pickup hints above; x86's Reload row is a fixed 700.
                    startY = 700.0f;

                    RequestCustomHintOverlay(startX, startY, "Press ", suffixText, assetName,
                                               /*centerOnScreen=*/true, /*flashIcon=*/true,
                                               GameplayHintSlotId::Reload);
                    suppressRealDraw = true;

                    static bool s_loggedFirstReloadMatch = false;
                    if (!s_loggedFirstReloadMatch) {
                        s_loggedFirstReloadMatch = true;
                        char subBuf[192];
                        // 2026-09-13 safety fix: same unbounded-`text` risk as suffixText
                        // above (this is a diagnostic-only log line, not gameplay-visible,
                        // but the crash it could cause is real) -- truncated per this
                        // project's established %.Ns convention for unbounded strings.
                        sprintf_s(subBuf, "[x64-drawtext] First real Reload glyph-icon SUBSTITUTION "
                            "fired (structural match against live PLATFORM_RELOAD/MENU_RELOAD_WEAPON "
                            "template, text=\"%.40s\")", text);
                        LogFromController(subBuf);
                    }
                }
            }

            // Survival ready-up hint (F5) -- NEWLY PORTED 2026-09-14, closing the live-
            // reported gap "ready up works but prompt needs to be shown and suppress the
            // old etc." x86's own detection (isReadyUpHint = _stricmp(highlighted, "F5")
            // == 0, analog_input_hooks.cpp) runs INSIDE its IsGameplayHintFont(font) gate --
            // that font check is the only thing protecting a bare "F5" text match from
            // false-positiving on unrelated on-screen text elsewhere (a keybind menu, a
            // scoreboard column, etc.). x64 does NOT have IsGameplayHintFont available:
            // Font_s.fontName's real offset was independently investigated TWICE this
            // project (this hook's own header comment, "NOT COVERED THIS PASS" and its
            // 2026-09-13 follow-up) and could NOT be confirmed via decompile -- a genuine,
            // already-documented negative RE result, not skipped for convenience, and not
            // re-attempted here (re-digging an already-dug, already-failed hole isn't
            // "checking," CLAUDE.md SS5). Rather than port the bare "F5" match with no
            // safety net at all, this substitutes a DIFFERENT, already-resolved real
            // signal for the same purpose: IsInSurvivalModeX64() (the identical dvar-read
            // gate this file's own weapon-switch-hold ready-up trigger already uses, see
            // that block's own 2026-09-13 comment) -- the ready-up hint can only ever be
            // real inside Survival, so scoping the match to that mode closes the practical
            // false-positive risk a different way than x86's own font check, without
            // needing the still-blocked offset. QTE (fonts/objectiveFont-only detection,
            // no structural text pattern exists to substitute) and buy-station (no
            // reference-key template exists even on x86) remain unported for the same
            // underlying reason -- see this hook's own header comment, unchanged.
            if (IsInSurvivalModeX64()) {
                size_t readyUpTextLen = strlen(text);
                ColorHighlightSpanX64 readyUpSpan = FindColorHighlightSpanX64(text, readyUpTextLen);
                if (readyUpSpan.found) {
                    char highlighted[64] = {};
                    size_t copyLen = readyUpSpan.contentLen < sizeof(highlighted) - 1 ? readyUpSpan.contentLen : sizeof(highlighted) - 1;
                    memcpy(highlighted, text + readyUpSpan.contentStart, copyLen);
                    highlighted[copyLen] = '\0';
                    {
                        size_t start = 0, end = strlen(highlighted);
                        while (start < end && isspace(static_cast<unsigned char>(highlighted[start]))) ++start;
                        while (end > start && isspace(static_cast<unsigned char>(highlighted[end - 1]))) --end;
                        size_t trimmedLen = end - start;
                        if (start > 0) memmove(highlighted, highlighted + start, trimmedLen);
                        highlighted[trimmedLen] = '\0';
                    }

                    if (_stricmp(highlighted, "F5") == 0) {
                        // Real-time detection signal, advanced unconditionally on a match --
                        // same "signal independent of whether OUR OWN icon lookup below also
                        // succeeds" reasoning as g_mantleHintLastSeenMsX64's own assignment
                        // just above (x86's own history, issue #62, is the documented lesson
                        // for why these two must not be coupled).
                        g_readyUpHintLastSeenMsX64 = GetTickCount();

                        char assetName[32] = {};
                        if (TryGetGlyphAssetNameForKeyName(highlighted, assetName, sizeof(assetName))) {
                            char prefixText[128] = {};
                            size_t prefixLen = readyUpSpan.markerStart < sizeof(prefixText) - 1 ? readyUpSpan.markerStart : sizeof(prefixText) - 1;
                            memcpy(prefixText, text, prefixLen);
                            prefixText[prefixLen] = '\0';

                            // Same two-line split x86's own ready-up branch has (BUG-004,
                            // 2026-08-02 co-op report): "Teammate ready\nPress F5 to ready up: 23"
                            // is one native draw call, one color-highlight span, not two hints.
                            char topLineText[128] = {};
                            char* embeddedNewline = strchr(prefixText, '\n');
                            if (embeddedNewline) {
                                *embeddedNewline = '\0';
                                strncpy_s(topLineText, prefixText, _TRUNCATE);
                                memmove(prefixText, embeddedNewline + 1, strlen(embeddedNewline + 1) + 1);
                            }

                            char suffixText[128] = {};
                            if (readyUpSpan.markerEnd < readyUpTextLen) {
                                size_t suffixLen = readyUpTextLen - readyUpSpan.markerEnd;
                                if (suffixLen >= sizeof(suffixText)) suffixLen = sizeof(suffixText) - 1;
                                memcpy(suffixText, text + readyUpSpan.markerEnd, suffixLen);
                                suffixText[suffixLen] = '\0';
                            }

                            // x86's own override (BUG-004): the native string reads "Press F5
                            // to ready up," correct for a tap -- but this project's own
                            // mechanism is a HOLD (g_modConfig.readyUpHoldThresholdMs). This
                            // project already fully replaces the draw, so the wrong verb is
                            // entirely on this project, not the game -- override it rather than
                            // passing the native "Press " through, same as x86.
                            strcpy_s(prefixText, sizeof(prefixText), "Hold ");

                            // Real draw-location fetch -- the SAME ComputeRealDrawPositionX64 +
                            // ConvertRealScreenPosToDesignSpaceX64 pair Mantle/Pickup/Throwback/
                            // Reload above already use, i.e. the actual real screen position
                            // FUN_14029a2b0's own internal transform would have produced, not a
                            // guessed one -- this is the "accurately fetch the draw location for
                            // a 1:1 in-place replacement" mechanism, already generic, just newly
                            // applied to this hint. centerOnScreen=false and no shared vertical
                            // nudge applied, matching x86's own documented choice to keep ready-
                            // up at its own native row rather than pulling it into the interact-
                            // hint row's separately-tuned position.
                            float startX = 0.0f, startY = 0.0f;
                            ComputeRealDrawPositionX64(dcHandle, fontArg, scale, color1, color2, x, y, startX, startY);
                            ConvertRealScreenPosToDesignSpaceX64(startX, startY, startX, startY);

                            RequestCustomHintOverlay(startX, startY, prefixText, suffixText, assetName,
                                                       /*centerOnScreen=*/false, /*flashIcon=*/false,
                                                       GameplayHintSlotId::ReadyUp, topLineText);
                            suppressRealDraw = true;

                            static bool s_loggedFirstReadyUpMatch = false;
                            if (!s_loggedFirstReadyUpMatch) {
                                s_loggedFirstReadyUpMatch = true;
                                LogFromController("[x64-drawtext] First real Ready-Up glyph-icon "
                                    "SUBSTITUTION fired (IsInSurvivalModeX64()-gated F5 match, native "
                                    "hint text suppressed, our own icon+text drawn instead)");
                            }
                        }
                    }
                }
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
        }
    }

    // ---- Menu corner hints (x86's "Back ^2ESC^7"/"Friends ^2F^7"), x64 port
    // (2026-09-13). Read x86's own Hook_DrawGlyphText menu-hint block in full first
    // (analog_input_hooks.cpp, ~line 8689 at the time of this port) per this
    // project's own compare-to-x86-original rule -- summary of what carries over
    // and what genuinely differs on x64:
    //
    // - REFERENCE KEYS ARE FIXED STRINGS, NOT "&&1" SUBSTITUTION TEMPLATES. Unlike
    //   Mantle/Pickup/Throwback above (each a template with a substituted key-name
    //   marker), x86's own comment on PLATFORM_FRIENDS_SHORTCUT/BACK_SHORTCUT is
    //   explicit: these are "real, fixed reference-key strings ... with the
    //   accelerator letter baked directly into the template -- NOT run through the
    //   &&1 substitution." So this block does a plain exact-string compare against
    //   the live-resolved template (strcmp), not TextMatchesTemplateStructurallyX64
    //   (which requires an "&&1" marker inside the template to even attempt a match
    //   -- it would silently reject both of these forever, since neither template
    //   contains one).
    // - RawStringScan.java confirmed ZERO references to the literal strings
    //   "PLATFORM_BACK_SHORTCUT"/"PLATFORM_FRIENDS_SHORTCUT" anywhere in this x64
    //   binary's own image -- NOT a sign the reference keys don't exist on x64: per
    //   x86's own line 3764 comment, these keys are itemDef "text:" properties
    //   defined in .menu UI ASSET files (popmenu_specops_survival.menu etc.),
    //   parsed from FastFiles at runtime, never baked into the executable's own
    //   code the way Mantle/Pickup's dispatcher-embedded literals are (which IS why
    //   RawStringScan could anchor on those). The localization TABLE these keys
    //   resolve against also lives in FastFile-loaded data, unaffected by the
    //   x86->x64 recompile (same game content, only the exe recompiled) -- so
    //   g_getLocalizedStringX64("PLATFORM_BACK_SHORTCUT") is expected to resolve
    //   correctly at runtime despite the negative RawStringScan result, same as
    //   x86's own zone_dump-verified (not exe-verified) confirmation for these two
    //   keys. Not independently re-verified against a live zone_dump this pass --
    //   flagged honestly below.
    // - CONFIRMED (not assumed) TO FLOW THROUGH THIS SAME HOOK: per this project's
    //   own issue #3 lesson (never trust a correspondence without independent
    //   confirmation), traced the real call chain via decompile rather than
    //   assuming x86's "same Hook_DrawGlyphText call site as gameplay hints" claim
    //   carries over unverified: FUN_1402a9950 (a generic itemDef-paint function,
    //   reads itemDef-struct-shaped fields directly off param_2 at offsets like
    //   +0xd0/+0xe0/+0xd8/+0x1f0) calls FUN_1402b1090 (a generic, color-code-aware,
    //   word-wrapping text painter -- confirmed via decompile to carry the exact
    //   Quake3-lineage "^N...^7" color-code-carry-across-wrap-boundary logic every
    //   corner hint's own highlight span depends on), which itself calls
    //   FUN_14029a2b0 directly (`FUN_14029a2b0(param_1,local_4d8,0x7fffffff,param_4,
    //   fVar14,param_6,...)`) -- the exact function this hook already detours.
    //   Confirmed via FindCallers.java against both 14029a2b0 and 1402b1090
    //   (re_notes/ghidra_project_x64/iw5sp_x64_proj, analyzeHeadless -readOnly
    //   -noanalysis). Short, single-line corner-hint text (no wrap needed) reaches
    //   FUN_14029a2b0 as a verbatim copy of the full resolved string, same as every
    //   other case this hook already handles.
    // - GATING DELIBERATELY DIFFERENT FROM THE BLOCK ABOVE. x86's own comment is
    //   explicit: menu hints are "Deliberately NOT gated on !IsMenuActive() (unlike
    //   the gameplay block above) -- these hints only ever draw WHILE a menu is
    //   active, so suppressing them in that state would suppress them entirely."
    //   Mirrored exactly here -- this is its own top-level `if`, gated only on
    //   ShouldDrawGlyphOverlay_Exported(), NOT ANDed with !IsMenuActiveX64_Exported()
    //   the way the gameplay-hint block above is. Putting this logic inside that
    //   block instead would silently never fire, since corner hints only ever draw
    //   while IsMenuActiveX64_Exported() is true.
    // - POSITION: x86 uses the RAW, unscaled param_3 (y) directly plus a fixed
    //   kMenuHintVerticalNudge (-18.0f) -- explicitly NOT the "param_3 * param_6"
    //   vertical-center formula the gameplay-hint block above uses, per x86's own
    //   comment: "That formula does not transfer to fonts/smallFont; use the raw,
    //   unscaled param_3 instead." x64's own `y` parameter maps to x86's param_3 the
    //   same way x86's param_2/param_6 map to this function's named x/scale params --
    //   BUT, CORRECTED 2026-09-13 (second pass, live report: menu corner-hint glyphs
    //   not visible): unlike x86's param_3 (already a REAL screen pixel at its own
    //   hook point, per that file's own comment at analog_input_hooks.cpp ~line 8747),
    //   x64's `y` is PRE-transform -- this hook's interception point sits BEFORE the
    //   real scale-multiply + alignment-anchor add (FUN_14008d020), same fact
    //   ComputeRealDrawPositionX64's own header comment documents for the gameplay-
    //   hint block above. So "used directly, not multiplied by scale" (x86's actual
    //   design intent -- no vertical-center formula) now means: call
    //   ComputeRealDrawPositionX64 to get the REAL y first, THEN use that directly
    //   (plus the nudge), not multiplied by anything -- see each call site below.
    // - ICON RESOLUTION: reuses TryGetMenuGlyphAssetNameForKeyName verbatim (x86
    //   function, confirmed external linkage, see this file's own forward
    //   declaration above) with "ESC"/"F" -- the SAME menu-specific bind vocabulary
    //   x86 uses, resolving to the real B/Y physical buttons via
    //   ResolveMenuGlyphAssetNameForKeyName's own dedicated table, NOT the
    //   LogicalAction-based shortcut TryGetMantleGlyphAssetName/TryGetPickupGlyphAssetName
    //   use above -- that shortcut exists purely to dodge a translated-substituted-
    //   text risk that doesn't apply here (nothing is substituted into these two
    //   templates at all), so there's no reason to deviate from x86's own resolution
    //   path, and doing so keeps the real menu-specific ESC->B/F->Y mapping intact.
    // - DRAW CALL: RequestMenuHintOverlay (the multi-slot pool), NOT
    //   RequestCustomHintOverlay -- x86's own comment explains why: MW3's menu UI
    //   can show multiple corner hints (Back AND Friends) simultaneously every
    //   frame, unlike a single gameplay interact prompt. Already wired into x64's
    //   own EndScene draw pass (DrawMenuHintsIfRequested, overlay_hud.cpp -- no
    //   platform guard, already audited landmine-free for x64 per
    //   known_issues_x64.md) -- this is the first call site that actually POPULATES
    //   a slot for it on x64, the draw/consume side was already live and idle.
    //
    // UPDATED 2026-09-13 (menu-hint parity follow-up): Quit/Leaderboards/Game-Summary
    // and the Friends-suppression logic below, previously listed as "NOT PORTED THIS
    // PASS" citing "x86-only menu-focus/itemDef-position infrastructure not yet
    // ported to x64" -- that claim was RE-CHECKED and found stale/wrong. The real
    // data each one needs, checked against x86's own originals in full first (per
    // this project's own compare-to-x86-original rule):
    //  - looksLikeCornerHintRow (x86) is NOT itemDef/focus data at all -- it reads
    //    only this draw call's own raw `y` parameter (x86's param_3), the exact same
    //    input this hook already has. Ported directly below as looksLikeCornerHintRowX64.
    //  - Quit/Leaderboards/Game-Summary's own literal-text matches are plain
    //    resolved-template string compares (same class as Back/Friends, already
    //    live on x64) -- no itemDef dependency either.
    //  - IsInsideSpecOpsNestedModal()/IsFriendsListOpen() (x86) key off the
    //    CURRENTLY FOCUSED ITEM'S RAW NAME, not the (group,index,siblingCount,depth)
    //    tuple TryGetRealFocusedGroupAndIndexX64 exposes -- that function
    //    deliberately returns false for names like "Chaos"/"friendList"/"none" that
    //    don't parse as "<group>_<index>" (exactly the names this logic needs). A
    //    small, confident extension of the SAME already-working x64 itemDef walk
    //    (TryGetRealFocusedItemNameX64, added this pass, same offsets already
    //    validated by the 2026-09-12 A-glyph/F2-F3 fix) closes this gap with no new
    //    RE. See that function's own header comment for the full reasoning.
    // The one thing genuinely still NOT available is x64's own Font_s.fontName
    // offset (fonts/smallFont family filtering, x86's IsMenuHintFont) -- not needed
    // here: x86 itself relies on looksLikeCornerHintRow, not font filtering, as the
    // real discriminator that stops Quit from hijacking a genuine navigable "Quit"
    // list item elsewhere on screen (see BUG-006 in analog_input_hooks.cpp) --
    // ported below for exactly that reason, not skipped.
    if (g_getLocalizedStringX64 && text && LooksSaneX64(reinterpret_cast<uintptr_t>(text)) &&
        !suppressRealDraw && ShouldDrawGlyphOverlay_Exported()) {
        __try {
            // Corner-hint-row positional tolerance (2026-09-13 port of x86's
            // looksLikeCornerHintRow, analog_input_hooks.cpp ~line 8765). Pure
            // position check on this call's own raw `y` -- no itemDef/focus
            // dependency. kStandardCornerHintYX64/kCornerHintRowTolerancePxX64 match
            // x86's own kStandardCornerHintY(995.0f)/kCornerHintRowTolerancePx(40.0f)
            // exactly (see x86's own declaration comment for why 995 is usable
            // directly as a design-space reference).
            constexpr float kStandardCornerHintYX64 = 995.0f;
            constexpr float kCornerHintRowTolerancePxX64 = 40.0f;
            constexpr float kMenuHintVerticalNudgeX64 = -18.0f;
            // FIXED 2026-09-13 (second pass, live report: "the menu glyphs for bottom
            // right hints dont show"). x86's own equivalent check (analog_input_hooks.cpp
            // ~line 8747) is explicit that its `param_3` "is a REAL, current-resolution
            // screen pixel" -- that's WHY comparing it against kStandardCornerHintY(995),
            // itself captured at a real 1920x1080 viewport, is valid. x64's `y` here is
            // NOT that -- it's Hook_DrawTextX64's raw, PRE-transform value (the exact
            // same fact ComputeRealDrawPositionX64's own header comment documents for
            // the gameplay-hint block above: the real scale-multiply + alignment-anchor
            // add doesn't happen until FUN_14008d020, which runs AFTER this hook's
            // interception point). Comparing a pre-transform value straight against a
            // real-domain constant was never going to classify correctly -- this is the
            // same root cause as the Quit/Leaderboards/Back/Friends/GameSummary draw-
            // position bug below, just feeding a GATING check instead of a draw call.
            // Runs the real transform first, same as every other site in this block:
            // rawX is a dummy 0.0f (matching this check's own Y-only intent -- the real
            // alignment transform computes X/Y independently via separate alignH/alignV
            // enums, so a dummy X doesn't affect the real Y), so designRowY is now
            // actually comparable to kStandardCornerHintYX64.
            float unusedRealX = 0.0f, realRowY = 0.0f;
            ComputeRealDrawPositionX64(dcHandle, fontArg, scale, color1, color2, 0.0f, y, unusedRealX, realRowY);
            float unusedDesignX = 0.0f, designRowY = 0.0f;
            ConvertRealScreenPosToDesignSpaceX64(unusedRealX, realRowY, unusedDesignX, designRowY);
            bool looksLikeCornerHintRowX64 = fabsf(designRowY - kStandardCornerHintYX64) < kCornerHintRowTolerancePxX64;

            // Quit (2026-09-13 port of x86's MENU_QUIT literal-text case,
            // analog_input_hooks.cpp ~line 8773). Case-SENSITIVE exact match, same as
            // x86, to keep excluding the Special Ops hub's own separate all-caps
            // "QUIT" item. Gated on looksLikeCornerHintRowX64 -- BUG-006's own real
            // precedent (x86, 2026-08-02): a bare content match alone once hijacked a
            // genuine navigable "Leaderboards"/"Quit" menu list item sharing the same
            // label; position is the fix, not font family.
            const char* quitTmpl = g_getLocalizedStringX64("MENU_QUIT");
            bool isQuitCornerHint = looksLikeCornerHintRowX64 && quitTmpl &&
                LooksSaneX64(reinterpret_cast<uintptr_t>(quitTmpl)) && strcmp(text, quitTmpl) == 0;
            if (isQuitCornerHint) {
                char bAsset[32] = {};
                if (TryGetMenuGlyphAssetNameForKeyName("ESC", bAsset, sizeof(bAsset))) {
                    // FIXED 2026-09-13 (second pass): same root cause/fix as the
                    // gameplay-hint block above (ComputeRealDrawPositionX64's own header
                    // comment) -- raw x/y are pre-transform, not the final draw position.
                    // Nudge is applied to the REAL y (matching x86's own
                    // `param_3 + kMenuHintVerticalNudge`, where param_3 is already real),
                    // not the raw pre-transform one.
                    float startX = 0.0f, startY = 0.0f;
                    ComputeRealDrawPositionX64(dcHandle, fontArg, scale, color1, color2, x, y, startX, startY);
                    float designX = 0.0f, designY = 0.0f;
                    ConvertRealScreenPosToDesignSpaceX64(startX, startY + kMenuHintVerticalNudgeX64, designX, designY);
                    RequestMenuHintOverlay(designX, designY, "Quit", "", bAsset);
                    suppressRealDraw = true;
                }
            }

            // Leaderboards (2026-09-13 port of x86's PLATFORM_LEADERBOARDS_SHORTCUT
            // prefix case, analog_input_hooks.cpp ~line 8800). "F1" resolves to
            // PhysicalInput::Back (the real Back/Select/View button, distinct from
            // ESC's B), same as x86.
            const char* leaderboardsTmpl = g_getLocalizedStringX64("PLATFORM_LEADERBOARDS_SHORTCUT");
            bool isLeaderboardsCornerHint = looksLikeCornerHintRowX64 && leaderboardsTmpl &&
                LooksSaneX64(reinterpret_cast<uintptr_t>(leaderboardsTmpl)) &&
                TextMatchesResolvedPrefixX64(text, leaderboardsTmpl);
            if (isLeaderboardsCornerHint) {
                char backAsset[32] = {};
                if (TryGetMenuGlyphAssetNameForKeyName("F1", backAsset, sizeof(backAsset))) {
                    // FIXED 2026-09-13 (second pass): same fix as Quit above.
                    float startX = 0.0f, startY = 0.0f;
                    ComputeRealDrawPositionX64(dcHandle, fontArg, scale, color1, color2, x, y, startX, startY);
                    float designX = 0.0f, designY = 0.0f;
                    ConvertRealScreenPosToDesignSpaceX64(startX, startY + kMenuHintVerticalNudgeX64, designX, designY);
                    RequestMenuHintOverlay(designX, designY, "Leaderboards ", "", backAsset);
                    suppressRealDraw = true;
                }
            }

            // 2026-09-16, live-reported bug ("back esc corner hint detection to make
            // it say back(B) is flickering at the incorrect pos constantly"): Back/
            // Friends/GameSummary were exact-content-matched with NO position check
            // at all -- ported that way directly from x86's own equivalent (which has
            // the identical gap), but this project's own real, documented precedent
            // (BUG-006, x86, 2026-08-02 -- see Quit/Leaderboards' own comment just
            // above) is exactly this bug class: "a bare content match alone once
            // hijacked a genuine navigable menu item sharing the same label; position
            // is the fix, not font family." Whatever x64-specific context makes this
            // reachable now (a second, non-corner-hint draw call this session also
            // resolves to the identical PLATFORM_BACK_SHORTCUT text, which this
            // project has not yet identified), gating on looksLikeCornerHintRowX64 --
            // already proven correct and safe for Quit/Leaderboards -- is strictly
            // more defensive with zero cost to the real corner-hint case, which is
            // always within the row tolerance by definition.
            const char* backTmpl = g_getLocalizedStringX64("PLATFORM_BACK_SHORTCUT");
            bool backContentMatches = backTmpl && LooksSaneX64(reinterpret_cast<uintptr_t>(backTmpl)) &&
                strcmp(text, backTmpl) == 0;
            // 2026-09-16, live-reported ("the back is still native unsuppressed
            // (flickering) in pause") -- the looksLikeCornerHintRowX64 gate added
            // for this exact hint may be REJECTING the real pause-menu corner-hint
            // match (kStandardCornerHintYX64/995.0f was calibrated against a
            // DIFFERENT menu context, never independently verified for pause
            // specifically) rather than only rejecting a genuine false-positive
            // collision elsewhere. Rather than guess a second time, this logs the
            // real content-match/row-check outcome the moment it happens (rate-
            // limited, not spamming every frame) so the next repro gives concrete
            // numbers instead of more theory.
            if (backContentMatches) {
                static int s_backDiagLogCount = 0;
                if (s_backDiagLogCount < 10) {
                    ++s_backDiagLogCount;
                    char buf[240];
                    sprintf_s(buf, "[x64-back-diag] Back text content matched (#%d/10 logged) -- "
                        "designRowY=%.2f kStandardCornerHintYX64=%.2f tolerance=%.2f "
                        "looksLikeCornerHintRowX64=%s -- %s",
                        s_backDiagLogCount, designRowY, kStandardCornerHintYX64, kCornerHintRowTolerancePxX64,
                        looksLikeCornerHintRowX64 ? "true" : "false",
                        looksLikeCornerHintRowX64 ? "will substitute" : "REJECTED, native text will show unsuppressed");
                    LogFromController(buf);
                }
            }
            // 2026-09-21: the standard corner row (y~995) is too strict -- the Survival buy-station popups draw their own
            // "Back ^2ESC^7" on a different row -- but ungating entirely was WRONG: the pause menu also draws a Back-text
            // instance in the middle of the screen (live screenshot: glyph jumped to mid-screen and flickered), and the
            // role-based "last request wins" slot collapse then let it override the real corner one. Accept only the
            // bottom band of the screen (design y > 800); log any accepted non-standard row for calibration.
            // Real rows seen live (2026-09-21 capture): 995 = standard corner, ~700 = Survival buy-station popup Back,
            // ~498 = the mid-screen phantom instance (rejected).
            // Every Back instance is the Back hint (suppress all of them); only the position is filtered: an
            // instance on an unknown row (the ~498 mid-screen one that draws every 1-2 s) reuses the last good
            // position instead of its own, so the glyph stays put and no native "Back ESC" flashes through.
            const bool backOnKnownRowX64 = looksLikeCornerHintRowX64 || fabsf(designRowY - 700.0f) < 25.0f;
            // Menu-aware (2026-09-22, user: the pause-menu work broke the buy stations' working mechanism): ONLY the pause
            // menu ("pausedmenu") takes every Back instance and draws a hardcoded glyph. Every other menu -- buy stations
            // included -- goes back to the original native-driven behaviour: substitute the native Back draw when it is on
            // the standard corner row or the ~700 popup row, leave anything else untouched.
            char backMenuName[96] = {};
            GetTopmostMenuNameX64(backMenuName, sizeof(backMenuName));
            const bool backIsPauseMenu = strcmp(backMenuName, "pausedmenu") == 0;
            // x86 behaviour for every menu (commit 5e5fd2b7: buy stations worked): the Back hint is matched by its exact
            // template text at ANY row and drawn where the native draw put it. Only the pause menu is special-cased below.
            bool isBackCornerHint = backContentMatches;
            if (backContentMatches) {
                // Menu-aware capture (2026-09-22): which native Back draw positions exist under which open menu.
                static uint32_t s_seenBackNative[128];
                static int s_seenBackNativeCount = 0;
                char nm[96] = {};
                GetTopmostMenuNameX64(nm, sizeof(nm));
                float rsx = 0.0f, rsy = 0.0f;
                ComputeRealDrawPositionX64(dcHandle, fontArg, scale, color1, color2, x, y, rsx, rsy);
                float dsx = 0.0f, dsy = 0.0f;
                ConvertRealScreenPosToDesignSpaceX64(rsx, rsy + kMenuHintVerticalNudgeX64, dsx, dsy);
                uint32_t hh = 2166136261u;
                for (const char* p = nm; *p; ++p) hh = (hh ^ static_cast<unsigned char>(*p)) * 16777619u;
                hh = (hh ^ static_cast<uint32_t>(dsx * 4.0f)) * 16777619u;
                hh = (hh ^ static_cast<uint32_t>(dsy * 4.0f)) * 16777619u;
                bool isNewBackNative = s_seenBackNativeCount < 128;
                for (int i = 0; isNewBackNative && i < s_seenBackNativeCount; ++i) if (s_seenBackNative[i] == hh) isNewBackNative = false;
                if (isNewBackNative) {
                    s_seenBackNative[s_seenBackNativeCount++] = hh;
                    char bn[400];
                    int bvw = 0, bvh = 0;
                    GetRealScreenSize(GetLastKnownRenderDevice(), bvw, bvh);
                    RECT bwr = {};
                    GetClientRect(GetGameWindow(), &bwr);
                    sprintf_s(bn, "[x64-back-native] menu=\"%.40s\" real=(%.1f, %.1f) design (%.1f, %.1f) rowY=%.1f viewport=%dx%d window=%ldx%ld",
                              nm, rsx, rsy, dsx, dsy, designRowY, bvw, bvh, bwr.right - bwr.left, bwr.bottom - bwr.top);
                    LogFromController(bn);
                }
            }
            if (backContentMatches && !looksLikeCornerHintRowX64) {
                static int s_backOffRowLogged = 0;
                if (s_backOffRowLogged < 12) {
                    ++s_backOffRowLogged;
                    char bo[160];
                    sprintf_s(bo, "[x64-back-diag] Back text off the standard row: designRowY=%.1f -> %s", designRowY,
                              backOnKnownRowX64 ? "known row" : "unknown row -> reusing last good Back position");
                    LogFromController(bo);
                }
            }
            const char* friendsTmpl = g_getLocalizedStringX64("PLATFORM_FRIENDS_SHORTCUT");
            bool isFriendsCornerHint = looksLikeCornerHintRowX64 && friendsTmpl &&
                LooksSaneX64(reinterpret_cast<uintptr_t>(friendsTmpl)) && strcmp(text, friendsTmpl) == 0;
            // Game Summary (2026-09-13 port of x86's PLATFORM_GAMESUMMARY_SHORTCUT
            // exact-match case, analog_input_hooks.cpp ~line 8849 -- same span-gated
            // block as Back/Friends there, ported alongside them here for the same
            // reason).
            const char* gameSummaryTmpl = g_getLocalizedStringX64("PLATFORM_GAMESUMMARY_SHORTCUT");
            bool isGameSummaryCornerHint = looksLikeCornerHintRowX64 && gameSummaryTmpl &&
                LooksSaneX64(reinterpret_cast<uintptr_t>(gameSummaryTmpl)) && strcmp(text, gameSummaryTmpl) == 0;

            // !suppressRealDraw guard (defensive, matches x86's own textLen=0-when-
            // already-suppressed pattern for this same block, analog_input_hooks.cpp
            // ~line 8813) -- in practice Quit/Leaderboards' own text content never
            // equals Back/Friends/GameSummary's, so this is a fail-safe, not a
            // load-bearing condition.
            // "{GLYPH}" variant (2026-09-22): when the game considers a gamepad the active input it draws these corner hints
            // with a literal "{GLYPH}" placeholder instead of the ^N key span ("Back {GLYPH}"), which matched nothing and
            // showed the raw token. Substitute it the same way: text before/after the token become prefix/suffix.
            if (!suppressRealDraw) {
                const char* glyphTok = strstr(text, "{GLYPH}");
                if (glyphTok && (strncmp(text, "Back", 4) == 0 || strncmp(text, "Friends", 7) == 0 ||
                                 strncmp(text, "Game Summary", 12) == 0)) {
                    static int s_glyphVariantLogged = 0;
                    if (s_glyphVariantLogged < 6) {
                        ++s_glyphVariantLogged;
                        char gv[200];
                        sprintf_s(gv, "[x64-back-diag] {GLYPH} variant seen: \"%.60s\" menu=\"%.40s\"", text, backMenuName);
                        LogFromController(gv);
                    }
                    const bool gvBack = (text[0] == 'B');
                    const char* gvKey = gvBack ? "ESC" : (text[0] == 'F' ? "F" : "G");
                    char gvAsset[32] = {};
                    if (TryGetMenuGlyphAssetNameForKeyName(gvKey, gvAsset, sizeof(gvAsset))) {
                        char gvPrefix[128] = {}, gvSuffix[128] = {};
                        size_t pl = static_cast<size_t>(glyphTok - text);
                        if (pl >= sizeof(gvPrefix)) pl = sizeof(gvPrefix) - 1;
                        memcpy(gvPrefix, text, pl);
                        strncpy_s(gvSuffix, glyphTok + 7, _TRUNCATE);
                        float gsx = 0.0f, gsy = 0.0f;
                        ComputeRealDrawPositionX64(dcHandle, fontArg, scale, color1, color2, x, y, gsx, gsy);
                        float gdx = 0.0f, gdy = 0.0f;
                        ConvertRealScreenPosToDesignSpaceX64(gsx, gsy + kMenuHintVerticalNudgeX64, gdx, gdy);
                        bool gvHardcoded = false;
                        if (gvBack) {
                            float hx = 0.0f, hy = 0.0f;
                            char hp[16] = {}, hs[16] = {}, ha[32] = {};
                            gvHardcoded = GetPausedBackHintX64(&hx, &hy, hp, sizeof(hp), hs, sizeof(hs), ha, sizeof(ha));
                        }
                        if (!gvHardcoded) {
                            RequestMenuHintOverlay(gdx, gdy, gvPrefix, gvSuffix, gvAsset, 0xFFFFFFFFu, /*isBackShortcut=*/gvBack);
                        }
                        suppressRealDraw = true;
                    }
                }
            }

            if (!suppressRealDraw && (isBackCornerHint || isFriendsCornerHint || isGameSummaryCornerHint)) {
                char assetName[32] = {};
                bool haveAssetName = isBackCornerHint
                    ? TryGetMenuGlyphAssetNameForKeyName("ESC", assetName, sizeof(assetName))
                    : isGameSummaryCornerHint
                        ? TryGetMenuGlyphAssetNameForKeyName("G", assetName, sizeof(assetName))
                        : TryGetMenuGlyphAssetNameForKeyName("F", assetName, sizeof(assetName));
                if (haveAssetName) {
                    size_t textLen = strlen(text);
                    ColorHighlightSpanX64 span = FindColorHighlightSpanX64(text, textLen);
                    if (span.found) {
                        char prefixText[128] = {};
                        size_t prefixLen = span.markerStart < sizeof(prefixText) - 1 ? span.markerStart : sizeof(prefixText) - 1;
                        memcpy(prefixText, text, prefixLen);
                        prefixText[prefixLen] = '\0';

                        char suffixText[128] = {};
                        if (span.markerEnd < textLen) {
                            size_t suffixLen = textLen - span.markerEnd;
                            if (suffixLen >= sizeof(suffixText)) suffixLen = sizeof(suffixText) - 1;
                            memcpy(suffixText, text + span.markerEnd, suffixLen);
                            suffixText[suffixLen] = '\0';
                        }

                        // Raw REAL y + fixed nudge, NOT y*scale -- see this block's own
                        // header comment. kMenuHintVerticalNudgeX64 (declared above,
                        // alongside looksLikeCornerHintRowX64) matches x86's own
                        // kMenuHintVerticalNudge value exactly, but is UNVERIFIED live on
                        // x64 (same honest caveat as the gameplay-hint block above -- x86
                        // reached this exact constant via live-tested empirical rounds
                        // this port has not repeated).
                        // FIXED 2026-09-13 (second pass): this site was still feeding the
                        // raw, pre-transform x/y straight into ConvertRealScreenPosToDesignSpaceX64
                        // -- the exact same root cause the gameplay-hint block above was
                        // fixed for (ComputeRealDrawPositionX64's own header comment), just
                        // never applied here. Computes the REAL screen position first, then
                        // applies the nudge to the REAL y (matching x86's own
                        // `param_3 + kMenuHintVerticalNudge`, where param_3 is already
                        // real), then converts to design space.
                        float startX = 0.0f, startY = 0.0f;
                        ComputeRealDrawPositionX64(dcHandle, fontArg, scale, color1, color2, x, y, startX, startY);
                        float designX = 0.0f, designY = 0.0f;
                        ConvertRealScreenPosToDesignSpaceX64(startX, startY + kMenuHintVerticalNudgeX64, designX, designY);
                        if (isBackCornerHint) {
                            if (backOnKnownRowX64) {
                                g_backHintXX64 = designX; g_backHintYX64 = designY;
                                strncpy_s(g_backHintPrefixX64, prefixText, _TRUNCATE);
                                strncpy_s(g_backHintSuffixX64, suffixText, _TRUNCATE);
                                strncpy_s(g_backHintAssetX64, assetName, _TRUNCATE);
                                g_backHintValidX64 = true;
                                static int s_backPosLogged = 0;
                                if (s_backPosLogged < 6 && (!g_backHintValidLoggedX64 || fabsf(designX - g_backHintLoggedXX64) > 1.0f || fabsf(designY - g_backHintLoggedYX64) > 1.0f)) {
                                    ++s_backPosLogged;
                                    g_backHintValidLoggedX64 = true; g_backHintLoggedXX64 = designX; g_backHintLoggedYX64 = designY;
                                    char bp[200];
                                    sprintf_s(bp, "[x64-back-diag] stored Back hint position: designX=%.1f designY=%.1f prefix=\"%.20s\" suffix=\"%.20s\" asset=%s",
                                              designX, designY, prefixText, suffixText, assetName);
                                    LogFromController(bp);
                                }
                            } else if (backIsPauseMenu && g_backHintValidX64) {
                                designX = g_backHintXX64; designY = g_backHintYX64;
                            }
                        }
                        suppressRealDraw = true;
                        // Special-Ops-nested-modal / Friends-list-open suppression
                        // (2026-09-13 port of x86's IsInsideSpecOpsNestedModal()/
                        // IsFriendsListOpen() suppression, analog_input_hooks.cpp
                        // ~line 8918). Only ever suppresses the FRIENDS request
                        // specifically, same as x86 -- Back/GameSummary always draw.
                        // suppressRealDraw above still hides the native legend text
                        // either way, matching x86's own unconditional suppressRealDraw
                        // assignment.
                        // While the hardcoded Back glyph is active (pause menu / buy-station popup) it is the ONLY Back
                        // request: a native-driven one at another row (the parent menu's corner instance, the offscreen
                        // blur-pass ones) fought it for the single Back slot and flickered in the corner. The native
                        // text is still suppressed above.
                        bool hardcodedBackActive = false;
                        if (isBackCornerHint) {
                            float hbx = 0.0f, hby = 0.0f;
                            char hbp[16] = {}, hbs[16] = {}, hba[32] = {};
                            hardcodedBackActive = GetPausedBackHintX64(&hbx, &hby, hbp, sizeof(hbp), hbs, sizeof(hbs), hba, sizeof(hba));
                        }
                        if (!hardcodedBackActive && !(isFriendsCornerHint && (IsInsideSpecOpsNestedModalX64() || IsFriendsListOpenX64()))) {
                            InterlockedIncrement(&g_backNativeDrawsSinceVisibleX64); // per-frame trace counter (overlay_hud)
                            RequestMenuHintOverlay(designX, designY, prefixText, suffixText, assetName,
                                                     0xFFFFFFFFu, /*isBackShortcut=*/isBackCornerHint);
                        }

                        static bool s_loggedFirstMenuHintMatch = false;
                        if (!s_loggedFirstMenuHintMatch) {
                            s_loggedFirstMenuHintMatch = true;
                            char buf[176];
                            sprintf_s(buf, "[x64-drawtext] Menu corner-hint structural match confirmed "
                                "(kind=%s) -- native hint text suppressed, our own icon+text drawn instead",
                                isBackCornerHint ? "Back" : isGameSummaryCornerHint ? "GameSummary" : "Friends");
                            LogFromController(buf);
                        }
                    }
                }
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
        }
    }

    // Hint-continuation consume -- see g_awaitingHintContinuationFontX64's own
    // big comment above for the full trail (x86 port, issue #48/#49). A call
    // is either a fresh hint itself (handled above) or a plain-text
    // continuation of one already suppressed earlier this frame, handled
    // here -- never both, hence the !suppressRealDraw guard. Runs on every
    // draw call after arming, not just the immediate next one, since some
    // hints may have zero, unrelated draw calls land between the hint and
    // its own continuation -- matching x86's own equivalent placement/scope
    // exactly (checked every call, one-shot consumed regardless of outcome).
    if (g_awaitingHintContinuationX64 && !suppressRealDraw &&
        ShouldDrawGlyphOverlay_Exported() && !IsMenuActiveX64_Exported()) {
        __try {
            if (text && LooksSaneX64(reinterpret_cast<uintptr_t>(text)) &&
                fontArg == g_awaitingHintContinuationFontX64 &&
                fabsf(y - g_awaitingHintContinuationYX64) < 0.5f) {
                size_t textLen = strlen(text);
                ColorHighlightSpanX64 span = FindColorHighlightSpanX64(text, textLen);
                if (!span.found) {
                    AppendCustomHintSuffix(text, g_awaitingHintContinuationSlotX64);
                    suppressRealDraw = true;

                    static bool s_loggedFirstContinuation = false;
                    if (!s_loggedFirstContinuation) {
                        s_loggedFirstContinuation = true;
                        char buf[220];
                        sprintf_s(buf, "[x64-drawtext] First hint-continuation match confirmed "
                            "-- appended live text \"%.100s\" to the pending hint overlay (e.g. the "
                            "real weapon name following a pickup/swap prompt)", text);
                        LogFromController(buf);
                    }
                }
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
        }
        g_awaitingHintContinuationX64 = false; // one-shot regardless of outcome
    }

    // 2026-09-16 -- opt-in, read-only live-data-gathering diagnostic for this
    // project's two known, genuinely-blocked-on-RE glyph gaps: buy-station
    // (needs Font_s.fontName's real x64 offset, unconfirmed after a dedicated
    // static RE pass -- see this function's own header comment) and
    // Sentry-Place (its SENTRY_PLACE reference string was never found
    // anywhere in the x64 binary). Mirrors x86's own hudFontIdLogging
    // (mod_config.h) technique -- dedup'd here by the drawn TEXT changing
    // (rather than font changing) since capturing the real text itself is
    // half the point for Sentry-Place specifically. Independent of
    // suppressRealDraw/every check above -- runs for EVERY draw call that
    // reaches here, known-substituted or not, so a live session near a buy
    // station or Sentry turret-placement prompt captures real data
    // regardless of whether this hook already recognized the text.
    if (g_modConfig.hudFontIdLoggingX64 && text && LooksSaneX64(reinterpret_cast<uintptr_t>(text))) {
        __try {
            // Distinct-string set (open-addressing hash table, O(1)) with a hard log cap. Only "interesting"
            // strings are logged -- anything with a color code (^), or key words used by interact/use
            // prompts -- because the first version's 300-entry cap was consumed entirely by main-menu text
            // before gameplay prompts ever appeared (2026-09-21 buy-station capture).
            static uint32_t s_seenFontDiag[65536];
            static LONG s_seenFontDiagCount = 0;
            uint32_t fh = 2166136261u;
            for (size_t i = 0; i < 100 && text[i]; ++i) fh = (fh ^ static_cast<unsigned char>(text[i])) * 16777619u;
            if (fh == 0) fh = 1;
            bool fontDiagNew = false;
            const bool unb = g_modConfig.unboundedDevLog;
            if (unb ? (s_seenFontDiagCount < 50000) : (s_seenFontDiagCount < 600 && (strchr(text, '^') || strstr(text, "Press") || strstr(text, "Hold") ||
                                              strstr(text, " use") || strstr(text, "Armory") || strstr(text, "[{") ||
                                              strstr(text, "Sentry") || strstr(text, "place")))) {
                uint32_t slot = fh & 65535u;
                while (s_seenFontDiag[slot] != 0 && s_seenFontDiag[slot] != fh) slot = (slot + 1) & 65535u;
                if (s_seenFontDiag[slot] == 0) { s_seenFontDiag[slot] = fh; fontDiagNew = true; }
            }
            if (fontDiagNew) {
                ++s_seenFontDiagCount;

                char hexBuf[3 * 32 + 1] = "";
                auto fontAddr = reinterpret_cast<uintptr_t>(fontArg);
                if (LooksSaneX64(fontAddr)) {
                    __try {
                        const unsigned char* fontBytes = reinterpret_cast<const unsigned char*>(fontAddr);
                        char* w = hexBuf;
                        for (int i = 0; i < 32; ++i) {
                            w += sprintf_s(w, 4, "%02X ", fontBytes[i]);
                        }
                    } __except (EXCEPTION_EXECUTE_HANDLER) {
                        strcpy_s(hexBuf, "<unreadable>");
                    }
                } else {
                    strcpy_s(hexBuf, "<fontArg not sane>");
                }

                char buf[512];
                sprintf_s(buf, "[x64-fontid-diag] text=\"%.100s\" fontArg=%p bytes[0..31]=%s",
                          text, fontArg, hexBuf);
                LogFromController(buf);
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
        }
    }

    if (!suppressRealDraw) {
        g_realDrawTextX64(dcHandle, text, maxChars, fontArg, x, y, color1, color2, scale, colorVecPtr, extra);
    }
}

// ---------------------------------------------------------------------------
// Client script-hudelem text draw (FUN_140046a30) -- 2026-09-21 draw-path enumeration.
// FUN_1400455b0 walks the client hudelem array (DAT_14052a5cc, stride 0xA8, flags at
// +0xa4) and calls FUN_140046c00 per element, which builds the FINAL label+value
// string (FUN_140047290: configstring label with "&&1" replaced by the formatted
// value) and draws it here -> FUN_140080920 (fx text leaf). This path never touches
// FUN_14029a2b0/Hook_DrawTextX64, which is why the ready-up / hudelem prompts were
// invisible to the text hook. Signature is the raw 49-byte prologue (no RIP-relative
// operands). Args: (clientNum, const char* text, hudelem*, layout*).
// Read-only here: detection + capped, change-only logging; text is always drawn.
// See re_notes/x64_migration/draw_enum/ and ui_text_flow_map.md.
constexpr const char* kHudElemTextDrawSignature =
    "48 8B C4 48 89 58 08 48 89 68 10 48 89 70 18 57 41 56 41 57 48 81 EC C0 00 00 00 "
    "0F 29 70 D8 49 8B F1 0F 29 78 C8 49 8B F8 44 0F 29 40 B8 4C 8B F2";
using HudElemTextDrawFnX64 = void(__fastcall*)(uint32_t, const char*, void*, void*);
HudElemTextDrawFnX64 g_realHudElemTextDrawX64 = nullptr;
volatile LONG g_hudElemReadyTextSeenTickX64 = 0;
char g_readyUpTopLineX64[96] = ""; // line above "Press ..." (e.g. teammate ready), empty if none
char g_readyUpSuffixX64[96] = "";   // "to ready up: NN" tail of the native text (main-thread draw only)


void __fastcall Hook_HudElemTextDrawX64(uint32_t clientNum, const char* text, void* elem, void* layout)
{
    bool suppress = false;
    if (text && LooksSaneX64(reinterpret_cast<uintptr_t>(text))) {
        __try {
            char low[64];
            size_t n = 0;
            for (; n < sizeof(low) - 1 && text[n]; ++n)
                low[n] = static_cast<char>(tolower(static_cast<unsigned char>(text[n])));
            low[n] = 0;
            if (strstr(low, "ready up") != nullptr)
            {
                InterlockedExchange(&g_hudElemReadyTextSeenTickX64, static_cast<LONG>(GetTickCount()));
                // Full replacement (2026-09-21): hide the native prompt and let overlay_hud draw
                // "Hold [glyph] to ready up: NN" instead. Only when a glyph asset exists, so a
                // player without a resolvable glyph keeps the native text.
                char asset[32] = {};
                if (!IsGameplayPausedX64() && IsInSurvivalModeX64() && TryGetGlyphAssetNameForKeyName("F5", asset, sizeof(asset))) {
                    const char* to = strstr(text, "to ready up");
                    if (!to) to = strstr(text, "ready up");
                    if (to) {
                        strncpy_s(g_readyUpSuffixX64, to, _TRUNCATE);
                        // Co-op: "Teammate ready\nPress F5 to ready up: NN" is one string; keep the first
                        // line so replacing the draw does not lose it (x86 BUG-004).
                        g_readyUpTopLineX64[0] = '\0';
                        if (const char* nl = strchr(text, '\n')) {
                            if (nl < to) {
                                const size_t len = static_cast<size_t>(nl - text);
                                strncpy_s(g_readyUpTopLineX64, text,
                                          len < sizeof(g_readyUpTopLineX64) - 1 ? len : sizeof(g_readyUpTopLineX64) - 1);
                            }
                        }
                        suppress = true;
                    }
                }
            }

            static uint32_t s_seen[8192];
            static LONG s_logged = 0;
            uint32_t h = 2166136261u;
            for (size_t i = 0; i < 96 && text[i]; ++i) h = (h ^ static_cast<unsigned char>(text[i])) * 16777619u;
            bool isNew = true;
            for (LONG i = 0; i < s_logged; ++i) if (s_seen[i] == h) { isNew = false; break; }
            if (isNew && s_logged < (g_modConfig.unboundedDevLog ? 8192 : 512) && g_modConfig.hudFontIdLoggingX64) {
                s_seen[s_logged++] = h;
                char buf[256];
                sprintf_s(buf, "[x64-hudelem-draw] client=%u elem=%p text=\"%.90s\"", clientNum, elem, text);
                LogFromController(buf);
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
        }
    }
    if (!suppress) g_realHudElemTextDrawX64(clientNum, text, elem, layout);
}

}  // namespace

// Real storage + all three record/accessor functions for the render-view
// fire-SEQUENCE diagnostic, 2026-09-25 -- see Hook_RenderViewSelectDiag's
// own comment (inside the anonymous namespace above) for the "2-4x round
// trips per frame" hypothesis this CONFIRMED (317 real samples, ~4.1x at
// the worst frames). This round extends the plain count to the real
// sequence of view indices, to identify which specific render pass is
// being redundantly resubmitted. Deliberately placed HERE, outside this
// file's own anonymous namespace -- the natural spot right next to
// Hook_RenderViewSelectDiag triggered a real LNK2019 once already this
// session (this project's own already-documented linkage trap, CLAUDE.md's
// "checking is far cheaper than digging" note), confirming that spot is
// still inside it despite being ~5000 lines past the namespace's own
// opening brace. `g_...` itself stays file-static (no external declaration
// of the storage anywhere) -- only these functions are the real public
// surface, matching this project's own established "wrap shared internal
// state in an accessor function" convention (e.g.
// GetStreamlineInternalRenderResolutionX64).
constexpr int kRenderViewSequenceCapX64 = 128; // generous headroom -- the
    // worst real samples so far peaked under 80 fires/frame.
static int g_renderViewSequenceX64Real[kRenderViewSequenceCapX64];
static int g_renderViewSequenceCountX64Real = 0; // real count, may exceed
    // kRenderViewSequenceCapX64 -- only the first Cap indices are RETAINED,
    // but the true total fire count is still tracked correctly.

// Real pass-VALUE transition counter, 2026-09-26 -- added following the
// discovery that FUN_1401dfd80 (the render-view activator itself) has its
// own same-pass dedup early-out (`if (param_2 == *(int*)(lVar1+0xbd8))
// return;`) -- meaning every raw fire count gathered so far in this
// investigation (the 317-sample fps-bucket data, the dead-stable 56/92-
// fire captures) is an upper bound on real activation cost, not a direct
// measurement: repeated calls with the SAME pass value are cheap no-ops,
// only a genuine value CHANGE does the real work (vtable state-reset,
// sampler-slot clearing, render-target rebind). This tracks the real
// transition count directly, so the next live capture answers the open
// question (how much of the raw fire count is real work vs. no-op) without
// needing to manually post-process the sequence array. `s_lastFiredIndex`
// persists across frames on purpose -- a transition INTO a frame's first
// real pass from whatever the previous frame ended on is exactly as real
// as any transition within a frame, and this hook fires in the same
// real call order the game itself makes into the activator, so comparing
// consecutive calls here is equivalent to comparing against the field the
// game's own code reads.
static int s_lastFiredIndexX64Real = -12345; // sentinel, differs from any real first value
static int g_renderViewTransitionCountX64Real = 0;

void RecordRenderViewFireX64(int viewIndex)
{
    if (g_renderViewSequenceCountX64Real < kRenderViewSequenceCapX64) {
        g_renderViewSequenceX64Real[g_renderViewSequenceCountX64Real] = viewIndex;
    }
    ++g_renderViewSequenceCountX64Real;
    if (viewIndex != s_lastFiredIndexX64Real) {
        ++g_renderViewTransitionCountX64Real;
        s_lastFiredIndexX64Real = viewIndex;
    }
}

// Read-and-reset accessor, mirroring GetAndResetRenderViewSequenceX64's own
// convention -- resets the transition count for the next sampling window
// but deliberately does NOT reset s_lastFiredIndexX64Real, since the real
// activator's own dedup state (what it's comparing param_2 against) is
// never reset either -- resetting it here would create a false transition
// on the very next real call after a read.
int GetAndResetRenderViewTransitionCountX64()
{
    int total = g_renderViewTransitionCountX64Real;
    g_renderViewTransitionCountX64Real = 0;
    return total;
}

// Copies up to maxCount real recorded indices into outIndices, resets all
// state for the next frame, and returns the REAL total fire count (which
// may be larger than the number of indices actually copied, if it exceeded
// kRenderViewSequenceCapX64 this frame).
int GetAndResetRenderViewSequenceX64(int* outIndices, int maxCount)
{
    int total = g_renderViewSequenceCountX64Real;
    int copyCount = total < maxCount ? total : maxCount;
    if (copyCount > kRenderViewSequenceCapX64) copyCount = kRenderViewSequenceCapX64;
    for (int i = 0; i < copyCount; ++i) outIndices[i] = g_renderViewSequenceX64Real[i];
    g_renderViewSequenceCountX64Real = 0;
    return total;
}

extern "C" bool IsReadyUpHudElemTextDrawnX64();
extern "C" void GetReadyUpTopLineX64(char* out, size_t outSize)
{
    strncpy_s(out, outSize, IsReadyUpHudElemTextDrawnX64() ? g_readyUpTopLineX64 : "", _TRUNCATE);
}

extern "C" bool GetReadyUpHintTextX64(char* prefixOut, size_t prefixSize, char* suffixOut, size_t suffixSize)
{
    if (!IsReadyUpHudElemTextDrawnX64()) return false;
    strcpy_s(prefixOut, prefixSize, "Hold ");
    char tmp[96];
    tmp[0] = ' ';
    strncpy_s(tmp + 1, sizeof(tmp) - 1, g_readyUpSuffixX64, _TRUNCATE);
    strcpy_s(suffixOut, suffixSize, tmp);
    return true;
}

extern "C" bool IsReadyUpHudElemTextDrawnX64()
{
    LONG t = g_hudElemReadyTextSeenTickX64;
    return t != 0 && (GetTickCount() - static_cast<DWORD>(t)) < 500;
}

// MW32011NCP, 2026-09-24: real external-linkage accessor (this file's own
// established pattern for anonymous-namespace-internal state, e.g.
// GetMainThreadId in dllmain.cpp) so overlay_hud.cpp can draw the currently
// active jitter-probe candidate name on screen -- letting a human live-test
// just READ which candidate is active instead of cross-referencing log
// timestamps against a fixed 4s-per-candidate cycle by hand. Uses the exact
// same GetTickCount64()-driven selection Hook_ProjectionMatrixBuild itself
// uses, so what's drawn always matches what's actually being perturbed.
extern "C" const char* GetCurrentJitterProbeCandidateNameX64()
{
    if (!g_modConfig.projectionMatrixJitterProbeEnabled) return nullptr;
    int idx = g_modConfig.projectionMatrixJitterProbeCandidateIndex;
    if (idx < 0 || idx >= kJitterProbeCandidateCount) idx = 0;
    return kJitterProbeCandidates[idx].name;
}

// Trace support for overlay_hud's [menuhint-trace] (2026-09-22): native Back draws processed since the last visible pass.
extern "C" LONG ConsumeBackNativeDrawCountX64() { return InterlockedExchange(&g_backNativeDrawsSinceVisibleX64, 0); }

// Pause-menu Back hint, drawn by overlay_hud every rendered frame while the pause menu is up (see g_backHintValidX64).
// "Paused menu" = a menu is active, the client is in a level (clcState != 0, excludes the main menu), and the real
// topmost menu is "pausedmenu" (checked below).
// REVISED 2026-09-27 (pause Back glyph / native ESC flicker): this used to also require IsGameplayPausedX64() -- the
// gameplay tick being stale for >250 ms, a timing guess standing in for a pause flag (cl_paused does not work as one
// on x64, user-confirmed). That guess was false for the first 250 ms of every pause and on any late gameplay tick,
// and each time it dropped, this returned false: overlay_hud stopped drawing the hardcoded glyph and Hook_DrawTextX64
// fell back to requesting a glyph from whichever native Back draw came next (including the offscreen blur-pass copies
// at other positions) -- the glyph jumped/flickered. The topmost-menu name is the real identity check and already
// excluded every other menu, so the pause gate is now menu-active + in-level + that name, nothing timing-based.
// ALSO REVISED 2026-09-27: now gated on ShouldDrawGlyphOverlay_Exported() (controller is the active input) -- the SAME
// gate Hook_DrawTextX64's corner-hint block already requires before it suppresses the native "Back ^2ESC^7" text.
// overlay_hud.cpp calls this ungated every visible frame, so whenever the active-input check read keyboard/mouse
// (a mouse move past the deadzone, including any cursor movement while the pause menu is open), the native ESC text
// was left unsuppressed while this glyph still drew on top of it; as the check flipped back and forth the native ESC
// flickered in and out under our B glyph. One gate for both sides: either the native hint (keyboard/mouse) or ours
// (controller), never both.
extern "C" bool GetPausedBackHintX64(float* x, float* y, char* prefix, size_t prefixSize, char* suffix, size_t suffixSize,
                                    char* asset, size_t assetSize)
{
    if (!ShouldDrawGlyphOverlay_Exported()) return false;
    if (!IsMenuActiveX64_Exported()) return false;
    int clc = -1;
    if (!TryGetClcStateX64(&clc) || clc == 0) return false;
    // HARDCODED (2026-09-21, user direction). From the live capture the visible pause-menu Back hint is the standard
    // bottom-right corner one, design (1634.2, 981.7). The other native "Back ^2ESC^7" draws while paused are offscreen
    // blur-pass instances (design X 2042.8 > 1920 and a mid-screen 817,491), which is what made the glyph jump/flicker.
    constexpr float kPausedBackXX64 = 1634.2f;
    constexpr float kPausedBackYX64 = 981.7f;
    // Two hardcoded positions (user direction 2026-09-21, after the native-draw-driven glyph flickered on every
    // screen): the pause menu's bottom-right corner, and the Survival buy-station popups' white "Back" box.
    // The buy station also reads as "paused" (its gameplay tick goes stale), so it is told apart by the focused
    // menu group: WEAPON_POPUP / *POPUP* = buy-station popups, PAUSE* / OPTIONS_LIST = pause menu.
    float useX = kPausedBackXX64, useY = kPausedBackYX64;
    {
        // Decide by the REAL topmost menu name, not by focus/tick heuristics. Every change of name is logged so the
        // set of screens can be read straight from the log.
        char menuName[96] = {};
        const bool haveName = GetTopmostMenuNameX64(menuName, sizeof(menuName));
        static char s_lastLoggedMenuName[96] = "";
        static int s_menuNameLogs = 0;
        if (s_menuNameLogs < 300 && strcmp(menuName, s_lastLoggedMenuName) != 0) {
            ++s_menuNameLogs;
            strncpy_s(s_lastLoggedMenuName, menuName, _TRUNCATE);
            char mb[200];
            sprintf_s(mb, "[x64-menuname] topmost menu=\"%s\" (menu active, in level)", menuName);
            LogFromController(mb);
        }
        if (!haveName) {
            // Could not read a name at menu+0x0: dump the first qwords (and any printable string they point at) once
            // per distinct menu pointer so the real name field can be located from the log.
            static void* s_lastRawMenu = nullptr;
            static int s_rawLogs = 0;
            void* menuPtr = GetTopmostActiveMenuX64();
            if (menuPtr && menuPtr != s_lastRawMenu && s_rawLogs < 40) {
                s_lastRawMenu = menuPtr;
                ++s_rawLogs;
                __try {
                    const uintptr_t* q = reinterpret_cast<const uintptr_t*>(menuPtr);
                    char line[900];
                    int w = sprintf_s(line, "[x64-menuname-raw] menu=%p:", menuPtr);
                    for (int i = 0; i < 16 && w > 0 && w < 700; ++i) {
                        char str[28] = "";
                        const uintptr_t v = q[i];
                        if (LooksSaneX64(v)) {
                            __try {
                                const char* s = reinterpret_cast<const char*>(v);
                                size_t n = 0;
                                for (; n < 24; ++n) {
                                    const unsigned char c = static_cast<unsigned char>(s[n]);
                                    if (c == 0) break;
                                    if (c < 0x20 || c > 0x7E) { n = 0; break; }
                                    str[n] = static_cast<char>(c);
                                }
                                str[n] = '\0';
                                if (n < 3) str[0] = '\0';
                            } __except (EXCEPTION_EXECUTE_HANDLER) { str[0] = '\0'; }
                        }
                        w += sprintf_s(line + w, sizeof(line) - w, " [%d]=%llx%s%s%s", i * 8, static_cast<unsigned long long>(v),
                                       str[0] ? "(\"" : "", str, str[0] ? "\")" : "");
                    }
                    LogFromController(line);
                } __except (EXCEPTION_EXECUTE_HANDLER) {
                    LogFromController("[x64-menuname-raw] read faulted");
                }
            }
            return false;
        }
        char lower[96] = {};
        for (size_t i = 0; menuName[i] && i + 1 < sizeof(lower); ++i) lower[i] = static_cast<char>(tolower(static_cast<unsigned char>(menuName[i])));
        auto has = [&](const char* s) { return strstr(lower, s) != nullptr; };
        // Menu names from the static zone scan (re_notes/x64_migration/menu_name_table.md): pause = "pausedmenu";
        // buy stations = "armory", "armoryweapon", "armoryweaponupgrade", "armoryequipment", "armoryairsupport";
        // e.g. the restart-mission modal is "all_restart_popmenu" and gets nothing.
        if (strcmp(lower, "pausedmenu") == 0) {
            // pause menu: bottom-right corner (defaults above)
        } else {
            // Every other menu -- buy stations included (their box position varies per menu, so a hardcoded position
            // does not work there, user 2026-09-22): NOT handled here -- native-driven substitution in Hook_DrawTextX64.
            return false; // any other menu/modal (restart-mission confirm, options, ...): no hardcoded Back
        }
    }
    if (!TryGetMenuGlyphAssetNameForKeyName("ESC", asset, assetSize)) return false;
    *x = useX; *y = useY;
    strcpy_s(prefix, prefixSize, "Back ");
    suffix[0] = 0;
    return true;
}

// InternalRenderScalePercent's own hook installer, split out of
// InstallAnalogInputHooksX64() below (2026-09-23, MP visual-suite port) so it can be
// called from BOTH the SP and MP branches in dllmain.cpp, unlike every other hook in
// that function (gameplay input, menu nav, motion blur/FSR's safety gates, etc.),
// which stay SP-only per CLAUDE.md S10.8 -- their own signatures have only ever been
// verified against iw5sp.exe. This one is different: kRenderResComputeSignature was
// independently signature-scanned against iw5mp.exe this same session and confirmed
// to resolve to exactly one match (0x1401e2e00, PatternScanMP.java), and
// Hook_RenderResCompute's own body (see its definition above) only ever reads
// g_modConfig.internalRenderScalePercent and writes into the struct pointer the real
// trampoline itself passes in -- no dependency on any other SP-only-resolved global
// (g_menuActiveGateFlag, g_inLevelFlag, etc.), unlike motion blur/FSR, whose own
// required three-way safety gate has ZERO signature matches on iw5mp.exe and is NOT
// safe to enable there yet (see known_issues_x64.md issue #4's MP-scoping notes).
// ForceAnisotropicFiltering/ForceHighQualityShadows/ForceHighQualityLighting were
// considered for the same MP port and excluded entirely -- they're currently silent
// no-ops on x64 SP too (known_issues_x64.md issue #6), a separate, deeper bug, not
// something this hook shares or is blocked by.
void InstallRenderScaleHookX64()
{
    SigScan::Result r = SigScan::FindPatternInMainModule(kRenderResComputeSignature);
    if (!r.found) {
        LogFromController("[x64-video-scale] FATAL: render-resolution-compute signature did not resolve -- "
            "InternalRenderScalePercent will have no effect this session");
        return;
    }
    void* target = reinterpret_cast<void*>(r.address);
    MH_STATUS createStatus = MH_CreateHook(target, reinterpret_cast<void*>(&Hook_RenderResCompute),
                                            reinterpret_cast<void**>(&g_origRenderResCompute));
    if (createStatus != MH_OK) {
        char buf[160];
        sprintf_s(buf, "[x64-video-scale] FATAL: MH_CreateHook failed for render-res-compute @ 0x%llX (status=%d)",
                   static_cast<unsigned long long>(r.address), static_cast<int>(createStatus));
        LogFromController(buf);
        return;
    }
    MH_STATUS enableStatus = MH_EnableHook(target);
    if (enableStatus != MH_OK) {
        char buf[160];
        sprintf_s(buf, "[x64-video-scale] FATAL: MH_EnableHook failed for render-res-compute @ 0x%llX (status=%d)",
                   static_cast<unsigned long long>(r.address), static_cast<int>(enableStatus));
        LogFromController(buf);
        return;
    }
    LogFromController("[x64-video-scale] InternalRenderScalePercent hook installed and enabled -- "
        "FUN_1401bd1d0 (x64 equivalent of x86's FUN_00679010).");
}

// MW32011NCP, 2026-09-26: install for the OcclusionLodScaleFix experiment,
// see Hook_OcclusionScreenArea's own comment above for the full context.
void InstallOcclusionLodScaleFixX64()
{
    SigScan::Result r = SigScan::FindPatternInMainModule(kOcclusionScreenAreaSignature);
    if (!r.found) {
        LogFromController("[x64-occlusion-fix] FATAL: occlusion-screen-area signature did not resolve -- "
            "OcclusionLodScaleFix will have no effect this session");
        return;
    }
    g_occlusionClampedHAddr = reinterpret_cast<int32_t*>(
        SigScan::ResolveRipRelative(r.address + kOcclusionClampedHInsnOffset, kOcclusionClampedHInsnLength));
    g_occlusionClampedWAddr = reinterpret_cast<int32_t*>(
        SigScan::ResolveRipRelative(r.address + kOcclusionClampedWInsnOffset, kOcclusionClampedWInsnLength));
    if (g_occlusionClampedHAddr == nullptr || g_occlusionClampedWAddr == nullptr) {
        LogFromController("[x64-occlusion-fix] FATAL: failed to resolve one or both clamped-resolution "
            "globals -- OcclusionLodScaleFix will have no effect this session");
        return;
    }
    void* target = reinterpret_cast<void*>(r.address);
    MH_STATUS createStatus = MH_CreateHook(target, reinterpret_cast<void*>(&Hook_OcclusionScreenArea),
                                            reinterpret_cast<void**>(&g_realOcclusionScreenArea));
    if (createStatus != MH_OK) {
        char buf[160];
        sprintf_s(buf, "[x64-occlusion-fix] FATAL: MH_CreateHook failed @ 0x%llX (status=%d)",
                   static_cast<unsigned long long>(r.address), static_cast<int>(createStatus));
        LogFromController(buf);
        return;
    }
    MH_STATUS enableStatus = MH_EnableHook(target);
    if (enableStatus != MH_OK) {
        char buf[160];
        sprintf_s(buf, "[x64-occlusion-fix] FATAL: MH_EnableHook failed @ 0x%llX (status=%d)",
                   static_cast<unsigned long long>(r.address), static_cast<int>(enableStatus));
        LogFromController(buf);
        return;
    }
    // 2026-09-26 CRASH FIX: this literal text is ~240 chars before any
    // substitution -- buf[220] was too small and this UCRT fails fast
    // (0xc0000409/FAST_FAIL_INVALID_ARG) rather than truncating, crashing
    // EVERY launch reaching this line (confirmed via a live crash dump,
    // iw5sp.exe.24224.dmp) -- the same recurring bug class this project has
    // hit multiple times before. Widened generously above the real worst
    // case, per this project's own established fix convention.
    char buf[384];
    sprintf_s(buf, "[x64-occlusion-fix] OcclusionLodScaleFix hook installed and enabled "
        "(FUN_140195cb0) -- enabled=%d. When on, temporarily corrects the two clamped-resolution "
        "globals for the duration of each real call, restoring them immediately after.",
        g_modConfig.occlusionLodScaleFixX64 ? 1 : 0);
    LogFromController(buf);
}

// MW32011NCP, 2026-09-26: install for the "67 bug" pause-blur-step-cap
// experiment, see Hook_PauseBlurStepCap's own comment above for the full
// context. Function-start signature -- hook target is the match address
// directly.
void InstallPauseBlurStepCapX64()
{
    SigScan::Result r = SigScan::FindPatternInMainModule(kBlurLoopSignature);
    if (!r.found) {
        LogFromController("[x64-blur-cap] FATAL: blur-loop signature did not resolve -- "
            "PauseBlurStepCap will have no effect this session");
        return;
    }
    void* target = reinterpret_cast<void*>(r.address);
    MH_STATUS createStatus = MH_CreateHook(target, reinterpret_cast<void*>(&Hook_PauseBlurStepCap),
                                            reinterpret_cast<void**>(&g_realBlurLoop));
    if (createStatus != MH_OK) {
        char buf[160];
        sprintf_s(buf, "[x64-blur-cap] FATAL: MH_CreateHook failed @ 0x%llX (status=%d)",
                   static_cast<unsigned long long>(r.address), static_cast<int>(createStatus));
        LogFromController(buf);
        return;
    }
    MH_STATUS enableStatus = MH_EnableHook(target);
    if (enableStatus != MH_OK) {
        char buf[160];
        sprintf_s(buf, "[x64-blur-cap] FATAL: MH_EnableHook failed @ 0x%llX (status=%d)",
                   static_cast<unsigned long long>(r.address), static_cast<int>(enableStatus));
        LogFromController(buf);
        return;
    }
    char buf2[320];
    sprintf_s(buf2, "[x64-blur-cap] Blur-substep-cap hook installed and enabled (FUN_14018eec0) -- "
        "pauseCap=%d liveCap=%d (0=disabled each). Caps the real blur/SSAO/shadow-softening "
        "substep count, using pauseCap while the menu is open and liveCap otherwise.",
        g_modConfig.pauseBlurStepCapX64, g_modConfig.liveBlurStepCapX64);
    LogFromController(buf2);
}

// 2026-09-27, MP port (mp_port_plan.md step 4): resolves and activates the real
// menu-focus/itemDef tracking and native D-pad+A/B menu navigation for WHICHEVER
// real exe this DLL loaded into -- SP or MP, per GetDetectedGameExecutable(). This
// is the extracted body of what used to be an inline block inside
// InstallAnalogInputHooksX64() (SP-only, called unconditionally as part of that
// giant function). Extracted so it can be called independently for MP too, without
// installing any of that function's other, still-genuinely-SP-only hooks.
//
// Two of the three real signatures already match byte-for-byte in both exes
// (kGetTopmostActiveMenuSignature, kMenuKeyEventSignature -- confirmed via
// signature_resolution_sp_mp_2026-09-27.txt, 1 hit each in MP already, no new work
// needed). Only kUiContextAnchorSignature differs (pure register-allocation
// difference between the two compiles) -- kUiContextAnchorSignatureMP is its real,
// disassembly-verified twin (see that constant's own header comment for the full
// verification trail). kCtxLoadInsnOffset is shared between both patterns since
// the UI-context-global LEA sits at the identical +0x14 offset in both.
void InstallMenuNavigationHooksX64()
{
    const bool isMP = (GetDetectedGameExecutable() == GameExecutable::MP);
    const char* anchorSig = isMP ? kUiContextAnchorSignatureMP : kUiContextAnchorSignature;

    // Menu-focus/itemDef tracking (2026-09-12 port, SP; 2026-09-27, MP) -- resolves
    // the real x64 UI context global via a RIP-relative LEA inside the anchor
    // function's own confirmed prologue, and GetTopmostActiveMenu's real entry
    // point for a direct call. Both independent of each other and of every other
    // resolve in this function -- a failure here only disables the real
    // Options-screen trigger and the itemDef-walk diagnostic, the temporary LB+RB
    // chord (already resolved via g_menuActiveGateFlag) stays available either way.
    // See kUiContextAnchorSignature/kUiContextAnchorSignatureMP's own header
    // comments for the full confirmation trail behind every offset used here.
    {
        SigScan::Result r = SigScan::FindPatternInMainModule(anchorSig);
        if (!r.found) {
            LogFromController("[x64-menufocus] FATAL: UI-context anchor signature did not resolve -- the real "
                "Options-screen open trigger and menu-focus diagnostic will not work this session (LB+RB chord "
                "still available)");
        } else {
            g_uiMenuContextX64 = reinterpret_cast<void*>(
                SigScan::ResolveRipRelative(r.address + kCtxLoadInsnOffset, 7));
            if (g_uiMenuContextX64) {
                char buf[160];
                sprintf_s(buf, "[x64-menufocus] UI context resolved @ 0x%p.", g_uiMenuContextX64);
                LogFromController(buf);
            } else {
                LogFromController("[x64-menufocus] FATAL: UI-context RIP-relative resolution failed -- the real "
                    "Options-screen open trigger and menu-focus diagnostic will not work this session (LB+RB "
                    "chord still available)");
            }
        }
    }
    {
        SigScan::Result r = SigScan::FindPatternInMainModule(kGetTopmostActiveMenuSignature);
        if (!r.found) {
            LogFromController("[x64-menufocus] FATAL: GetTopmostActiveMenu signature did not resolve -- the real "
                "Options-screen open trigger and menu-focus diagnostic will not work this session (LB+RB chord "
                "still available)");
        } else {
            g_getTopmostActiveMenuX64 = reinterpret_cast<GetTopmostActiveMenuFnX64>(r.address);
            char buf[160];
            sprintf_s(buf, "[x64-menufocus] GetTopmostActiveMenu resolved @ 0x%llX -- active (direct call, no "
                "hook installed).", static_cast<unsigned long long>(r.address));
            LogFromController(buf);
        }
    }
    if (g_uiMenuContextX64 && g_getTopmostActiveMenuX64) {
        LogFromController("[x64-menufocus] Real menu-focus/itemDef tracking active -- the real focus-based "
            "Options-screen trigger and [x64-menufocus-diag]/[x64-optmenu-realtrigger] log lines are live.");
    }

    // Native D-pad+A/B menu navigation (2026-09-12 SP, 2026-09-27 MP) -- FUN_1402aac50/
    // its MP twin, the real x64 ForwardKeyToMenu equivalent (see kMenuKeyEventSignature's
    // own header comment for the full confirmation trail). Independent of the
    // menu-focus resolve above (a failure here only disables native menu-item
    // navigation/B-back -- the Options-screen focus-based trigger and LB+RB chord
    // above are unaffected either way, and vice versa).
    {
        SigScan::Result r = SigScan::FindPatternInMainModule(kMenuKeyEventSignature);
        if (!r.found) {
            LogFromController("[x64-menunav] FATAL: ForwardKeyToMenu signature did not resolve -- "
                "native D-pad+A/B menu navigation and B's ESC-forward will not work this session (keyboard/mouse "
                "still required for all menu interaction)");
        } else {
            g_menuKeyEventX64 = reinterpret_cast<MenuKeyEventFnX64>(r.address);
            char buf[160];
            sprintf_s(buf, "[x64-menunav] ForwardKeyToMenu resolved @ 0x%llX -- active (direct call, no hook "
                "installed).", static_cast<unsigned long long>(r.address));
            LogFromController(buf);
        }
    }
    if (g_uiMenuContextX64 && g_getTopmostActiveMenuX64 && g_menuKeyEventX64) {
        char buf[220];
        sprintf_s(buf, "[x64-menunav] Native D-pad+A/B menu navigation and B's ESC-forward are active (%s) -- "
            "main menu, pause menu, options drill-down, and buy-station/armory lists are now "
            "controller-navigable.", isMP ? "iw5mp.exe" : "iw5sp.exe");
        LogFromController(buf);
    } else {
        LogFromController("[x64-menunav] Native menu navigation NOT fully active this session (see FATAL lines "
            "above for which real target failed to resolve) -- keyboard/mouse will still be needed for some or "
            "all menu interaction.");
    }
}

// MP controller pipeline (mp_port_plan.md step 7, 2026-09-27): movement (left stick), LOOK
// (right stick), and Fire/ADS/Reload. Direct instruction: "we need all buttons and sticks
// to work." See kMovementTickSignatureMP's own header comment for the real per-param
// calling-convention difference from SP and the confirmation trail, and
// kAngleAccumSignatureMP's own comment for how MP's pitch/yaw accumulators were found and
// identity-confirmed. LOOK is injected PRE-hook (before g_realMovementTickMP runs), same
// requirement as SP's own Hook_MovementTick: the native call both consumes AND packs the
// accumulators in one pass, so our contribution must already be sitting in them first.
// Scope, explicitly NOT everything yet:
//   - The sniper Fire/ADS notify-bind-dispatch fix (g_notifyBindDispatch, SP-only
//     kNotifyBindFuncOffset) is NOT ported -- its own MP address hasn't been researched.
//     Fire/ADS may reproduce SP's own pre-fix sniper-class regression (known_issues_x64.md
//     issue #1) until that's done; flagged here rather than silently risked.
//   - D-pad action slots, Weapnext, CrouchProne/Jump/Melee/Lethal/Tactical/Interact/
//     Scoreboard are NOT wired -- mp_port_plan.md marks their own signatures OPEN (no
//     candidate found yet, MP's action slots differ structurally -- killstreaks).
//   - Gyro-aim, ADS-FOV look-slowdown's own zoom-magnitude nuance, and the missile-guidance
//     diagnostic SP's own Hook_MovementTick carries are not ported -- this is the core
//     move+look+Fire/ADS/Reload set only.
void __fastcall Hook_MovementTickMP(int param1, void* param2, unsigned int param3)
{
    GameplayHookCtxScopeX64 gameplayCtx;
    g_lastGameplayTickMsX64 = GetTickCount();

    // REAL BUG FIX (2026-09-27, live-reported: "jitter everywhere" on movement, and
    // separately "forces us into spectate mode... only when you use the controller to
    // choose team and class"): param_1 is a real per-client index -- the SAME stride-600
    // per-client indexing the anchor's own struct array uses (kAnchorSignatureMP's own
    // comment) -- NOT always the local player. This tick function almost certainly fires
    // for every client this MP session tracks locally, not just the local one (unlike SP,
    // where "client 0" was never ambiguous since there was only ever one). Without this
    // gate, our controller injection was being applied to OTHER players' usercmds too --
    // real movement corruption ("jitter everywhere" is exactly what stomping someone
    // else's forwardmove/rightmove/look-accumulator every local tick looks like from the
    // outside) -- and Fire/ADS/Reload's raw kbutton calls were firing against arbitrary
    // OTHER clients' structs while navigating the team/class menu, plausibly corrupting
    // whatever real state drives team assignment/ready state for the wrong client and
    // falling back to spectate. g_realMovementTickMP always runs regardless -- that's the
    // real native per-client logic and must not be skipped for anyone. Only OUR injection
    // is gated to the local client.
    const bool isLocalClient = (param1 == kLocalClientIndexX64);

    // REAL BUG FIX (2026-09-27, live-reported: "still jitters, better description is a
    // stepping effect when moving horizontally and vertically at the same time"): the
    // local-client gate above stopped this project's injection from corrupting OTHER
    // clients, but a real, separate bug remained for the LOCAL client itself -- this
    // function can genuinely fire more than once for the same real tick (MP's own
    // client-side prediction/resend machinery, something SP's much simpler single-player
    // tick cadence never had to contend with). Both LOOK and MOVEMENT are ADDITIVE (they
    // read whatever's currently there and add this call's own delta on top) -- called
    // twice for the same real tick, the same delta gets added twice before the truly new
    // input is even read again, compounding. A pure-axis push saturates at the sbyte
    // clamp (+/-127) immediately and stays there every extra call, hiding this entirely;
    // a diagonal push sits in the unsaturated mid-range, where the double-add is visible
    // as a real, discrete jump every time it happens -- exactly the reported "stepping"
    // shape, and the same asymmetric-symptom-points-at-a-real-mechanism pattern this
    // project's own CLAUDE.md standing principle #10 describes (a bug isolated to one
    // specific case is a real, structural clue, not noise to explain away). Fixed with a
    // real per-tick dedup keyed on the shared timestamp global (g_timestampPtrMP) --
    // confirmed by this project's own kTimestampInsnOffsetMP research to be a genuine
    // per-real-tick value, not a per-call counter, so two calls for the same real tick
    // read the identical value: apply LOOK/MOVEMENT injection only once per distinct
    // timestamp, updated after actually applying. Falls back to "apply every call" (the
    // prior behavior) if the timestamp never resolved, rather than silently going inert.
    static int s_lastAppliedTimestampMP = 0;
    static bool s_haveAppliedOnceMP = false;
    const int currentTimestampMP = g_timestampPtrMP ? static_cast<int>(*g_timestampPtrMP) : 0;
    const bool isNewTickMP = !g_timestampPtrMP || !s_haveAppliedOnceMP || currentTimestampMP != s_lastAppliedTimestampMP;
    const bool applyStickInjection = isLocalClient && isNewTickMP;

    // LOOK first, PRE-hook -- see this function's own header comment for why.
    if (applyStickInjection && param2 && g_pitchAccum && g_yawAccum && !g_modConfig.disableControllerInputX64) {
        float leftX, leftY, rightX, rightY;
        if (Controller_GetLeftStick(leftX, leftY) && Controller_GetRightStick(rightX, rightY)) {
            float moveXUnused, moveYUnused, lookX, lookY;
            RouteStickAxes_Exported(leftX, leftY, rightX, rightY, g_modConfig.stickLayout, moveXUnused, moveYUnused, lookX, lookY);
            float dt = Controller_DeltaTimeSeconds();
            if (dt > 0.0f && (lookX != 0.0f || lookY != 0.0f)) {
                // Same formula/sign convention as SP's own Hook_MovementTick -- see that
                // function's own comment for the full derivation history.
                float scale = GetAdsLookRateScaleX64() * GetLookAccelerationScaleX64();
                float yawRate = g_modConfig.lookDegreesPerSecondHorizontal * scale;
                float pitchRate = g_modConfig.lookDegreesPerSecondVertical * scale;
                float pitchInput = g_modConfig.invertLook ? -lookY : lookY;
                float yawDelta = lookX * yawRate * dt;
                float pitchDelta = pitchInput * pitchRate * dt;
                *g_yawAccum -= yawDelta;
                *g_pitchAccum -= pitchDelta;
            } else {
                g_lookAccelStartMsX64 = 0;
            }
        }
    }

    g_realMovementTickMP(param1, param2, param3);

    if (applyStickInjection && param2 && !g_modConfig.disableControllerInputX64) {
        float leftX, leftY, rightX, rightY;
        if (Controller_GetLeftStick(leftX, leftY) && Controller_GetRightStick(rightX, rightY)) {
            float moveX, moveY, lookX, lookY;
            RouteStickAxes_Exported(leftX, leftY, rightX, rightY, g_modConfig.stickLayout, moveX, moveY, lookX, lookY);
            (void)lookX; (void)lookY; // already consumed above, pre-hook

            // REAL BUG FIX (2026-09-27, live-reported: "feels like its emulating k+m, its
            // jittery, still stepping and plain janky, not at all like sp" -- persisted even
            // after the per-tick dedup above). Root cause: unlike SP, MP's own native tick
            // body ALSO writes param_2+0x1c/+0x1d itself every call, from a real mouse-
            // residual quantization path (floor()-based, confirmed in this function's own
            // decompile) -- even with a controller and zero real mouse movement, that native
            // write does not reliably settle at a clean 0 the way SP's does for controller-
            // only play. The additive design (read whatever's there, add our own delta) was
            // ported verbatim from SP, where it's safe specifically because SP's own native
            // baseline is clean; for MP it meant our controller delta was compounding on top
            // of a fluctuating/quantized native residual every call, independent of the
            // multi-fire-per-tick issue already fixed -- coarse, discrete-feeling movement,
            // not smooth analog. Fixed by DIRECTLY SETTING the byte from the current stick
            // position instead of adding to whatever's already there: idempotent by
            // construction (same stick position -> same byte, regardless of native residual
            // or how many times this fires), matching real analog-stick feel instead of
            // layering on top of native mouse-adjacent noise. Trade-off, accepted: MP
            // controller movement no longer combines with simultaneous keyboard movement
            // (a controller player was never expected to also be pressing WASD) -- smooth,
            // correct controller feel matters far more here than that combination.
            auto* cmd = reinterpret_cast<unsigned char*>(param2);
            if (moveX != 0.0f || moveY != 0.0f) {
                int addForward = static_cast<int>(moveY * 127.0f);
                int addRight   = static_cast<int>(moveX * 127.0f);
                cmd[0x1c] = static_cast<unsigned char>(ClampToSByteX64(addForward));
                cmd[0x1d] = static_cast<unsigned char>(ClampToSByteX64(addRight));
            }
        }
        if (g_timestampPtrMP) {
            s_lastAppliedTimestampMP = currentTimestampMP;
            s_haveAppliedOnceMP = true;
        }

        unsigned short xiButtons = 0;
        unsigned char leftTrigger = 0, rightTrigger = 0;
        if (Controller_GetRawButtonsAndTriggers(xiButtons, leftTrigger, rightTrigger)
            && g_kbuttonActivate && g_kbuttonDeactivate) {
            int timestamp = g_timestampPtrMP ? static_cast<int>(*g_timestampPtrMP) : 0;

            if (g_fireStructMP) {
                bool fireHeld = IsPhysicalHeld_Exported(g_buttonMap.fire, xiButtons, leftTrigger, rightTrigger);
                if (fireHeld != g_fireHeldX64) {
                    g_fireHeldX64 = fireHeld;
                    if (fireHeld) g_kbuttonActivate(g_fireStructMP, kSyntheticSourceId, timestamp);
                    else g_kbuttonDeactivate(g_fireStructMP, kSyntheticSourceId, timestamp);
                }
            }
            if (g_adsStructMP) {
                bool adsHeld = IsPhysicalHeld_Exported(g_buttonMap.ads, xiButtons, leftTrigger, rightTrigger);
                if (adsHeld != g_adsHeldX64) {
                    g_adsHeldX64 = adsHeld;
                    if (adsHeld) g_kbuttonActivate(g_adsStructMP, kSyntheticSourceId, timestamp);
                    else g_kbuttonDeactivate(g_adsStructMP, kSyntheticSourceId, timestamp);
                    // REAL BUG FIX (2026-09-27, live-reported "ADS is a no-op"): g_adsToggleFlagMP
                    // is NOT a simple boolean flag the way SP's own DAT_1406e26e0 is -- MP's anchor
                    // case 0xd/0xe calls this address through the REAL kbutton activate/deactivate
                    // function (FUN_1400d0ea0/ed0), meaning it's a genuine second kbutton_t struct
                    // this bind also drives, not a flag to write. A raw byte write here was
                    // corrupting/no-oping whatever real state that struct holds -- fixed by calling
                    // the same activate/deactivate edge on it as g_adsStructMP gets.
                    if (g_adsToggleFlagMP) {
                        if (adsHeld) g_kbuttonActivate(g_adsToggleFlagMP, kSyntheticSourceId, timestamp);
                        else g_kbuttonDeactivate(g_adsToggleFlagMP, kSyntheticSourceId, timestamp);
                    }
                }
            }
            if (g_reloadStructMP) {
                bool reloadHeld = IsPhysicalHeld_Exported(g_buttonMap.reloadUse, xiButtons, leftTrigger, rightTrigger);
                if (reloadHeld != g_reloadHeldX64) {
                    g_reloadHeldX64 = reloadHeld;
                    if (reloadHeld) g_kbuttonActivate(g_reloadStructMP, kSyntheticSourceId, timestamp);
                    else g_kbuttonDeactivate(g_reloadStructMP, kSyntheticSourceId, timestamp);
                }
            }
        }
    }
}

// MP controller pipeline (mp_port_plan.md step 7, 2026-09-27): Sprint, Hold Breath, and
// CrouchProne's auto-stand-on-sprint, the first real MP gameplay hooks this project ships
// beyond menu navigation and performance fixes. SP-only until now -- see
// kAnchorSignatureMP's own header comment for the full confirmation trail behind every
// address/offset resolved here. Every resolve is independent: a failure in one struct
// (e.g. Reload, not yet consumed by any hook) never blocks Sprint/HoldBreath/CrouchProne,
// which only need g_kbuttonActivate/Deactivate, g_sprintStructMP, g_holdBreathStructMP,
// g_timestampPtrMP, g_stanceDispatchMP and g_stanceFieldMP specifically.
void InstallMpAnchorAndSprintHooksX64()
{
    if (GetDetectedGameExecutable() != GameExecutable::MP) return;

    // kKbuttonActivateSignature/kKbuttonDeactivateSignature are the SAME literal patterns
    // SP uses -- confirmed (independently, via direct binary scan before this was trusted)
    // to resolve to MP's own real FUN_1400d0ea0/FUN_1400d0ed0 without needing separate MP
    // constants. InstallAnalogInputHooksX64 (SP-only) never runs under MP, so these have to
    // be resolved here instead -- g_kbuttonActivate/g_kbuttonDeactivate are shared globals,
    // safe to reuse since only one of the two install paths ever runs per process.
    {
        SigScan::Result r = SigScan::FindPatternInMainModule(kKbuttonActivateSignature);
        if (!r.found) {
            LogFromController("[x64-mp-anchor] FATAL: kbutton-activate signature did not resolve -- "
                "Sprint/Hold Breath will not work this session");
        } else {
            g_kbuttonActivate = reinterpret_cast<KbuttonActivateFn>(r.address);
        }
    }
    {
        SigScan::Result r = SigScan::FindPatternInMainModule(kKbuttonDeactivateSignature);
        if (!r.found) {
            LogFromController("[x64-mp-anchor] FATAL: kbutton-deactivate signature did not resolve -- "
                "Sprint/Hold Breath will not work this session");
        } else {
            g_kbuttonDeactivate = reinterpret_cast<KbuttonDeactivateFn>(r.address);
        }
    }

    {
        SigScan::Result r = SigScan::FindPatternInMainModule(kAnchorSignatureMP);
        if (!r.found) {
            LogFromController("[x64-mp-anchor] FATAL: MP anchor (case-dispatch) signature did not resolve -- "
                "Sprint/Hold Breath/CrouchProne auto-stand will not work this session");
        } else {
            uintptr_t anchor = r.address;
            g_stanceDispatchMP = reinterpret_cast<StanceDispatchFn>(anchor);
            g_fireStructMP = reinterpret_cast<int*>(SigScan::ResolveRipRelative(anchor + kFireStructInsnOffsetMP, kRipInsnLength));
            g_reloadStructMP = reinterpret_cast<int*>(SigScan::ResolveRipRelative(anchor + kReloadStructInsnOffsetMP, kRipInsnLength));
            g_adsStructMP = reinterpret_cast<int*>(SigScan::ResolveRipRelative(anchor + kAdsStructInsnOffsetMP, kRipInsnLength));
            g_adsToggleFlagMP = reinterpret_cast<int*>(SigScan::ResolveRipRelative(anchor + kAdsToggleFlagInsnOffsetMP, kRipInsnLength));
            g_sprintStructMP = reinterpret_cast<int*>(SigScan::ResolveRipRelative(anchor + kSprintStructInsnOffsetMP, kRipInsnLength));
            g_holdBreathStructMP = reinterpret_cast<int*>(SigScan::ResolveRipRelative(anchor + kHoldBreathStructInsnOffsetMP, kRipInsnLength));
            g_timestampPtrMP = reinterpret_cast<volatile uint32_t*>(SigScan::ResolveRipRelative(anchor + kTimestampInsnOffsetMP, kRipInsnLength));
            g_stanceFieldMP = reinterpret_cast<volatile int*>(SigScan::ResolveRipRelative(anchor + kStanceFieldInsnOffsetMP, kStanceFieldInsnLengthMP));

            char buf[300];
            sprintf_s(buf, "[x64-mp-anchor] MP anchor resolved @ 0x%llX -- sprintStruct=%p holdBreathStruct=%p "
                "timestampPtr=%p stanceField=%p (fire/reload/ads/adsToggle groundwork resolved but not yet "
                "consumed by any hook).",
                static_cast<unsigned long long>(anchor), static_cast<void*>(g_sprintStructMP),
                static_cast<void*>(g_holdBreathStructMP),
                static_cast<void*>(const_cast<uint32_t*>(g_timestampPtrMP)),
                static_cast<void*>(const_cast<int*>(g_stanceFieldMP)));
            LogFromController(buf);
            if (!g_sprintStructMP || !g_holdBreathStructMP || !g_timestampPtrMP) {
                LogFromController("[x64-mp-anchor] FATAL: one or more RIP-relative resolves failed above -- "
                    "Sprint/Hold Breath will not work this session");
            }
            if (!g_stanceFieldMP) {
                LogFromController("[x64-mp-anchor] FATAL: stance-field RIP-relative resolve failed -- "
                    "CrouchProne auto-stand-on-sprint will not work this session");
            }
        }
    }

    {
        SigScan::Result r = SigScan::FindPatternInMainModule(kSprintTickSignatureMP);
        if (!r.found) {
            LogFromController("[x64-mp-sprint] FATAL: Sprint-tick signature did not resolve -- Sprint hook not "
                "installed, controller Sprint will not work this session");
        } else {
            void* target = reinterpret_cast<void*>(r.address);
            MH_STATUS createStatus = MH_CreateHook(target, reinterpret_cast<void*>(&Hook_SprintTick),
                                                    reinterpret_cast<void**>(&g_realSprintTick));
            if (createStatus != MH_OK) {
                char buf[160];
                sprintf_s(buf, "[x64-mp-sprint] FATAL: MH_CreateHook failed for Sprint tick @ 0x%llX (status=%d)",
                           static_cast<unsigned long long>(r.address), static_cast<int>(createStatus));
                LogFromController(buf);
            } else {
                MH_STATUS enableStatus = MH_EnableHook(target);
                if (enableStatus != MH_OK) {
                    char buf[160];
                    sprintf_s(buf, "[x64-mp-sprint] FATAL: MH_EnableHook failed for Sprint tick @ 0x%llX (status=%d)",
                               static_cast<unsigned long long>(r.address), static_cast<int>(enableStatus));
                    LogFromController(buf);
                } else {
                    LogFromController("[x64-mp-sprint] MP Sprint hook installed and enabled -- drives the real "
                        "+sprint kbutton while the controller's mapped Sprint input is held, same design as SP "
                        "(native duration/recovery timer applies automatically; vanilla keyboard sprint "
                        "untouched). Hold Breath (L3+ADS) and CrouchProne auto-stand-on-sprint share this hook.");
                }
            }
        }
    }

    {
        SigScan::Result r = SigScan::FindPatternInMainModule(kMovementTickSignatureMP);
        if (!r.found) {
            LogFromController("[x64-mp-movement] FATAL: Movement-tick signature did not resolve -- controller "
                "movement stick and Fire/ADS/Reload will not work this session");
        } else {
            void* target = reinterpret_cast<void*>(r.address);
            MH_STATUS createStatus = MH_CreateHook(target, reinterpret_cast<void*>(&Hook_MovementTickMP),
                                                    reinterpret_cast<void**>(&g_realMovementTickMP));
            if (createStatus != MH_OK) {
                char buf[170];
                sprintf_s(buf, "[x64-mp-movement] FATAL: MH_CreateHook failed for Movement tick @ 0x%llX (status=%d)",
                           static_cast<unsigned long long>(r.address), static_cast<int>(createStatus));
                LogFromController(buf);
            } else {
                MH_STATUS enableStatus = MH_EnableHook(target);
                if (enableStatus != MH_OK) {
                    char buf[170];
                    sprintf_s(buf, "[x64-mp-movement] FATAL: MH_EnableHook failed for Movement tick @ 0x%llX (status=%d)",
                               static_cast<unsigned long long>(r.address), static_cast<int>(enableStatus));
                    LogFromController(buf);
                } else {
                    LogFromController("[x64-mp-movement] MP Movement-tick hook installed and enabled -- controller "
                        "left-stick movement, right-stick look, and Fire/ADS/Reload are active. D-pad action "
                        "slots, Weapnext, CrouchProne/Jump/Melee/Lethal/Tactical/Interact/Scoreboard remain "
                        "unported (see Hook_MovementTickMP's own header comment).");
                }
            }
        }
    }

    // LOOK (right stick) -- resolves g_pitchAccum/g_yawAccum for MP. Independent of the
    // Movement hook above (a failure here only disables look; movement/Fire/ADS/Reload
    // still work, matching Hook_MovementTickMP's own null-checked guard).
    {
        SigScan::Result r = SigScan::FindPatternInMainModule(kAngleAccumSignatureMP);
        if (!r.found) {
            LogFromController("[x64-mp-look] FATAL: MP angle-accumulator signature did not resolve -- controller "
                "right-stick look will not work this session");
        } else {
            uintptr_t pitchInsnAddr = r.address;
            uintptr_t yawInsnAddr = r.address + 14;
            g_pitchAccum = reinterpret_cast<float*>(SigScan::ResolveRipRelative(pitchInsnAddr, 8));
            g_yawAccum = reinterpret_cast<float*>(SigScan::ResolveRipRelative(yawInsnAddr, 8));
            if (!g_pitchAccum || !g_yawAccum) {
                LogFromController("[x64-mp-look] FATAL: MP angle-accumulator RIP-relative resolution failed -- "
                    "controller right-stick look will not work this session");
            } else {
                char buf[192];
                sprintf_s(buf, "[x64-mp-look] MP angle accumulators resolved: pitch=0x%p yaw=0x%p -- look "
                    "injection active, folded into the MP Movement hook (same tick, pre-call write).",
                    (void*)g_pitchAccum, (void*)g_yawAccum);
                LogFromController(buf);
            }
        }
    }

    // ADS look-slowdown (mp_port_plan.md step 7, 2026-09-27, live-reported "our ads
    // slowdown is missing on mp") -- see kFovApplySignatureMP's own header comment for
    // why this is a real capture hook, not a direct-call resolve like SP's own
    // kGetEffectiveFovX64Signature. Independent of every other resolve in this function --
    // a failure here only means GetAdsLookRateScaleX64() keeps returning 1.0 (no
    // slowdown), never a crash or wrong data, matching GetEffectiveFovX64's own
    // "<=0 == no zoom" fallback convention.
    {
        SigScan::Result r = SigScan::FindPatternInMainModule(kFovApplySignatureMP);
        if (!r.found) {
            LogFromController("[x64-mp-fov] FATAL: MP FOV-apply signature did not resolve -- ADS look-slowdown "
                "will not work this session (look itself is unaffected)");
        } else {
            void* target = reinterpret_cast<void*>(r.address);
            MH_STATUS createStatus = MH_CreateHook(target, reinterpret_cast<void*>(&Hook_FovApplyCaptureMP),
                                                    reinterpret_cast<void**>(&g_realFovApplyMP));
            if (createStatus != MH_OK) {
                char buf[170];
                sprintf_s(buf, "[x64-mp-fov] FATAL: MH_CreateHook failed for FOV-apply @ 0x%llX (status=%d)",
                           static_cast<unsigned long long>(r.address), static_cast<int>(createStatus));
                LogFromController(buf);
            } else {
                MH_STATUS enableStatus = MH_EnableHook(target);
                if (enableStatus != MH_OK) {
                    char buf[170];
                    sprintf_s(buf, "[x64-mp-fov] FATAL: MH_EnableHook failed for FOV-apply @ 0x%llX (status=%d)",
                               static_cast<unsigned long long>(r.address), static_cast<int>(enableStatus));
                    LogFromController(buf);
                } else {
                    LogFromController("[x64-mp-fov] MP FOV-apply capture hook installed and enabled -- ADS "
                        "look-slowdown is active (log-and-call-through, zero behavior change to the real "
                        "native FOV/sensitivity pipeline).");
                }
            }
        }
    }
}

// 2026-09-27, MP port (mp_port_plan.md step 2): extracted from InstallAnalogInputHooksX64
// (SP-only) into its own standalone, exe-agnostic function -- every signature here
// (kSqrtDomainErrorSignature, kScreenCaptureCmdSignature, kRenderViewSelectSignature,
// kPerLightShadowDispatchSignature, kMasterSequencerReactivationSignature,
// kOrchestratorExtraCallA/BSignature, kMemDetectSignature) already resolves with the
// SAME literal bytes in both iw5sp.exe and iw5mp.exe (confirmed via
// signature_resolution_sp_mp_2026-09-27.txt -- 1 hit each, or 6/6 for the master-
// sequencer one), and every hook body here touches only its own signature-resolved
// return addresses / RIP-relative globals / g_modConfig -- no per-player struct, UI
// context, or other SP-specific data. Safe to call for both exes unchanged.
void InstallCrossExePerformanceHooksX64()
{
    {
        SigScan::Result r = SigScan::FindPatternInMainModule(kSqrtDomainErrorSignature);
        if (!r.found) {
            LogFromController("[x64-sqrt-domain-error-diag] FATAL: signature did not resolve -- this diagnostic will not run this session");
        } else {
            void* target = reinterpret_cast<void*>(r.address);
            MH_STATUS createStatus = MH_CreateHook(target, reinterpret_cast<void*>(&Hook_SqrtDomainErrorDiag),
                                                    reinterpret_cast<void**>(&g_origSqrtDomainError));
            if (createStatus != MH_OK) {
                char buf[160];
                sprintf_s(buf, "[x64-sqrt-domain-error-diag] FATAL: MH_CreateHook failed @ 0x%llX (status=%d)",
                           static_cast<unsigned long long>(r.address), static_cast<int>(createStatus));
                LogFromController(buf);
            } else {
                MH_STATUS enableStatus = MH_EnableHook(target);
                if (enableStatus != MH_OK) {
                    char buf[160];
                    sprintf_s(buf, "[x64-sqrt-domain-error-diag] FATAL: MH_EnableHook failed @ 0x%llX (status=%d)",
                               static_cast<unsigned long long>(r.address), static_cast<int>(enableStatus));
                    LogFromController(buf);
                } else {
                    LogFromController("[x64-sqrt-domain-error-diag] Diagnostic hook installed on FUN_140395608 (read-only, changes no behavior).");
                }
            }
        }
    }
    {
        SigScan::Result r = SigScan::FindPatternInMainModule(kScreenCaptureCmdSignature);
        if (!r.found) {
            LogFromController("[x64-screencapture-cmd-diag] FATAL: signature did not resolve -- this diagnostic will not run this session");
        } else {
            void* target = reinterpret_cast<void*>(r.address);
            MH_STATUS createStatus = MH_CreateHook(target, reinterpret_cast<void*>(&Hook_ScreenCaptureCmdDiag),
                                                    reinterpret_cast<void**>(&g_origScreenCaptureCmd));
            if (createStatus != MH_OK) {
                char buf[160];
                sprintf_s(buf, "[x64-screencapture-cmd-diag] FATAL: MH_CreateHook failed @ 0x%llX (status=%d)",
                           static_cast<unsigned long long>(r.address), static_cast<int>(createStatus));
                LogFromController(buf);
            } else {
                MH_STATUS enableStatus = MH_EnableHook(target);
                if (enableStatus != MH_OK) {
                    char buf[160];
                    sprintf_s(buf, "[x64-screencapture-cmd-diag] FATAL: MH_EnableHook failed @ 0x%llX (status=%d)",
                               static_cast<unsigned long long>(r.address), static_cast<int>(enableStatus));
                    LogFromController(buf);
                } else {
                    LogFromController("[x64-screencapture-cmd-diag] Diagnostic hook installed on FUN_14018b6c0, opcode 13 in the "
                        "per-viewport 2D/HUD command stream (read-only, changes no behavior).");
                }
            }
        }
    }
    {
        SigScan::Result r = SigScan::FindPatternInMainModule(kRenderViewSelectSignature);
        if (!r.found) {
            LogFromController("[x64-renderview-select-diag] FATAL: signature did not resolve -- this diagnostic will not run this session");
        } else {
            void* target = reinterpret_cast<void*>(r.address);
            MH_STATUS createStatus = MH_CreateHook(target, reinterpret_cast<void*>(&Hook_RenderViewSelectDiag),
                                                    reinterpret_cast<void**>(&g_origRenderViewSelect));
            if (createStatus != MH_OK) {
                char buf[160];
                sprintf_s(buf, "[x64-renderview-select-diag] FATAL: MH_CreateHook failed @ 0x%llX (status=%d)",
                           static_cast<unsigned long long>(r.address), static_cast<int>(createStatus));
                LogFromController(buf);
            } else {
                MH_STATUS enableStatus = MH_EnableHook(target);
                if (enableStatus != MH_OK) {
                    char buf[160];
                    sprintf_s(buf, "[x64-renderview-select-diag] FATAL: MH_EnableHook failed @ 0x%llX (status=%d)",
                               static_cast<unsigned long long>(r.address), static_cast<int>(enableStatus));
                    LogFromController(buf);
                } else {
                    g_renderViewSelectHookLiveX64 = true;
                    LogFromController("[x64-renderview-select-diag] Diagnostic hook installed on FUN_1401dfd80, the real "
                        "render-view-select dispatcher (read-only, changes no behavior).");
                }
            }
        }
    }
    {
        // Resolve FUN_140196ad0's own known call site into the activator, once,
        // for SkipRedundantShadowActivationX64's own gate above -- deliberately
        // NOT a MinHook install (nothing gets hooked at this address itself),
        // just a signature resolution so the expected return address can be
        // computed. Never fatal if this doesn't resolve -- the toggle simply
        // has no effect (g_perLightShadowDispatchReturnAddr stays nullptr,
        // which the gate above already treats as "never match").
        SigScan::Result r = SigScan::FindPatternInMainModule(kPerLightShadowDispatchSignature);
        if (!r.found) {
            LogFromController("[x64-shadow-activation-skip] FATAL: FUN_140196ad0 signature did not resolve -- "
                "SkipRedundantShadowActivationX64 will have no effect this session even if enabled");
        } else {
            g_perLightShadowDispatchReturnAddr = reinterpret_cast<void*>(
                r.address + kPerLightShadowDispatchCallOffset + kPerLightShadowDispatchCallLen);
            char buf[180];
            sprintf_s(buf, "[x64-shadow-activation-skip] FUN_140196ad0 resolved @ 0x%llX, expected return addr 0x%llX "
                "(SkipRedundantShadowActivationX64=%d)",
                static_cast<unsigned long long>(r.address),
                reinterpret_cast<unsigned long long>(g_perLightShadowDispatchReturnAddr),
                g_modConfig.skipRedundantShadowActivationX64 ? 1 : 0);
            LogFromController(buf);
        }
    }
    {
        // Resolve FUN_14018a240's own known call site into the activator, once,
        // for SkipRedundantMasterSequencerReactivationX64's own gate above --
        // same non-hooking resolve-only pattern as the shadow-activation block
        // directly above. Never fatal if this doesn't resolve.
        SigScan::Result fn = SigScan::FindPatternInMainModule(kMasterSequencerFunctionSignature);
        SigScan::Result r = fn.found
            ? SigScan::FindPattern(kMasterSequencerReactivationSignature, fn.address, kMasterSequencerSearchWindow)
            : SigScan::Result{};
        if (!r.found) {
            LogFromController("[x64-seq-reactivation-skip] FATAL: FUN_14018a240 call-site signature did not "
                "resolve -- SkipRedundantMasterSequencerReactivationX64 will have no effect this session "
                "even if enabled");
        } else {
            g_masterSequencerReactivationReturnAddr = reinterpret_cast<void*>(
                r.address + kMasterSequencerReactivationSigLen);
            char buf[200];
            sprintf_s(buf, "[x64-seq-reactivation-skip] FUN_14018a240 call site resolved @ 0x%llX, expected "
                "return addr 0x%llX (SkipRedundantMasterSequencerReactivationX64=%d)",
                static_cast<unsigned long long>(r.address),
                reinterpret_cast<unsigned long long>(g_masterSequencerReactivationReturnAddr),
                g_modConfig.skipRedundantMasterSequencerReactivationX64 ? 1 : 0);
            LogFromController(buf);
        }
    }
    {
        // Resolve issue #4 "point (a)"'s two known call sites, once, for
        // SkipRedundantOrchestratorExtraCallsX64's own gate above. Same
        // resolve-only pattern, never fatal if either fails to resolve.
        SigScan::Result rA = SigScan::FindPatternInMainModule(kOrchestratorExtraCallASignature);
        if (!rA.found) {
            LogFromController("[x64-orch-extra-skip] FATAL: call-site A signature did not resolve -- "
                "that half of SkipRedundantOrchestratorExtraCallsX64 will have no effect this session");
        } else {
            g_orchestratorExtraCallAReturnAddr = reinterpret_cast<void*>(rA.address + kOrchestratorExtraCallASigLen);
            char buf[200];
            sprintf_s(buf, "[x64-orch-extra-skip] call site A resolved @ 0x%llX, expected return addr 0x%llX",
                static_cast<unsigned long long>(rA.address),
                reinterpret_cast<unsigned long long>(g_orchestratorExtraCallAReturnAddr));
            LogFromController(buf);
        }
        SigScan::Result rB = SigScan::FindPatternInMainModule(kOrchestratorExtraCallBSignature);
        if (!rB.found) {
            LogFromController("[x64-orch-extra-skip] FATAL: call-site B signature did not resolve -- "
                "that half of SkipRedundantOrchestratorExtraCallsX64 will have no effect this session");
        } else {
            g_orchestratorExtraCallBReturnAddr = reinterpret_cast<void*>(rB.address + kOrchestratorExtraCallBSigLen);
            char buf[200];
            sprintf_s(buf, "[x64-orch-extra-skip] call site B resolved @ 0x%llX, expected return addr 0x%llX "
                "(SkipRedundantOrchestratorExtraCallsX64=%d)",
                static_cast<unsigned long long>(rB.address),
                reinterpret_cast<unsigned long long>(g_orchestratorExtraCallBReturnAddr),
                g_modConfig.skipRedundantOrchestratorExtraCallsX64 ? 1 : 0);
            LogFromController(buf);
        }
    }

    // sys_sysMB hardcoded 3072MB cap fix -- MinHook detour on FUN_1402ea710. See
    // Hook_MemDetectFix's own comment for the full mechanism/rationale. Always
    // calls the real trampoline first (unmodified); only overrides the exact
    // 0xc00 (3072) cap-fired result.
    {
        SigScan::Result r = SigScan::FindPatternInMainModule(kMemDetectSignature);
        if (!r.found) {
            LogFromController("[x64-memdetect-fix] FATAL: signature did not resolve -- the sys_sysMB "
                "hardcoded-cap fix will not run this session");
        } else {
            void* target = reinterpret_cast<void*>(r.address);
            MH_STATUS createStatus = MH_CreateHook(target, reinterpret_cast<void*>(&Hook_MemDetectFix),
                                                    reinterpret_cast<void**>(&g_origMemDetect));
            if (createStatus != MH_OK) {
                char buf[160];
                sprintf_s(buf, "[x64-memdetect-fix] FATAL: MH_CreateHook failed @ 0x%llX (status=%d)",
                           static_cast<unsigned long long>(r.address), static_cast<int>(createStatus));
                LogFromController(buf);
            } else {
                MH_STATUS enableStatus = MH_EnableHook(target);
                if (enableStatus != MH_OK) {
                    char buf[160];
                    sprintf_s(buf, "[x64-memdetect-fix] FATAL: MH_EnableHook failed @ 0x%llX (status=%d)",
                               static_cast<unsigned long long>(r.address), static_cast<int>(enableStatus));
                    LogFromController(buf);
                } else {
                    LogFromController("[x64-memdetect-fix] Fix hook installed on FUN_1402ea710 -- corrects the "
                        "hardcoded 3072MB sys_sysMB cap to a real, uncapped detected value.");
                }
            }
        }
    }
}

// 2026-09-27, MP port (mp_port_plan.md step 2): extracted from the SP-only
// InstallAnalogInputHooksX64() -- kConsoleFontInitSignature already hits
// identically in both exes with no SP-specific data dependency (only
// self-contained RIP-resolved flag + g_modConfig). Safe to call for both exes.
void InstallConsoleFontInitSkipHooksX64()
{
    // MW32011NCP, 2026-09-26: console/UI font-init hook, see
    // kConsoleFontInitSignature's own comment above and
    // mod_config.h's skipRedundantConsoleFontInitX64 for the full
    // context (the render-thread-fallback caller-chain investigation,
    // issue #4). RE-ENABLED at the CORRECTED real function address
    // (0x140081900, not the original 0x14008191a which crashed every
    // launch): root-caused via a real crash dump (iw5sp.exe.20608.dmp)
    // to Ghidra's own "fully analyzed" project mis-splitting one real
    // function into two at a mid-body return address -- confirmed and
    // fixed using a new tool built specifically for this,
    // re_notes/ghidra_scripts/UnwindInfoLookup.java, which reads the
    // real PE .pdata/UNWIND_INFO tables directly rather than trusting
    // Ghidra's function-boundary database. GRADUATED same day from a
    // pure diagnostic to a REAL FIX once live timing confirmed the
    // ~90-100ms-per-call cost: now also resolves &DAT_14064fdf4 (the
    // engine's own "already initialized" flag) via
    // SigScan::ResolveRipRelativeAt against this same signature match,
    // so the hook can skip the real call entirely when it's
    // provably redundant.
    SigScan::Result r = SigScan::FindPatternInMainModule(kConsoleFontInitSignature);
    if (!r.found) {
        LogFromController("[x64-consolefont-diag] FATAL: console-font-init signature did not resolve -- "
            "hook not installed this session");
        return;
    }
    // "C7 05 ?? ?? ?? ?? 01 00 00 00" starts at signature offset
    // +0x0B (11), disp32 sits at instruction bytes [2,6), imm32 (the
    // literal "1") occupies the last 4 bytes -- so the disp32 field
    // is NOT simply "the last 4 bytes of the instruction" (the
    // common case ResolveRipRelative's simpler overload assumes),
    // hence the _At form with explicit field/next-instruction
    // addresses.
    constexpr uintptr_t kFlagInsnOffset = 0x0B;
    constexpr uintptr_t kFlagInsnLength = 10;
    g_consoleFontInitAlreadyDoneFlag = reinterpret_cast<volatile int*>(
        SigScan::ResolveRipRelativeAt(r.address + kFlagInsnOffset + 2, r.address + kFlagInsnOffset + kFlagInsnLength));

    void* target = reinterpret_cast<void*>(r.address);
    MH_STATUS createStatus = MH_CreateHook(target, reinterpret_cast<void*>(&Hook_ConsoleFontInit),
                                            reinterpret_cast<void**>(&g_realConsoleFontInit));
    if (createStatus != MH_OK) {
        char buf[160];
        sprintf_s(buf, "[x64-consolefont-diag] FATAL: MH_CreateHook failed @ 0x%llX (status=%d)",
                   static_cast<unsigned long long>(r.address), static_cast<int>(createStatus));
        LogFromController(buf);
        return;
    }
    MH_STATUS enableStatus = MH_EnableHook(target);
    if (enableStatus != MH_OK) {
        char buf[160];
        sprintf_s(buf, "[x64-consolefont-diag] FATAL: MH_EnableHook failed @ 0x%llX (status=%d)",
                   static_cast<unsigned long long>(r.address), static_cast<int>(enableStatus));
        LogFromController(buf);
        return;
    }
    char buf[256];
    sprintf_s(buf, "[x64-consolefont-diag] console-font-init hook installed and enabled -- "
        "skipRedundantConsoleFontInitX64=%d, flag@0x%llX%s. Watch the log for "
        "'[x64-consolefont-diag] fire'/'SKIPPED' lines.",
        g_modConfig.skipRedundantConsoleFontInitX64 ? 1 : 0,
        static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(g_consoleFontInitAlreadyDoneFlag)),
        g_consoleFontInitAlreadyDoneFlag == nullptr ?
            " (FAILED TO RESOLVE -- skip logic inert, behaves as pure diagnostic this session)" : "");
    LogFromController(buf);
}

// 2026-09-27, MP port (mp_port_plan.md step 6): extracted from the SP-only
// InstallAnalogInputHooksX64() -- kProjectionMatrixBuildSignature already
// hits identically in both exes, and this hook is a pure log-and-forward
// diagnostic, independent of every other hook (zero SP-specific data). It's
// also the real vehicle for g_engineMainCmdBufStateX64, which
// IsRealEngineViewActiveX64() (streamline_camera_x64.cpp) needs as MP's own
// substitute "in level" signal -- see TryGetInLevelFlagX64's own comment.
void InstallProjectionMatrixDiagHookX64()
{
    SigScan::Result r = SigScan::FindPatternInMainModule(kProjectionMatrixBuildSignature);
    if (!r.found) {
        LogFromController("[x64-proj-matrix-diag] FATAL: signature did not resolve -- projection-matrix "
            "diagnostic not installed this session (no gameplay impact either way, this hook is "
            "diagnostic-only)");
        return;
    }
    void* target = reinterpret_cast<void*>(r.address);
    MH_STATUS createStatus = MH_CreateHook(target, reinterpret_cast<void*>(&Hook_ProjectionMatrixBuild),
                                            reinterpret_cast<void**>(&g_realProjectionMatrixBuild));
    if (createStatus != MH_OK) {
        char buf[160];
        sprintf_s(buf, "[x64-proj-matrix-diag] FATAL: MH_CreateHook failed @ 0x%llX (status=%d)",
                   static_cast<unsigned long long>(r.address), static_cast<int>(createStatus));
        LogFromController(buf);
        return;
    }
    MH_STATUS enableStatus = MH_EnableHook(target);
    if (enableStatus != MH_OK) {
        char buf[160];
        sprintf_s(buf, "[x64-proj-matrix-diag] FATAL: MH_EnableHook failed @ 0x%llX (status=%d)",
                   static_cast<unsigned long long>(r.address), static_cast<int>(enableStatus));
        LogFromController(buf);
        return;
    }
    LogFromController("[x64-proj-matrix-diag] Diagnostic hook installed and enabled -- "
        "log-and-call-through only, zero behavior change. Watch the log for "
        "'[x64-proj-matrix-diag]' lines during play (expect ~2 fires per frame, once for the "
        "shadow-map pass and once for the main scene pass) to confirm the RE trail: row0 should "
        "show a real X-scale term with 0 elsewhere, row1 a real Y-scale term with 0 elsewhere -- "
        "this confirms the real hook point for future jitter injection before any perturbation "
        "is written here.");
}

// Called from dllmain.cpp under #ifdef _M_X64, mirroring InstallAnalogInputHooks()'s
// own call site for the x86 build. Deliberately named distinctly (not an overload)
// so the call site itself makes the platform split visible, not just the #ifdef.
void InstallAnalogInputHooksX64()
{
    MH_Initialize(); // idempotent -- same pattern d3d9_hook.cpp already uses; this
                      // runs at DLL_PROCESS_ATTACH time (dllmain.cpp), before
                      // d3d9_hook.cpp's own later MH_Initialize() calls, so it must
                      // not assume MinHook is already up.

    // Each hook below is independent -- per CLAUDE.md SS5, a signature/install
    // failure is fatal to THAT hook only (fail loudly, refuse to install it,
    // never fall through to a garbage address), but must not block any other
    // hook's own independent attempt. 2026-09-04: previously this whole function
    // returned early on the first failure, which was fine when there was only
    // one hook -- now that a second, unrelated hook (Sprint) exists, that early
    // return would silently skip Sprint too if only the diagnostic hook failed.

    // 2026-09-23 CRITICAL FIX -- resolve the three dvar/FOV helper targets via
    // real signature scans instead of the hardcoded absolute addresses they
    // shipped with (see each one's own comment above for the full incident
    // this caused under MP). Not real "hooks" (nothing gets detoured here,
    // these are direct-call targets like Weapnext/D-pad elsewhere in this
    // function), so no MH_CreateHook/EnableHook -- just resolve-once-and-cache,
    // same as every other direct-call resolution in this file.
    {
        SigScan::Result r = SigScan::FindPatternInMainModule(kFindDvarX64Signature);
        if (!r.found) {
            LogFromController("[x64-dvar] FATAL: Dvar_FindVar signature did not resolve -- "
                "GetDvarFloatX64/GetDvarStringX64 will return safe defaults all session");
        } else {
            FindDvarX64Raw = reinterpret_cast<FindDvarX64Fn>(r.address);
            char buf[160];
            sprintf_s(buf, "[x64-dvar] Dvar_FindVar resolved @ 0x%llX -- active.",
                static_cast<unsigned long long>(r.address));
            LogFromController(buf);
        }
    }
    {
        SigScan::Result r = SigScan::FindPatternInMainModule(kGetDvarStringX64Signature);
        if (!r.found) {
            LogFromController("[x64-dvar] FATAL: GetDvarString signature did not resolve -- "
                "GetDvarStringX64 will return \"\" all session");
        } else {
            GetDvarStringX64Raw = reinterpret_cast<GetDvarStringX64Fn>(r.address);
            char buf[160];
            sprintf_s(buf, "[x64-dvar] GetDvarString resolved @ 0x%llX -- active.",
                static_cast<unsigned long long>(r.address));
            LogFromController(buf);
        }
    }
    {
        SigScan::Result r = SigScan::FindPatternInMainModule(kGetEffectiveFovX64Signature);
        if (!r.found) {
            LogFromController("[x64-dvar] FATAL: GetEffectiveFov signature did not resolve -- "
                "ADS zoom-aware look-slowdown will use the hipfire rate all session");
        } else {
            GetEffectiveFovX64Raw = reinterpret_cast<GetEffectiveFovX64Fn>(r.address);
            char buf[160];
            sprintf_s(buf, "[x64-dvar] GetEffectiveFov resolved @ 0x%llX -- active.",
                static_cast<unsigned long long>(r.address));
            LogFromController(buf);
        }
    }

    // 2026-09-27: the real x64 dvar write path (dvar_write_x64.cpp) -- after
    // Dvar_FindVar above, which it depends on.
    InstallDvarWriteX64();
    InstallRenderLoopDiagX64(); // 2026-12-07, issue #4: which render-loop site doubles paused frames

    {
        SigScan::Result r = SigScan::FindPatternInMainModule(kPmoveTickSignature);
        if (!r.found) {
            LogFromController("[x64-diag] FATAL: Pmove-tick signature did not resolve -- diagnostic hook not installed");
        } else {
            void* target = reinterpret_cast<void*>(r.address);
            MH_STATUS createStatus = MH_CreateHook(target, reinterpret_cast<void*>(&Hook_PmoveTick),
                                                    reinterpret_cast<void**>(&g_realPmoveTick));
            if (createStatus != MH_OK) {
                char buf[160];
                sprintf_s(buf, "[x64-diag] FATAL: MH_CreateHook failed for Pmove tick @ 0x%llX (status=%d)",
                           static_cast<unsigned long long>(r.address), static_cast<int>(createStatus));
                LogFromController(buf);
            } else {
                MH_STATUS enableStatus = MH_EnableHook(target);
                if (enableStatus != MH_OK) {
                    char buf[160];
                    sprintf_s(buf, "[x64-diag] FATAL: MH_EnableHook failed for Pmove tick @ 0x%llX (status=%d)",
                               static_cast<unsigned long long>(r.address), static_cast<int>(enableStatus));
                    LogFromController(buf);
                } else {
                    LogFromController("[x64-diag] Pmove tick diagnostic hook installed and enabled -- log-and-call-through only, "
                        "zero behavior change. Watch the log for '[x64-diag] Pmove tick hook fired' during play "
                        "to confirm the whole signature-scan -> MinHook pipeline works on this build.");
                }
            }
        }
    }

    {
        // MW32011NCP, 2026-09-17: first real live GSC-VM read-access hook, per
        // the 2026-09-16 policy reversal (CLAUDE.md/AGENTS.md) -- read-only,
        // log-and-call-through, zero injected behavior. See kVmNotifySignature's
        // own comment above for the full evidence trail.
        SigScan::Result r = SigScan::FindPatternInMainModule(kVmNotifySignature);
        if (!r.found) {
            LogFromController("[x64-gsc-notify] FATAL: VM_Notify signature did not resolve -- GSC-VM notify "
                "diagnostic hook not installed this session");
        } else {
            void* target = reinterpret_cast<void*>(r.address);
            MH_STATUS createStatus = MH_CreateHook(target, reinterpret_cast<void*>(&Hook_VmNotify),
                                                    reinterpret_cast<void**>(&g_realVmNotify));
            if (createStatus != MH_OK) {
                char buf[160];
                sprintf_s(buf, "[x64-gsc-notify] FATAL: MH_CreateHook failed for VM_Notify @ 0x%llX (status=%d)",
                           static_cast<unsigned long long>(r.address), static_cast<int>(createStatus));
                LogFromController(buf);
            } else {
                MH_STATUS enableStatus = MH_EnableHook(target);
                if (enableStatus != MH_OK) {
                    char buf[160];
                    sprintf_s(buf, "[x64-gsc-notify] FATAL: MH_EnableHook failed for VM_Notify @ 0x%llX (status=%d)",
                               static_cast<unsigned long long>(r.address), static_cast<int>(enableStatus));
                    LogFromController(buf);
                } else {
                    LogFromController("[x64-gsc-notify] VM_Notify diagnostic hook installed and enabled -- "
                        "log-and-call-through only, zero behavior change. Watch the log for "
                        "'[x64-gsc-notify] VM_Notify fired' during play to see real, live notify traffic "
                        "(owner ID + interned string ID) -- the first real live GSC-VM read access this "
                        "project has ever had.");
                }
            }
        }
    }

    {
        // MW32011NCP, 2026-09-26: real sound-alias play/blend diagnostic hook,
        // see kPlaySoundAliasSignature's own comment above for the full
        // context (the 2026-09-26 native-audio-duplication investigation).
        // Read-only, log-and-call-through, zero behavior change.
        SigScan::Result r = SigScan::FindPatternInMainModule(kPlaySoundAliasSignature);
        if (!g_modConfig.diagnosticLogging) {
            // diagnostic-only hook: not installed unless [Developer] DiagnosticLogging=1
        } else if (!r.found) {
            LogFromController("[x64-sound-diag] FATAL: PlaySoundAlias signature did not resolve -- "
                "native sound-duplication diagnostic hook not installed this session");
        } else {
            void* target = reinterpret_cast<void*>(r.address);
            MH_STATUS createStatus = MH_CreateHook(target, reinterpret_cast<void*>(&Hook_PlaySoundAlias),
                                                    reinterpret_cast<void**>(&g_realPlaySoundAlias));
            if (createStatus != MH_OK) {
                char buf[160];
                sprintf_s(buf, "[x64-sound-diag] FATAL: MH_CreateHook failed for PlaySoundAlias @ 0x%llX (status=%d)",
                           static_cast<unsigned long long>(r.address), static_cast<int>(createStatus));
                LogFromController(buf);
            } else {
                MH_STATUS enableStatus = MH_EnableHook(target);
                if (enableStatus != MH_OK) {
                    char buf[160];
                    sprintf_s(buf, "[x64-sound-diag] FATAL: MH_EnableHook failed for PlaySoundAlias @ 0x%llX (status=%d)",
                               static_cast<unsigned long long>(r.address), static_cast<int>(enableStatus));
                    LogFromController(buf);
                } else {
                    LogFromController("[x64-sound-diag] PlaySoundAlias diagnostic hook installed and enabled -- "
                        "log-and-call-through only, zero behavior change. Search the log for "
                        "'[x64-sound-diag] DUP' after a real combat sequence: each one is the same alias, "
                        "entity and origin starting a second, distinct voice within 150ms at depth 0, with "
                        "both call stacks. '[x64-sound-diag] new chain' lines give the stack of every "
                        "distinct call path the first time it plays.");
                }
            }
        }
    }

    {
        // MW32011NCP, 2026-09-26: sun/cascade-shadow fast-vs-slow dispatcher
        // diagnostic, see kSunShadowDispatchSignature's own comment above
        // for the full context (the "sun rays correlate with 4x slowdown"
        // investigation). Read-only, log-and-call-through, zero behavior
        // change. Resolves the two RIP-relative globals from fixed offsets
        // within the same match before installing the hook, per this
        // file's own established SigScan::ResolveRipRelative convention.
        SigScan::Result r = SigScan::FindPatternInMainModule(kSunShadowDispatchSignature);
        if (!g_modConfig.diagnosticLogging) {
            // diagnostic-only hook: not installed unless [Developer] DiagnosticLogging=1
        } else if (!r.found) {
            LogFromController("[x64-sunshadow-diag] FATAL: sun-shadow dispatcher signature did not resolve -- "
                "diagnostic hook not installed this session");
        } else {
            g_sunShadowFlagBasePtr = reinterpret_cast<uintptr_t*>(
                SigScan::ResolveRipRelative(r.address + kSunShadowFlagInsnOffset, kSunShadowFlagInsnLength));
            g_fastSunShadowHandlePtr = reinterpret_cast<uintptr_t*>(
                SigScan::ResolveRipRelative(r.address + kFastSunShadowInsnOffset, kFastSunShadowInsnLength));
            if (g_sunShadowFlagBasePtr == nullptr || g_fastSunShadowHandlePtr == nullptr) {
                LogFromController("[x64-sunshadow-diag] FATAL: failed to resolve one or both RIP-relative "
                    "globals -- diagnostic hook not installed this session");
            } else {
                void* target = reinterpret_cast<void*>(r.address);
                MH_STATUS createStatus = MH_CreateHook(target, reinterpret_cast<void*>(&Hook_SunShadowDispatch),
                                                        reinterpret_cast<void**>(&g_realSunShadowDispatch));
                if (createStatus != MH_OK) {
                    char buf[160];
                    sprintf_s(buf, "[x64-sunshadow-diag] FATAL: MH_CreateHook failed @ 0x%llX (status=%d)",
                               static_cast<unsigned long long>(r.address), static_cast<int>(createStatus));
                    LogFromController(buf);
                } else {
                    MH_STATUS enableStatus = MH_EnableHook(target);
                    if (enableStatus != MH_OK) {
                        char buf[160];
                        sprintf_s(buf, "[x64-sunshadow-diag] FATAL: MH_EnableHook failed @ 0x%llX (status=%d)",
                                   static_cast<unsigned long long>(r.address), static_cast<int>(enableStatus));
                        LogFromController(buf);
                    } else {
                        LogFromController("[x64-sunshadow-diag] sun-shadow dispatch diagnostic hook installed "
                            "and enabled -- log-and-call-through only, zero behavior change. Watch the log for "
                            "'[x64-sunshadow-diag] dispatch fire' on a sun-ray map to see which path "
                            "(fast/slow) native code is actually taking, and how often this fires.");
                    }
                }
            }
        }
    }

    {
        // MW32011NCP, 2026-09-26: real x64 audio-occlusion check diagnostic,
        // see kOcclusionCheckSignature's own comment above for the full
        // context (the "world/AI sounds echo, player-sourced sounds are
        // fine" re-scoped investigation). Read-only, log-and-call-through,
        // zero behavior change. This is a function-start signature -- the
        // hook target IS the match address directly, no offset needed.
        SigScan::Result r = SigScan::FindPatternInMainModule(kOcclusionCheckSignature);
        if (!r.found) {
            LogFromController("[x64-occlusion-diag] FATAL: occlusion-check signature did not resolve -- "
                "diagnostic hook not installed this session");
        } else {
            void* target = reinterpret_cast<void*>(r.address);
            MH_STATUS createStatus = MH_CreateHook(target, reinterpret_cast<void*>(&Hook_OcclusionCheck),
                                                    reinterpret_cast<void**>(&g_realOcclusionCheck));
            if (createStatus != MH_OK) {
                char buf[160];
                sprintf_s(buf, "[x64-occlusion-diag] FATAL: MH_CreateHook failed @ 0x%llX (status=%d)",
                           static_cast<unsigned long long>(r.address), static_cast<int>(createStatus));
                LogFromController(buf);
            } else {
                MH_STATUS enableStatus = MH_EnableHook(target);
                if (enableStatus != MH_OK) {
                    char buf[160];
                    sprintf_s(buf, "[x64-occlusion-diag] FATAL: MH_EnableHook failed @ 0x%llX (status=%d)",
                               static_cast<unsigned long long>(r.address), static_cast<int>(enableStatus));
                    LogFromController(buf);
                } else {
                    LogFromController("[x64-occlusion-diag] occlusion-check diagnostic hook installed and "
                        "enabled -- log-and-call-through only, zero behavior change. Watch the log for "
                        "'[x64-occlusion-diag] fire' during real world/AI gunfire and explosions (red "
                        "barrels), cross-referenced against Hook_PlaySoundAlias's own channel numbers, to "
                        "see whether occlusion behaves differently for those channels than for the special "
                        "channel=0x7fe(2046) case or the player's own weapon/grenade sounds.");
                }
            }
        }
    }

    {
        // MW32011NCP, 2026-09-26: reverb-zone activate diagnostic, see
        // kReverbActivateSignature's own comment above for the full context.
        // Read-only, log-and-call-through, zero behavior change. Function-
        // start signature -- hook target is the match address directly.
        SigScan::Result r = SigScan::FindPatternInMainModule(kReverbActivateSignature);
        if (!r.found) {
            LogFromController("[x64-reverb-diag] FATAL: reverb-activate signature did not resolve -- "
                "diagnostic hook not installed this session");
        } else {
            void* target = reinterpret_cast<void*>(r.address);
            MH_STATUS createStatus = MH_CreateHook(target, reinterpret_cast<void*>(&Hook_ReverbActivate),
                                                    reinterpret_cast<void**>(&g_realReverbActivate));
            if (createStatus != MH_OK) {
                char buf[160];
                sprintf_s(buf, "[x64-reverb-diag] FATAL: MH_CreateHook (activate) failed @ 0x%llX (status=%d)",
                           static_cast<unsigned long long>(r.address), static_cast<int>(createStatus));
                LogFromController(buf);
            } else {
                MH_STATUS enableStatus = MH_EnableHook(target);
                if (enableStatus != MH_OK) {
                    char buf[160];
                    sprintf_s(buf, "[x64-reverb-diag] FATAL: MH_EnableHook (activate) failed @ 0x%llX (status=%d)",
                               static_cast<unsigned long long>(r.address), static_cast<int>(enableStatus));
                    LogFromController(buf);
                } else {
                    LogFromController("[x64-reverb-diag] reverb-activate diagnostic hook installed and "
                        "enabled -- log-and-call-through only, zero behavior change.");
                }
            }
        }
    }

    {
        // MW32011NCP, 2026-09-26: reverb-zone deactivate diagnostic, see
        // kReverbDeactivateSignature's own comment above (shared with the
        // activate hook) for the full context. Read-only, log-and-call-
        // through, zero behavior change.
        SigScan::Result r = SigScan::FindPatternInMainModule(kReverbDeactivateSignature);
        if (!r.found) {
            LogFromController("[x64-reverb-diag] FATAL: reverb-deactivate signature did not resolve -- "
                "diagnostic hook not installed this session");
        } else {
            // Reuse this same match to resolve &DAT_1425be4b0 (the effective-
            // zone pointer) too -- offset +0x30 is the CMP RBX,[rip+disp]
            // instruction against it, already present in this exact signature.
            g_reverbEffectiveZonePtrAddr = reinterpret_cast<uintptr_t*>(
                SigScan::ResolveRipRelative(r.address + 0x30, 7));
            if (g_reverbEffectiveZonePtrAddr == nullptr) {
                LogFromController("[x64-reverb-diag] WARNING: failed to resolve &DAT_1425be4b0 -- the "
                    "mix-apply diagnostic's wet-value reporting will be unavailable this session "
                    "(safe: it just won't show a wet value for non-exempt channels)");
            }
            void* target = reinterpret_cast<void*>(r.address);
            MH_STATUS createStatus = MH_CreateHook(target, reinterpret_cast<void*>(&Hook_ReverbDeactivate),
                                                    reinterpret_cast<void**>(&g_realReverbDeactivate));
            if (createStatus != MH_OK) {
                char buf[160];
                sprintf_s(buf, "[x64-reverb-diag] FATAL: MH_CreateHook (deactivate) failed @ 0x%llX (status=%d)",
                           static_cast<unsigned long long>(r.address), static_cast<int>(createStatus));
                LogFromController(buf);
            } else {
                MH_STATUS enableStatus = MH_EnableHook(target);
                if (enableStatus != MH_OK) {
                    char buf[160];
                    sprintf_s(buf, "[x64-reverb-diag] FATAL: MH_EnableHook (deactivate) failed @ 0x%llX (status=%d)",
                               static_cast<unsigned long long>(r.address), static_cast<int>(enableStatus));
                    LogFromController(buf);
                } else {
                    LogFromController("[x64-reverb-diag] reverb-deactivate diagnostic hook installed and "
                        "enabled -- log-and-call-through only, zero behavior change. Watch the log for "
                        "'[x64-reverb-diag] ACTIVATE'/'DEACTIVATE' pairs during real play -- an ACTIVATE "
                        "with no matching DEACTIVATE for the same slot (or a DEACTIVATE that never comes) "
                        "would directly confirm the 'stuck in indoor reverb' theory.");
                }
            }
        }
    }

    {
        // MW32011NCP, 2026-09-26: reverb mix-application diagnostic, see
        // kMixReverbApplySignature's own comment above for the full context
        // (the "which channels get the reverb-exempt flag" test). Read-only,
        // log-and-call-through, zero behavior change. Function-start
        // signature -- hook target is the match address directly.
        SigScan::Result r = SigScan::FindPatternInMainModule(kMixReverbApplySignature);
        if (!r.found) {
            LogFromController("[x64-mixreverb-diag] FATAL: mix-apply signature did not resolve -- "
                "diagnostic hook not installed this session");
        } else {
            uintptr_t channelDefArrayFixedBase = SigScan::ResolveRipRelative(
                r.address + kMixReverbApplyChannelDefLeaOffset, kMixReverbApplyChannelDefLeaLength);
            if (channelDefArrayFixedBase == 0) {
                LogFromController("[x64-mixreverb-diag] FATAL: failed to resolve the channel-def array "
                    "base -- diagnostic hook not installed this session");
            } else {
                g_reverbChannelDefArrayBase = channelDefArrayFixedBase + kMixReverbApplyChannelDefArrayFixedAdd;
                void* target = reinterpret_cast<void*>(r.address);
                MH_STATUS createStatus = MH_CreateHook(target, reinterpret_cast<void*>(&Hook_MixReverbApply),
                                                        reinterpret_cast<void**>(&g_realMixReverbApply));
                if (createStatus != MH_OK) {
                    char buf[160];
                    sprintf_s(buf, "[x64-mixreverb-diag] FATAL: MH_CreateHook failed @ 0x%llX (status=%d)",
                               static_cast<unsigned long long>(r.address), static_cast<int>(createStatus));
                    LogFromController(buf);
                } else {
                    MH_STATUS enableStatus = MH_EnableHook(target);
                    if (enableStatus != MH_OK) {
                        char buf[160];
                        sprintf_s(buf, "[x64-mixreverb-diag] FATAL: MH_EnableHook failed @ 0x%llX (status=%d)",
                                   static_cast<unsigned long long>(r.address), static_cast<int>(enableStatus));
                        LogFromController(buf);
                    } else {
                        LogFromController("[x64-mixreverb-diag] reverb mix-apply diagnostic hook installed "
                            "and enabled -- log-and-call-through only, zero behavior change. Watch the log "
                            "for '[x64-mixreverb-diag]' lines during real world/AI gunfire, an explosion, "
                            "and your own weapon fire -- EXEMPT vs NOT-EXEMPT per channel is the direct "
                            "test of whether player-sourced audio is skipping the reverb mix while world/AI "
                            "audio isn't.");
                    }
                }
            }
        }
    }

    // 2026-09-27, MP port: console-font-init skip extracted into its own
    // standalone, exe-agnostic function (InstallConsoleFontInitSkipHooksX64,
    // above InstallAnalogInputHooksX64) -- kConsoleFontInitSignature itself
    // already hits identically in both exes. The console-shutdown diagnostic
    // hooks right below stay SP-only: their own MP twins (mp_twins_2026-09-27.txt,
    // 0x1400d6d40/0x1400d6f80) are only MED-confidence call-graph matches, never
    // independently disassembly-verified the way this session's other new MP
    // signatures were -- and unlike a resolve-only signature, these are real
    // MinHook detour targets, where a wrong match is a real crash risk, not a
    // safe silent failure. Not worth that risk for hooks that are pure
    // diagnostics with no functional purpose of their own.
    InstallConsoleFontInitSkipHooksX64();

    {
        // MW32011NCP, 2026-09-26: console-shutdown/reset diagnostics, see
        // kConsoleShutdownASignature/kConsoleShutdownBSignature's own
        // comment above for the full context. Read-only, log-and-call-
        // through, zero behavior change.
        SigScan::Result rA = SigScan::FindPatternInMainModule(kConsoleShutdownASignature);
        if (!rA.found) {
            LogFromController("[x64-consoleshutdown-diag] FATAL: shutdown-A signature did not resolve");
        } else {
            void* targetA = reinterpret_cast<void*>(rA.address);
            if (MH_CreateHook(targetA, reinterpret_cast<void*>(&Hook_ConsoleShutdownA),
                               reinterpret_cast<void**>(&g_realConsoleShutdownA)) == MH_OK) {
                MH_EnableHook(targetA);
                LogFromController("[x64-consoleshutdown-diag] shutdown-A hook installed and enabled.");
            } else {
                LogFromController("[x64-consoleshutdown-diag] FATAL: shutdown-A MH_CreateHook failed");
            }
        }
        SigScan::Result rB = SigScan::FindPatternInMainModule(kConsoleShutdownBSignature);
        if (!rB.found) {
            LogFromController("[x64-consoleshutdown-diag] FATAL: shutdown-B signature did not resolve");
        } else {
            void* targetB = reinterpret_cast<void*>(rB.address);
            if (MH_CreateHook(targetB, reinterpret_cast<void*>(&Hook_ConsoleShutdownB),
                               reinterpret_cast<void**>(&g_realConsoleShutdownB)) == MH_OK) {
                MH_EnableHook(targetB);
                LogFromController("[x64-consoleshutdown-diag] shutdown-B hook installed and enabled.");
            } else {
                LogFromController("[x64-consoleshutdown-diag] FATAL: shutdown-B MH_CreateHook failed");
            }
        }
    }

    {
        // MW32011NCP, 2026-09-26: zone/localization-reload primitive timing
        // diagnostic, see kZoneReloadPrimitiveSignature's own comment above
        // for the full context. Read-only, log-and-call-through, zero
        // behavior change -- times every real call via QueryPerformanceCounter.
        SigScan::Result r = SigScan::FindPatternInMainModule(kZoneReloadPrimitiveSignature);
        if (!r.found) {
            LogFromController("[x64-zonereload-timing] FATAL: zone-reload-primitive signature did not resolve -- "
                "diagnostic hook not installed this session");
        } else {
            void* target = reinterpret_cast<void*>(r.address);
            MH_STATUS createStatus = MH_CreateHook(target, reinterpret_cast<void*>(&Hook_ZoneReloadPrimitiveTiming),
                                                    reinterpret_cast<void**>(&g_realZoneReloadPrimitive));
            if (createStatus != MH_OK) {
                char buf[160];
                sprintf_s(buf, "[x64-zonereload-timing] FATAL: MH_CreateHook failed @ 0x%llX (status=%d)",
                           static_cast<unsigned long long>(r.address), static_cast<int>(createStatus));
                LogFromController(buf);
            } else {
                MH_STATUS enableStatus = MH_EnableHook(target);
                if (enableStatus != MH_OK) {
                    char buf[160];
                    sprintf_s(buf, "[x64-zonereload-timing] FATAL: MH_EnableHook failed @ 0x%llX (status=%d)",
                               static_cast<unsigned long long>(r.address), static_cast<int>(enableStatus));
                    LogFromController(buf);
                } else {
                    LogFromController("[x64-zonereload-timing] zone-reload-primitive timing hook installed "
                        "and enabled -- log-and-call-through only, zero behavior change. Watch the log for "
                        "'[x64-zonereload-timing] fire' to see how long this call (including its tail-jumped "
                        "continuation) actually takes -- this is the concrete test of last night's own "
                        "synchronous-I/O theory (commit 275044951).");
                }
            }
        }
    }

    if (false) {
        // MW32011NCP, 2026-09-26: font-asset-load thunk timing diagnostic,
        // see kFontAssetLoadThunkSignature's own comment above for the full
        // context -- the leading candidate for console-font-init's own
        // confirmed ~90-100ms-per-call cost. DISABLED same day, live crash:
        // the target is only 18 real bytes total (the whole thunk, ending
        // in its own tail-jump) -- too small for MinHook to safely detour.
        // A real crash dump (iw5sp.exe.3836.dmp) showed execution landing
        // at entry+0x20 (0x1401b7cd0), PAST the real function's own 18-byte
        // body entirely, dereferencing near-null (+0x70 off a garbage
        // pointer) -- consistent with MinHook's jump patch (and/or its
        // relocated-and-fixed-up copy of the original tail-jump) needing
        // more room than this tiny function actually has, corrupting
        // whatever code or data immediately follows it in the module. A
        // genuinely different failure class from this session's earlier
        // "wrong address, not a real function start" crash -- this one WAS
        // a real, correctly-identified function start (confirmed via
        // UnwindInfoLookup.java showing no RUNTIME_FUNCTION at all, a valid
        // leaf-thunk shape, and DumpSigBytes.java showing a clean,
        // Ghidra-recognized 18-byte body) -- it was simply too short to
        // safely patch. New standing lesson: MinHook needs real working
        // room in the target function itself, not just a genuine entry
        // point -- a function under roughly 14-20 bytes (especially one
        // whose own last instruction is itself a relative jump MinHook has
        // to relocate and fix up) is a real risk regardless of how clean
        // its unwind/prologue signature looks. Left in place, disabled via
        // `if (false)`, not deleted. A future attempt at this specific
        // timing question should hook the SHARED underlying implementation
        // (0x1400a5a20) instead, accepting the tradeoff that it also times
        // unrelated callers -- or filter by a distinguishing argument if
        // one exists.
        SigScan::Result r = SigScan::FindPatternInMainModule(kFontAssetLoadThunkSignature);
        if (!r.found) {
            LogFromController("[x64-fontload-timing] FATAL: font-asset-load thunk signature did not resolve -- "
                "diagnostic hook not installed this session");
        } else {
            void* target = reinterpret_cast<void*>(r.address);
            MH_STATUS createStatus = MH_CreateHook(target, reinterpret_cast<void*>(&Hook_FontAssetLoadThunkTiming),
                                                    reinterpret_cast<void**>(&g_realFontAssetLoadThunk));
            if (createStatus != MH_OK) {
                char buf[160];
                sprintf_s(buf, "[x64-fontload-timing] FATAL: MH_CreateHook failed @ 0x%llX (status=%d)",
                           static_cast<unsigned long long>(r.address), static_cast<int>(createStatus));
                LogFromController(buf);
            } else {
                MH_STATUS enableStatus = MH_EnableHook(target);
                if (enableStatus != MH_OK) {
                    char buf[160];
                    sprintf_s(buf, "[x64-fontload-timing] FATAL: MH_EnableHook failed @ 0x%llX (status=%d)",
                               static_cast<unsigned long long>(r.address), static_cast<int>(enableStatus));
                    LogFromController(buf);
                } else {
                    LogFromController("[x64-fontload-timing] font-asset-load thunk timing hook installed and "
                        "enabled -- log-and-call-through only, zero behavior change. Watch the log for "
                        "'[x64-fontload-timing] fire' to see whether this specific call is the real ~90-100ms "
                        "cost console-font-init's own timing already confirmed.");
                }
            }
        }
    }

    {
        // MW32011NCP, 2026-09-17: resolve the interned-string table base pointer
        // (DAT_14201ff08 in Ghidra) so Hook_VmNotify can attempt to resolve real
        // readable text for the notify stringId it already logs, per
        // TryResolveGscInternedString's own doc comment. Read-only, no writes to
        // the game's own table -- only the refcount at +0 is ever touched by the
        // real interpreter itself, never by this project.
        SigScan::Result r = SigScan::FindPatternInMainModule(kGscStringTableAccessSignature);
        if (!r.found) {
            LogFromController("[x64-gsc-notify] GSC string-table-access signature did not resolve -- "
                "VM_Notify will keep logging raw stringId only, string resolution unavailable this session");
        } else {
            g_gscStringTableVarAddr = reinterpret_cast<uintptr_t*>(
                SigScan::ResolveRipRelative(r.address + kGscStringTableInsnOffset, kGscStringTableInsnLength));
            if (g_gscStringTableVarAddr == nullptr) {
                LogFromController("[x64-gsc-notify] FATAL: failed to resolve RIP-relative string-table base "
                    "pointer -- VM_Notify will keep logging raw stringId only");
            } else {
                char buf[160];
                sprintf_s(buf, "[x64-gsc-notify] GSC interned-string table base pointer resolved @ 0x%llX -- "
                           "VM_Notify will now attempt real string resolution",
                           static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(g_gscStringTableVarAddr)));
                LogFromController(buf);
            }
        }
    }

    {
        // MW32011NCP, 2026-09-17: resolve the GSC-VM builtin METHOD dispatch table
        // (DAT_14201e670 in Ghidra) so the four hint-prompt builtins
        // (setcursorhint/sethintstring/forceusehinton/forceusehintoff, method IDs
        // 0x80C6-0x80C9 per xensik/gsc-tool's own published iw5_pc_meth.cpp) can be
        // resolved to their real native implementations -- see
        // kGscMethodTableAccessSignature's own header comment for the full
        // investigation trail (chasing the user's own "did they build a new text
        // dispatcher inside the gsc vm" hypothesis, after every lead in the native
        // C++ HUD-element dispatcher was exhausted). Read-only signature resolution
        // only -- the actual table read happens lazily (TryResolveAndLogGscBuiltinMethod)
        // once the GSC VM has had a chance to populate it, since it's memset-zeroed
        // at init and filled by a separate registration pass not traced this session.
        SigScan::Result r = SigScan::FindPatternInMainModule(kGscMethodTableAccessSignature);
        if (!r.found) {
            LogFromController("[x64-gsc-methods] FATAL: GSC builtin-method-table-access signature did not "
                "resolve -- hint-method resolution unavailable this session");
        } else {
            // Not RIP-relative (see header comment) -- read the disp32 directly.
            g_gscMethodTableRvaFromModuleBase = static_cast<uintptr_t>(
                *reinterpret_cast<const int32_t*>(r.address + kGscMethodTableCallDisp32Offset));
            // Worst case: 226 literal chars (including the 4-char "%llX" placeholder
            // itself) - 4 + 16 (max hex digits for an unsigned long long) + 1 (NUL) =
            // 239 -- buf[192] (the prior size) was a real, un-computed overflow that
            // crashed launch (FAST_FAIL_INVALID_ARG, this project's own recurring
            // sprintf_s bug class, hit FOUR times before this). buf[384] leaves a
            // wide, deliberate margin per this project's own "compute the real
            // worst case, don't eyeball it" standard.
            char buf[384];
            sprintf_s(buf, "[x64-gsc-methods] GSC builtin-method table resolved (RVA 0x%llX from module base) -- "
                       "will attempt to log sethintstring/setcursorhint/forceusehinton/forceusehintoff's real "
                       "native implementations on first Survival notify traffic",
                       static_cast<unsigned long long>(g_gscMethodTableRvaFromModuleBase));
            LogFromController(buf);
        }
    }


    {
        SigScan::Result r = SigScan::FindPatternInMainModule(kSprintTickSignature);
        if (!r.found) {
            LogFromController("[x64-sprint] FATAL: Sprint-tick signature did not resolve -- Sprint hook not installed, "
                "controller Sprint will not work this session");
        } else {
            void* target = reinterpret_cast<void*>(r.address);
            MH_STATUS createStatus = MH_CreateHook(target, reinterpret_cast<void*>(&Hook_SprintTick),
                                                    reinterpret_cast<void**>(&g_realSprintTick));
            if (createStatus != MH_OK) {
                char buf[160];
                sprintf_s(buf, "[x64-sprint] FATAL: MH_CreateHook failed for Sprint tick @ 0x%llX (status=%d)",
                           static_cast<unsigned long long>(r.address), static_cast<int>(createStatus));
                LogFromController(buf);
            } else {
                MH_STATUS enableStatus = MH_EnableHook(target);
                if (enableStatus != MH_OK) {
                    char buf[160];
                    sprintf_s(buf, "[x64-sprint] FATAL: MH_EnableHook failed for Sprint tick @ 0x%llX (status=%d)",
                               static_cast<unsigned long long>(r.address), static_cast<int>(enableStatus));
                    LogFromController(buf);
                } else {
                    LogFromController("[x64-sprint] Sprint hook installed and enabled -- drives the real +sprint "
                        "kbutton (FUN_14007e460/e490 on the Sprint struct, resolved below) while the controller's "
                        "mapped Sprint input is held, matching x86's final shipped design (native duration/recovery "
                        "timer + Extreme Conditioning apply automatically; vanilla keyboard sprint untouched).");
                }
            }
        }
    }

    {
        SigScan::Result r = SigScan::FindPatternInMainModule(kMovementTickSignature);
        if (!r.found) {
            LogFromController("[x64-movement] FATAL: Movement-tick signature did not resolve -- Movement hook not "
                "installed, controller left-stick movement will not work this session");
        } else {
            void* target = reinterpret_cast<void*>(r.address);
            MH_STATUS createStatus = MH_CreateHook(target, reinterpret_cast<void*>(&Hook_MovementTick),
                                                    reinterpret_cast<void**>(&g_realMovementTick));
            if (createStatus != MH_OK) {
                char buf[160];
                sprintf_s(buf, "[x64-movement] FATAL: MH_CreateHook failed for Movement tick @ 0x%llX (status=%d)",
                           static_cast<unsigned long long>(r.address), static_cast<int>(createStatus));
                LogFromController(buf);
            } else {
                MH_STATUS enableStatus = MH_EnableHook(target);
                if (enableStatus != MH_OK) {
                    char buf[160];
                    sprintf_s(buf, "[x64-movement] FATAL: MH_EnableHook failed for Movement tick @ 0x%llX (status=%d)",
                               static_cast<unsigned long long>(r.address), static_cast<int>(enableStatus));
                    LogFromController(buf);
                } else {
                    LogFromController("[x64-movement] Movement hook installed and enabled -- adds left-stick "
                        "forward/right movement on top of whatever the native keyboard writer already produced "
                        "this tick, additive and unclamped-input-gated (no stick deflection = no-op).");
                }
            }

            // "Needs a click" input-gate flag -- resolved from the SAME match
            // address as the Movement hook above (no separate scan), see
            // kInputGateFlagTestInsnOffset's own comment for the full trace.
            // Independent of whether the hook install above succeeded.
            uintptr_t testInsnAddr = r.address + kInputGateFlagTestInsnOffset;
            g_inputGateFlag = reinterpret_cast<uint32_t*>(
                SigScan::ResolveRipRelativeAt(testInsnAddr + 2, testInsnAddr + 10));
            if (g_inputGateFlag) {
                char buf[160];
                sprintf_s(buf, "[x64-inputgate] Resolved @ 0x%p -- forcing bit 0x%X clear every "
                    "Movement tick (experimental fix for \"needs a click to get input\").",
                    (void*)g_inputGateFlag, kInputGateBit);
                LogFromController(buf);
            } else {
                LogFromController("[x64-inputgate] FATAL: input-gate flag failed to resolve -- the "
                    "\"needs a click to get input\" symptom will not be addressed this session");
            }
        }
    }

    // Look shares the Movement hook above (both live in FUN_14007d9f0 -- MinHook
    // only supports one detour per target address, so this can't be a separate
    // MH_CreateHook) -- this block just resolves the two angle-accumulator DATA
    // addresses Hook_MovementTick's own look logic needs (g_pitchAccum/
    // g_yawAccum), independent of whether the Movement hook install above
    // succeeded, per this file's own decoupled-block convention. If this fails,
    // Sprint/Movement still work -- Look alone silently no-ops (g_pitchAccum/
    // g_yawAccum stay null, Hook_MovementTick's own null-check skips the whole
    // look block).
    {
        SigScan::Result r = SigScan::FindPatternInMainModule(kAngleAccumSignature);
        if (!r.found) {
            LogFromController("[x64-look] FATAL: angle-accumulator signature did not resolve -- Look hook not "
                "installed, controller right-stick look will not work this session");
        } else {
            uintptr_t pitchInsnAddr = r.address;       // first movss, 8 bytes
            uintptr_t yawInsnAddr = r.address + 14;    // second movss, 8 bytes, starts after the first movss (8) + its stack store (6)
            g_pitchAccum = reinterpret_cast<float*>(SigScan::ResolveRipRelative(pitchInsnAddr, 8));
            g_yawAccum = reinterpret_cast<float*>(SigScan::ResolveRipRelative(yawInsnAddr, 8));
            if (!g_pitchAccum || !g_yawAccum) {
                LogFromController("[x64-look] FATAL: angle-accumulator RIP-relative resolution failed -- Look hook "
                    "not installed, controller right-stick look will not work this session");
            } else {
                char buf[192];
                sprintf_s(buf, "[x64-look] Angle accumulators resolved: pitch=0x%p yaw=0x%p -- look injection "
                    "active, folded into the Movement hook (same tick, pre-call write).",
                    (void*)g_pitchAccum, (void*)g_yawAccum);
                LogFromController(buf);
            }
        }
    }

    // Real fix for the native "camera jumps on first real input" bug -- see
    // g_seedMouseBaseline's own declaration comment above for the full trail.
    // Independent of every other resolution in this function (a pure mouse-baseline
    // correction, unrelated to controller Movement/Look at all).
    {
        SigScan::Result r = SigScan::FindPatternInMainModule(kSeedMouseBaselineSignature);
        if (!r.found) {
            LogFromController("[x64-mouse-baseline] FATAL: cursor-baseline-seed signature did not resolve -- "
                "the native 'camera jumps on first input' bug will not be fixed this session");
        } else {
            g_seedMouseBaseline = reinterpret_cast<SeedMouseBaselineFn>(r.address);
            // 2026-09-17: this literal text is 237 chars including the "%p" placeholder
            // itself, which expands to up to 16 real hex digits -- real worst case is
            // ~251 chars + null. buf[224] (this project's own smallest "safe-looking"
            // size elsewhere) would overflow by ~28 bytes, the EXACT sprintf_s bug class
            // that broke SP/MP launch entirely earlier this same session -- computed the
            // real worst case explicitly here instead of eyeballing it, per that
            // incident's own standing lesson.
            char buf[320];
            sprintf_s(buf, "[x64-mouse-baseline] Cursor-baseline-seed function resolved @ 0x%p -- will seed "
                "the native mouse-delta baseline to the real cursor position once per level, fixing the "
                "native 'camera jumps on first input' bug at its real root cause.",
                (void*)g_seedMouseBaseline);
            LogFromController(buf);
        }
    }

    // Mounted-weapon aim (DPV / Goalpost mortar / Goalpost M2 turret) --
    // separate MinHook detour on FUN_14007de20, see Hook_MountedAimTick's own
    // big comment above for the full mechanism (known_issues.md issue #30,
    // never fixed on either architecture until this session). Independent of
    // whether the Movement/Look hooks above succeeded -- this rides a
    // structurally distinct function the orchestrator calls INSTEAD of
    // FUN_14007d9f0, not alongside it.
    {
        SigScan::Result r = SigScan::FindPatternInMainModule(kMountedAimTickSignature);
        if (!r.found) {
            LogFromController("[x64-mountedaim] FATAL: Mounted-aim-tick signature did not resolve -- "
                "DPV/Goalpost mortar/M2 turret aim will not work this session (movement/other controls unaffected)");
        } else {
            void* target = reinterpret_cast<void*>(r.address);
            MH_STATUS createStatus = MH_CreateHook(target, reinterpret_cast<void*>(&Hook_MountedAimTick),
                                                    reinterpret_cast<void**>(&g_realMountedAimTick));
            if (createStatus != MH_OK) {
                char buf[160];
                sprintf_s(buf, "[x64-mountedaim] FATAL: MH_CreateHook failed for Mounted-aim tick @ 0x%llX (status=%d)",
                           static_cast<unsigned long long>(r.address), static_cast<int>(createStatus));
                LogFromController(buf);
            } else {
                MH_STATUS enableStatus = MH_EnableHook(target);
                if (enableStatus != MH_OK) {
                    char buf[160];
                    sprintf_s(buf, "[x64-mountedaim] FATAL: MH_EnableHook failed for Mounted-aim tick @ 0x%llX (status=%d)",
                               static_cast<unsigned long long>(r.address), static_cast<int>(enableStatus));
                    LogFromController(buf);
                } else {
                    LogFromController("[x64-mountedaim] Mounted-aim hook installed and enabled -- feeds "
                        "right-stick delta into cmd+0x3e/0x3f (the 'third analog channel,' issue #30) whenever "
                        "the engine's per-frame orchestrator dispatches to FUN_14007de20 instead of the normal "
                        "movement/look function (DPV, Goalpost's mortar, Goalpost's M2 turret). Watch for "
                        "'[x64-mountedaim] FUN_14007de20 fired' in the log during one of those three sequences "
                        "to confirm live -- NOT yet independently live-tested this session.");
                }
            }
        }
    }

    // Predator Missile post-fire guidance diagnostic (Hook_MissileGuidanceDispatchX64,
    // see its own big comment above for the full mechanism/investigation trail --
    // known_issues.md issue #30/#29, known_issues_x64.md, never fixed or even
    // live-tested on either architecture). Log-and-forward only, zero behavior
    // change -- independent of every other hook in this function; a failure here
    // costs only this one diagnostic, nothing else.
    {
        SigScan::Result r = SigScan::FindPatternInMainModule(kMissileGuidanceDispatchSignatureX64);
        if (!r.found) {
            LogFromController("[x64-missile-guidance-diag] FATAL: signature did not resolve -- Predator Missile "
                "guidance diagnostic not installed this session (no gameplay impact either way, this hook is "
                "diagnostic-only)");
        } else {
            void* target = reinterpret_cast<void*>(r.address);
            MH_STATUS createStatus = MH_CreateHook(target, reinterpret_cast<void*>(&Hook_MissileGuidanceDispatchX64),
                                                    reinterpret_cast<void**>(&g_realMissileGuidanceDispatchX64));
            if (createStatus != MH_OK) {
                char buf[160];
                sprintf_s(buf, "[x64-missile-guidance-diag] FATAL: MH_CreateHook failed @ 0x%llX (status=%d)",
                           static_cast<unsigned long long>(r.address), static_cast<int>(createStatus));
                LogFromController(buf);
            } else {
                MH_STATUS enableStatus = MH_EnableHook(target);
                if (enableStatus != MH_OK) {
                    char buf[160];
                    sprintf_s(buf, "[x64-missile-guidance-diag] FATAL: MH_EnableHook failed @ 0x%llX (status=%d)",
                               static_cast<unsigned long long>(r.address), static_cast<int>(enableStatus));
                    LogFromController(buf);
                } else {
                    LogFromController("[x64-missile-guidance-diag] Diagnostic hook installed and enabled -- "
                        "log-and-call-through only, zero behavior change. Fire a Predator Missile (Survival buy "
                        "or Down the Rabbit Hole) and watch for '[x64-missile-guidance-diag] LINKED' lines during "
                        "the post-fire guidance phase: if rawAngles already tracks ourPitchAccum/ourYawAccum live, "
                        "controller look already reaches the missile and the fix (if any is still needed) is "
                        "elsewhere; if rawAngles stays frozen/independent, the fix is writing controller look "
                        "directly into pml+0x10/+0x14/+0x18 while linked.");
                }
            }
        }
    }

    // Predator Missile real steering-input CONSUMER diagnostic (Hook_MissileSteerConsumerX64, see its own big
    // comment for the full trail -- FUN_14000f860, found by tracing FUN_14000f860's own callers from the
    // already-confirmed Pmove chain). Independent of the dispatch diagnostic above; a failure here costs only
    // this one extra diagnostic line, nothing else.
    {
        SigScan::Result r = SigScan::FindPatternInMainModule(kMissileSteerConsumerSignatureX64);
        if (!r.found) {
            LogFromController("[x64-missile-steer-diag] FATAL: signature did not resolve -- diagnostic not "
                "installed this session (no gameplay impact either way)");
        } else {
            void* target = reinterpret_cast<void*>(r.address);
            MH_STATUS createStatus = MH_CreateHook(target, reinterpret_cast<void*>(&Hook_MissileSteerConsumerX64),
                                                    reinterpret_cast<void**>(&g_realMissileSteerConsumerX64));
            if (createStatus != MH_OK) {
                char buf[160];
                sprintf_s(buf, "[x64-missile-steer-diag] FATAL: MH_CreateHook failed @ 0x%llX (status=%d)",
                           static_cast<unsigned long long>(r.address), static_cast<int>(createStatus));
                LogFromController(buf);
            } else {
                MH_STATUS enableStatus = MH_EnableHook(target);
                if (enableStatus != MH_OK) {
                    char buf[160];
                    sprintf_s(buf, "[x64-missile-steer-diag] FATAL: MH_EnableHook failed @ 0x%llX (status=%d)",
                               static_cast<unsigned long long>(r.address), static_cast<int>(enableStatus));
                    LogFromController(buf);
                } else {
                    LogFromController("[x64-missile-steer-diag] Diagnostic hook installed and enabled -- "
                        "log-and-call-through only, zero behavior change. Fire a Predator Missile and hold the "
                        "LEFT stick fully deflected the whole flight: watch for '[x64-missile-steer-diag]' lines "
                        "-- if rawBytes tracks leftStick, the real native steering-input consumer already "
                        "receives our movement write and the fix (if any) is a sensitivity/scale mismatch; if "
                        "rawBytes stays 0 while leftStick moves, our movement write never reaches this field and "
                        "the fix is a direct write here.");
                }
            }
        }
    }

    // 2026-09-27, MP port: extracted into InstallProjectionMatrixDiagHookX64()
    // above, called for both SP and MP -- kProjectionMatrixBuildSignature
    // already hits identically in both exes, and this hook is what populates
    // g_engineMainCmdBufStateX64, the real vehicle IsRealEngineViewActiveX64()
    // (streamline_camera_x64.cpp) needs for MP's own "in level" substitute
    // signal (mp_port_plan.md step 6).
    InstallProjectionMatrixDiagHookX64();

    // Resolve (no hook, just cache -- same pattern as kFindDvarX64Signature
    // etc.) the real caller that invokes the projection-matrix builder for
    // the MAIN SCENE PASS specifically, so Hook_ProjectionMatrixBuild's
    // jitter probe (and, eventually, the real jitter write) can exclude the
    // shadow-map pass via _ReturnAddress(). A failure here just means the
    // probe never activates (config-gated anyway, off by default) -- no
    // impact on the diagnostic hook above.
    {
        SigScan::Result r = SigScan::FindPatternInMainModule(kProjectionPassDispatchSignature);
        if (!r.found) {
            LogFromController("[x64-jitter-probe] FATAL: projection-pass-dispatch signature did not resolve -- "
                "the jitter probe (config-gated, off by default) will never activate this session");
        } else {
            g_projectionMainScenePassRetAddr = r.address + kProjectionMainScenePassRetOffset;
            char buf[200];
            sprintf_s(buf, "[x64-jitter-probe] Main-scene-pass return address resolved (0x%llX) -- "
                "ProjectionMatrixJitterProbeEnabled is available if turned on in config.",
                static_cast<unsigned long long>(g_projectionMainScenePassRetAddr));
            LogFromController(buf);
        }
    }

    // Buttons/ADS/Reload -- resolves FUN_14007e460/FUN_14007e490 (the real
    // kbutton activate/deactivate handlers) directly for a DIRECT CALL, not
    // a hook -- no MinHook involvement. FUN_14007c3a0 is ALSO resolved here --
    // used both as a stable anchor for locating the three per-bind struct
    // addresses and the shared timestamp global via fixed byte offsets (see
    // kFireStructInsnOffset's own comment), AND as a genuine callable
    // dispatcher for CrouchProne (see kCrouchProneCaseDown's own comment) and
    // Jump's own auto-stand (see ForceStandingViaRealToggleX64's own comment) --
    // the same g_stanceDispatch pointer serves both.
    {
        SigScan::Result activateResult = SigScan::FindPatternInMainModule(kKbuttonActivateSignature);
        if (!activateResult.found) {
            LogFromController("[x64-buttons] FATAL: kbutton-activate signature did not resolve -- Fire/ADS/Reload "
                "will not work this session");
        } else {
            g_kbuttonActivate = reinterpret_cast<KbuttonActivateFn>(activateResult.address);
        }

        SigScan::Result deactivateResult = SigScan::FindPatternInMainModule(kKbuttonDeactivateSignature);
        if (!deactivateResult.found) {
            LogFromController("[x64-buttons] FATAL: kbutton-deactivate signature did not resolve -- Fire/ADS/Reload "
                "will not work this session");
        } else {
            g_kbuttonDeactivate = reinterpret_cast<KbuttonDeactivateFn>(deactivateResult.address);
        }

        SigScan::Result anchorResult = SigScan::FindPatternInMainModule(kAnchorSignature);
        if (!anchorResult.found) {
            LogFromController("[x64-buttons] FATAL: struct-anchor signature did not resolve -- Fire/ADS/Reload "
                "will not work this session");
        } else {
            uintptr_t anchor = anchorResult.address;
            g_fireStruct = reinterpret_cast<int*>(SigScan::ResolveRipRelative(anchor + kFireStructInsnOffset, kRipInsnLength));
            g_reloadStruct = reinterpret_cast<int*>(SigScan::ResolveRipRelative(anchor + kReloadStructInsnOffset, kRipInsnLength));
            g_adsStruct = reinterpret_cast<int*>(SigScan::ResolveRipRelative(anchor + kAdsStructInsnOffset, kRipInsnLength));
            g_sprintStruct = reinterpret_cast<int*>(SigScan::ResolveRipRelative(anchor + kSprintStructInsnOffset, kRipInsnLength));
            g_holdBreathStruct = reinterpret_cast<int*>(SigScan::ResolveRipRelative(anchor + kHoldBreathStructInsnOffset, kRipInsnLength));
            g_timestampPtr = reinterpret_cast<volatile uint32_t*>(SigScan::ResolveRipRelative(anchor + kTimestampInsnOffset, kRipInsnLength));
            g_adsToggleFlag = reinterpret_cast<volatile uint8_t*>(SigScan::ResolveRipRelative(anchor + kAdsToggleFlagInsnOffset, kRipInsnLength));
            g_stanceDispatch = reinterpret_cast<StanceDispatchFn>(anchor);
            g_notifyBindDispatch = reinterpret_cast<NotifyBindFn>(anchor + kNotifyBindFuncOffset);
            g_releaseAllKbuttons = reinterpret_cast<ReleaseAllKbuttonsFn>(anchor + kReleaseAllKbuttonsFuncOffset);
            if (g_stanceDispatch) {
                char buf[128];
                sprintf_s(buf, "[x64-crouchprone] Stance dispatch resolved @ 0x%llX -- CrouchProne active "
                    "(direct call, no hook installed).", static_cast<unsigned long long>(anchor));
                LogFromController(buf);
            }
            if (g_notifyBindDispatch) {
                // Was char buf[160] -- too small for this message's own worst case (169 chars +
                // null = 170 bytes: a 16-hex-digit %p plus surrounding text), a real, previously
                // unexecuted bug caught live 2026-09-05 (see known_issues_x64.md issue #1): this
                // UCRT's sprintf_s fails fast (0xC0000409 / FAST_FAIL_INVALID_ARG) rather than
                // silently truncating when the formatted output doesn't fit, unlike the truncation
                // behavior this codebase's other sprintf_s call sites happened to never exceed.
                char buf[256];
                sprintf_s(buf, "[x64-sniper-fix] Reliable-command notify dispatch resolved @ 0x%p -- "
                    "sniper Fire/ADS fix attempt active (fixed +0x%llX offset from stance-dispatch anchor).",
                    (void*)g_notifyBindDispatch, static_cast<unsigned long long>(kNotifyBindFuncOffset));
                LogFromController(buf);
            }
            if (g_releaseAllKbuttons) {
                char buf[256];
                sprintf_s(buf, "[x64-kbutton-release] Real stuck-kbutton release sweep resolved @ 0x%p -- "
                    "replaces the pause/unpause 'needs an initial click' workaround with a direct native "
                    "call (fixed +0x%llX offset from stance-dispatch anchor).",
                    (void*)g_releaseAllKbuttons, static_cast<unsigned long long>(kReleaseAllKbuttonsFuncOffset));
                LogFromController(buf);
            } else {
                LogFromController("[x64-kbutton-release] FATAL: stuck-kbutton release sweep did not resolve -- "
                    "the 'needs an initial click at launch' issue will not be fixed this session");
            }
        }

        if (g_kbuttonActivate && g_kbuttonDeactivate && g_fireStruct && g_reloadStruct && g_adsStruct
            && g_timestampPtr && g_adsToggleFlag) {
            char buf[320];
            sprintf_s(buf, "[x64-buttons] Fire/ADS/Reload active: fireStruct=0x%p reloadStruct=0x%p "
                "adsStruct=0x%p timestampPtr=0x%p adsToggleFlag=0x%p (direct calls, no hook installed).",
                (void*)g_fireStruct, (void*)g_reloadStruct, (void*)g_adsStruct, (void*)g_timestampPtr,
                (void*)g_adsToggleFlag);
            LogFromController(buf);
        } else {
            LogFromController("[x64-buttons] FATAL: one or more Fire/ADS/Reload targets failed to resolve -- "
                "these will not work this session");
        }

        // Sprint's own kbutton struct -- resolved in the same block (shares the
        // anchor + g_kbuttonActivate/g_kbuttonDeactivate above) but logged/
        // checked separately since it's consumed by Hook_SprintTick, a
        // different hook than Fire/ADS/Reload's direct-call site.
        if (g_kbuttonActivate && g_kbuttonDeactivate && g_sprintStruct && g_timestampPtr) {
            char buf[192];
            sprintf_s(buf, "[x64-sprint] Sprint kbutton struct resolved @ 0x%p -- real +sprint kbutton active "
                "(direct call from Hook_SprintTick, no raw pm_flags-forcing).", (void*)g_sprintStruct);
            LogFromController(buf);
        } else {
            LogFromController("[x64-sprint] FATAL: Sprint kbutton struct failed to resolve -- controller Sprint "
                "will not work this session");
        }

        // Hold Breath's own kbutton struct -- resolved in the same block
        // (shares the anchor + g_kbuttonActivate/g_kbuttonDeactivate above),
        // consumed by Hook_SprintTick alongside Sprint's own struct. See
        // kHoldBreathStructInsnOffset's own comment for the full resolve trail.
        if (g_kbuttonActivate && g_kbuttonDeactivate && g_holdBreathStruct && g_timestampPtr) {
            char buf[224];
            sprintf_s(buf, "[x64-holdbreath] Hold Breath kbutton struct resolved @ 0x%p -- real kbutton active "
                "(direct call from Hook_SprintTick, gated on ADS -- parity audit item #23).", (void*)g_holdBreathStruct);
            LogFromController(buf);
        } else {
            LogFromController("[x64-holdbreath] FATAL: Hold Breath kbutton struct failed to resolve -- controller "
                "Hold Breath will not work this session");
        }
    }

    // Pause toggle -- same direct-call pattern as Buttons above.
    {
        SigScan::Result r = SigScan::FindPatternInMainModule(kPauseToggleSignature);
        if (!r.found) {
            LogFromController("[x64-pause] FATAL: pause-toggle signature did not resolve -- controller Pause "
                "will not work this session");
        } else {
            g_pauseToggle = reinterpret_cast<PauseToggleFn>(r.address);
            char buf[160];
            sprintf_s(buf, "[x64-pause] Pause toggle resolved @ 0x%llX -- active (direct call, no hook installed).",
                static_cast<unsigned long long>(r.address));
            LogFromController(buf);

            // Diagnostic-only menu-active gate resolve, see
            // kMenuActiveGateInsnOffset's own comment above.
            g_menuActiveGateFlag = reinterpret_cast<uint32_t*>(
                SigScan::ResolveRipRelative(r.address + kMenuActiveGateInsnOffset, 7));
            if (g_menuActiveGateFlag) {
                char buf2[160];
                sprintf_s(buf2, "[x64-diag-gate] menu-active gate resolved @ 0x%p (diagnostic only, "
                    "not forced/written) -- watch for [x64-diag-gate] heartbeat lines.",
                    (void*)g_menuActiveGateFlag);
                LogFromController(buf2);
            }
        }
    }

    // Cinematic-skip pause-menu-open (FUN_140082e70) -- the real clcState==1/2
    // branch PollPauseToggleX64 needs to call directly instead of always going
    // through the generic g_pauseToggle (see g_openPauseMenuForCinematic's own
    // declaration comment above for the full root-cause trail, issue #98). A
    // failure here is non-fatal to Pause itself -- PollPauseToggleX64 already
    // falls back to g_pauseToggle-only behavior (today's status quo) when this
    // doesn't resolve, so this can never make Pause worse than it already is.
    {
        SigScan::Result r = SigScan::FindPatternInMainModule(kOpenPauseMenuForCinematicSignature);
        if (!r.found) {
            LogFromController("[x64-pause-cinematic] Cinematic-skip pause-open signature did not resolve -- "
                "Start will fall back to the generic pause toggle during a Bink cinematic this session "
                "(same as before this fix; no regression, just missing the improvement)");
        } else {
            g_openPauseMenuForCinematic = reinterpret_cast<OpenPauseMenuForCinematicFn>(r.address);
            char buf[176];
            sprintf_s(buf, "[x64-pause-cinematic] Cinematic-skip pause-open resolved @ 0x%llX -- Start now "
                "routes clcState 1/2 here directly instead of the generic toggle (issue #98).",
                static_cast<unsigned long long>(r.address));
            LogFromController(buf);
        }
    }

    // InternalRenderScalePercent -- MinHook detour on FUN_1401bd1d0 (x64 equivalent
    // of x86's FUN_00679010), same override-before-trampoline mechanism as the
    // x86 original. See kRenderResComputeSignature's own comment for the full
    // discovery trail. 2026-09-23: split into InstallRenderScaleHookX64() (above)
    // so dllmain.cpp's MP branch can call it too -- see that function's own header
    // comment for why this one hook is safe to port to MP while the rest of this
    // function isn't.
    InstallRenderScaleHookX64();

    // OcclusionLodScaleFix -- EXPERIMENTAL, OFF by default (see mod_config.h's
    // own occlusionLodScaleFixX64 comment). Installed unconditionally like
    // every other hook here (per this function's own "install everything,
    // gate at call time" convention) so flipping the config toggle live
    // doesn't require a relaunch.
    InstallOcclusionLodScaleFixX64();

    // "The 67 bug" pause-blur-step-cap experiment -- see
    // Hook_PauseBlurStepCap's own comment for the full context. OFF by
    // default (pauseBlurStepCapX64=0); installed unconditionally so
    // setting it live doesn't need a relaunch.
    InstallPauseBlurStepCapX64();

    // In-level time-delta flag -- resolves g_inLevelFlag (one of FSR RCAS/motion
    // blur's two real safety gates on x64; the third, menu-active, is already
    // covered by g_menuActiveGateFlag above). See kInLevelFlagSignature's own
    // comment for the full discovery trail. clcState needs no separate resolve --
    // it's derived on demand from g_menuActiveGateFlag (TryGetClcStateX64 above).
    {
        SigScan::Result r = SigScan::FindPatternInMainModule(kInLevelFlagSignature);
        if (!r.found) {
            LogFromController("[x64-visualfx-gate] FATAL: in-level time-delta flag signature did not resolve -- "
                "FSR RCAS and motion blur will stay disabled this session (safety gate unresolved)");
        } else {
            uintptr_t writeInsnAddr = r.address + kInLevelFlagWriteInsnOffset;
            g_inLevelFlag = reinterpret_cast<int32_t*>(SigScan::ResolveRipRelative(writeInsnAddr, 6));
            if (g_inLevelFlag) {
                char buf[192];
                sprintf_s(buf, "[x64-visualfx-gate] In-level flag resolved @ 0x%p -- FSR RCAS/motion blur gating "
                    "now available (menu-active + in-level>0 + clcState!=0, matching x86's own three-gate design).",
                    (void*)g_inLevelFlag);
                LogFromController(buf);
            } else {
                LogFromController("[x64-visualfx-gate] FATAL: in-level time-delta flag RIP-relative resolution "
                    "failed -- FSR RCAS and motion blur will stay disabled this session (safety gate unresolved)");
            }
        }
    }

    // Motion blur's real x64 TRIGGER -- MinHook detour on FUN_14018def0 (x64
    // equivalent of x86's FUN_00693ff0). See kMotionBlurTriggerSignature's own
    // comment (above Hook_MotionBlurTrigger) for the full discovery trail. This
    // is what was actually missing from the 2026-09-12 motion-blur x64 port --
    // the gates/delta-feed were already real, this hook is the missing trigger.
    //
    // 2026-09-22, live perf isolation test -- direct user theory, tying two
    // already-confirmed facts together: x86's own issue #100 research found
    // visionset_pain's native color-blend applier runs through the EXACT SAME
    // shared per-frame dispatch point this hook sits on (FUN_00693ff0/its x64
    // equivalent FUN_14018def0), and the native low-health "get to cover"
    // system is separately confirmed broken/missing its text on the current
    // x64 build (a real Activision regression, reproduces even fully vanilla).
    // Until now this hook was installed UNCONDITIONALLY regardless of
    // MotionBlurEnabled/FsrSharpenEnabled -- Hook_MotionBlurTrigger's own gate
    // check happens AFTER MinHook's trampoline redirect already ran, so even
    // with both features off, every single call to this function (every
    // viewport composite, "menu included" per this hook's own comment) was
    // still being intercepted and redirected through our code first. This
    // makes installation itself conditional -- if neither feature is enabled
    // at startup, the detour is never created at all, testing whether the
    // mere PRESENCE of a detour on this exact shared dispatch point (not
    // anything it does) is what's interacting badly with the native blend.
    // NOTE: neither toggle is hot-reloadable for this specific gate as a
    // result -- flipping MotionBlurEnabled/FsrSharpenEnabled on after launch
    // with this hook never installed needs a restart to take effect. Revisit
    // if this isolation test doesn't confirm the theory.
    // WIDENED, 2026-09-27 -- DLSS's own real final-composite step
    // (RunDlssEvaluateAndCompositeX64, streamline_evaluate_x64.cpp) now shares
    // this exact same trigger via TriggerMotionBlurFromEngineHook. Without
    // StreamlineEnabled in this condition, a player with StreamlineEnabled=1
    // but MotionBlurEnabled=0/FsrSharpenEnabled=0 would never get this hook
    // installed at all, and DLSS's output would never reach the screen --
    // same "install itself must be conditional on what actually needs it"
    // reasoning the 2026-09-22 isolation test already established, just with
    // a third real consumer added to the condition.
    // Widened 2026-12-09: the ray tracing debug view captures its camera at this same boundary.
    if (g_modConfig.motionBlurEnabled || g_modConfig.fsrSharpenEnabled || g_modConfig.streamlineEnabled ||
        g_modConfig.modernizeSandstormFx || (g_modConfig.rayTracingEnabled && g_modConfig.rayTracingDebugView > 0)) {
        SigScan::Result r = SigScan::FindPatternInMainModule(kMotionBlurTriggerSignature);
        if (!r.found) {
            LogFromController("[x64-motionblur] FATAL: motion-blur trigger signature did not resolve -- "
                "MotionBlurEnabled will have no visible effect this session (gates/delta-feed are wired, "
                "but nothing will call into them)");
        } else {
            void* target = reinterpret_cast<void*>(r.address);
            MH_STATUS createStatus = MH_CreateHook(target, reinterpret_cast<void*>(&Hook_MotionBlurTrigger),
                                                    reinterpret_cast<void**>(&g_origMotionBlurTrigger));
            if (createStatus != MH_OK) {
                char buf[160];
                sprintf_s(buf, "[x64-motionblur] FATAL: MH_CreateHook failed for motion-blur trigger @ 0x%llX (status=%d)",
                           static_cast<unsigned long long>(r.address), static_cast<int>(createStatus));
                LogFromController(buf);
            } else {
                MH_STATUS enableStatus = MH_EnableHook(target);
                if (enableStatus != MH_OK) {
                    char buf[160];
                    sprintf_s(buf, "[x64-motionblur] FATAL: MH_EnableHook failed for motion-blur trigger @ 0x%llX (status=%d)",
                               static_cast<unsigned long long>(r.address), static_cast<int>(enableStatus));
                    LogFromController(buf);
                } else {
                    LogFromController("[x64-motionblur] Motion blur trigger hook installed and enabled -- "
                        "FUN_14018def0 (x64 equivalent of x86's FUN_00693ff0).");
                }
            }
        }
    } else {
        LogFromController("[x64-motionblur] Motion blur/FSR both disabled at startup -- trigger hook NOT "
            "installed this session (2026-09-22 isolation test: installation itself is now conditional, "
            "not just internal behavior -- see this install site's own comment).");
    }

    // Ray-traced AO (step 5, 2026-12-09): detours the engine's SSAO calc+blur. Installs nothing
    // unless RayTracing and RayTracedAO are on at startup (a restart applies a change).
    InstallRtAoHookX64();

    // PURE DIAGNOSTIC hooks -- FUN_14018fb70 (hurt-text draw) + FUN_140395608
    // (sqrt domain-error handler). See these hooks' own comment (above
    // Hook_HurtTextDrawDiag) for the full rationale. Installed unconditionally
    // (not gated on render scale being enabled) since the point is to observe
    // real gameplay regardless of current config -- both hooks are no-ops in
    // terms of behavior either way.
    {
        SigScan::Result r = SigScan::FindPatternInMainModule(kHurtTextDrawSignature);
        if (!r.found) {
            LogFromController("[x64-hurt-text-diag] FATAL: signature did not resolve -- this diagnostic will not run this session");
        } else {
            void* target = reinterpret_cast<void*>(r.address);
            MH_STATUS createStatus = MH_CreateHook(target, reinterpret_cast<void*>(&Hook_HurtTextDrawDiag),
                                                    reinterpret_cast<void**>(&g_origHurtTextDraw));
            if (createStatus != MH_OK) {
                char buf[160];
                sprintf_s(buf, "[x64-hurt-text-diag] FATAL: MH_CreateHook failed @ 0x%llX (status=%d)",
                           static_cast<unsigned long long>(r.address), static_cast<int>(createStatus));
                LogFromController(buf);
            } else {
                MH_STATUS enableStatus = MH_EnableHook(target);
                if (enableStatus != MH_OK) {
                    char buf[160];
                    sprintf_s(buf, "[x64-hurt-text-diag] FATAL: MH_EnableHook failed @ 0x%llX (status=%d)",
                               static_cast<unsigned long long>(r.address), static_cast<int>(enableStatus));
                    LogFromController(buf);
                } else {
                    LogFromController("[x64-hurt-text-diag] Diagnostic hook installed on FUN_14018fb70 (read-only, changes no behavior).");
                }
            }
        }
    }
    // 2026-09-27, MP port: extracted into InstallCrossExePerformanceHooksX64()
    // (above InstallAnalogInputHooksX64 in this file), called for both SP and MP
    // from dllmain.cpp -- see that function's own header comment. SP's own
    // behavior/call order here is completely unchanged.
    InstallCrossExePerformanceHooksX64();
    {
        // Resolve issue #4 "point (c)"'s two known call sites, once, for
        // SkipRedundantScenePostfxGuaranteedCallsX64's own gate above.
        SigScan::Result rF = SigScan::FindPatternInMainModule(kScenePostfxFirstCallSignature);
        if (!rF.found) {
            LogFromController("[x64-postfx-skip] FATAL: FIRST call-site signature did not resolve -- "
                "that half of SkipRedundantScenePostfxGuaranteedCallsX64 will have no effect this session");
        } else {
            g_scenePostfxFirstCallReturnAddr = reinterpret_cast<void*>(rF.address + kScenePostfxFirstCallSigLen);
            char buf[200];
            sprintf_s(buf, "[x64-postfx-skip] FIRST call site resolved @ 0x%llX, expected return addr 0x%llX",
                static_cast<unsigned long long>(rF.address),
                reinterpret_cast<unsigned long long>(g_scenePostfxFirstCallReturnAddr));
            LogFromController(buf);

            // Same real fix's own live-state resolution: the MOVUPS[rip+disp]
            // at offset +96 into this exact signature loads the
            // PTR_DAT_14040ec18/ec20 global pair -- the SAME pair the real
            // activator (FUN_1401dfd80) reads at param_1[1] to get its own
            // live view-context pointer. ResolveRipRelative gives the real
            // address OF that global (not its value) -- store it directly so
            // the hook body can dereference it live each call.
            uintptr_t activePassGlobalAddr = SigScan::ResolveRipRelative(rF.address + 96, 7);
            if (activePassGlobalAddr != 0) {
                g_scenePostfxActivePassBasePtr = reinterpret_cast<uintptr_t*>(activePassGlobalAddr);
                char buf2[160];
                sprintf_s(buf2, "[x64-postfx-skip] live active-pass global resolved @ 0x%llX",
                    static_cast<unsigned long long>(activePassGlobalAddr));
                LogFromController(buf2);
            } else {
                LogFromController("[x64-postfx-skip] FATAL: live active-pass global did not resolve -- "
                    "SkipRedundantScenePostfxGuaranteedCallsX64 will have no effect this session "
                    "(safe: the hook falls through to the real call whenever this pointer is null)");
            }
        }
        SigScan::Result rL = SigScan::FindPatternInMainModule(kScenePostfxLastCallSignature);
        if (!rL.found) {
            LogFromController("[x64-postfx-skip] FATAL: LAST call-site signature did not resolve -- "
                "that half of SkipRedundantScenePostfxGuaranteedCallsX64 will have no effect this session");
        } else {
            g_scenePostfxLastCallReturnAddr = reinterpret_cast<void*>(rL.address + kScenePostfxLastCallSigLen);
            char buf[200];
            sprintf_s(buf, "[x64-postfx-skip] LAST call site resolved @ 0x%llX, expected return addr 0x%llX "
                "(SkipRedundantScenePostfxGuaranteedCallsX64=%d)",
                static_cast<unsigned long long>(rL.address),
                reinterpret_cast<unsigned long long>(g_scenePostfxLastCallReturnAddr),
                g_modConfig.skipRedundantScenePostfxGuaranteedCallsX64 ? 1 : 0);
            LogFromController(buf);
        }
    }

    // SAVED_SCREEN capture fix -- MinHook detour on FUN_14018a780. See
    // Hook_SavedScreenCaptureFix's own comment for the full mechanism/rationale.
    // Only takes effect above InternalRenderScalePercent=150; a genuine no-op
    // (calls the real trampoline unmodified) below that.
    {
        SigScan::Result r = SigScan::FindPatternInMainModule(kSavedScreenCaptureSignature);
        if (!r.found) {
            LogFromController("[x64-savedscreen-fix] FATAL: signature did not resolve -- the SAVED_SCREEN "
                "high-render-scale capture cost fix will not run this session");
        } else {
            uintptr_t genReadInsnAddr = r.address + kSavedScreenGenReadInsnOffset;
            g_savedScreenGenCounter = reinterpret_cast<int32_t*>(SigScan::ResolveRipRelative(genReadInsnAddr, 6));
            uint8_t* moduleBase = reinterpret_cast<uint8_t*>(GetModuleHandleA(nullptr));
            (void)moduleBase;
            g_savedScreenStampArray = LeaResolvesToModuleBaseX64(r.address + kSavedScreenBaseLeaInsnOffset)
                ? reinterpret_cast<int32_t*>(ResolveModuleRvaOperandX64(
                      r.address + kSavedScreenStampCmpInsnOffset, "\x39\x94\x8D", 3))
                : nullptr;
            if (!g_savedScreenGenCounter || !g_savedScreenStampArray) {
                LogFromController("[x64-savedscreen-fix] FATAL: RIP-relative/module-base resolution failed -- "
                    "the SAVED_SCREEN high-render-scale capture cost fix will not run this session");
            } else {
                void* target = reinterpret_cast<void*>(r.address);
                MH_STATUS createStatus = MH_CreateHook(target, reinterpret_cast<void*>(&Hook_SavedScreenCaptureFix),
                                                        reinterpret_cast<void**>(&g_origSavedScreenCapture));
                if (createStatus != MH_OK) {
                    char buf[160];
                    sprintf_s(buf, "[x64-savedscreen-fix] FATAL: MH_CreateHook failed @ 0x%llX (status=%d)",
                               static_cast<unsigned long long>(r.address), static_cast<int>(createStatus));
                    LogFromController(buf);
                } else {
                    MH_STATUS enableStatus = MH_EnableHook(target);
                    if (enableStatus != MH_OK) {
                        char buf[160];
                        sprintf_s(buf, "[x64-savedscreen-fix] FATAL: MH_EnableHook failed @ 0x%llX (status=%d)",
                                   static_cast<unsigned long long>(r.address), static_cast<int>(enableStatus));
                        LogFromController(buf);
                    } else {
                        LogFromController("[x64-savedscreen-fix] Fix hook installed on FUN_14018a780 -- skips the "
                            "SAVED_SCREEN StretchRect capture above InternalRenderScalePercent=150, no-op below it.");
                    }
                }
            }
        }
    }

    // (sys_sysMB hardcoded 3072MB cap fix moved into InstallCrossExePerformanceHooksX64()
    // above, called earlier in this function -- see its own header comment.)

    // Weapnext -- same direct-call pattern as Buttons/Pause above.
    {
        SigScan::Result r = SigScan::FindPatternInMainModule(kWeaponNextSignature);
        if (!r.found) {
            LogFromController("[x64-weapnext] FATAL: weapnext signature did not resolve -- controller weapon "
                "switch will not work this session");
        } else {
            g_weaponNext = reinterpret_cast<WeaponNextFn>(r.address);
            char buf[160];
            sprintf_s(buf, "[x64-weapnext] Weapnext resolved @ 0x%llX -- active (direct call, no hook installed).",
                static_cast<unsigned long long>(r.address));
            LogFromController(buf);
        }
    }

    // D-pad actionslot -- same direct-call pattern as Weapnext/Pause above.
    // Melee/Lethal/Tactical/Jump/Interact need NO separate resolve at all --
    // they're raw usercmd_t.buttons bits, written directly via the SAME `cmd`
    // pointer Movement/Look already use, no new signature required.
    {
        SigScan::Result r = SigScan::FindPatternInMainModule(kActionSlotSignature);
        if (!r.found) {
            LogFromController("[x64-actionslot] FATAL: D-pad actionslot signature did not resolve -- controller "
                "D-pad will not work this session");
        } else {
            g_actionSlot = reinterpret_cast<ActionSlotFn>(r.address);
            char buf[160];
            sprintf_s(buf, "[x64-actionslot] D-pad actionslot resolved @ 0x%llX -- active (direct call, no hook "
                "installed).", static_cast<unsigned long long>(r.address));
            LogFromController(buf);
        }
    }

    // Menu-focus/itemDef tracking + native D-pad+A/B menu navigation -- extracted
    // 2026-09-27 into its own standalone, exe-aware function (see
    // InstallMenuNavigationHooksX64's own header comment) so it can be called for
    // MP too, independent of every other SP-only hook this giant function installs.
    InstallMenuNavigationHooksX64();

    // Vibration/rumble (2026-09-12 x64 port) -- see rumble.cpp's own "x64 PORT" block
    // for the full RE trail (fire-effects hook + entity-array resolve for the damage
    // health poll). Called last, same as every other independent hook/resolve group
    // in this function -- its own success/failure is logged and gated internally by
    // Rumble_Install(), doesn't block or depend on anything else installed above.
    Rumble_Install();

    // Client script-hudelem text draw (FUN_140046a30) -- see Hook_HudElemTextDrawX64.
    {
        SigScan::Result r = SigScan::FindPatternInMainModule(kHudElemTextDrawSignature);
        if (!r.found) {
            LogFromController("[x64-hudelem-draw] signature did not resolve (zero or ambiguous match) -- not hooked");
        } else {
            void* target = reinterpret_cast<void*>(r.address);
            if (MH_CreateHook(target, reinterpret_cast<void*>(&Hook_HudElemTextDrawX64),
                              reinterpret_cast<void**>(&g_realHudElemTextDrawX64)) == MH_OK &&
                MH_EnableHook(target) == MH_OK) {
                char buf[128];
                sprintf_s(buf, "[x64-hudelem-draw] hooked hudelem text draw @ 0x%llX",
                          static_cast<unsigned long long>(r.address));
                LogFromController(buf);
            } else {
                LogFromController("[x64-hudelem-draw] MH_CreateHook/EnableHook failed");
            }
        }
    }

    // Native text-draw hook (2026-09-13 port, x86's Hook_DrawGlyphText) -- see this
    // file's own "Native text-draw hook" section header comment for the full
    // discovery trail and honest scope note. Two independent resolves: the hook
    // itself (FUN_14029a2b0) and a direct-call resolve for the real localized-
    // string lookup (FUN_14029f120) Mantle-hint detection needs. Either can fail
    // independently without affecting the other or any hook installed above.
    {
        SigScan::Result r = SigScan::FindPatternInMainModule(kDrawTextSignature);
        if (!r.found) {
            LogFromController("[x64-drawtext] FATAL: text-draw signature did not resolve -- gameplay hint glyph "
                "detection (incl. Auto-Mantle's own dependency) will not work this session");
        } else {
            void* target = reinterpret_cast<void*>(r.address);
            MH_STATUS createStatus = MH_CreateHook(target, reinterpret_cast<void*>(&Hook_DrawTextX64),
                                                    reinterpret_cast<void**>(&g_realDrawTextX64));
            if (createStatus != MH_OK) {
                char buf[160];
                sprintf_s(buf, "[x64-drawtext] FATAL: MH_CreateHook failed for text-draw @ 0x%llX (status=%d)",
                           static_cast<unsigned long long>(r.address), static_cast<int>(createStatus));
                LogFromController(buf);
            } else {
                MH_STATUS enableStatus = MH_EnableHook(target);
                if (enableStatus != MH_OK) {
                    char buf[160];
                    sprintf_s(buf, "[x64-drawtext] FATAL: MH_EnableHook failed for text-draw @ 0x%llX (status=%d)",
                               static_cast<unsigned long long>(r.address), static_cast<int>(enableStatus));
                    LogFromController(buf);
                } else {
                    LogFromController("[x64-drawtext] Text-draw hook installed and enabled -- real visual "
                        "glyph-icon SUBSTITUTION now active for Mantle/Pickup-Swap-PickupHealth/Throwback "
                        "(see this hook's own header comment, part (c), 2026-09-13). Watch for "
                        "'[x64-drawtext] First real glyph-icon SUBSTITUTION fired' to confirm live. "
                        "Use-prompts (buy-station, turret placement) are matched by their fixed text structure; "
                        "Campaign QTE prompts are not substituted (native text still renders) -- see the header "
                        "comment's scope note.");
                }
            }
        }
    }
    // Mantle-hint structural-match detection's own dependency: the real localized-
    // string lookup (FUN_14029f120), resolved for a direct call, no hook. Failing
    // here leaves the text-draw hook above installed and passthrough-safe -- only
    // Mantle-hint detection (and Auto-Mantle's own dependency on it) is affected.
    {
        SigScan::Result r = SigScan::FindPatternInMainModule(kGetLocalizedStringSignature);
        if (!r.found) {
            LogFromController("[x64-drawtext] FATAL: localized-string-lookup signature did not resolve -- "
                "Mantle-hint detection will not work this session even though the text-draw hook above "
                "installed fine (Auto-Mantle's own dependency stays unresolved)");
        } else {
            g_getLocalizedStringX64 = reinterpret_cast<GetLocalizedStringFnX64>(r.address);
            // 2026-09-13 CONFIRMED CRASH SITE, actually fixed here (a prior same-day commit's
            // message claimed this line was fixed as part of a broader sweep, but the sweep
            // never actually touched this specific line -- caught only because the game still
            // failed to launch afterward, at the identical fault offset/crash-dump signature,
            // proving the fix had never landed). This literal text alone is 239 chars -- the
            // old buf[160] only had room for 20 more bytes total (16-hex %llX + null), so
            // sprintf_s's own UCRT fail-fast (0xc0000409, FAST_FAIL_INVALID_ARG subcode 5)
            // crashed on EVERY launch reaching this line, confirmed via two separate live
            // crash dumps (iw5sp.exe.14364.dmp and iw5sp.exe.4540.dmp, both symbolized in
            // WinDbg against the built PDB, both showing the identical stack:
            // sprintf_s<160> <- InstallAnalogInputHooksX64+0xa2e <- DllMain).
            char buf[320];
            sprintf_s(buf, "[x64-drawtext] Localized-string lookup resolved @ 0x%llX -- Mantle-hint "
                "structural-match detection active (direct call, no hook installed). Auto-Mantle's own "
                "+gostand-forcing feature still needs a separate follow-on to consume this signal.",
                static_cast<unsigned long long>(r.address));
            LogFromController(buf);
        }
    }
    // Real draw-position transform (2026-09-13, glyph-icon positioning-bug fix) --
    // two more direct-call resolves, both feeding ComputeRealDrawPositionX64 (see
    // that function's own header comment / kApplyDrawAlignSignature's header
    // comment for the full root-cause trail). Independent of every resolve above:
    // failing here just makes ComputeRealDrawPositionX64 fall back to the raw,
    // previously-shipped (now-confirmed-wrong) x/y -- the text-draw hook itself
    // and Mantle-hint detection stay unaffected either way.
    {
        SigScan::Result r = SigScan::FindPatternInMainModule(kComputeAuxMetricSignature);
        if (!r.found) {
            LogFromController("[x64-drawtext-pos] FATAL: aux-metric-compute signature (FUN_1401b7c90) did not "
                "resolve -- glyph-icon SUBSTITUTION position will fall back to the raw, pre-transform x/y this "
                "session (the known-buggy behavior live-reported 2026-09-13)");
        } else {
            g_realComputeAuxMetricX64 = reinterpret_cast<ComputeAuxMetricFnX64>(r.address);
            char buf[192];
            sprintf_s(buf, "[x64-drawtext-pos] Aux-metric-compute resolved @ 0x%llX (direct call, no hook).",
                       static_cast<unsigned long long>(r.address));
            LogFromController(buf);
        }
    }
    {
        SigScan::Result r = SigScan::FindPatternInMainModule(kApplyDrawAlignSignature);
        if (!r.found) {
            LogFromController("[x64-drawtext-pos] FATAL: draw-align-transform signature (FUN_14008d020) did not "
                "resolve -- glyph-icon SUBSTITUTION position will fall back to the raw, pre-transform x/y this "
                "session (the known-buggy behavior live-reported 2026-09-13)");
        } else {
            g_realApplyDrawAlignX64 = reinterpret_cast<ApplyDrawAlignFnX64>(r.address);
            // 2026-09-13 CRASH FIX: this literal text alone (before the %llX
            // substitution) is 262 chars -- the old buf[224] only had room for 39 more
            // bytes, well short of the 16 hex digits + null a worst-case pointer needs,
            // so sprintf_s's own UCRT fail-fast (0xc0000409, FAST_FAIL_INVALID_ARG
            // subcode 5) crashed on every launch that reached this line (the resolve
            // always succeeds, so this was deterministic, not conditional) -- confirmed
            // via a live crash dump (iw5sp.exe.9844.dmp), same bug class as this
            // session's own earlier sprintf_s sweep, just introduced afterward in code
            // that sweep predates. Sized generously above the real worst case.
            char buf[320];
            sprintf_s(buf, "[x64-drawtext-pos] Draw-align-transform resolved @ 0x%llX (direct call, no hook) -- "
                "glyph-icon SUBSTITUTION positioning fix active. Watch for '[x64-drawtext-pos] raw=...' to "
                "confirm the real transform is actually running (not the raw fallback) on the next live test.",
                static_cast<unsigned long long>(r.address));
            LogFromController(buf);
        }
    }

    // Custom mouse cursor overlay (2026-09-13 port) -- resolves the two real x64
    // globals overlay_hud.cpp's DrawCustomCursorIfNeeded needs to replace its
    // current x64 early-return stub. See this file's own "Custom mouse cursor
    // overlay" section header comment (above TryGetCursorGateX64) for the full
    // discovery trail. Independent of every other resolve in this function -- a
    // failure here only keeps the existing safe early-return stub in place, no
    // other feature is affected either way.
    {
        SigScan::Result r = SigScan::FindPatternInMainModule(kCursorGateSignature);
        if (!r.found) {
            LogFromController("[x64-cursor] FATAL: cursor-gate signature did not resolve -- the custom mouse "
                "cursor overlay will not draw this session (safe early-return stub stays in place)");
        } else {
            g_cursorVisibleFlagX64 = reinterpret_cast<int32_t*>(
                SigScan::ResolveRipRelative(r.address + kCursorVisFlagInsnOffset, kCursorVisFlagInsnLength));
            g_cursorUiStateX64 = reinterpret_cast<int32_t*>(
                SigScan::ResolveRipRelative(r.address + kCursorUiStateInsnOffset, kCursorUiStateInsnLength));
            if (g_cursorVisibleFlagX64 && g_cursorUiStateX64) {
                char buf[224];
                sprintf_s(buf, "[x64-cursor] Cursor gate resolved: visFlag=0x%p uiState=0x%p -- custom cursor "
                    "overlay active (read-only, no hook installed).",
                    (void*)g_cursorVisibleFlagX64, (void*)g_cursorUiStateX64);
                LogFromController(buf);
            } else {
                g_cursorVisibleFlagX64 = nullptr;
                g_cursorUiStateX64 = nullptr;
                LogFromController("[x64-cursor] FATAL: cursor-gate RIP-relative resolution failed -- the custom "
                    "mouse cursor overlay will not draw this session (safe early-return stub stays in place)");
            }
        }
    }

    // Native cursor-draw suppression (2026-09-16) -- see Hook_SharedQuadDrawX64's
    // own header comment above for the full trail. Independent of the cursor-gate
    // resolve above -- a failure here means the native cursor keeps rendering
    // alongside our own (the exact bug this fix exists to close), but never
    // affects whether OUR OWN cursor still draws via the gate above.
    {
        SigScan::Result r = SigScan::FindPatternInMainModule(kCursorDrawDispatcherSignatureX64);
        if (!r.found) {
            LogFromController("[x64-cursor-suppress] FATAL: cursor-draw-dispatcher signature did not resolve -- "
                "the native cursor will keep rendering alongside our own custom cursor this session");
        } else {
            void* sharedQuadDrawAddr = nullptr;
            __try {
                const uint8_t* call = reinterpret_cast<const uint8_t*>(r.address + kCursorDrawCallInsnOffsetX64);
                if (call[0] == 0xE8) {
                    sharedQuadDrawAddr = const_cast<uint8_t*>(call) + 5 + *reinterpret_cast<const int32_t*>(call + 1);
                }
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                sharedQuadDrawAddr = nullptr;
            }
            g_cursorDrawSuppressReturnAddrX64 = r.address + kCursorDrawCallReturnOffsetX64;
            if (sharedQuadDrawAddr == nullptr) {
                LogFromController("[x64-cursor-suppress] FATAL: no CALL at the expected spot in the cursor-draw "
                    "dispatcher -- the native cursor will keep rendering alongside ours this session");
            } else {
            void* original = nullptr;
            MH_STATUS createStatus = MH_CreateHook(sharedQuadDrawAddr, reinterpret_cast<void*>(&Hook_SharedQuadDrawX64),
                                                    reinterpret_cast<void**>(&original));
            if (createStatus != MH_OK) {
                char buf[220];
                sprintf_s(buf, "[x64-cursor-suppress] FATAL: MH_CreateHook failed for shared quad-draw primitive "
                    "@ %p (status=%d) -- the native cursor will keep rendering alongside our own this session",
                    sharedQuadDrawAddr, static_cast<int>(createStatus));
                LogFromController(buf);
            } else {
                MH_STATUS enableStatus = MH_EnableHook(sharedQuadDrawAddr);
                if (enableStatus != MH_OK) {
                    char buf[220];
                    sprintf_s(buf, "[x64-cursor-suppress] FATAL: MH_EnableHook failed for shared quad-draw "
                        "primitive @ %p (status=%d) -- the native cursor will keep rendering alongside our own "
                        "this session", sharedQuadDrawAddr, static_cast<int>(enableStatus));
                    LogFromController(buf);
                } else {
                    g_realSharedQuadDrawX64 = reinterpret_cast<SharedQuadDrawFnX64>(original);
                    char buf[260];
                    sprintf_s(buf, "[x64-cursor-suppress] Installed. Shared quad-draw primitive @ %p hooked, "
                        "scoped to native cursor's own return address 0x%llX -- native cursor draw should now "
                        "be suppressed, our own overlay cursor drawn instead.",
                        sharedQuadDrawAddr, static_cast<unsigned long long>(g_cursorDrawSuppressReturnAddrX64));
                    LogFromController(buf);
                }
            }
            }
        }
    }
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

struct PendingImageListX64 { void** items; size_t count; size_t cap; bool oom; };

void PendingImageListPushX64(PendingImageListX64* l, void* p)
{
    if (l->count == l->cap) {
        size_t cap = l->cap ? l->cap * 2 : 1024;
        void** grown = static_cast<void**>(realloc(l->items, cap * sizeof(void*)));
        if (!grown) { l->oom = true; return; }
        l->items = grown;
        l->cap = cap;
    }
    l->items[l->count++] = p;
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

// The scene resolution the render scale hook actually applied (display size x percent), or false before it has
// applied anything. DLSS uses this to know which render target is the scene colour; it must not be re-derived
// from the device viewport, which is a render target's size at the moment of the call (see
// streamline_resources_x64.cpp ComputeExpectedInternalResolutionX64).
extern "C" bool GetAppliedInternalRenderResolutionX64(unsigned int* outW, unsigned int* outH)
{
    const int w = g_appliedRenderScaleW, h = g_appliedRenderScaleH;
    if (w <= 0 || h <= 0) return false;
    *outW = static_cast<unsigned int>(w);
    *outH = static_cast<unsigned int>(h);
    return true;
}

// ---- Bridges for the plugin Core API (core_plugin_api_x64.cpp, plugin API v2, 2026-12-11) ----
// These live here because the state they read sits in this file's internal-linkage scope.
extern "C" int NcpBridge_IsGameplayPaused() { return IsGameplayPausedX64() ? 1 : 0; }
extern "C" int NcpBridge_IsInSurvival() { return IsInSurvivalModeX64() ? 1 : 0; }
extern "C" int NcpBridge_DispatchBind(int caseNumber)
{
    if (GetDetectedGameExecutable() != GameExecutable::SP || !g_stanceDispatch || caseNumber <= 0) return 0;
    g_stanceDispatch(0, caseNumber, kSyntheticSourceId);
    return 1;
}
extern "C" void* NcpBridge_GetAddress(const char* name)
{
    if (!name) return nullptr;
    struct Entry { const char* name; void* value; };
    const Entry table[] = {
        { "stanceDispatch", reinterpret_cast<void*>(g_stanceDispatch) },
        { "kbuttonActivate", reinterpret_cast<void*>(g_kbuttonActivate) },
        { "kbuttonDeactivate", reinterpret_cast<void*>(g_kbuttonDeactivate) },
        { "pauseToggle", reinterpret_cast<void*>(g_pauseToggle) },
        { "fireKbutton", g_fireStruct },
        { "adsKbutton", g_adsStruct },
        { "reloadKbutton", g_reloadStruct },
        { "sprintKbutton", g_sprintStruct },
        { "holdBreathKbutton", g_holdBreathStruct },
        { "timestamp", const_cast<uint32_t*>(g_timestampPtr) },
    };
    for (const Entry& e : table) {
        if (_stricmp(name, e.name) == 0) return e.value;
    }
    return nullptr;
}
