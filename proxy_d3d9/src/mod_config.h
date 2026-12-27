#pragma once

// mod_config — user-facing tuning values, loaded from an INI file next to the DLL
// (task #14). Ships with sane defaults matching what was previously hardcoded
// throughout analog_input_hooks.cpp; this file replaces those constants with runtime
// values so a player can retune without recompiling. A real in-game options screen
// (sliders, live preview) is future work once controller menu/UI navigation exists --
// this INI is the interim, and the file this mod ships with today.

// ---- Button/stick layout presets (task #15, 2026-07-16) ---------------------------
//
// The original Xbox 360/PS3 console builds are confirmed to have no controller
// layout data present in this PC binary at all (PC never shipped controller support
// in the first place -- consistent with CLAUDE.md's original findings: no native
// gamepad-nav cvars, no controller-menu asset strings found in any .iwd). These
// presets are therefore reconstructed from the known-unchanged CoD4->MW2->MW3
// console control scheme (user-supplied) rather than RE'd from this binary.
// CONFIRMED CORRECT against real hardware, 2026-07-19 -- including TacticalLefty,
// previously the one open accuracy question in this table.
// Custom (2026-08-06, issue #66 full-scope expansion, explicit direction: "add a
// controller bindings section for people who wish to use custom controller/stick
// layouts we dont yet offer") -- set automatically the moment a player edits any row
// on the new Binds tab; g_buttonMap then comes from g_modConfig.customButtonMap
// directly instead of ResolveButtonMap's preset switch. Picking one of the 4 real
// presets from the Controller tab's own Button Layout drilldown abandons Custom back
// to that preset (the customButtonMap itself is preserved on disk either way, so
// switching back to Custom later restores it).
enum class ButtonLayout { Default, Tactical, Lefty, TacticalLefty, Custom };
enum class StickLayout { Default, Southpaw, Legacy, LegacySouthpaw };

// Controller-glyph icon style (task #6, 2026-07-21) -- independent of ButtonLayout:
// XInput doesn't distinguish an Xbox-branded pad from a PlayStation-branded one on
// Windows, so which button-prompt ART a player wants can't be auto-detected from the
// input API alone, same reasoning already documented in re_notes/ui_assets.md's "Open
// questions" section. Names match assets/button_glyphs/'s own real file-prefix
// convention exactly (Xbox360 -> xbox360_*, XboxModern -> xboxmodern_*, PlayStation ->
// ps_*) -- don't invent new naming here. This selects ICON STYLE ONLY; it has no
// effect yet -- the actual glyph rendering it would drive is still being built
// (pivoted 2026-07-31 from in-font substitution to independent overlay quads
// drawn over the real button-prompt character; see re_notes/known_issues.md
// issue #48 for the current approach and status).
enum class GlyphStyle { Xbox360, XboxModern, PlayStation };

// [Video] GraphicsApi (2026-09-23, locked architecture decision -- see
// re_notes/x64_migration/vulkan_dlss_pipeline_research.md and
// re_notes/known_issues_x64.md issue #2 for the full research trail). Real
// selector between this project's existing, already-proven native D3D9
// pipeline and a real, working DXVK-in-process Vulkan translation pipeline
// (needed underneath NVIDIA Streamline/DLSS, since Streamline has no D3D9
// support at all -- confirmed directly from NVIDIA's own SDK). **Vulkan is
// now the default on iw5sp.exe (2026-09-26)**, following a real, accumulated
// live-confirmation track record across multiple sessions -- see the
// struct field's own comment (below, ModConfig::graphicsApi) for the full
// rationale and the standing, unchanged SP-only/MP-VAC-risk gate. LegacyD3D9
// remains a pure label for "the existing pipeline, unchanged" -- selecting
// it changes nothing, and it's still what any binary Vulkan mode doesn't
// apply to (currently `iw5mp.exe`) gets automatically regardless of this
// setting. See InitGraphicsApiMode() in d3d9_hook.cpp for the real,
// live-tested (not stub) branch point.
enum class GraphicsApi { LegacyD3D9, Vulkan };

// One entry per logical action; resolves to whichever physical XInput button/trigger
// the active ButtonLayout (+ FlipTriggers) currently assigns it to. Scoreboard (Back)
// is included for completeness even though nothing is wired to it yet (task #5).
// kModVersionString lives in ncp_version.h (shared with the loader, loader/).
#include "ncp_version.h"
// Pre-1.0 dev-build watermark string (Fortnite/Rocket League style), drawn small and low-opacity in a screen
// corner every frame -- REMOVE once 1.0 ships (see CLAUDE.md/AGENTS.md). Built from compile-time __DATE__/__TIME__,
// so it always reflects the actual running build, not a hand-maintained string.
const char* GetBuildWatermarkString();
// Release status of this version from the repo's versions.json (e.g. "LTS"), set by the loader; empty until known.
void SetVersionStatusLabel(const char* label);
// True while mw32011ncptest.ini (same directory) exists -- it replaces mw3ncp_config.ini entirely for as long as it
// exists. Drives the on-screen TEST CONFIG notice (DrawTestConfigNoticeX64, overlay_hud.cpp). See mod_config.cpp's
// GetConfigPath.
bool IsTestConfigActiveX64();
bool GetVersionStatusLabel(char* out, size_t outSize); // false while unknown

enum class PhysicalInput { RT, LT, RB, LB, X, Y, A, B, LS, RS, Start, Back };

struct ButtonMap
{
    PhysicalInput fire = PhysicalInput::RT;
    PhysicalInput ads = PhysicalInput::LT;
    PhysicalInput lethal = PhysicalInput::RB;
    PhysicalInput tactical = PhysicalInput::LB;
    PhysicalInput reloadUse = PhysicalInput::X;
    PhysicalInput weaponSwitch = PhysicalInput::Y;
    PhysicalInput jump = PhysicalInput::A;
    PhysicalInput crouchProne = PhysicalInput::B;
    PhysicalInput sprint = PhysicalInput::LS;
    PhysicalInput melee = PhysicalInput::RS;
    PhysicalInput pause = PhysicalInput::Start;
    PhysicalInput scoreboard = PhysicalInput::Back;
};

// Resolved once by LoadModConfig() (via ResolveButtonMap()) from
// g_modConfig.buttonLayout + g_modConfig.flipTriggers. Read-only after startup, same
// as g_modConfig itself.
extern ButtonMap g_buttonMap;

// Computes a ButtonMap for the given layout + flip-triggers setting. Exposed (not
// just called internally from LoadModConfig) so it's independently testable/callable.
ButtonMap ResolveButtonMap(ButtonLayout layout, bool flipTriggers);

struct ModConfig
{
    // [Look]
    float lookDegreesPerSecondHorizontal = 250.0f; // right-stick turn rate at full
                                                    // deflection, yaw (left/right) axis
    float lookDegreesPerSecondVertical = 145.0f;   // right-stick turn rate at full
                                                    // deflection, pitch (up/down) axis --
                                                    // split from horizontal 2026-07-31 per
                                                    // user request, as a deliberate PC-side
                                                    // enhancement (real MW3 console has only
                                                    // ONE Sensitivity slider driving both
                                                    // axes through a fixed internal ratio,
                                                    // not independently tunable -- confirmed
                                                    // both by the real console Options menu
                                                    // itself and by the user's own firsthand
                                                    // console play experience, 2026-08-03).
                                                    // Default corrected TWICE the same day:
                                                    // 250 (an ~80% ratio, wrongly assumed to
                                                    // match console) -> 75 (an initial ~30%
                                                    // estimate from feel alone, live-tested
                                                    // and found way too slow) -> 145 (~58%,
                                                    // the corrected live-tested estimate,
                                                    // "closer to about 55-60%"). See
                                                    // re_notes/known_issues.md issue #65.
    float adsSlowdownStrength = 1.75f;     // 0 = off, 1 = fully proportional to live zoom;
                                            // 1.75 confirmed live to feel closer to real
                                            // console controller CoD than exactly 1.0
                                            // (1.5 was tried first and improved on, too)
    float adsSlowdownBaseline = 0.65f;     // multiplied on top of the zoom-proportional
                                            // curve above -- without this, low-zoom optics
                                            // (ratio close to 1.0) got almost no slowdown
                                            // at all regardless of strength, since
                                            // ratio^strength stays near 1 when ratio does.
                                            // 0.65 confirmed live better than an initial 0.85.
                                            // REVERTED BACK to 0.65 (2026-07-31) after a
                                            // same-day round-trip to 0.45 and back: lowering
                                            // this SHARED constant to fix pistols/iron sights
                                            // (issue #44) also multiplies down the already-
                                            // small high-zoom ratio^strength term by the same
                                            // proportion, and live testing confirmed that WAS
                                            // perceptible ("too harsh on higher zoom") even
                                            // though the absolute numbers looked tiny -- a
                                            // single multiplicative constant structurally
                                            // cannot tune the ratio~1 and ratio~0 ends
                                            // independently, since it scales every ratio value
                                            // by the same relative percentage. The real fix is
                                            // adsCloseRangeSlowdownStrength below, a genuinely
                                            // separate, decoupled knob -- this constant is back
                                            // to being ONLY "how strongly zoom itself slows you
                                            // down," its original, proven-good role.
                                            // 1.0 = no baseline effect (old behavior);
                                            // lower = more slowdown even with minimal zoom.
    float adsCloseRangeSlowdownStrength = 0.35f; // Issue #44's real fix (2026-07-31):
                                            // an EXTRA slowdown multiplier that only matters
                                            // for low-zoom weapons (ratio close to 1.0, e.g.
                                            // pistols/iron sights) and decays away rapidly as
                                            // ratio drops, so it does NOT compound with
                                            // adsSlowdownBaseline/Strength's existing,
                                            // already-tuned high-zoom feel the way lowering
                                            // adsSlowdownBaseline itself did. Computed as
                                            // (1 - this * ratio^kCloseRangeFocusPower) in
                                            // GetAdsLookRateScale() -- at ratio=1 (pistol) this
                                            // multiplies scale by (1-0.35)=0.65 on top of
                                            // baseline, giving ~0.65*0.65=0.42 total (a real,
                                            // meaningful slowdown); by ~0.4 zoom ratio (a 3x+
                                            // scope) ratio^kCloseRangeFocusPower is already
                                            // negligible, so this contributes essentially
                                            // nothing there -- restoring high-zoom feel to
                                            // exactly what it was before issue #44 touched
                                            // anything. 0 = off (no extra low-zoom slowdown,
                                            // pre-issue-44 behavior). Must stay in [0, 1] --
                                            // clamped on load (1.0 would fully zero out
                                            // look at ratio=1, almost certainly too extreme).
                                            // NOT YET LIVE-CONFIRMED at this exact value.
    bool invertLook = false;               // OG console "Invert Look" -- flips vertical look
    unsigned long lookAccelerationRampMs = 33; // ms for look turn-rate to ramp from 0 to full
                                                  // speed after the stick leaves neutral, matching
                                                  // real console CoD (MW2/Black Ops, same IW-engine
                                                  // era as MW3) confirmed via external research to
                                                  // apply a linear turn-speed ramp rather than
                                                  // instant full-rate response -- this project's own
                                                  // look had none at all until 2026-07-19. 200ms was
                                                  // tried first and confirmed WRONG live (2026-07-20)
                                                  // -- user live-tested many values and concluded the
                                                  // real ramp is tied to this old engine's locked
                                                  // 30fps tick (33.33ms/frame), not an arbitrary
                                                  // wall-clock duration: one engine tick, not ~0.2s.
                                                  // 33 = one 30fps frame, confirmed live as the right
                                                  // feel. 0 = off (instant-response behavior).

    // [Gyro] (2026-08-11, issue #76) -- PREVIEW/WIP, per this project's own
    // shipped-but-unplayed labeling convention: real native gyro-aim, sourced
    // directly from a raw-HID DualSense (dualsense_input.h), deliberately NOT
    // routed through Steam Input's own gyro-to-mouse remapping -- the explicit
    // reason this exists at all is that Steam Input's device passthrough was found
    // unreliable for this project (issue #74), and a player who wants gyro
    // shouldn't be forced to choose between that and this mod ever seeing their
    // controller. DEFAULT OFF: unlike this project's other tunables (look
    // sensitivity, ADS slowdown, etc.), this hasn't been live-tested even once --
    // no DualSense is available to the developer. Additive on top of the existing
    // right-stick look delta, not a replacement for it (matches how gyro-as-
    // fine-aim commonly works elsewhere, e.g. Splatoon/Steam Input's own default).
    bool gyroEnabled = false;
    // 1.0 -> 0.25 (2026-08-28, first real live-tester report, Nexus/"Biactyk"):
    // "the sensitivity for the gyro is far too high haha." No specific target
    // number was given, so this is a directional correction (4x lower), not a
    // confirmed value -- same iterative "estimate, live-test, correct" pattern
    // already used for [Look] SensitivityHorizontal/Vertical (250->75->145).
    // Still genuinely uncalibrated raw units, see the comment below.
    float gyroSensitivity = 0.25f; // multiplies the raw, uncalibrated gyro units
                                    // (see dualsense_input.h) before adding to look
                                    // delta -- NOT a claimed degrees/second value,
                                    // purely an empirical starting point to be
                                    // live-tuned, same convention this project
                                    // already used for kCurveExponent/vibration
                                    // intensity before those were dialed in via
                                    // real playtesting.
    bool gyroInvertPitch = false; // axis-sign guess, unverified -- see dualsense_input.h
    bool gyroInvertYaw = false;   // axis-sign guess, unverified -- see dualsense_input.h
    // 2026-08-28, direct live-tester request ("if possible activation on L2
    // would be appreciated, not strictly necessary just nice to have"):
    // default OFF (preserves the original always-on gyro behavior this
    // feature shipped with) -- when ON, the gyro-look delta in
    // InjectControllerLookAngles() only applies while g_adsHeld is true,
    // matching a common gyro-aim UX convention (Splatoon/Steam Input's own
    // default gyro-while-ADS mode).
    bool gyroOnlyWhileAds = false;

    // [Stance]
    unsigned long proneHoldThresholdMs = 400; // B: hold vs. tap threshold

    // [Interact]
    unsigned long interactHoldThresholdMs = 300; // X: hold-to-interact threshold;
                                                  // 300 confirmed live to feel better
                                                  // than the original 740 default

    // [Survival]
    unsigned long readyUpHoldThresholdMs = 740; // Y: hold-to-ready-up threshold (Survival only)

    // [Movement] Auto-mantle (2026-08-03) -- STRICTLY opt-in, OFF by default per
    // explicit user direction. The real native mantle trigger is the same +gostand
    // command Jump already drives (ForceStandingViaRealToggle) -- confirmed via
    // FindStringRefs on the PLATFORM_MANTLE hint string, resolving to a single real
    // call site (FUN_00568da0 -> FUN_004fafd0(param_1, "+gostand", ...)); the engine
    // itself contextually reinterprets +gostand as mantle-over-a-ledge vs. stand-up
    // based on its own real condition flags (see re_notes/iw5sp.md's "Mantle --
    // found, concretely" section) -- this project never needs to detect the ledge
    // itself, only decide WHEN to drive the same real command automatically instead
    // of waiting for an explicit Jump press. When enabled, driving +gostand every
    // frame the player is real-sprinting AND pushing the left stick within
    // AutoMantleForwardConeDegrees of straight-forward at at least
    // AutoMantleMinStickMagnitude deflection -- a no-op on flat ground (same
    // command Jump already spams harmlessly while held), only doing anything when
    // the engine's own mantle condition is separately true.
    bool autoMantleEnabled = false;
    float autoMantleForwardConeDegrees = 45.0f; // total cone width (not half-angle),
                                                 // centered on straight-forward --
                                                 // user-specified as "top 45 degree cone"
    float autoMantleMinStickMagnitude = 0.9f;   // stick deflection (0..1) must be at
                                                 // least this close to full to count as
                                                 // "full analog stick forward"

    // [Sprint] section removed 2026-07-19 (task #9): Sprint now drives the real
    // +sprint kbutton_t directly (CallKbuttonDown/CallKbuttonUp), so the engine's own
    // native sprint duration/recovery timer applies automatically -- LIVE-CONFIRMED
    // this also correctly picks up Extreme Conditioning's real duration override for
    // free, with no separate detection code needed. The custom stamina/cooldown
    // timer layer this project maintained since 2026-07-15 (to work around the
    // earlier pm_flags-forcing approach bypassing the real timer entirely) is gone;
    // see re_notes/known_issues.md issue #6 and PATCHNOTES.md for the full history.

    // [Bindings] -- OG console layout presets, see the enum comments above.
    ButtonLayout buttonLayout = ButtonLayout::Default;
    // [CustomBinds] -- per-action override for ButtonLayout::Custom (2026-08-06, issue
    // #66's Binds tab). Struct defaults match ButtonLayout::Default's own resolved
    // map, same as ResolveButtonMap's own "defaults already correct" convention, so a
    // player who's never touched the Binds tab has a sane starting point the moment
    // they first change one row instead of an unrelated/stale layout.
    ButtonMap customButtonMap;
    StickLayout stickLayout = StickLayout::Default;
    bool flipTriggers = false; // independent toggle: swaps RT<->RB and LT<->LB
    GlyphStyle glyphStyle = GlyphStyle::Xbox360; // task #6 -- see enum comment above;
                                                   // purely cosmetic until the
                                                   // substitution feature below is
                                                   // both implemented AND enabled.
                                                   // Also serves as the AUTO-detect
                                                   // fallback (see glyphStyleAuto right
                                                   // below) when no recognized
                                                   // controller is currently connected,
                                                   // and as the manually-chosen value
                                                   // whenever glyphStyleAuto is off.
    // Auto-detect (2026-08-25, user-requested: "a default option for glyphs which
    // detects controller type ps/xbox/xbmodern and sets accordingly"). Default TRUE
    // for a fresh install; an EXISTING config that already has an explicit GlyphStyle
    // value written gets glyphStyleAuto defaulted to FALSE on migration instead (see
    // ReadGlyphStyle/mod_config.cpp) -- same "explicit value always wins" policy this
    // project already applies to FontItalic's own default flip, so a player who
    // deliberately picked PlayStation glyphs (say, for a DualSense they're not
    // currently testing with) doesn't get silently overridden the next time this
    // config loads. When true, Controller_DetectGlyphStyle() (dualsense_input.cpp)
    // runs ONCE, at the exact moment controller_input.cpp's poll thread locks onto a
    // real input SOURCE for the session (XInput or DualSense) -- not on a recurring
    // timer. This project's own input-locking design already requires a restart to
    // switch device families (XInputPollThreadProc's own comments), so continuously
    // re-detecting glyph style independently of that lock would be inconsistent with
    // it, and could report the wrong brand's glyphs while still actually reading a
    // translator layer (e.g. Steam Input presenting a DualSense as a virtual XInput
    // pad) -- exactly the confusion the native DualSense backend exists to avoid. The
    // result is written directly into glyphStyle above, so every one of this
    // project's ~20 existing g_modConfig.glyphStyle read sites picks up the detected
    // value with zero changes needed at any of them. DualSense is checked first (this
    // project's own already-open HID connection state, the strongest signal
    // available); Xbox 360 vs. Modern is a best-effort VID/PID table (not
    // independently verified against real hardware across every generation -- see
    // that table's own comment); a controller matching neither (third-party/non-
    // standard pad) leaves glyphStyle at whatever it already was.
    bool glyphStyleAuto = true;
    bool engineGlyphs = true; // [Bindings] EngineGlyphs: button icons inside the game's own text (engine_glyphs_x64.cpp)

    // Aim assist (task #16) permanently removed 2026-07-20 -- see
    // re_notes/known_issues.md issue #15/#16 for why: reading live entity/target data
    // out of process memory to adjust aim is mechanically identical to a soft-aimbot
    // regardless of intent, and this project's own VAC research found the closest real
    // precedent for a proxy-DLL that manipulates gameplay state beyond pure input
    // remapping (ENB, vs. ReShade's visual-only clean record) has actual documented
    // ban history. Cut entirely rather than left disabled-by-default, since the goal
    // is removing the risk surface, not just defaulting it off.

    // [Vibration] (task #17, 2026-07-18) -- no native rumble infrastructure exists in
    // this build at all (confirmed zero-hit string search for "rumble"/"vibrat"/
    // "forcefeedback" -- see re_notes/known_issues.md issue #24), so this is entirely
    // our own XInputSetState output, driven off two real, disassembly-confirmed native
    // notify choke points (FUN_004895b0 for weapon fire, FUN_0044cdb0 for damage taken
    // by the local player -- see rumble.h/.cpp). This one Enabled toggle IS this
    // feature's kill-switch (no separate [Experimental] entry needed on top of it).
    bool vibrationEnabled = true;
    // Strength/duration bumped three times now (2026-08-03): 0.25->0.55->0.85 /
    // 60->90->150ms across rounds 1-2 (see rumble.cpp's kRumbleSustainFraction for
    // round 2's sustain/decay-envelope fix, addressing real ERM motors' ~50-100ms
    // physical spin-up lag) -- still user-reported "better now but kinda weak" after
    // round 2. Round 3: FireIntensity raised to its own ceiling (1.0 -- there's no
    // headroom left above this; XInputSetState's wLeftMotorSpeed/wRightMotorSpeed are
    // already commanded at their real maximum, 65535, at this value), duration
    // extended further, and the sustain fraction itself raised alongside it
    // (kRumbleSustainFraction 0.6->0.7) so more of an already-longer pulse sits at
    // that ceiling before decaying. If this is STILL reported weak on the same
    // physical controller, the remaining variable is very likely the controller's own
    // hardware (third-party/Bluetooth pads commonly have materially weaker real motor
    // response than a genuine Xbox controller) rather than anything left to tune in
    // software -- there is no higher intensity value to send. Still fully
    // user-tunable; not yet live-retested.
    float vibrationFireIntensity = 1.0f;    // motor strength [0,1] on each real shot -- already at the ceiling
    unsigned long vibrationFireDurationMs = 180; // how long a fire pulse takes to decay
    float vibrationDamagePerPoint = 0.12f;   // motor strength added per point of real
                                              // damage taken (local player only)
    float vibrationDamageMaxIntensity = 1.0f;   // hard cap regardless of damage amount
    unsigned long vibrationDamageDurationMs = 280; // how long a damage pulse takes to decay

    // [Overlay] (task #47/#48, 2026-07-31) -- the top-right on-screen notification
    // text, plus every other overlay/HUD/custom-Options-screen text draw that routes
    // through overlay_hud.cpp's shared GDI text helpers. Default font is now
    // Isotherm Sans (switched 2026-08-24, see re_notes for the swap rationale),
    // bundled directly in this DLL as a private, in-process-only font
    // (proxy_d3d9.rc/resource.h, AddFontMemResourceEx in overlay_hud.cpp's
    // LoadOverlayFonts) since the 2026-07-31 follow-up -- no longer depends on the
    // font being installed system-wide (previously requested by face name only,
    // silently falling back to a default font if missing; see
    // re_notes/known_issues.md issue #47).
    //
    // FontFamily (2026-08-24) -- overrides which font family CreateFontA actually
    // requests for the GENERAL default (everything except the few hint call sites
    // that explicitly ask for the Condensed role -- see FontFamilyCondensed below).
    // Defaults to "Isotherm Sans UI" (the bundled default, always registered by
    // LoadOverlayFonts regardless of this setting, so the default never depends on
    // anything outside this DLL). Any OTHER value is looked up as a real,
    // system-installed font by name -- deliberately unrestricted, same "ask GDI for
    // this face name" mechanism the bundled font itself uses, just pointed at
    // whatever the player already has installed instead of our own embedded
    // resource. GDI's own graceful degradation applies if the name doesn't resolve
    // to anything installed (silently substitutes a default system font, same as
    // it always has for a missing face) -- no separate validation needed here.
    char overlayFontFamily[64] = "Isotherm Sans UI";
    // FontFamilyCondensed (2026-08-24) -- the same kind of override as FontFamily
    // above, but for the CONDENSED role specifically (throwback prompt, sentry gun
    // placement -- see analog_input_hooks.cpp's own hint call sites). Empty string
    // (the default) means "use the bundled Isotherm Sans Condensed" -- a player
    // wanting a custom look for BOTH roles sets this independently from FontFamily,
    // e.g. a real condensed system font here alongside a different default above.
    // Same unrestricted system-font lookup and graceful degradation as FontFamily.
    char overlayFontFamilyCondensed[64] = "";
    bool overlayFontItalic = false; // default changed true->false 2026-08-24: italic
                                     // was a Barlow Condensed-era styling choice, not
                                     // a property of the bundled font itself -- both
                                     // bundled Isotherm Sans variants (UI, Condensed)
                                     // default to upright. Still player-toggleable:
                                     // selects the active variant's real Italic
                                     // style (both variants' Regular and Italic .ttf
                                     // weights are embedded, not a GDI-faked oblique
                                     // slant) -- for an arbitrary system font picked
                                     // via FontFamily/FontFamilyCondensed above, this
                                     // is still passed through to CreateFontA's own
                                     // nItalic parameter, so it uses that font's real
                                     // italic if it has one or GDI's own synthesized
                                     // oblique if it doesn't.
    bool overlayTestCycleAllVariants = false; // STRICTLY A TESTING TOGGLE, default off.
                                     // When on, continuously cycles through every
                                     // known message/animation-style variant (Plain,
                                     // the rare "Thanks" text, Gold, Rainbow, Sweep)
                                     // every few seconds for as long as this stays
                                     // enabled, instead of the normal one-shot
                                     // startup roll -- lets every variant actually be
                                     // seen on demand rather than waiting on a 1-in-20
                                     // RNG roll. Never enable this for normal play.
    bool lightmapTestMarkEnabled = false; // STRICTLY A TESTING TOGGLE, default off (2026-12-12, NR Stage 2).
                                     // When on, at level start lightmap index 0's SECONDARY texture is
                                     // overwritten in place with an unmistakable magenta/yellow checker
                                     // test pattern (rt_scene_x64.cpp's ApplyLightmapTestMarkX64) --
                                     // proves this project can really swap what the game's own baked-
                                     // lighting shaders sample, before any real bake is attempted. Never
                                     // enable for normal play; the level looks wrong on purpose wherever
                                     // that one lightmap applies.
    bool rayTracingCompositeMidFrame = false; // EXPERIMENTAL (2026-12-13): composite right after the main view's AO pass instead of at the end of the frame; broke the view in testing, off
    bool rayTracingShowSkippedPixels = false; // [Developer] RayTracingShowSkippedPixels: tint red where the depth test leaves a pixel without traced lighting
    bool rayTracingDepthAwareUpsample = true; // [Developer] RayTracingDepthAwareUpsample (2026-12-12). 1 = the ray-traced lighting composite weights traced pixels by depth; 0 = plain bilinear (the old filtering). A/B switch for the new composite.
    bool overlayTestShowAllModals = false; // STRICTLY A TESTING TOGGLE, default off (v0.0.3-x64).
                                     // When on, queues every real dismiss-required modal this mod
                                     // can show (welcome, possibly-outdated, the Multiplayer notice,
                                     // the DLSS DLAA-override notice, the DLSS hardware-unsupported
                                     // notice, and a sample config-value-corrected report) ONCE at
                                     // startup, all in one sitting via the modal queue -- lets every
                                     // one actually be inspected and its dismiss handling exercised
                                     // on demand, without needing a fresh version, a 4-week-old build,
                                     // an actual MP launch, a high render scale, or a non-RTX GPU to
                                     // trigger the real condition. See QueueAllTestModalsIfRequested()
                                     // (d3d9_hook.cpp). Never enable this for normal play.

    // [Experimental] (2026-07-18) -- individually toggleable, not-yet-fully-proven
    // behaviors, so a hypothesis under live test can be flipped off without a
    // recompile if it turns out to be wrong or to cause a regression, instead of
    // reverting/re-editing source. Once a toggle here is confirmed correct and
    // stable, it graduates to being unconditional (the toggle is removed, not left
    // around indefinitely) -- this section is for active experimentation, not a
    // permanent settings surface.
    // VisualFxClcStateTestValue (2026-08-28, issue #99/#100/#103) -- direct
    // user methodology: rather than guess which clcState value means
    // "gameplay", test each one exclusively, one at a time. -1 (default) =
    // disabled, use the normal gates (IsMenuActive_Exported + in-level flag)
    // unchanged. Any other value (0/1/2/3/4/6/7, the engine's own confirmed
    // valid clcState set -- see analog_input_hooks.cpp's clcstate-diag) makes
    // BOTH motion blur (RunPreOverlayMotionBlurPassIfEnabled) AND FSR
    // (RunFullScreenPostProcessIfEnabled) run ONLY while DAT_00B36218
    // (clcState) equals exactly that value, bypassing every other gate
    // entirely -- a clean, uncontaminated signal for "does this one value
    // alone correctly distinguish gameplay from menu/loading/cutscene,"
    // rather than layering it on top of gates that might mask the real
    // answer. Shared between both effects (renamed from
    // MotionBlurClcStateTestValue 2026-08-28 once issue #103 implicated FSR
    // too, direct user request: "fsr needs the same working motion blur
    // gameplay gate") since they're testing the same underlying question, not
    // two separate ones. Hot-reloadable -- cycle through values in one play
    // session without rebuilding. Not a permanent feature; remove once the
    // real value (or confirmation that no single value works) is found.
    int visualFxClcStateTestValue = -1;
    // DamageDiagLoggingEnabled (2026-08-28, issue #100) -- TEMPORARY, dev-only
    // diagnostic. Default off. See overlay_hud.cpp's
    // PollDamageDiagLoggingIfEnabled for the full story: logs a per-frame
    // sample window (native visionset/render-context state) starting the
    // instant a real hit is detected, sampled from inside the render thread
    // itself rather than an external memdiff capture -- built after eleven
    // forks of static RE + existing-dump analysis confirmed the offline
    // capture technique is genuinely exhausted for this issue's transient
    // state. Not a permanent feature; remove once issue #100 is resolved or
    // this is confirmed unhelpful.
    bool damageDiagLoggingEnabled = false;
    bool fireNotifyQueueKick = true; // task #7/#29: also pushes the literal command
        // "n" onto the local player's real command queue (via FUN_00428a70) on
        // Fire's down-edge, alongside the existing real +attack kbutton call --
        // an attempt to reach notifyonplayercommand's real delivery mechanism for
        // killstreaks like Predator Missile. NOT YET LIVE-CONFIRMED to help or be
        // harmless; toggle off here if it's ever suspected of causing a gameplay
        // regression, without needing to touch analog_input_hooks.cpp.
    bool bindResolverHookLogging = false; // 2026-09-22, release prep: was `true` -- a dev-only
        // logging toggle should not default on for every fresh player install. See
        // re_notes/known_issues.md issue #35 for what this actually does. task #6/#35 (2026-07-21): the bind-resolver
        // text hook (FUN_0061f6f0) itself is always installed and always forwards to
        // the real trampoline completely unmodified (log-only first pass, no glyph
        // substitution yet -- see re_notes/known_issues.md issue #35) -- this toggle
        // only controls whether it LOGS what it observes. Default on for the first
        // live test; turn off if the hint-resolution log line ever gets too noisy
        // during normal play (it's already deduped to log only on text changes, not
        // every frame a hint is on screen, but a busy interact-hint-heavy session
        // could still be chatty).
    bool bindResolverGlyphSubstitution = false; // task #6/#35 (2026-07-21): when the
        // bind-resolver hook (FUN_0061f6f0) resolves real hint text for one of the 3
        // real hint-resolution callers (the key-rebind-capture caller is always
        // skipped regardless of this flag -- see known_issues.md issue #35) to a
        // single, unmodified key name this project has a glyph mapping for (see
        // analog_input_hooks.cpp's glyph-substitution table), overwrite the real
        // output buffer with a substitution codepoint sequence instead of leaving the
        // plain key-name text in place. DEFAULT OFF, DELIBERATELY: this is pure
        // preparatory groundwork -- no font asset currently loaded in the running
        // game can render the substitution codepoints yet (see known_issues.md issue
        // #23's still-open safe-loading problem), so flipping this on today would
        // just replace readable key-name text with tofu/missing-glyph boxes, a
        // regression, not an improvement. SUPERSEDED, NOT JUST BLOCKED, as of
        // 2026-07-31: the project pivoted away from in-font glyph substitution
        // entirely, toward independent overlay quads drawn over the real button-
        // prompt character instead (see known_issues.md issue #48) -- this toggle
        // stays here only in case that pivot doesn't pan out; don't assume it's on
        // the critical path for glyph work going forward.
    bool hudFontIdLogging = false; // 2026-09-22, release prep: was `true` -- same reasoning as
        // bindResolverHookLogging above, a dev-only diagnostic shouldn't default on for every
        // fresh install. task #6/#34 (2026-07-21): read-only diagnostic hook
        // on FUN_00690c80 (the real glyph-draw call every on-screen HUD/menu text goes
        // through) that logs the real Font_s.fontName whenever it CHANGES -- built to
        // empirically identify which real font renders interact-hint text, after
        // static tracing (FUN_00568110 -> ... -> FUN_00690c80) confirmed the font is
        // threaded as a parameter from a data-driven HUD-element source rather than
        // selected via the generic textfont enum (see known_issues.md issue #34).
        // Always forwards to the real trampoline completely unmodified regardless of
        // this toggle; only controls whether it logs. Default on for the first live
        // test.
    bool hudGlyphPositionLogging = false; // issue #48 (2026-07-31): read-only diagnostic,
        // same hook site as hudFontIdLogging above (FUN_00690c80/Hook_DrawGlyphText) but
        // dedup'd by DRAWN TEXT changing rather than by font changing, and logs the full
        // raw parameter set (param_2/param_3/param_5..param_9/param_14 -- x/y/scale/color
        // are suspected but NOT yet confirmed among these) instead of just the font name.
        // Purpose: empirically determine the real screen-space position/size convention
        // interact-hint text draws at, so a future overlay-quad glyph icon (issue #48's
        // proposed pivot away from in-font glyph injection) can be positioned against it
        // without guessing. DEFAULT OFF -- this is a one-off investigation toggle, not
        // meant to stay on during normal play; turn on, reproduce a real interact-hint
        // prompt (e.g. stand near a weapon/ammo pickup), then check proxy_d3d9.log for
        // "[hud-glyph-pos]" lines and turn back off. Always forwards to the real
        // trampoline completely unmodified regardless of this toggle; only controls
        // whether it logs.
    bool hudFontIdLoggingX64 = false; // 2026-09-16 -- x64 equivalent of hudFontIdLogging
    // 2026-09-21: dev-only. Lifts the caps/filters on the diagnostic logs (fontid-diag logs EVERY distinct
    // string; hudelem-draw, res-scale and automantle logs uncapped) so a capture session cannot miss data.
    // The log file is still truncated at every boot; leave off for normal play.
    bool hangWatchdog = false; // 2026-12-10: dev tool, 6 s main-thread stall -> hangdump_*.dmp; off unless [Developer] HangWatchdog=1
    bool diagnosticLogging = false; // 2026-12-10: master switch for every [*-diag] log line and the diagnostic-only hooks
    bool unboundedDevLog = false;
    // F9/F10/F11 (memory dump/sampling profile/RenderDoc capture) and F4 (AI-spawn-disable) hotkeys moved to
    // dev_plugins/dev_hotkeys and dev_plugins/ai_suppress (2026-12-15, Core API v6) -- no config key here can
    // trigger any of them anymore.
        // above, same purpose: a live-data-gathering toggle for exactly the two known,
        // genuinely-blocked-on-RE gaps this project has on x64 -- buy-station's own
        // glyph substitution (needs Font_s.fontName's real x64 offset, which a dedicated
        // multi-angle static RE pass already tried and could NOT confirm -- see
        // analog_input_hooks_x64.cpp's own Hook_DrawTextX64 comment) and Sentry-Place
        // (its SENTRY_PLACE reference string was searched for across the whole x64
        // binary and found zero times -- the real x64 key name, if any, is unknown).
        // When on, Hook_DrawTextX64 logs the resolved TEXT (dedup'd on change) plus the
        // raw `fontArg` pointer and a short hex dump of the bytes at it, for every draw
        // call that reaches this hook while a menu isn't active -- gives real, live data
        // to work from instead of guessing: (1) capture the real text drawn while
        // standing at a Survival buy station or the Sentry gametype's turret-placement
        // prompt -- confirms/corrects the assumed reference key for each; (2) compare the
        // raw Font_s bytes captured at a buy-station prompt against bytes already known
        // to work for an already-substituted hint (e.g. Mantle) -- may empirically reveal
        // where the real font-name data actually lives even though static tracing
        // couldn't find it. DEFAULT OFF -- a one-off investigation toggle, not meant to
        // stay on during normal play (this hook fires extremely often -- every real HUD/
        // menu text draw -- dedup'd by text change keeps it from flooding regardless, but
        // it's still diagnostic-only). Turn on, reproduce the target prompt live, then
        // check proxy_d3d9.log for "[x64-fontid-diag]" lines and turn back off. Always
        // forwards to the real trampoline completely unmodified regardless of this
        // toggle -- read-only, never changes what's drawn.
    bool checkForUpdates = true; // 2026-12-08: [General] CheckForUpdates. Only written to the template here; the
        // loader (d3d9.dll, loader/src/update_checker.cpp) reads it straight from the ini.
    bool modZones = false; // [General] ModZones: load rebuilt zones from <game>\mods\zones (tools/mod_installer)
    bool disableControllerInputX64 = false; // 2026-09-16 -- a hot-reloadable "K+M safe
        // mode" for the x64 line, added directly for keyboard/mouse players: this
        // project's own live testing has always been controller-first, and K+M's own
        // input path gets comparatively little direct verification each session (it's
        // exercised incidentally, not as its own dedicated test pass) -- this toggle
        // lets a K+M player opt out of every controller/mod-side INPUT path entirely if
        // a regression is ever suspected, without losing config loading/hot-reload or
        // this mod's own non-input features (the visual-enhancement suite -- motion
        // blur, FSR, render scale, forced shadows/lighting/anisotropic -- all live
        // entirely in the EndScene/Present render path, never in the per-tick
        // controller-injection functions this toggle gates, so they keep working
        // unaffected). DEFAULT OFF (normal, full controller support). When ON: skips
        // Hook_MovementTick's own controller-injection logic (both the PRE-hook LOOK/
        // gyro block and the entire POST-hook movement/button block -- see its own
        // early-return gate) while the real native call-through
        // (`g_realMovementTick(param1, param2)`) always still runs unconditionally, so
        // K+M's own real input is completely untouched either way -- this toggle can
        // never take input AWAY from a keyboard/mouse player, only stop this mod's own
        // controller-side additions from running. Also gates the always-on menu tick's
        // own controller-specific calls (Pause-toggle poll, auto-unstick cycle, custom
        // Options-screen input, D-pad/B menu-navigation, rumble-expiry watchdog) in
        // `InjectMenuInputTick` -- `Controller_RequestPoll()` itself stays unconditional
        // (pure polling, no injection, and other systems may still want fresh
        // controller-connection state even in this mode).
    bool listItemPositionLogging = false; // issue #67 log-slimming pass (2026-08-08):
        // `[list-item-diag]` used to fire unconditionally on EVERY menu text-draw call
        // (i.e. once per visible list item, on ANY active menu screen) with no gating
        // and no dedup at all -- a real, confirmed contributor to proxy_d3d9.log
        // growing to ~22GB in one session (see re_notes/known_issues.md issue #67).
        // The specific hypothesis it was originally added to test (ordinal-vs-
        // selIndex matching, issue #51) was CLOSED 2026-08-02 via a different fix
        // (kManualGlyphPositions, a per-group calibrated table) -- but the ordinal-
        // based fallback this log sits in is still live for any menu group WITHOUT a
        // manual table entry yet, so the data is still occasionally useful for
        // calibrating a NEW screen, just not worth paying unconditionally on every
        // frame of every session. DEFAULT OFF -- turn on, reproduce the specific menu
        // screen needing calibration, check proxy_d3d9.log for "[list-item-diag]"
        // lines, then turn back off. Always forwards to the real trampoline
        // completely unmodified regardless of this toggle; only controls whether it
        // logs.
    // glyphIconOverlayEnabled REMOVED 2026-08-16 (issue #74 root-cause fix follow-up).
    // This was the master on/off switch for the whole controller-glyph overlay --
    // introduced issue #48 (2026-07-31) defaulted OFF as an internal "first live-test
    // round" flag, never flipped on for release, and directly caused every "no glyphs"
    // community report across v0.3.0/v0.3.1/v0.3.1.h1 (see known_issues.md issue #74).
    // Flipping the in-code default to `true` (2026-08-15) is NOT enough on its own:
    // ReadBool() below would still load `GlyphIconOverlay=0` from any EXISTING user's
    // already-written mw3ncp_config.ini (this key gets written out by SaveModConfig on
    // every run, so every past install already has an explicit `false` on disk) and
    // silently override the new default right back to broken -- upgraders would stay
    // stuck with no glyphs forever with no obvious reason why. Removed the flag and its
    // ini key entirely rather than just changing the default, so a stale on-disk `false`
    // from before this fix physically cannot block the overlay anymore. The overlay is
    // now gated only by ShouldDrawGlyphOverlay()'s remaining real condition
    // (forceGlyphOverlay || IsControllerActiveInputMethod()).
    bool armorFieldScanLogging = false; // issue #63 follow-up (2026-08-03): user-reported
        // the damage-rumble health poll (rumble.cpp's PollDamageRumble) never fires while
        // Survival's purchasable Body Armor is absorbing hits, since armor is a separate
        // value from real health and doesn't touch the +0x150 health field this project
        // already polls -- no prior research in this codebase has located that separate
        // armor field. DEFAULT OFF -- a one-off investigation toggle, not meant to stay on
        // during normal play. When enabled, scans a window of the local player's entity
        // struct every tick for any value that was STABLE for at least 2 consecutive
        // frames and then dropped by a plausible single-hit amount (filters out
        // continuously-ticking countdown timers, which are never stable beforehand) --
        // candidates are logged tagged "[armor-scan-diag]". Turn on, play a Survival wave
        // with Body Armor purchased and equipped, take a few hits while armored (confirm
        // on the real HUD that the armor number is what's dropping, not health), then send
        // back proxy_d3d9.log so the real offset can be picked out of the candidates.
        // Capped at 100 total log lines per session so a noisy candidate can't flood the
        // log across a long play session.
    bool forceGlyphOverlay = false; // 2026-08-08: community-reported (Nexus, v0.3.1) --
        // several players see NO controller-glyph icons at all, even on English with
        // default settings, and it's NOT reproducible on the developer's own machine --
        // meaning this is a per-environment issue (a real candidate: Controller_GetLeftStick/
        // etc. hardcode XInput user index 0, never scanning other slots, so a controller
        // sitting in slot 1+ -- e.g. Steam Input passthrough, multiple pads -- would never
        // register as "active," and ShouldDrawGlyphOverlay's IsControllerActiveInputMethod()
        // gate would then always be false), not a universal regression. DEFAULT OFF -- a
        // one-off diagnostic toggle, not meant to stay on during normal play. When enabled,
        // ShouldDrawGlyphOverlay (analog_input_hooks.cpp) draws the glyph/hint overlay
        // regardless of whether a controller is currently detected as the active input
        // method. If icons then show correctly, that confirms the "controller never
        // detected as active" theory (points at the XInput-slot issue above); if they still
        // don't show even forced on, the real cause is elsewhere (glyph-detection/resolver
        // logic itself, not the active-input gate) and this flag has done its job narrowing
        // that down. Does not affect glyph SELECTION (GlyphStyle) or the cursor overlay's
        // own separate visibility gate -- only this one gate.
    // The F2/F3 glyph-position editor (menu items and gameplay hints both) moved out of the core mod
    // entirely, 2026-12-15, into dev_plugins/glyph_editor -- this config key, and the always-shipped
    // drag/hit-test/export code it used to gate, are both gone. See dev_plugins/README.md and
    // plugin_api/docs/core-api.md's own "Glyph calibration (v5)" section for what replaced it.

    bool captureRuntimeMenuAssets = false; // 2026-08-17, tools/ui_harness .menu-renderer
        // project follow-up: the static OpenAssetTools extraction under
        // D:\Tools\OpenAssetTools\zone_dump\ui\materials\/images\ only has 310/301 files --
        // real, but incomplete, and some real material names (e.g. "white") are almost
        // certainly procedurally generated at runtime and will never exist as an
        // extractable file no matter how thorough a re-extraction is. This dumps every
        // material texture the REAL game actually creates while playing to
        // <gameDir>\runtime_asset_capture\materials\<materialName>.dds, name-keyed off
        // the real material name (read from FindOrLoadAsset's own `name` argument at
        // FUN_004ff000, assetType==5==material -- an already-confirmed, plain __cdecl,
        // disassembly-verified signature from an earlier RE pass, see re_notes/iw5sp.md's
        // "FindOrLoadAsset" entry -- no new naked-hook/implicit-register risk introduced),
        // correlated forward to whichever CreateTexture call happens while that material's
        // load is still on the stack. DEFAULT OFF: this is a dev-only diagnostic capture
        // mode, not something that should run for normal play -- unbounded per-texture disk
        // writes every session is exactly the class of mistake issue #67's 22GB log file
        // already taught this project to avoid by default. Turn on, play a session touching
        // the menus/screens you want captured (main menu at minimum exercises some real
        // materials), turn back off -- captured files persist across sessions (never
        // auto-cleared) so the ui_harness's own .menu renderer can pick them up next time
        // it runs. See dllmain.cpp's InstallAssetCaptureHooks / analog_input_hooks.cpp's
        // FindOrLoadAsset hook for the implementation.

    bool fullScreenPassthroughTest = false; // Phase A, visual-suite plan, 2026-08-26 --
        // validates the new full-screen capture/composite pipeline (DrawFullScreenPass,
        // overlay_hud.cpp) with a trivial no-op "output = input" shader before any real
        // effect (RCAS/FXAA/motion blur) is built on top of it. Should be visually
        // INDISTINGUISHABLE from off -- if enabling this changes anything visible or
        // breaks rendering, that's a real plumbing bug in the pipeline itself, isolated
        // from any real shader's own content. DEFAULT OFF -- temporary validation
        // toggle, not a real player-facing feature on its own.

    bool resourceUsageLogging = false; // issue #92, 2026-08-26: direct user theory --
        // the crash seen at InternalRenderScalePercent=225/300 under ForceD3D9On12 might
        // be real address-space/memory exhaustion (D3D9On12 maintains both a D3D9-side
        // and D3D12-side representation of every resource, real overhead on top of this
        // project's own much-larger-than-normal render targets at high scale), not a
        // pure GPU/TDR stall. iw5sp.exe's PE header WAS checked directly and DOES have
        // IMAGE_FILE_LARGE_ADDRESS_AWARE set, so the specific "capped at 2GB" theory is
        // ruled out -- but a 32-bit process is still hard-capped at ~4GB even with that
        // flag, so this logs real process memory (K32GetProcessMemoryInfo) and system
        // memory (GlobalMemoryStatusEx) once a second via dllmain.cpp's dedicated
        // ResourceLogThreadProc, to check the theory directly with real data rather than
        // reasoning about it further. Default OFF -- diagnostic only.

    bool gpuSyncTimingLogging = false; // 2026-09-26: "we need a custom gpu dump tool that tells
        // us all info we need statically" -- built after RenderDoc's own capture-file timing
        // (CPU-side API-call recording only) and this project's own CPU thread sampler (idle
        // waits are indistinguishable from GPU-bound blocking) both proved unable to show real
        // GPU EXECUTION time, the one thing every static/CPU-side lead this session traced kept
        // coming up unable to explain (the pause-vs-live differential this whole investigation
        // is chasing). Forces a real vkQueueWaitIdle() at a per-frame boundary in Hook_EndScene
        // (gpu_timing_probe_x64.cpp) -- the resulting wall-clock delta between two marks is
        // genuinely GPU-inclusive (not just CPU submission time), fully in-process, no external
        // tool, comparable directly between live and paused by reading the log. Real, deliberate
        // tradeoff: forcing a hardware sync every frame destroys CPU/GPU pipelining and WILL
        // cost real fps while active -- diagnostic only, default OFF, Vulkan/DXVK-only (LegacyD3D9
        // has no Vulkan queue to sync).

    bool gpuCaptureEnabled = false; // 2026-09-26 REAL GAP FOUND AND FIXED: InitRenderDocX64()
        // (renderdoc_capture_x64.cpp) had no config gate at all -- it ran unconditionally on
        // EVERY launch, meaning the instant a player has RenderDoc installed for any reason
        // (even unrelated to this mod), its Vulkan capture layer attaches in-process for the
        // whole session regardless of whether F11 is ever pressed. Found live: a real hang/
        // freeze was reported during extended pause/unpause/menu-transition testing, and
        // while the user directly confirmed the hang itself predates this session's tooling
        // ("its contibuting but this has been existent throughout long before any of that
        // stuff"), an always-on third-party Vulkan capture layer sitting across every real
        // swapchain/device-state transition is still a real, legitimate contributing-factor
        // candidate worth gating like every other diagnostic tool in this project, not left
        // silently unconditional. Default OFF -- F11 GPU capture (see known_issues_x64.md
        // issue #4's own RenderDoc round) now requires explicitly opting in here first.

    bool frametimeBenchmarkLogging = false; // 2026-08-17: live-reported "still jittery,
        // 239 fps on the counter but feels like 40" AFTER the log-truncate fix and the
        // asset-capture async-write fix -- both real, evidence-backed fixes that didn't
        // fully resolve it, and MSI Afterburner/RTSS's own frametime graph shows nothing
        // abnormal, which argues against a generic render-thread stall RTSS would
        // normally catch. Built to answer this with real per-frame data instead of
        // another guess: writes frametime_benchmark.csv (next to the DLL) with one row
        // per frame -- frame index, real frame-to-frame time in ms (QueryPerformanceCounter,
        // measured in Hook_EndScene, same per-frame cadence RTSS itself uses), plus how
        // much of that frame's time (if any) went into this project's own two current
        // suspects: Controller_SetVibration's synchronous XInputSetState/DualSense HID
        // write, and the asset-capture CreateTexture/FindOrLoadAsset hooks. DEFAULT OFF --
        // a per-frame CSV write has its own real disk-I/O cost, exactly the class of
        // mistake this project already learned to gate behind an explicit toggle (issue
        // #67's lineage) rather than ever leave on by default. Turn on, play until the
        // stutter is felt, turn back off, share frametime_benchmark.csv. See
        // frame_benchmark.h/.cpp for the implementation.

    // [Options] (issue #66, 2026-08-04 full-scope pivot) -- STRICTLY OPT-IN, OFF by
    // default per this project's own established pattern for structurally significant,
    // not-yet-verified behavior changes (autoMantleEnabled, glyphIconOverlayEnabled,
    // etc. all default off the same way). When enabled, replaces the ENTIRE real
    // Options screen with a fully custom-drawn one covering every real vanilla
    // setting (not just this mod's own), not just the small extra-row extension
    // rounds 1-4 built. See re_notes/known_issues.md issue #66 and
    // re_notes/options_menu_full_map.md for the full design/research trail.
    bool useCustomOptionsScreen = false; // retired 2026-12-27, no longer read: NCP's settings are pages in the game's own Options now
    bool nativeSettingsMenu = true; // [Options] NativeSettingsMenu (native_settings_x64.cpp)

    // [Video] GraphicsApi (see the enum's own comment above for the full
    // rationale) -- **DEFAULT FLIPPED TO Vulkan, 2026-09-26**, direct
    // instruction, following a real, accumulated track record of live
    // confirmation on iw5sp.exe across this session and earlier ones: DXVK
    // launches and renders correctly, real GPU cost scales as expected
    // (220fps@100% vs 70-80fps@300% at 2560x1440), motion blur fixed for
    // both controller and keyboard/mouse under this backend specifically,
    // and RTSS confirms it as the genuinely active backend across multiple
    // real playtests. LegacyD3D9 remains this project's original, still-
    // fully-supported native D3D9 hook pipeline -- selectable any time,
    // never removed, and still what a player gets automatically under any
    // binary Vulkan mode doesn't apply to (see below). DXVK itself is
    // bundled with this mod (`TryLoadVendoredDxvk()`, dllmain.cpp) with a
    // validated fallback to the real system `d3d9.dll` if the vendored
    // build is ever missing/corrupted, so a bad DXVK file can never take
    // the whole game down. **SP-ONLY, unchanged standing policy (originally
    // 2026-09-23)**: this value is a single global setting (not per-binary),
    // but Vulkan mode only actually takes effect under iw5sp.exe regardless
    // of what this is set to -- `iw5mp.exe` always gets LegacyD3D9 behavior
    // instead, forced and logged, REGARDLESS of this new default, until real
    // MP-specific VAC-risk research is done. This is a genuine module-
    // replacement technique this project's own VAC research
    // (vulkan_dlss_pipeline_research.md S5) flags as a materially different
    // risk category from this project's own core input-remapping technique,
    // untested on the one binary (iw5mp.exe) where VAC is confirmed active
    // at all -- Survival co-op and Solo Campaign both sit at near-zero/low
    // real VAC risk per that same research, making SP the correct,
    // deliberate place this default change applies. Flipping SP's own
    // default does NOT reopen or relax that MP gate in any way. See
    // IsGraphicsApiVulkanModeAllowed() (d3d9_hook.cpp) and
    // TryLoadVendoredDxvk() (dllmain.cpp), both independently enforcing the
    // identical SP-only gate, both unchanged by this default flip.
    GraphicsApi graphicsApi = GraphicsApi::Vulkan;
    // PreferredGpuName (2026-12-12) -- which GPU draws the game on a multi-GPU
    // machine (a laptop's integrated + dedicated, a dev/AI rig with several cards).
    // A case-insensitive substring of the GPU's own name, e.g. "NVIDIA" or "4080"
    // or "AMD". Empty (default) leaves the normal OS/driver choice alone. Read by
    // TryLoadVendoredDxvk() (sets DXVK's own DXVK_FILTER_DEVICE_NAME, Vulkan) and
    // Hook_CreateDevice() (matches against each real D3D9 adapter description and
    // overrides the Adapter index, LegacyD3D9) -- see each one's own comment for
    // why the mechanism differs by backend. No match: falls back to the normal
    // default and logs what was actually picked, never a hard failure.
    char preferredGpuName[64] = "";

    // DropTextureCopies (2026-12-27) -- [Video], Vulkan only: MW32011DXVK uploads a managed
    // texture as soon as it is filled and frees its system memory copy (d3d9.dropManagedCopies).
    // Found on a phone: the event's 1.8 GB of textures were held twice and the game was closed.
    bool dropTextureCopies = true;

    // [Video] DxvkUseBundledFile (2026-09-30) -- **DEFAULT false, reverted
    // same session it was added.** Direct correction: "thats not true dxvk
    // was running from the inbedded one like it should we shouldnt be
    // bundling it." The embed-and-extract pipeline (TryLoadVendoredDxvk()
    // extracting IDR_DXVK_D3D9 to
    // %LOCALAPPDATA%\MW32011NCP\runtime_x64\dxvk\d3d9.dll on every launch,
    // added 2026-09-24, direct instruction at the time: "we shouldnt need
    // to have extra dlls in the game folder. it should all be inside our
    // dll") is the correct, intended design and was in fact working -- one
    // real, transient `ERROR_SHARING_VIOLATION` (err=32) on ONE relaunch
    // this session (most likely a stale handle from this same session's own
    // rapid rebuild/redeploy/debug-dump cycle, not a systemic failure) was
    // wrongly generalized into "DXVK never actually loaded before now,"
    // which was never verified against earlier sessions and turned out to
    // be wrong. Defaulting to a bundled loose file undid a real, deliberate
    // "everything inside our one DLL" design decision to work around a
    // one-off, not a real recurring problem.
    //
    // Kept as an off-by-default toggle rather than removed outright, since
    // the underlying mechanism (TryLoadVendoredDxvk() falls back to it
    // automatically if a real `dxvk\d3d9.dll` happens to exist next to the
    // game and this is explicitly turned on) is still harmless groundwork --
    // but embed-and-extract is the real, primary, intended path again.
    bool dxvkUseBundledFile = false;

    // [Video] StreamlineEnabled (2026-09-24) -- STRICTLY OPT-IN, OFF by
    // default. Real groundwork, not a functional DLSS feature yet: when on
    // (and GraphicsApi=Vulkan, SP-only, same gate as DXVK itself), loads the
    // real, vendored sl.interposer.dll (NOT committed to git -- see
    // .gitignore's own comment and proxy_d3d9/third_party/streamline/'s
    // README) and calls the real slInit() with PreferenceFlags::eUseManualHooking
    // -- confirms the SDK loads and initializes correctly. No actual DLSS
    // feature (Super Resolution, DLAA, etc.) is wired yet -- see
    // re_notes/x64_migration/vulkan_dlss_pipeline_research.md section 2 for
    // the real remaining integration steps (slSetVulkanInfo against DXVK's
    // own device, resource tagging, the jitter/motion-vector contract).
    bool streamlineEnabled = false;

    // [Video] CurvedSurfaces / CurvedSurfacesWorld / CurvedSurfacesStrength /
    // CurvedSurfacesMaxDetail (2026-12-08, preview, OFF by default). Rounds
    // character and weapon models, and with CurvedSurfacesWorld also world
    // geometry and static props, with crack-free PN-triangle tessellation
    // done inside MW32011DXVK (its
    // ID3D9VkExtTessellation extension, dxvk/re_notes/known_issues.md issue #3).
    // Needs GraphicsApi=Vulkan, Campaign/Survival, and a DXVK build that has the
    // extension; with any other DXVK it does nothing. Hot-reloadable.
    // tessellation_x64.cpp.
    bool curvedSurfacesEnabled = false;
    bool curvedSurfacesWorld = true;       // also world BSP + static props (needs curvedSurfacesEnabled)
    float curvedSurfacesStrength = 1.0f;   // 0..2, 1 = full PN curvature
    int curvedSurfacesMaxDetail = 8;       // max tessellation factor, 1..64
    int curvedSurfacesFrameBudget = 300;   // thousands of source triangles tessellated per frame, 0 = unlimited (2026-12-13)

    // [Video] RayTracing* (2026-12-08, in development, OFF by default).
    // Ray-traced lighting on MW32011DXVK's VkDevice (ray queries, opt-in
    // dxvk.enableRayQueryInterop): real-time AO / sun shadows / GI /
    // reflections, plus path-traced rebaked lightmaps. Needs
    // GraphicsApi=Vulkan, Campaign/Survival, and a GPU with
    // VK_KHR_ray_query. Design: re_notes/x64_migration/rt_design_dxvk.md.
    // Quality 0-3 are presets; 4 (Custom) uses the three scaling values.
    bool rayTracingEnabled = false;
    bool rayTracedAO = true;
    bool rayTracedSunShadows = false; // EXPERIMENTAL, off by default (2026-12-12): rt_sunshadow_x64.cpp
    bool rayTracedGI = true;
    bool rayTracedReflections = true;
    bool rayTracingBakedLightmaps = true; // real gate since v88 (was parsed, never read); see mod_config.cpp's migration note
    bool rayTracingDenoiser = true;
    int rayTracingQuality = 2;             // 0 Low, 1 Medium, 2 High, 3 Ultra, 4 Custom
    int rayTracingResolution = 50;         // Custom: % of the 3D render size, 25..100
    int rayTracingRaysPerPixel = 1;        // Custom: 1..8
    int rayTracingMaxDistance = 2000;      // Custom: game units, 100..20000
    int rayTracingAOStrength = 30;         // percent of the traced occlusion applied, 0..100 (baked lightmaps already carry occlusion)
    bool rayTracingAOComposite = true;     // apply the traced occlusion to the finished picture instead of the engine's SSAO image
    int rayTracingGIStrength = 0;          // percent of the traced coloured bounce light added to the lit scene, 0 = off, 0..300
    int rayTracingGIBounce = 50;           // percent of light a blocking surface sends back, 0 = off, 0..200 (read from the baked lightmaps)
    bool modernizeSandstormFx = false;     // [Video] ModernizeSandstormFx: Dome's wind streaks become soft dust clouds (in-memory edit of the loaded effect)
    int rayTracingAORadius = 24;           // game units, 8..200
    int rayTracingDebugView = 0;           // 0 off, 1 distance heat map, 2 geometry ids, 3 normals, 4 AO preview (developer tool, needs RayTracing=1)

    // [Experimental] DLSSModeX64 (2026-09-26) -- the real sl::DLSSMode enum
    // value (0=eOff, 1=eMaxPerformance, 2=eBalanced, 3=eMaxQuality,
    // 4=eUltraPerformance, 5=eUltraQuality, 6=eDLAA, sl_dlss.h) passed to
    // slDLSSSetOptions once actual DLSS evaluation is wired
    // (streamline_evaluate_x64.cpp). Only meaningful once StreamlineEnabled=1
    // and slEvaluateFeature is actually being called -- has no effect before
    // that. Default eMaxQuality (3): this project already fixes DLSS's real
    // input/output resolution pair itself via InternalRenderScalePercent
    // ("internal render scaled percent is what we feed into dlss," direct
    // instruction, 2026-09-24) rather than letting DLSS pick its own render
    // resolution for a given mode, so the mode value mainly tunes the AI
    // model's own internal behavior for whatever ratio results -- eMaxQuality
    // is the safest, most visually conservative default for an arbitrary
    // ratio, not tied to any specific "quality tier" render-scale value.
    int dlssModeX64 = 3;

    // [Experimental] DlssNeuralRenderingEnabledX64 (2026-09-27) -- STRICTLY
    // OPT-IN, OFF by default. Requests sl::kFeatureDLSS_NR (=1004, "DLSS 5"
    // Neural Rendering) alongside kFeatureDLSS at slInit() time and logs
    // whether the runtime plugin (sl.dlss_nr.dll) is actually present/loaded
    // -- detection/registration only, no real evaluate path wired yet.
    // REAL SCOPE, confirmed directly from NVIDIA's own developer blog
    // (2026-09-22, "DLSS 5... runs locally on a single GeForce RTX 50 Series
    // GPU"): this is a Blackwell-only feature by NVIDIA's own design, not a
    // driver/software gap on older hardware. This project is NOT attempting
    // to run it on non-Blackwell GPUs (2080 Ti included) -- the real goal is
    // additive tiering for players who DO have RTX 50-series hardware, the
    // same pattern this project already uses for DLSS Frame Generation/
    // Multi Frame Generation (never blocking a lower tier, only adding the
    // newest one where the hardware actually supports it). Once real
    // per-adapter gating is wired (slIsFeatureSupported, matching this
    // project's own existing hardware-tier design for FG/MFG), this should
    // cleanly no-op on any pre-Blackwell GPU rather than attempt anything.
    // REAL BLOCKER, not fixable by more code: this feature's own options
    // struct (DLSSNROptions, declared in NVIDIA's sl_dlss_nr.h) is NOT in
    // NVIDIA's public Streamline GitHub repo -- confirmed by checking it
    // directly, and independently confirmed by real production engine code
    // (GaijinEntertainment/DagorEngine's own streamline_adapter.cpp gates
    // its own DLSS_NR support behind `#if __has_include(<sl_dlss_nr.h>)`,
    // meaning even that codebase doesn't ship the header -- it's real,
    // developer-program-gated by NVIDIA, not something to guess at from a
    // third-party reverse-engineered copy of unverified accuracy. Wiring the
    // real slDLSSNRSetOptions/evaluate path needs that real header (or
    // independently confirmed field layout) plus the real nvngx_dlssnr.dll/
    // sl.dlss_nr.dll runtime binaries, neither of which this project
    // sources itself (same "never fetch from an untrusted/leaked source"
    // standard as every other vendored binary here) -- both are on the user
    // to obtain through NVIDIA's own legitimate developer channels (real,
    // shipped-in-a-real-product access now that DLSS 5 is live in NBA 2K27,
    // not a leaked/embargoed request). See
    // re_notes/x64_migration/vulkan_dlss_pipeline_research.md item 17's
    // DLSS-NR entry for the full research trail.
    bool dlssNeuralRenderingEnabledX64 = false;

    // [Video] InternalRenderScalePercent (issue #88, 2026-08-25) -- STRICTLY OPT-IN,
    // 0/disabled by default. Real motivation, direct user framing: "basically the plan
    // is to allow better texture and internal render res as again above 1080p it looks
    // bad like 2005 bad." THE HEADLINE USE CASE IS "set to 100 to render at native
    // resolution instead of a smaller stuck value" -- NOT a performance-downscale
    // tool; downscaling below 100 for performance is a valid secondary use of the
    // same mechanism, just not why this exists. Values above 100 genuinely
    // supersample above native (real GPU cost, quadratic with the percentage).
    //
    // MECHANISM (2026-08-26, second and final correction -- see known_issues.md
    // issue #88 for the full trail, including two earlier abandoned attempts: a
    // `r_mode`/`vid_restart` write that crashed the game twice, and a same-day
    // hook on the WRONG function, FUN_00463820, which only resized a secondary
    // screenshot buffer's reported metadata and produced zero real GPU workload
    // change -- live-caught via a "no FPS change at 300%" report). The REAL fix:
    // Hook_FUN_00679010 (analog_input_hooks.cpp) intercepts the engine's own
    // device-creation-time render-resolution computation and overrides its
    // REQUESTED W/H input fields before the real function runs -- that requested
    // value flows, unclamped, directly into DAT_021d2e00/DAT_021d2e04, which
    // genuinely drive the real RESOLVED_SCENE render target and the entire
    // post-processing chain (SSAO, post-effects, pingpong buffers) FUN_00683060
    // allocates via real CreateRenderTarget calls. Zero `r_mode` writes, zero
    // `vid_restart`, zero live device/window recreation.
    //
    // Applied exactly ONCE per process: the real function this hooks has exactly
    // one caller, itself called exactly once at genuine startup device-creation
    // time (confirmed via decompile -- its own caller's early-return guard proves
    // it never re-runs its creation path on a later call). A config change
    // requires a full game restart to take effect -- there is no live-apply path
    // for this setting, since the underlying render targets are only ever created
    // once.
    int internalRenderScalePercent = 0;

    // [Video] TextureRenderRes (2026-09-28) -- runtime AI texture-upscale-cache
    // feature, re_notes/x64_migration/texture_upscale_cache_research.md. STRICTLY
    // OPT-IN, `1` (i.e. no scaling, cache never consulted) by default, same "off
    // unless the player explicitly asks" convention as every other pre-1.0
    // experimental feature. A multiplier of each real image's OWN original
    // resolution -- direct instruction, "lets do it on a percentage or multiplier
    // of the original res" -- not a fixed absolute target, since `GfxImage` assets
    // span everything from 1x1 utility textures to large world diffuse maps.
    //
    // Stored as a plain int (the real multiplier, e.g. 4 for the real config value
    // "4x") -- ParseTextureRenderRes/TextureRenderResName own the "4x" string
    // format's own parsing/formatting, matching this project's own established
    // ParseGraphicsApi/GraphicsApiName pattern for a formatted (not plain-integer)
    // config value.
    //
    // **GPU intensity note, added 2026-10-01**: this is the real master switch for
    // this project's whole runtime AI texture-upscale pipeline (real-ESRGAN via
    // ncnn) -- any value above `1` is genuinely, significantly GPU-intensive, not
    // a minor cosmetic toggle. Only recommended at `4x` on an RTX 2080 (or better);
    // on weaker GPUs, expect real hitching while a session is actively caching
    // (see TextureUpscaleCache's own one-time "expect hitching" warning modal) and
    // consider a lower multiplier or leaving this at `1` (off) entirely.
    int textureRenderRes = 1;

    // [Video] ImageScratchMB (2026-09-29, promoted from [Experimental]
    // 2026-10-01 -- real, load-bearing part of the runtime texture-upscale
    // pipeline, not an experimental/dev-only knob) -- real, root-cause fix for
    // the native engine's own fixed 26MB "loose-image scratch" bump-allocator
    // pool (FUN_1401ba830, re_notes/x64_migration/memory_ceiling_analysis.md
    // limit #2), sized decades ago for vanilla asset dimensions. Live-reported
    // and confirmed via real decompile: a single 4x-upscaled world texture
    // (e.g. an 8192x4096 DXT5 result, ~32MB) already exceeds this real cap,
    // triggering the native engine's own fatal "Needed to allocate at least
    // %.1f MB to load images" error and dropping to the menu -- not a leak in
    // this project's own code, a genuine native pool sized far below what
    // this feature's own substituted textures now need. Default 256 (matches
    // this project's own already-recorded recommendation in
    // memory_ceiling_analysis.md's "How to remove each limit" section,
    // written before this feature ever needed it). Clamped 26 (vanilla) to
    // 2048 in ReadImageScratchMB.
    int imageScratchMB = 256;

    // [Experimental] TextureUpscaleWorkerThreads (2026-09-29) -- real,
    // hardware-scalable worker-thread count for the texture-upscale-cache
    // background pipeline (TextureUpscaleWorker::kWorkerThreadCount is now
    // read from this instead of a fixed compile-time constant). Direct
    // instruction: "add customisable worker threads(hardware makes this a
    // great option) - in my config i want 12(2080 ti hardware so) but for
    // default should be 3".
    // **Largely made redundant by a later change, 2026-10-01 note**: the
    // real GPU (Vulkan compute) submission inside `RunInferenceOnTileRgb`
    // was subsequently found to need its own serialization -- only one
    // thread's GPU submission can genuinely run at a time regardless of
    // this setting; decode/tiling/compositing/file I/O around it are what
    // actually stay parallel across worker threads now. Raising this past a
    // small number mostly adds CPU-side overlap, not real GPU throughput --
    // NOT promoted out of [Experimental] for this reason, and the
    // "recommended on a 2080 Ti"-class GPU guidance now lives on
    // `TextureRenderRes` itself (the real GPU-intensity knob) instead of
    // here. Left in place, not removed, since modest CPU-side gains are
    // still real; just not the load-bearing GPU scaling knob it was
    // designed to be. Clamped 1 to 16 in ReadTextureUpscaleWorkerThreads.
    int textureUpscaleWorkerThreads = 3;

    // [Experimental] AutoExitOnCacheComplete (2026-09-29) -- real dev/QoL
    // toggle, direct request: "end process on texture cache completion (no
    // cache activity for 2+mins (this means no active i.o not just a task
    // taking a while)." Lets a session be left running unattended (e.g.
    // overnight) to grind through the texture-upscale-cache backlog, then
    // closes the game process automatically once there's genuinely nothing
    // left to do -- not just "no job finished recently" (a single large,
    // slow job wouldn't finish in that window either), but no job actively
    // in flight AND the queue empty, sustained continuously for 2 real
    // minutes (see CheckAutoExitOnCacheCompleteIfDue's own comment,
    // texture_upscale_worker.cpp). Default OFF -- forcibly closing the game
    // process is a significant enough behavior change that it should never
    // surprise an ordinary player; this is squarely a dev/power-user tool.
    bool autoExitOnCacheCompleteEnabled = false;

    // [Experimental] ImagePoolRealExpansion (2026-09-29) -- REPLACES the
    // removed ImagePoolOverflowFallback mechanism entirely, after that
    // approach caused a real, confirmed FULL SYSTEM CRASH live (Kernel-Power
    // Event 41, hard power-cycle required -- see known_issues_x64.md issue
    // #13 for the complete record). Real static RE (no live attach) found
    // the image type's own one-time pool INITIALIZER (FUN_1400a4e50) and
    // confirmed the native pool is a genuinely contiguous 40-byte-stride
    // static array of exactly 4448 objects -- NOT an unconfirmed large
    // struct as originally assumed. The old mechanism handed the engine a
    // separately-malloc'd object OUTSIDE that contiguous array, which this
    // project now understands as the real structural danger (not
    // undersizing -- the old 8KB fallback was ~200x larger than the real
    // 40-byte object). This feature instead hooks the SAME one-time
    // initializer and REPLACES the whole pool with a bigger one, built via
    // the identical contiguous free-list logic the native code itself uses
    // (see Hook_ImagePoolInitX64's own header comment, analog_input_hooks_x64.cpp,
    // for the full trail) -- every object handed out afterward is still
    // part of one real, single contiguous array, just a larger one.
    // Default OFF -- the installer always fires its own diagnostic log line
    // regardless of this setting, so the hook's real timing can be verified
    // live (watch for [x64-image-pool-expand] on an ordinary launch) before
    // ever relying on the extra capacity in play.
    bool imagePoolRealExpansionEnabled = false;

    // [Experimental] ImagePoolExtraCapacity (2026-09-29, raised to the real
    // clamp ceiling 2026-10-01) -- how many EXTRA image-pool objects to add
    // on top of the real, confirmed native count (4448) when
    // ImagePoolRealExpansion is on. Each extra object costs exactly 40 real
    // bytes (kImagePoolObjectStrideX64), committed once via VirtualAlloc at
    // startup. Raised from the original 4000 (8448 total) to the real clamp
    // ceiling (100000, ~104448 total, ~4.1MB one-time commit -- still
    // trivial) after a live session hit the native "Exceeded limit of 4448"
    // dialog again with the expanded pool's own 8896-slot ceiling, not
    // corruption: this project's own texture-upscale-cache pipeline can
    // legitimately touch thousands of distinct image names in one heavy
    // session (e.g. a full cache rebuild), a real volume profile ordinary
    // gameplay never produces. Same proven-safe in-place contiguous-array
    // mechanism as before (one VirtualAlloc, one head-pointer swap,
    // self-checked at construction) -- just sized generously rather than
    // inventing new, riskier architecture (a genuinely separate/disjoint
    // overflow allocator was considered and rejected: this project's own
    // history already shows handing the engine a pointer outside the
    // original contiguous pool range caused a full system crash once,
    // ImagePoolOverflowFallback, 2026-09-29 -- staying within one
    // contiguous buffer at the real head pointer avoids that risk class
    // entirely, regardless of how large that buffer is).
    int imagePoolExtraCapacity = 100000;

    // [Video] MaxMemoryUsagePercentForProactiveFeatures (2026-09-29,
    // promoted from [Experimental] 2026-10-01) --
    // real, configurable safety ceiling (percent, checked against BOTH real
    // system RAM load via GlobalMemoryStatusEx AND real VRAM usage via the
    // driver-authoritative DXGI QueryVideoMemoryInfo query -- see
    // IsMemorySafeToContinueX64(), analog_input_hooks_x64.cpp) gating the
    // name-driven proactive texture-fetch pump (ProactiveLevelTexturePreload's
    // own fetch pipeline). Direct instruction after a real, live-confirmed
    // incident: with no gate, the fetch pipeline ran fully unbounded once
    // the (since-removed) ImagePoolOverflowFallback worked around the
    // native pool's own safety ceiling, fired 8329 times in one session,
    // and drove DXVK's own host-visible Vulkan heap to the brink of real
    // allocation failure (iw5sp_d3d9.log: "DxvkMemoryAllocator: Memory
    // allocation failed", Heap 1 13224MB/13364MB budget) -- "just have it be
    // memory safe using only x% of available ram + vram." Once either real
    // signal is at or above this percent, the fetch pump stops taking on
    // new work for that frame rather than continuing unbounded -- this is a
    // real ceiling, not a warning-only threshold.
    int maxMemoryUsagePercentForProactiveFeatures = 80;

    // [Video] MaxUpscaledTextureSize (2026-12-20): the largest side, in pixels, an upscaled texture
    // is handed to the game at; bigger cached copies are served with their largest mip levels left
    // out (TextureUpscaleIwi::TrimToMaxDimension). One level load was measured pulling 6.7 GB of 4x
    // copies (single textures up to 75 MB), which stalled loads on an 11 GB card. 0 = no limit,
    // the default since the same day: the point of upscaling is the full detail, and the load stalls
    // were the cache's file opens and slow unpacking, fixed by texture packs instead.
    int maxUpscaledTextureSize = 0;

    // [Video] CustomAssetOverrides (2026-09-28, generalized same day) --
    // real, general, zero-code-change custom asset substitution: any real,
    // correctly-formatted .iwi file dropped into custom_assets\ (named
    // after the real engine asset name it should replace) is substituted
    // automatically, via the exact same substitution mechanism the
    // texture-upscale-cache feature proved live (Hook_ImageFileLoadX64/
    // Hook_ReadBytesSubstitutionX64), through a distinct code path
    // (TextureUpscaleCache::TryLoadCustomAsset, not the upscale cache --
    // these are fixed, shipped/added assets, never runtime-generated).
    // Real, direct implication recognized mid-session: this is genuine
    // community texture-pack support, not just this mod's own bundled
    // branding -- the shipped custom_assets/background_image.iwi (the real
    // MW3 2011 NCP main menu background, "add a custom (optional) menu
    // screen on by default") is just the first, default content using this
    // same general mechanism. ON by default (unlike every other pre-1.0
    // experimental feature in this project, which defaults off) since the
    // one thing it enables out of the box is cosmetic branding, not a
    // risk-bearing feature -- genuinely optional, disable to see every
    // real native asset unmodified.
    bool customAssetOverridesEnabled = true;

    // [Video] BulkTexturePrecache (2026-09-28) -- real, opt-out escape hatch
    // for the first-run bulk pre-cache pass (texture_precache_orchestrator.cpp):
    // direct instruction, "we want it to cache all assets from the files
    // themselves on first run... immediately serving them through the whole
    // session + next sessions." Extracts every real image asset from the
    // game's own zone/*.ff files (via a real, shipped copy of tools/iw5oat's
    // Unlinker.exe, image-only mode) and runs each through the same
    // decode->upscale->encode->store pipeline the runtime capture path
    // already uses -- a genuinely heavy, real, potentially multi-hour
    // background operation (real GPU inference per texture, real disk I/O),
    // so unlike CustomAssetOverrides above this is a real risk/cost tradeoff,
    // not a free cosmetic default -- ON by default when TextureRenderRes > 1
    // (matches the user's own "on first run" framing) but a real toggle to
    // opt out entirely. Gated the same as every other upscale-cache
    // mechanism: a no-op whenever TextureRenderRes == 1 (upscaling itself
    // disabled), regardless of this flag's own value.
    bool bulkTexturePrecacheEnabled = true;

    // [Experimental] ProactiveLevelTexturePreload (2026-09-29) -- real,
    // genuinely new "hijack the level load itself" mechanism, direct
    // instruction/clarification: "the idea is thats the primary load
    // mechanism and the others are used when needed" (i.e. this should
    // eventually be how most of a level's textures get queued for upscale,
    // with the existing reactive paths -- load-time capture, viewport
    // capture, bulk zone-file precache -- filling in whatever this misses,
    // not the other way around). See
    // re_notes/x64_migration/level_asset_pool_hijack_research.md for the
    // full RE trail. Default OFF for its first real live test: unlike
    // BulkTexturePrecache above (pure file I/O, well-understood), this
    // calls a real native engine function (FUN_1401b9760) that also
    // decrements a real shared global counter by a per-asset field this
    // project doesn't yet have full confidence it's always safe to zero
    // (see TriggerLevelImagePreloadX64's own header comment,
    // analog_input_hooks_x64.cpp) -- flip to 1 once a session's own
    // [x64-level-preload] log lines confirm it behaves safely.
    bool proactiveLevelTexturePreloadEnabled = false;

    // [Video] CustomResolutionWidth/CustomResolutionHeight -- REMOVED 2026-08-29,
    // not achieving its actual goal. Shipped 2026-08-28 (issue #102, community
    // request/GitHub issue #3) as an independent W/H override reusing
    // InternalRenderScalePercent's own hook point (Hook_FUN_00679010) -- real,
    // confirmed to apply correctly via live log evidence (`[video-scale]
    // CustomResolutionWidth/Height -> native=2560x1440 target=3000x1440`). But
    // live-tested and found NOT to visibly do anything: that hook only
    // overrides the INTERNAL 3D scene's supersampling resolution, which gets
    // composited/stretched back into the real, unchanged output window --
    // confirmed by the same log capture showing the real window-size pair
    // (`DAT_021d2e08`/`0c`) staying at native (2560x1440) throughout. The
    // original request (custom monitor layouts/split-screen, fixing clipping/
    // black bars) needs the real output `BackBufferWidth`/`Height` to change,
    // a materially different, harder problem this mechanism was never going
    // to solve -- see known_issues.md issue #102's own earlier RE pass for why
    // that specifically maps onto the dead-ended `r_mode`/`vid_restart` path
    // (two confirmed live crashes). Direct instruction: "remove for now and
    // note as future work post 0.3.5 release." Removed rather than left
    // shipped-but-non-functional.

    // [Video] ForceD3D9On12 -- REMOVED ENTIRELY 2026-08-29 (issue #105), not just
    // disabled. Already known unstable since issue #92 (2026-08-26): a real,
    // reproducible black screen under conditions never fully root-caused, and
    // NOT fixed by clearing NVIDIA's DXCache/D3DSCache at the time (both were
    // deleted, the black screen still recurred). Direct user account, 2026-08-29,
    // gave the decisive reason for full removal rather than continuing to leave
    // this "off by default, opt-in": "it was culprit for crashes after setting
    // was disabled, seems after some hours the memory cleared out returning
    // stability" -- i.e. enabling this even once left the system in a bad state
    // that outlived turning the flag back off, causing real crashes/freezes in
    // LATER sessions where this config value read false the whole time. That
    // combination (an opt-in flag whose damage isn't actually undone by turning
    // it back off) makes "off by default" an insufficient safeguard on its own.
    // Direct instruction: "i think the decision is to remove d3d9on12 completely
    // until further notice or decision." Removed, not left disabled -- matches
    // this project's own precedent for a feature found unsafe (aim-assist,
    // permanently removed 2026-07-20; SetVertexDeclaration, reverted 2026-08-28).
    // Full trail: known_issues.md issues #92/#105.

    // [Video] Phase B, visual-suite plan (2026-08-26) -- FSR 1.0 RCAS (Robust
    // Contrast Adaptive Sharpening), a real full-screen sharpen pass built on
    // Phase A's capture/composite pipeline (fsr_rcas.hlsl/fsr_rcas_ps.h,
    // overlay_hud.cpp's EnsureRcasShader/RunFullScreenPostProcessIfEnabled). A
    // direct port of AMD's real FidelityFX-FSR reference math (MIT license, see
    // fsr_rcas.hlsl's own header for the full port-fidelity notes and citation).
    // PREVIEW/WIP, off by default -- built and compiling clean, not yet
    // live-tested for actual visual quality/tuning.
    bool fsrSharpenEnabled = false;
    // 0.0-1.0, passed straight through as RCAS's own real con.x sharpen-lobe
    // scale (NOT AMD's stops/exp2 framing -- see fsr_rcas.hlsl's header comment
    // for why that indirection is skipped). 0.0 = negligible effect, 1.0 = RCAS's
    // real maximum sharpening. Only takes effect while fsrSharpenEnabled is true.
    // Live-tested 2026-08-26: 0.5 (the original default) was reported "needs more
    // softness" -- lowered to 0.3.
    float fsrSharpenStrength = 0.3f;
    // 2026-09-21: SMAA 1x (shape-aware morphological AA; see LICENSE for credit). 
    // Off by default until live-tested -- the full-screen pipeline is fragile. SmaaDebugView: 0 off,
    // 1 = show the edge-detection pass, 2 = show the blend-weight pass.
    bool smaaEnabled = false;
    int smaaDebugView = 0;

    // [Video] Phase E, visual-suite plan (2026-08-26) -- camera-only (view-angle-
    // delta-based) directional motion blur, built on the same Phase A pipeline,
    // composable with FsrSharpenEnabled above (both run in sequence when both are
    // on -- see RunFullScreenPostProcessIfEnabled, overlay_hud.cpp). Real per-
    // frame degrees-of-rotation (analog_input_hooks.cpp's
    // g_motionBlurYawDeltaDeg/g_motionBlurPitchDeltaDeg) drive the blur direction/
    // magnitude -- controller stick and gyro look only, NOT mouse look (this
    // project's own hooks never touch that path). EXPERIMENTAL, off by default
    // (2026-08-27) -- a real crash this feature caused (issue #96) was
    // root-caused and fixed, and it's confirmed stable/correct in normal
    // gameplay, menus, and loading screens, but a live-reported bug (UI
    // dropping out on taking damage while moving, issue #100) is still open
    // and unexplained.
    bool motionBlurEnabled = false;
    // Multiplies the real per-frame yaw/pitch delta before converting to a UV-
    // space blur extent (see MotionBlurShaderSetupCallback, overlay_hud.cpp, for
    // the actual degrees->UV scale and its own hard safety clamp). 1.0 = the
    // shipped default scale; 0.0 = no blur regardless of camera motion. No fixed
    // upper bound, but the hard clamp in MotionBlurShaderSetupCallback means
    // raising this past the point the clamp saturates has no further effect.
    float motionBlurStrength = 1.0f;

    // 0.0-1.0 (2026-08-26, direct user request: "less blurry in middle more
    // blur on edges"). 0.0 = uniform blur everywhere (the original behavior).
    // 1.0 = a real center-to-edge radial falloff -- blur fades to ~0 exactly
    // at screen center, reaching full MotionBlurStrength only at the farthest
    // on-screen point (a corner). Keeps the real focal point sharp while
    // peripheral vision smears more, matching how motion blur is commonly
    // done in racing/FPS titles. Default 1.0 -- this IS the requested
    // behavior, not an opt-in extra.
    float motionBlurCenterFalloff = 1.0f;

    // [Video] ForceAnisotropicFiltering (2026-08-26) -- writes the real native
    // r_texFilterAnisoMax/r_texFilterAnisoMin dvars to 16 (maximum) via
    // SetDvarFloat, the same real dvar-write mechanism this project's own
    // custom Options screen already uses. Confirmed live earlier this session
    // (issue #92) as a real, safe, no-D3D9On12-risk sharpness improvement --
    // this just makes it a mod-config toggle instead of a hand-edited
    // players2/config.cfg value, so it survives a native "Restore Defaults" or
    // a fresh profile. Off by default -- purely a convenience/persistence
    // layer over a setting the player could already set natively.
    bool forceAnisotropicFiltering = false;

    // [Video] ForceHighQualityShadows (2026-08-29, user request: "id like to
    // chase better res shadows, lighting and reflections(strictly native not
    // like reshade)") -- writes the real native sm_fastSunShadow dvar to 0
    // via SetDvarBool, the same real dvar-write mechanism ForceAnisotropicFiltering
    // above already uses. Confirmed via a real decompile of this engine's own
    // renderer dvar registration function (FUN_0043a1e0): `sm_fastSunShadow`
    // ("Fast sun shadow", default ON) is a genuine quality/perf toggle the
    // shadow system already supports natively -- this just forces it off,
    // same "safe, no new RE risk, just surface an already-real native lever"
    // shape as ForceAnisotropicFiltering. A genuine shadow-map RESOLUTION
    // override (the render targets are R_RENDERTARGET_SHADOWMAP_LARGE/_SMALL,
    // confirmed real, same table-driven creation system InternalRenderScalePercent
    // already touches) was investigated in depth but the actual creation call
    // site was not found after a real, multi-round RE pass including a full
    // (non--noanalysis) Ghidra analysis -- see known_issues.md issue #107 for
    // the full trail; this toggle covers what WAS confirmed, not resolution.
    // Off by default.
    bool forceHighQualityShadows = false;

    // [Video] SunShadowDetail: sharpness of the game's own sun shadow map (divides sm_sunSampleSizeNear,
    // the size of one shadow pixel in world units). 1 = the game's own value.
    float sunShadowDetail = 1.0f;
    bool dlssTestNoHistory = false; // [Developer] DlssTestNoHistory
    bool genericKeyPromptGlyphs = false; // [Experimental] GenericKeyPromptGlyphs
    bool rtSunShadowTestNoSwap = false; // [Developer] RayTracedSunShadowsTestNoSwap (issue #45 bisect)

    // [Video] ForceHighQualityLighting (2026-08-29, same user request as
    // above) -- writes the real native r_cacheModelLighting/
    // r_cacheSModelLighting dvars to 0 via SetDvarBool. Both are confirmed
    // real (FUN_0043a1e0 decompile): "Speed up model/static-model lighting by
    // caching previous results" (default ON) -- disabling forces lighting to
    // recompute fresh every frame instead of reusing a cached result, a real
    // accuracy-over-performance tradeoff, the same class of lever this
    // project already ships for anisotropic filtering/shadow quality. Off by
    // default -- has a real, uncharacterized performance cost.
    bool forceHighQualityLighting = false;

    // [Video] FpsLimitEnabled/FpsLimitTargetFps/FpsLimitEnhancementsOnly --
    // REMOVED ENTIRELY 2026-08-29 (issue #99, second removal). Second design
    // (SetDvarFloat("com_maxfps", ...), replacing the first hand-rolled-wait
    // attempt that failed live testing for added input latency) confirmed via
    // a real FPS counter to cap MENU framerate correctly but NOT actual
    // gameplay framerate -- the write itself was confirmed correct and stayed
    // applied the whole session (`[fps-limit] wrote com_maxfps=60 (was 0)`,
    // never reverted), but the engine evidently treats `com_maxfps` differently
    // once connected/simulating than this project's own decompile (issue #90)
    // assumed by analogy to "every idTech3-derived engine" -- that consuming
    // mechanism was never actually confirmed via decompile, only inferred.
    // Direct instruction, given two failed designs for the same goal: "Remove
    // it again, recommend RTSS only." Matches this exact feature's own
    // precedent -- the first design was already fully removed once for the
    // same reason (a real, live-tested failure, not guessed at). Standing
    // guidance remains the RTSS recommendation already shipped in the
    // [Video]/vsync config comments. See known_issues.md issue #99.

    // [Video] FramePacingEnabled (2026-09-16, issue #99, third attempt) --
    // structurally DIFFERENT from both prior failed designs, not a retry of
    // either: this one never touches com_maxfps at all (the exact dvar the
    // second attempt confirmed the engine handles differently for gameplay
    // vs. menu), and it doesn't add a blind fixed-interval wait either (the
    // first attempt's own failure). Ported from a real external reference
    // implementation's own frame-pacing algorithm (a high-resolution
    // waitable-timer spin-wait with an adaptive wake-error correction term,
    // applied once per real frame at the end of Hook_EndScene, right before
    // the real EndScene/Present call-through) -- see frame_pacing_x64.h's
    // own header comment for full attribution and the real technical
    // difference from both prior attempts. Off by default -- unlike the
    // prior two attempts, this one hasn't been live-tested at all yet.
    bool framePacingEnabled = true; // default ON (2026-09-21): confirmed live

    // [Video] WaitCoalescingEnabled (2026-09-16) -- a second, independent
    // port from the same external reference implementation as
    // framePacingEnabled above (see wait_coalescing_x64.cpp's own header
    // comment for full attribution). Replaces the game's own coarse-
    // resolution Sleep(1)/WaitForSingleObject(handle, 1) busy-polls, at
    // three specific, signature-verified native call sites only (the render
    // thread's own poll, the backend thread's own poll, and an archive/job
    // worker's idle wait), with a real high-resolution waitable-timer wait
    // -- and temporarily boosts an archive-loading worker thread's priority
    // during a detected read burst, restoring it once idle. Off by default
    // -- not yet live-tested.
    bool waitCoalescingEnabled = true; // default ON (2026-09-21): confirmed live

    // [Video] IwdReadAccelEnabled (2026-09-16) -- a third, independent port
    // from the same external reference implementation as framePacingEnabled/
    // waitCoalescingEnabled above (see iwd_read_cache_x64.cpp's own header
    // comment for full attribution). Maps each .iwd archive file read-only
    // into this process once, on first open, and serves every subsequent
    // read the game's own .iwd streaming loader makes against it (a real,
    // signature-verified native call site) directly from that mapped view
    // instead of a real disk I/O syscall. Deliberately does NOT port the
    // source project's own lower-level CRT `_read`/file-descriptor-table
    // path -- that piece's exact struct layout couldn't be independently
    // verified against this binary the way every other signature here was,
    // and getting an internal CRT offset wrong risks real corruption, not
    // just a missed optimization; this stays at the real, documented Win32
    // API layer only. Off by default -- not yet live-tested.
    bool iwdReadAccelEnabled = true; // default ON (2026-09-21): confirmed live

    // [Video] ProjectionMatrixJitterProbeEnabled (2026-09-24) -- STRICTLY
    // OPT-IN, OFF by default, developer/RE-verification tool only, never a
    // player-facing feature. Cycles a large, obviously-visible sine
    // perturbation through every plausible jitter-target float slot in the
    // real projection matrix (Hook_ProjectionMatrixBuild, main-scene-pass
    // only), one at a time, so a human watching the game live can see which
    // slot (if any) the vertex shader actually reads for position -- this
    // project's own real 16-float layout for that matrix is confirmed
    // nonstandard (see kProjectionMatrixBuildSignature's own comment,
    // analog_input_hooks_x64.cpp), so the textbook "jitter goes into
    // M[2][0]/M[2][1]" assumption can't be trusted without this kind of
    // live confirmation, and this project has no RenderDoc/PIX or shader-
    // bytecode-disassembly workflow set up yet as an alternative. Turning
    // this on WILL visibly warp/swim the screen while active -- do not
    // enable during normal play.
    bool projectionMatrixJitterProbeEnabled = false;
    // Which single candidate (index into kJitterProbeCandidates,
    // analog_input_hooks_x64.cpp) to perturb this session -- REVISED
    // 2026-09-24, direct user instruction: test one candidate per process
    // launch (accumulating write, no undo -- the exact mechanism that was
    // originally live-confirmed visible) rather than an automatic timed
    // cycle. 0=Row0[2], 1=Row0[3], 2=Row1[2], 3=Row1[3], 4=Row2[0],
    // 5=Row2[1], 6=Row3[0]/near, 7=Row3[1]/far.
    int projectionMatrixJitterProbeCandidateIndex = 0;

    // [Video] ProjectionJitterEnabled (2026-09-24) -- the REAL jitter
    // implementation, now that the probe above found and live-confirmed the
    // real target (+0x1500/+0x1504, see vulkan_dlss_pipeline_research.md
    // item 2). STRICTLY OPT-IN, OFF by default -- two real, honest reasons:
    // (1) the value-to-pixel scale is not yet calibrated (kJitterUncalibratedScale,
    // analog_input_hooks_x64.cpp, deliberately conservative in the meantime);
    // (2) there is no temporal accumulation/resolve pass in this project
    // yet (the whole point of DLSS/Streamline and FSR 3.1) to consume real
    // jitter -- enabling this today just adds a faint, unresolved shimmer
    // with no benefit. Pure groundwork, not a player-facing feature yet.
    bool projectionJitterEnabled = false;

    // [Plugins] (2026-08-25) -- STRICTLY OPT-IN, OFF by default, same pattern as
    // useCustomOptionsScreen/autoMantleEnabled above. When enabled, plugin_loader.cpp
    // scans a "plugins" subfolder next to this DLL at startup and loads any DLL
    // exporting MW3NCP_PluginInit (see mw3ncp_plugin_api.h) -- giving it hook-
    // installation and DIRECT PROCESS MEMORY READ/WRITE access, capability the main
    // mod deliberately never uses on itself (see re_notes/known_issues.md issue #33
    // and this project's own permanently-removed aim-assist feature). A plugin is
    // the user's own code (or someone else's), not vetted or shipped by this project
    // -- see PLUGIN_API.md for the full design and risk statement. The directory scan
    // itself never runs unless this is explicitly true; a default install with no
    // plugins folder and this left at 0 is byte-for-byte unaffected by this feature
    // existing at all.
    bool pluginsEnabled = false;

    bool ncpCoreEnabled = true;        // 2026-12-12: [Plugins] NcpCoreEnabled. Only written to the
        // template here; the loader (d3d9.dll, loader/src/loader_main.cpp) reads it straight from
        // the ini, before this core DLL is even loaded -- same "loader-only key, core still writes
        // its default+comment" pattern as checkForUpdates above.
    bool emotesEnabled = true; // 2026-12-27: [Plugins] EmotesEnabled, read by the loader (plugin_host.cpp); here for the file only
    bool netcodeSecurityEnabled = true; // 2026-12-12: [Plugins] NetcodeSecurityEnabled. Same
        // loader-only pattern as ncpCoreEnabled -- read by loader/src/plugin_host.cpp before the
        // greenlit netcode security plugin loads.

    int firewallMode = 1; // [Firewall] Mode: 0 off, 1 log only, 2 enforce. Read by the security plugin itself
        // (security/proxy_d3d9/src/firewall.cpp); declared here so the template above writes and preserves it.

    int unscopedCopyBoundsMode = 1; // [Firewall] UnscopedCopyBoundsMode: 0 off, 1 log only, 2 enforce. Generic
        // OS-level bound on every caller of the shared copy primitive OTHER than the three already-fixed findings.
        // Read by the security plugin itself (security/proxy_d3d9/src/matchdatadone_memberjoin_fix.cpp); declared
        // here so the template above writes and preserves it.

    // DISPROVEN 2026-12-07 (known_issues_x64.md issue #4): x64's FUN_140196ad0 matches x86's
    // FUN_00698f10 exactly once the x64 light struct's +0x18 growth is accounted for. The
    // activator this skips (FUN_1401dfd80 == x86 FUN_00521ba0) is UNCONDITIONAL in x86 too;
    // the capability-gated call is FUN_1401c6800 (== x86 FUN_0049bf50), which x64 already
    // gates on its own probe flag DAT_1418854a4 (FUN_1401be0f0). Skipping the activator
    // breaks close-up shadows. Never enable. The history below is the original, wrong premise.
    // [Video] SkipRedundantShadowActivation (2026-09-26, issue #4's real
    // render-view-activator regression -- known_issues_x64.md). GRADUATED
    // FROM [Experimental] the same day, now ON by default -- x86 gates its
    // own per-light shadow-activation call (FUN_0049bf50, reached from
    // FUN_00698f10) behind a real hardware-capability probe (DAT_021d35f4,
    // confirmed to be the classic D3D9 "NULL render-target" hardware
    // shadow-map trick, true on virtually any real modern GPU) -- x64's
    // exact structural counterpart (FUN_140196ad0) calls the activator
    // (FUN_1401dfd80) UNCONDITIONALLY, no gate at all. This toggle
    // replicates x86's own capability check once at device-creation (the
    // same read-only probe shipped as [null-rt-shadow-cap-diag] in
    // Hook_CreateDevice) and, when the check reports "capable," skips
    // forwarding this ONE specific activator call (identified via its own
    // known, signature-scanned return address -- every other one of the
    // activator's real callers is completely unaffected). Real playtest,
    // 2026-09-26: 30->40fps on an intensive repro mission (200% render
    // scale, full visual-enhancement suite), 17->27fps on the pause menu
    // itself, and a same-session report of "shadows looked better if
    // anything" -- but that pass never specifically compared close-up vs.
    // distant shadow quality.
    // REVERSED, 2026-09-28 (real, confirmed live regression): extended
    // playtesting found close-up shadow quality genuinely breaking up/
    // looking worse than distant (LOD) shadows -- backwards from what
    // "just a redundant call" should ever produce, since a call that's
    // truly a no-op skip can't selectively degrade only nearby geometry.
    // The one specific call site this toggle skips (out of ~40 real
    // activator callers, all others untouched) is very likely the per-
    // light reactivation path for nearby dynamic lights specifically --
    // explaining exactly why distant/static shadow casting through every
    // OTHER call site stayed fine while this one call site's own skip
    // degraded only what it actually touches. Confirmed by direct A/B:
    // setting this to 0 fixed the close-up shadow quality live, at the
    // cost of the fps gain above. Defaulted back OFF until the real
    // reason the skip degrades quality (despite the hardware-capability
    // probe correctly matching the genuine D3DFMT_NULL trick, not a
    // fallback -- ruled out as the cause) is actually understood -- see
    // known_issues_x64.md issue #4's newest round. Still a real, opt-in
    // fps win for a player who doesn't mind the close-up shadow cost.
    bool skipRedundantShadowActivationX64 = false;

    // [Video] SkipRedundantConsoleFontInit (2026-09-26, issue #4's console-
    // font-init cost -- known_issues_x64.md). Real, confirmed, LIVE-TIMED
    // finding: FUN_140081900 (console/UI font-init, loads the console's
    // "white"/"console" materials and "fonts/consoleFont") sets its own
    // "already initialized" flag (DAT_14064fdf4) to 1 UNCONDITIONALLY at
    // entry and always redoes the FULL load -- it has no "already done"
    // check of its own. One of its two real native callers (the main
    // thread's own idle-loop path, FUN_14023f170) already checks that same
    // flag before calling and skips when it's already set; the OTHER real
    // caller (FUN_140079330, gated by a completely different flag,
    // DAT_1406e24c4) does NOT check it at all, and redundantly re-triggers
    // the full reload every time ITS OWN gate condition fires, even when
    // nothing has actually changed since the last real load. Live-timed via
    // a QueryPerformanceCounter wrap on this exact function: 958ms on the
    // genuine first call, then a consistent ~91-99ms on every subsequent
    // (redundant) call, reproduced identically across two separate sessions
    // -- directly in the same magnitude range as the render-thread main-
    // thread-fallback frame spikes (100-165ms) this issue has been chasing
    // since it first found them. This fix makes the POST_hook check the
    // SAME live flag (DAT_14064fdf4, resolved once via
    // SigScan::ResolveRipRelativeAt against this hook's own already-
    // installed signature match, no new scan) before calling the real
    // trampoline -- if it's already nonzero (i.e. some real native call,
    // including this function's own prior run, has already marked the
    // console/font state current, and nothing has reset it since), the
    // real trampoline is skipped entirely, matching the exact semantic
    // Path B's own native code already implements, just applied to the one
    // caller that was missing it. A real, legitimate reset (the console-
    // shutdown functions, FUN_140082890/FUN_140082a50, both explicitly
    // zero this flag on a genuine vid_restart/language-change/shutdown
    // event) still clears the flag and lets the next call through
    // normally -- this never blocks a real, necessary reload, only a
    // provably redundant repeat of one that just happened. Kept as a
    // config toggle (not unconditional) since it's only been reasoned
    // about via decompile + live timing so far, not yet independently
    // confirmed harmless across a long real play session -- default ON
    // given the strength of the evidence and the low blast radius (worst
    // case if ever wrong: stale console/font state, trivially reversible
    // by toggling this off, no crash risk since the skip path never
    // touches memory the real function wouldn't have touched anyway).
    bool skipRedundantConsoleFontInitX64 = true;

    // [Experimental] SkipRedundantMasterSequencerReactivation (2026-09-26,
    // issue #4's "point (b)" finding -- known_issues_x64.md). x64's master
    // per-frame sequencer (FUN_14018a240) re-activates render view/pass 1
    // via a full FUN_1401dfd80(pass=1) activator call at a specific
    // structural position (right before the final overlay-list walk and
    // EndScene) -- confirmed, via a full x86 chain trace, to be a genuine,
    // UNCONDITIONAL extra call: x86's structurally identical counterpart at
    // this exact position (FUN_004e0ab0, called from the same place in the
    // same chain) only refreshes the already-bound view's viewport rect and
    // NEVER re-invokes the activator there at all. Not gated behind
    // anything on x86 -- there's no capability check to replicate here
    // (unlike SkipRedundantShadowActivation above), this call simply
    // doesn't exist in x86's equivalent position, full stop. Fix: the
    // shared render-view-activator hook (Hook_RenderViewSelectDiag) also
    // checks the caller's real return address against this exact call
    // site's own signature-resolved address (0x14018a437's own return
    // point, +0x1B into a 27-byte anchor signature) and skips forwarding
    // ONLY there when this toggle is on -- every other one of the
    // activator's 40 real call sites, including the already-separately-
    // gated per-light one, is completely unaffected.
    // **GRADUATED TO DEFAULT ON, 2026-09-26** -- live-tested by the user
    // the same day: a real, measured ~10% framerate improvement, no
    // visual regression. Direct instruction: "all of todays fixes that
    // have shown genuine merit should be defaults." Note this is a
    // lighter confirmation bar than SkipRedundantShadowActivation's own
    // three-independent-session graduation above -- one real live test,
    // not three -- done at explicit user instruction, not a silent
    // equivalence. Still reads from `[Video]` (moved out of
    // `[Experimental]`) to match; still watch for `[x64-seq-reactivation-
    // skip]` lines and any stale view/pass-1 state if further testing
    // ever surfaces one.
    // **REVERTED TO DEFAULT OFF, 2026-12-08 (system audit 4).** The skip
    // never actually ran: its call-site signature matched 6 times in both
    // exes, so it failed to resolve on every launch ("[x64-seq-reactivation-
    // skip] FATAL" in every log), including the 2026-09-26 test above -- the
    // ~10% measured that day came from the other skips tested alongside it.
    // The signature is fixed now, which would make this run for every player
    // for the first time, untested, and its sibling SkipRedundantShadowActivation
    // broke close-up shadows once it ran. Off until it has its own live test;
    // config v49->v50 resets an existing =1 to 0 once.
    bool skipRedundantMasterSequencerReactivationX64 = false;

    // [Experimental] SkipRedundantOrchestratorExtraCalls (2026-09-26, issue
    // #4's "point (a)" finding -- known_issues_x64.md). x64's per-frame
    // orchestrator (FUN_14018e0d0) makes 3-4 direct activator calls where
    // x86's structurally identical counterpart (FUN_006942e0) makes exactly
    // 2 -- confirmed via full decompile: the first two calls (a hardcoded
    // pass-5 call, and a dynamic-pass call) match x86's own baseline
    // exactly, but x64 has a real THIRD call (gated by
    // `*(char*)(param_1+0x1b5)!=0`, no x86 equivalent found in FUN_006942e0's
    // own body) and a FOURTH (gated by `*(int*)(lVar4+0x41a7c)!=0`, same).
    // Both extra call sites' exact runtime addresses were confirmed via
    // FindCallersAt.java + direct disassembly (0x14018e4b8 and 0x14018e637).
    // Fix: extends the same shared activator hook the two toggles above
    // already use, matching these two additional known return addresses and
    // skipping forwarding only there.
    // **GRADUATED TO DEFAULT ON, 2026-09-26** -- live-tested by the user
    // the same day alongside the fix above: another real ~10% improvement
    // on top (compounding to ~19-20% total), no visual regression. Same
    // "one real live test, explicit user instruction" graduation bar as
    // the toggle above -- see its own comment. Now reads from `[Video]`
    // (moved out of `[Experimental]`).
    bool skipRedundantOrchestratorExtraCallsX64 = true;

    // [Experimental] SkipRedundantScenePostfxGuaranteedCalls (2026-09-26,
    // issue #4's "point (c)" finding -- known_issues_x64.md). x64's
    // scene-wide post-effect function (FUN_1401939f0) makes exactly 2
    // GUARANTEED, unconditional activator calls per invocation -- one at
    // the very top of the function (before any content branch), one
    // immediately before it returns -- confirmed via full decompile. Two
    // independently-found x86 chains doing the equivalent visual work (a
    // material-rebind path and a full DOF/color-grade/fog/lens-flare-
    // equivalent postfx-setup batch, all 6 functions individually
    // decompiled and confirmed) never call the activator at all for this
    // work -- x86 achieves it via direct struct writes. This is the single
    // largest confirmed real contributor of the three points found this
    // session, since it fires unconditionally on every real invocation
    // (present whether paused or live, independent of content). Both exact
    // call sites' runtime addresses were confirmed via direct disassembly
    // from the function's own real entry point (0x1401939f0, first call)
    // and its real epilogue-adjacent block (0x14019410c, last call).
    // **ORIGINAL BLIND VERSION CONFIRMED BROKEN, LIVE-TESTED 2026-09-26.**
    // Direct user report with the old unconditional skip on (alongside the
    // other two skip toggles): "viewport is broken completely, except for
    // when paused." Isolated by disabling this one toggle alone (the other
    // two stayed on) -- viewport corruption confirmed gone. Root cause: the
    // real activator (FUN_1401dfd80) has its own live dedup check at entry
    // -- `if (param_2 == *(int*)(lVar1 + 0xbd8)) return;` -- and the old fix
    // assumed BOTH of these guaranteed calls were always redundant, when
    // they're actually only redundant when the requested pass already
    // happens to be the live-active one at that exact point. Skipping
    // unconditionally sometimes threw away real, necessary activation work.
    // **REVISED same day to a conditional fix**: resolves the same live
    // device/view-context global the real activator itself reads
    // (PTR_DAT_14040ec18/ec20, via the MOVUPS[rip+disp] already present in
    // both call-site signatures) and replicates the activator's own check
    // live -- only skips when the pass is ALREADY active (a case where
    // calling through is proven to be a no-op; this can never differ from
    // calling through in any other case, since it falls through whenever
    // the pass differs or the live read fails). SEH-guarded. Still
    // EXPERIMENTAL/off by default pending live confirmation of this new
    // mechanism -- see known_issues_x64.md issue #4's newest round before
    // enabling, and watch for `[x64-postfx-skip]` log lines saying
    // "genuinely-redundant" once tested.
    bool skipRedundantScenePostfxGuaranteedCallsX64 = false;

    // MW32011NCP, 2026-09-26: real, live-confirmed root cause for the
    // "world/AI sounds and explosions sound like they're in a room, my own
    // weapon doesn't" report -- issue #10, known_issues_x64.md. The
    // player's own weapon-fire audio (channel=0) never reaches the native
    // reverb-mixing function at all (confirmed live: channel=0 never once
    // appeared across 255 real mix-apply diagnostic fires), while nearly
    // every other sound (NPC fire, explosions, ambience) does, and gets the
    // level's own currently-active reverb zone wet level (this mission:
    // wet=0.900, constant across every room type it authored) multiplied
    // straight into its real 3D-computed output gain with NO shaping --
    // `outputGain = x3dGain * wetLevel`, a flat linear multiply, confirmed
    // via decompile of FUN_14030e740. x86's equivalent mixing lives inside
    // the closed-source Miles Sound System (mss32.dll, not imported on
    // x64 at all -- x64 replaced it with a from-scratch X3DAudioCalculate-
    // based mixer, confirmed via import-table diff), so there's no way to
    // statically compare how Miles itself shaped the same wet value --
    // plausible Miles applied something gentler (e.g. a reverb-bus send
    // curve) than this new mixer's blunt direct multiply, given the same
    // "0.9" level data produces a much stronger, more constant effect here.
    // Reversible, config-driven: scales the wet level actually used by the
    // real mixer (temporarily overwriting the live effective-zone wet float
    // right before the real call, restoring it immediately after -- the
    // real function re-reads this value fresh on every call, never caches
    // it) by this factor, ADDITIONALLY divided by `sqrt(concurrentVoice-
    // Count)` when more than one reverb-affected channel is active at once
    // (fixes a second, separate missing-cap bug -- see
    // g_mixReverbConcurrentCountPrevTick's own comment in
    // analog_input_hooks_x64.cpp). 1.0 = fully unchanged.
    // **GRADUATED TO 0.5 DEFAULT, 2026-09-26** -- live-tested by the user
    // across both single-shot and overlapping-gunfire cases (the
    // concurrent-voice fix landed the same day) and confirmed correct
    // ("perfection"). Direct instruction: "all of todays fixes that have
    // shown genuine merit should be defaults." Unlike the two boolean
    // skip-fixes above, this is a genuinely subjective tuning value, not a
    // provably-safe-or-not toggle -- 0.5 is what this user confirmed
    // sounds right on their own system/session, not a value RE alone
    // could prove universally correct. Stays overridable via
    // `[Experimental] ReverbWetScale` for anyone who wants a different
    // balance. See known_issues_x64.md issue #10 (now Resolved).
    float reverbWetScaleX64 = 0.5f;

    // MW32011NCP, 2026-09-26: EXPERIMENTAL fix for the render-scale-
    // disproportionate-cost report (issue #4) -- see
    // Hook_OcclusionScreenArea's own comment in analog_input_hooks_x64.cpp
    // for the full mechanism. Direct instruction: "lets just try a fix, if
    // it doesnt work then we dont keep it." Temporarily substitutes a
    // scale-corrected (roughly native-equivalent) resolution into the two
    // clamped-resolution globals for the duration of the real per-entity
    // occlusion/LOD-screen-coverage function's call, restoring the real
    // render-scale-driven values immediately after -- every other reader
    // of those globals (actual render-target sizing, viewport setup) is
    // unaffected. OFF by default -- not yet live-tested, real behavior-
    // changing code (could affect occlusion-culling/LOD correctness if the
    // theory is wrong). See known_issues_x64.md issue #4's newest round.
    bool occlusionLodScaleFixX64 = false;

    // MW32011NCP, 2026-09-26: "the 67 bug" (issue #4) -- direct user
    // insight: "in the pause menu its laregly redundant there already is a
    // gaussian blur in the menu over the dimmed viewport." The real
    // iterative separable-blur/downsample loop behind SSAO's downsample
    // chain and the cascade-shadow softening pass (`FUN_14018eec0`, its
    // real trip count computed from a formula that scales with the
    // render-scale-driven requested resolution -- see
    // Hook_PauseBlurStepCap's own comment in analog_input_hooks_x64.cpp)
    // is genuinely wasted work while the pause menu is open: its real
    // output already sits underneath the menu's own separate blur+dim
    // overlay, so reducing its quality there is expected to be invisible.
    // This caps the real trip count to this value ONLY while
    // `IsMenuActiveX64_Exported()` is true -- live gameplay is completely
    // unaffected regardless of this value. A real, positive value keeps
    // the loop's own bookkeeping/state-tracking intact (still runs, just
    // fewer iterations) rather than skipping the call outright, avoiding
    // any risk of stale/uninitialized state for whatever later code might
    // read from it.
    // **GRADUATED TO DEFAULT ON (value 2), 2026-09-26** -- unlike
    // liveBlurStepCapX64 below, this one has no legitimate visual
    // downside AT ALL: its output is unconditionally masked by the pause
    // menu's own separate blur+dim overlay, confirmed by direct user
    // report ("little to no visual change") after a real, massive win
    // (Dome 24fps -> over 80fps while paused -- a full REVERSAL of the
    // long-standing "pause runs worse than live gameplay" regression, not
    // just a fix to parity). Direct instruction: "graduate the blur-cap
    // fixes to defaults too." Now reads from `[Video]` (moved out of
    // `[Experimental]`), matching the same graduation bar as
    // SkipRedundantShadowActivation/SkipRedundantMasterSequencerReactivation
    // above.
    int pauseBlurStepCapX64 = 2;

    // MW32011NCP, 2026-09-26: LIVE-GAMEPLAY counterpart to
    // pauseBlurStepCapX64 above -- direct instruction after the pause-only
    // version was live-confirmed a real, massive win on Dome (24fps ->
    // over 80fps while paused, little to no visual change): "we need to
    // test this in gameplay." Unlike the pause case, this substep count's
    // real output IS directly visible during live gameplay (no menu
    // blur/dim masking it), so this is a genuine quality-vs-performance
    // trade the player has to judge for themselves. Applies whenever
    // `IsMenuActiveX64_Exported()` is false; the pause-only cap above
    // keeps applying independently while it's true, so both can be tuned
    // separately (e.g. a conservative live cap, an aggressive pause-only
    // one) rather than sharing one value.
    // **GRADUATED TO DEFAULT 3, 2026-09-26** -- live-tested by the user
    // on Dome at `InternalRenderScalePercent=250` (the hardest case this
    // whole investigation used as its reference point): "full fix 85 fps
    // in gameplay on dome 250%" / "it looks no worse either ibr" -- a
    // real, confirmed ~3.3x improvement (23.3fps -> averaging 76.1fps)
    // with no reported visual regression, and a follow-up report that
    // the map-to-map FPS variance itself collapsed from ~69% to ~18% as
    // a direct result. Direct instruction: "graduate the blur-cap fixes
    // to defaults too." Unlike pauseBlurStepCapX64 above, this stays in
    // `[Experimental]` (not moved to `[Video]`) -- its output genuinely
    // is visible during live gameplay, so 3 is what this user judged
    // acceptable on their own system, not a value RE alone could prove
    // universally safe, matching reverbWetScaleX64's own graduation
    // precedent above.
    int liveBlurStepCapX64 = 3;

    // sprintStaminaBypassForTesting (task #9) REMOVED 2026-07-19: graduated to
    // unconditional the same day it was added -- Sprint's real +sprint kbutton
    // migration was LIVE-CONFIRMED working, and with it confirmed that the real
    // engine's own native stamina/duration timer (and Extreme Conditioning's real
    // override) now applies automatically. There's no longer a custom timer left
    // to bypass, so the toggle itself is dead weight, not just proven-safe.
};

// The loaded config, populated by LoadModConfig() at startup and re-populated live by
// CheckConfigHotReload() (added v0.2.5) whenever mw3ncp_config.ini's on-disk write time
// changes -- no longer strictly read-only after startup.
extern ModConfig g_modConfig;

// Reads mw3ncp_config.ini from the same directory as this DLL, filling in any
// missing/malformed key with its default. Writes a fresh, fully-commented default file
// if none exists yet, so the file is discoverable and self-documenting on first run.
// Call once, early in DllMain (before any hook that reads g_modConfig runs).
void LoadModConfig();
bool AddOnLevelsInstalled(); // <game>\plugins\levels, looked at once per start

// Persists the CURRENT in-memory g_modConfig back to mw3ncp_config.ini, in the
// current schema -- for the in-game custom options overlay (2026-08-04) to call
// after the player adjusts a value live. Safe to call from any thread the game's
// own hooks already run on (same file I/O this project's existing config code
// already does synchronously).
extern "C" void SaveModConfig();

// TESTING AID (v0.0.3-x64, [Overlay] TestShowAllModals) -- queues one sample
// config-value-corrected modal, in the exact real format ShowConfigIssuesModalIfAny
// itself uses, using two fixed, made-up example corrections rather than touching the
// real g_configIssues state (so this never interferes with an actual load's own
// report). Called from QueueAllTestModalsIfRequested (d3d9_hook.cpp).
void QueueSampleConfigIssuesModalPreview();

// [Video] InternalRenderScalePercent (see this struct's own field comment above)
// needs no separate apply function -- Hook_FUN_00679010 (analog_input_hooks.cpp)
// reads g_modConfig directly, once, at real device-creation time.

// ---- Vanilla settings mirror (issue #66, 2026-08-04 full-scope pivot) -------------
//
// Unlike g_modConfig above (where the ini IS the source of truth, loaded into memory
// and driving mod behavior), the real vanilla dvars/keybinds remain the source of
// truth for actual gameplay -- these two functions mirror between the real engine
// and mw3ncp_config.ini as a genuine local settings BACKUP, independent of Steam
// Cloud sync issues (explicit user request: "it allows much better settings backups
// so if people have issue with steam saving options we actually help with that
// too"). NOT called from LoadModConfig()/DllMain() -- the real dvar/keybind systems
// are not guaranteed initialized that early; callers must only invoke these once the
// game is confirmed running (same timing class as this project's other per-frame
// hooks).

// Reads every real vanilla setting's CURRENT value (live from the real dvar/keybind
// table, via vanilla_settings_sync.h) and writes it into mw3ncp_config.ini, one
// section per Options tab. Read-only against the engine -- never changes a real
// setting. Safe to call periodically to keep the backup fresh.
void SyncVanillaSettingsToIni();

// The reverse direction: reads every real vanilla setting's LAST-SYNCED value back
// out of mw3ncp_config.ini and writes it to the real engine. An explicit, user-
// triggered action (e.g. a "Restore from Backup" UI control) -- never called
// automatically, since silently overwriting live game settings from a possibly-
// stale ini on every launch would be surprising, not helpful.
void RestoreVanillaSettingsFromIni();

// The settings file in use just now (the test file while there is one).
void GetActiveConfigPath(char* outPath, size_t outPathSize);
