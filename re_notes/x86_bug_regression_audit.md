# x86 bug regression audit for `v0.0.7-x64`

**Status:** In progress (2026-12-11, batch 1 done: 36 Resolved/Fixed issues checked at code level). `v0.0.7-x64` is the bug-fix and verification release (plus finishing ray tracing). Goal: for every x86-era issue below, confirm the fix or the feature exists in the x64 build and works, or record why it does not apply. The x86 line is frozen, so this checks x64 only.

How to fill in the last column: **Present** (code confirmed and, where possible, live-confirmed), **Missing** (open a numbered issue in `known_issues_x64.md`), **N/A** (x86-only mechanism, with the reason), **Unchecked**. Check by reading the x86 fix in full first, then the x64 code, as the crouch latch fix (x64 issue #38) was found. No live testing is planned for now, so most verdicts will be code-level.

| x86 issue | Title (from `known_issues.md`) | x86 status | x64 verdict |
|---|---|---|---|
| #1 | Buy-station + pause menu completely breaks movement — RESOLVED (2026-07-15) | Resolved | Present (code): stuck-kbutton sweep + unpause path; not re-tested after #38 fix |
| #2 | No real one-shot command dispatcher for weapnext / Start unpause — BOTH RESOLVED | Resolved | Present: `g_pauseToggle`, weapnext case 0x42; live-confirmed 2026-09-05 |
| #3 | Back (`+scores`) regression — bind-name-table index ≠ `FUN_00438710` case number | Unmarked | Unchecked |
| #4 | D-pad (`+actionslot 1-4`) — RESOLVED (2026-07-15, later session) | Resolved | Present: D-pad block, `kXI_DPAD*`; actionslot case dispatch |
| #5 | Survival ready-up (hold Y) — SOLVED via a temporary keypress-synthesis workaround | Unmarked | Unchecked |
| #6 | Sprint stamina/cooldown — RESOLVED 2026-07-19: real kbutton makes the whole | Resolved | Present: real `+sprint` kbutton (`g_sprintKbuttonActiveX64`), native timer; no custom timer layer needed |
| #7 | Remaining unassigned controller inputs | Unmarked | Unchecked |
| #8 | ADS look-slowdown — root cause found via diagnostic logging, fixed (2026-07-16) | Fixed | Present: `GetEffectiveFovX64` ADS slowdown |
| #9 | Crouch/prone rewired to the real togglecrouch/toggleprone toggle (2026-07-16) | Unmarked | Unchecked |
| #10 | Sprint pm_flags hooks broke vanilla keyboard sprint — RESOLVED (2026-07-16) | Resolved | N/A: x64 never forced `pm_flags`; uses the real kbutton |
| #11 | Keyboard/mouse deprioritized as a primary input path — decided 2026-07-16 | Unmarked | Unchecked |
| #12 | `regbreak` live-breakpoint tool crashed the running game — abandoned in favor of static analysis (2026-07-16) | Unmarked | Unchecked |
| #13 | B doesn't exit pause — PARTIALLY RESOLVED (2026-07-16) | Partially Resolved | Unchecked |
| #14 | D-pad Left squadmate call-in failed 100% (task #13) — fixed via a narrowly-scoped key-synthesis exception (202 | Fixed | Present: `SendSyntheticActionSlot4KeyX64` (D-pad Left) |
| #15 | Aim assist entity classification — PERMANENTLY REMOVED (2026-07-20), superseding the "parked" status below | Parked | Unchecked |
| #22 | Real controller menu navigation (D-pad + A) — RESOLVED, confirmed live (2026-07-17) | Resolved | Present: `InjectControllerMenuNavX64`; main menu live-confirmed 2026-09-13 |
| #23 | Real controller options menu — native zone/menu injection, blocked on a real architectural limit (2026-07-17) | Unmarked | Unchecked |
| #24 | Vibration/rumble — REIMPLEMENTED (2026-08-03): fire via a re-verified hook, damage via a per-frame poll instea | Unmarked | Unchecked |
| #25 | MW3 client compatibility — Plutonium/AlterWare/DeckOps survey (2026-07-17) | Unmarked | Unchecked |
| #26 | Full-breadth engine research pass — killstreaks, weapons, perks, HUD/UI, AI/vehicles, physics/health, MP (2026 | Unmarked | Unchecked |
| #27 | Campaign controller playtest, live findings (2026-07-17, later session — in progress) | Unmarked | Unchecked |
| #28 | Back → real `+scores` (scoreboard/objectives) — implemented via the third key-synthesis exception (2026-07-17) | Resolved | Present: `SendSyntheticScoreboardKeyX64` |
| #29 | Fire (RT) rewired off the raw usercmd bit onto the real `+attack` kbutton — Predator Missile launch CONFIRMED  | Unmarked | Unchecked |
| #30 | Third analog-input channel (`cmd+0x3e`/`0x3f`) discovered — likely UNIFYING root cause for DPV/mortar/turret ( | Unmarked | Unchecked |
| #31 | Master `notifyonplayercommand`/`notifyoncommand` survey — two distinct builtins found, squadmate call-in's rea | Unmarked | Unchecked |
| #32 | Console look input likely had a real acceleration ramp — this project's look currently has none (2026-07-19, w | Resolved | Present: `GetLookAccelerationScale` mirrored |
| #33 | Multiplayer feasibility research (2026-07-20) — technical RE, VAC risk, and a real cross-project correction | Unmarked | Unchecked |
| #34 | Glyph-patch mechanism test (`InjectFontGlyphPatchTest`, LB+RB+A) still not visually provable — wrong font targ | Unmarked | Unchecked |
| #35 | Bind-resolver text hook (`FUN_0061f6f0`) — LOG-ONLY first pass IMPLEMENTED, not yet live-tested (2026-07-21) | Unmarked | Unchecked |
| #36 | Local splitscreen co-op — user roadmap idea, NOT YET INVESTIGATED (2026-07-21) | Roadmap | Unchecked |
| #37 | WaW-style animated dev clan tags — feasibility research (2026-07-21) | Unmarked | Unchecked |
| #38 | Menu-entry and interact-prompt glyph substitution — real UI pipeline mapped, pivot away from hudBigFont-ammo-c | Unmarked | Unchecked |
| #39 | Font-zone injection (`InstallGlyphFontExtension`, real-new-art path) — precondition for enabling now MET live; | Unmarked | Unchecked |
| #40 | AC-130 (Iron Lady / Fire Mission) — CONFIRMED WORKING on controller except gun-type switching (2026-07-23, liv | Unmarked | Unchecked |
| #41 | Reframing hypothesis: reported killstreak/vehicle-control bugs may be PC-specific rebalance/reimplementation,  | Unmarked | Unchecked |
| #42 | Crouch sometimes doesn't fire until B is pressed first — first bug from the user's 0.2.2 stream (2026-07-31, r | Resolved | **Was missing, fixed 2026-12-11** (x64 issue #38); built, not tested in game |
| #43 | Roadmap idea (not a bug, not implemented): the pre-native Sprint implementation had a "sprint while crouched"  | Roadmap | Unchecked |
| #44 | ADS look-slowdown heavily skewed toward 3x+ scopes, pistols/iron sights barely slowed — tuning pass, NOT YET L | Unmarked | Unchecked |
| #45 | Config auto-migration added — existing `mw3ncp_config.ini` files now carry forward across key renames AND retu | Unmarked | Unchecked |
| #46 | CRITICAL — can't fire while holding breath on a sniper — root-caused via existing research, FIXED, CONFIRMED L | Fixed | Present: Fire/ADS/Hold Breath use distinct real kbuttons; movement-tick early-return bug fixed 2026-09-14 |
| #47 | On-screen top-right notifications (startup message + config hot-reload) — new capability, first real render ho | Unmarked | Unchecked |
| #48 | Controller-glyph icons rendered as a full custom hint-redraw system — RESOLVED, confirmed live (2026-07-31) | Resolved | Present: overlay hint system, shared code |
| #49 | Roadmap idea: generalize the overlay technique to arbitrary in-game text, not just button glyphs — live captur | Roadmap | Unchecked |
| #50 | Menu UI corner-hint glyphs (Back/Friends) extended to full menu system — RESOLVED, confirmed live (2026-08-01) | Resolved | Present: menu corner hints ported 2026-09-13 |
| #51 | Highlighted-item A-glyph in vertical list menus — RESOLVED for single-layer screens, real gap found for nested | Resolved | Present (same single-layer scope as x86); nested-menu gap is the same as x86 |
| #52 | Custom mouse cursor overlay — RESOLVED, confirmed live (2026-08-01) | Resolved | Present: `DrawCustomCursorIfNeeded` ported 2026-09-13; live-confirmed at main menu |
| #53 | Crouch input occasionally stops responding (first public Survival co-op stream report, 2026-08-02) | Unmarked | Unchecked |
| #54 | Survival ready-up prompt UI conflicts (first public Survival co-op stream report, 2026-08-02) | Unmarked | Unchecked |
| #55 | Co-op mouse cursor visible + re-centered at buy stations (first public Survival co-op stream report, 2026-08-0 | Unmarked | Unchecked |
| #56 | Menu text replacement targets incorrect UI elements (first public Survival co-op stream report, 2026-08-02) | Unmarked | Unchecked |
| #57 | Co-op money-sharing has no dedicated controller prompt (first public Survival co-op stream report, 2026-08-02) | Unmarked | Unchecked |
| #58 | Turret placement prompt shows mouse text on controller (first public Survival co-op stream report, 2026-08-02) | Unmarked | Unchecked |
| #59 | Jump from crouch/prone didn't stand the player up first (user-reported, 2026-08-02) | Unmarked | Unchecked |
| #60 | Freeze while loading a map, triggered a crash reporter, then recovered (user-reported, 2026-08-02) | Unmarked | Unchecked |
| #61 | Glyph overlays now hide whenever keyboard/mouse is the active input method (user-requested, 2026-08-02) | Unmarked | Unchecked |
| #62 | Auto-mantle while sprinting — CONFIRMED WORKING 2026-08-16 (round 3 fix), still ships disabled by default (202 | Unmarked | Unchecked |
| #63 | Vibration strength/reload-vibration follow-up (2026-08-03) — strength maxed out for v0.3.0, armor support and  | Deferred | Unchecked |
| #64 | Single AV vendor flags the release DLL — assessed as a false positive, recurring pattern (2026-08-03, updated  | Unmarked | Unchecked |
| #65 | Xbox 360 console ground-truth: Sensitivity setting memory location (2026-08-03) | Unmarked | Unchecked |
| #66 | Custom in-game options overlay (first implementation) — 2026-08-04 | Unmarked | Unchecked |
| #67 | `proxy_d3d9.log` has grown to 22GB — FIXED 2026-08-08 | Fixed | Present: log opened in `w` mode, throttled flush; shared code |
| #68 | Controller-glyph icons never showing on a non-English game language (2026-08-05) | Unmarked | Unchecked |
| #69 | Full mod localization / multi-language support (2026-08-05, roadmap-level tracking issue) | Roadmap | Unchecked |
| #70 | Corner hints + gameplay hints malformed/mispositioned at non-16:9 resolutions — 2026-08-08 | Unmarked | Unchecked |
| #73 | Pickup weapon / throw grenade controller prompts don't show at 4:3 resolutions (Reload unaffected) -- 2026-08- | Unmarked | Unchecked |
| #72 | Real resource-lifecycle crash bug: `g_optWhiteTexture` and every Options-screen text cache never released — 20 | Unmarked | Unchecked |
| #71 | Some players see no controller-glyph icons at all, even on English with default settings — RESOLVED via issue  | Resolved | Present: `glyphIconOverlayEnabled` removed, glyphs always on |
| #74 | "No glyphs" reports persist post-v0.3.1.h1 -- RESOLVED, root cause found and fixed (2026-08-11, resolved 2026- | Resolved | Present: same removal |
| #75 | "Dust to Dust" elevator mantle -- controller falls through instead of grabbing ledge, keyboard/mouse unaffecte | Unmarked | Unchecked |
| #76 | Native DualSense support (raw HID, bypassing Steam Input) + first-pass gyro-aim -- PREVIEW/WIP, implemented, n | Unmarked | Unchecked |
| #77 | Bluetooth DualSense: stick input garbled/unusable -- RESOLVED, real integer overflow found and fixed (2026-08- | Resolved | Present: DualSense int16 overflow clamp is in shared `dualsense_input.cpp` |
| #78 | QTE prompts (Campaign scripted sequences AND Survival's dog/hyena melee-struggle) have no controller-glyph cov | Parked | Unchecked |
| #79 | Extended-session stutter -- three real, evidence-backed causes found and fixed; one residual (enemy-look GPU c | Fixed | Present: event-driven threads are shared code; x86's residual enemy-look GPU cost N/A |
| #80 | Full save states (emulator-style) — PAUSED, KEY FEATURE (2026-08-25) | Unmarked | Unchecked |
| #81 | Mantle's drag handle in the in-game glyph position editor silently never worked -- RESOLVED, two real bugs, on | Resolved | Present (code): editor is shared overlay code; drag-handle fix not re-checked on x64 |
| #82 | Controller-glyph icons had a faint white cutout-fringe ring -- RESOLVED (2026-08-25) | Resolved | Present: premultiplied-alpha fringe fix in shared overlay code |
| #83 | Glyph-style auto-detect (Xbox 360, Xbox Modern, PlayStation) -- PREVIEW/WIP, not live-tested (2026-08-25) | Unmarked | Unchecked |
| #84 | Pause menu right-side panels -- glyph editor detects a selection, but nothing is verified/drawn there (2026-08 | Unmarked | Unchecked |
| #85 | Plugin API (hook installation, memory read/write, text/glyph color override) -- CONFIRMED WORKING LIVE (2026-0 | Unmarked | Unchecked |
| #86 | "B Back" corner hint shows twice on Survival buy-station screens, 3 layers deep -- RESOLVED, confirmed live fo | Resolved | Needs check: x64 draws its own pause-menu Back hint (see `g_backHintValidX64`); double-draw on buy-station layers not verified |
| #87 | Recurring freeze every 2-5 seconds -- THREE real, evidence-backed causes found and fixed; not yet live-confirm | Fixed | Present: thread split is shared code; x64 stutter is a separate issue (#35) |
| #88 | Internal render resolution — RESOLVED: 1920x1080 is a per-profile `r_mode` config value, NOT a hardcoded engin | Resolved | Present: `InternalRenderScalePercent` live-confirmed 2026-09-14 |
| #89 | Survival scoreboard: real stat data source -- CONFIRMED (GSC script-local state, not natively readable), real  | Unmarked | Unchecked |
| #90 | 60fps engine tick: com_maxfps/fixedtime/com_timescale CONFIRMED real, registered, and clustered -- fixedtime's | Unmarked | Unchecked |
| #91 | Vanilla in-game Resolution change also crashes the game -- confirms this is a real, pre-existing engine/hook-c | Unmarked | Unchecked |
| #92 | Renderer-backend investigation (D3D11/12/Vulkan) -- ForceD3D9On12 REMOVED ENTIRELY 2026-08-29 (issue #105); DX | Parked | Unchecked |
| #93 | Phase A (visual-suite plan) full-screen passthrough crashed on init -- RESOLVED, Phase A now genuinely done (2 | Resolved | Present: shared capture/composite pipeline |
| #94 | Phase B (visual-suite plan): FSR 1.0 RCAS full-screen sharpening -- RESOLVED, live-tuned and stable (2026-08-2 | Resolved | Present: FSR gated on menu/clcState/in-level; live-confirmed |
| #95 | Phase E (visual-suite plan): camera-only motion blur -- RESOLVED, Phase E is done (2026-08-28) | Resolved | Present: x64 trigger `FUN_14018def0`; live-confirmed 2026-09-14 |
| #96 | Game "literally exited" mid-session -- RESOLVED 2026-08-27: root-caused to `Hook_FUN_00497210`'s unconditional | Resolved | Present: x64 uses the correct hook point (`FUN_14018def0`), not the x86 one |
| #97 | Motion blur (issue #96 continuation): menu + loading-screen gates shipped, cutscene report RETRACTED on retest | Unmarked | Unchecked |
| #98 | Cutscene-skip audio keeps playing after skip (x86) / Start does not skip cutscenes at all (x64) -- CONTROLLER- | Fixed | Present: x64 calls the real skip chain for clcState 1/2; London-style scripted cinematics not covered (as on x86) |
| #99 | Camera-look stutter/jitter -- RESOLVED: real root cause is vsync, confirmed via cross-machine test (2026-08-27 | Resolved | N/A: vsync, player setting |
| #100 | Motion blur: UI disappears when taking damage while moving -- RESOLVED (2026-08-27, real fix 2026-08-28) | Resolved | Present: motion blur draw path avoids the `SetFVF`/vertex-declaration trap (shared code); native low-health text is missing in retail x64 itself |
| #101 | Roadmap note: broader performance/optimization/modern-hardware pass, user's own framing (2026-08-27) | Roadmap | Unchecked |
| #102 | External feature request received: custom Width/Height resolution override via .ini, for custom monitor layout | Unmarked | Unchecked |
| #103 | Real crash + hard hang + cutscene black screen -- RESOLVED: FSR's own full-screen pass had zero state gating,  | Resolved | Present: gates wired for FSR and motion blur |
| #104 | FSR black-screen/#103-class bug recurs specifically on "exit level -> main menu" -- RESOLVED (2026-08-28) | Resolved | Present: `clcState` gate wired |
| #105 | Live crash/freeze investigation (2026-08-28 night) -- RESOLVED ON ITS OWN, real-world confirmation of the ling | Resolved | N/A: `ForceD3D9On12` removed |
| #106 | Real-world performance note: running ALL visual-enhancement features stacked together is genuinely GPU-intensi | Unmarked | Unchecked |
| #107 | Native shadow/lighting/reflection quality improvements (user request) -- Tier 1 tuning dvars shipped, shadow-m | Unmarked | Unchecked |
| #108 | Campaign scripted sequences require a genuine button-PRESS event, not steady-state kbutton injection -- likely | Unmarked | Unchecked |
| #109 | Campaign pause-menu popup batch (SWF_COMMON_DESC_RESIZE_POPUP_NAME/RESUME_POPUP depth=3) -- REVERTED, needs be | Unmarked | Unchecked |
| #110 | Buy-station menu occasionally opens into a stuck "thinks it's open but isn't drawn" state when entered while c | Open | Unchecked |
| #111 | CRITICAL: MW3 (2011) recompiled to x64 -- mod completely broken, every hardcoded address invalidated (2026-09- | Unmarked | Unchecked |
