<div align="center">

# 🎮 MW32011NCP

### Native Community Patches for MW3 (2011)

[![Release](https://img.shields.io/github/v/release/k8se10/MW32011NCP?label=release)](https://github.com/k8se10/MW32011NCP/releases)
[![Build](https://github.com/k8se10/MW32011NCP/actions/workflows/build.yml/badge.svg)](https://github.com/k8se10/MW32011NCP/actions/workflows/build.yml)
[![Last commit](https://img.shields.io/github/last-commit/k8se10/MW32011NCP)](https://github.com/k8se10/MW32011NCP/commits/main)
[![License](https://img.shields.io/badge/license-custom%20(free%2C%20no%20resale)-blue)](LICENSE)
[![Support on Ko-fi](https://img.shields.io/badge/support-ko--fi-FF5E5B?logo=ko-fi&logoColor=white)](https://ko-fi.com/officialk8)

</div>

## Current release

There are two current releases, one per **game generation**. Pick the one that matches **your copy of the game**:

| | 🚀 **x64 (64-bit)** — current, actively developed | 🗄️ **x86 (32-bit)** — Legacy, frozen |
|---|---|---|
| **Release** | [`v0.0.4-x64`](https://github.com/k8se10/MW32011NCP/releases/latest) | [`v0.3.5-x86`](https://github.com/k8se10/MW32011NCP/releases/tag/v0.3.5) (also on [Nexus](https://www.nexusmods.com/callofdutymodernwarfare3/mods/29?tab=files), under older files) |
| **For** | MW3 as Steam ships it **today** (updated 2026-09-03) | Only a copy kept on the **older, pre-2026-09-03** game version |
| **Status** | ![Release v0.0.4-x64](https://img.shields.io/badge/release-v0.0.4--x64-2ea44f) ![LTS candidate v0.0.4-x64](https://img.shields.io/badge/LTS%20candidate-v0.0.4--x64-blue) | ![Legacy](https://img.shields.io/badge/legacy-frozen%2C%20no%20updates-lightgrey) |
| **Updates & support** | Yes, all development happens here | None. Re-released due to very high demand, as-is |

Older x64 releases `v0.0.1-x64` and `v0.0.2-x64` are archived (2026-12-07) and no longer offered. If you're on one,
update to `v0.0.4-x64`.

<!-- scheduled-archival:v0.0.3-x64:start -->
> [!WARNING]
> **`v0.0.3-x64` is deprecated and will be archived on 2026-12-15.** From that date it is no longer offered or
> supported. If you're on it, move to a newer release now (currently `v0.0.4-x64`). The newer release also fixes
> `v0.0.3-x64`'s launch crash and includes the netcode security plugin, which `v0.0.3-x64`'s download never had.
<!-- scheduled-archival:v0.0.3-x64:end -->

> [!TIP]
> **Not sure which one you need? Use x64.** "x86" and "x64" mean 32-bit and 64-bit. Here it is about **the game's own
> version, not your PC**. Almost every PC today is 64-bit, but that doesn't decide anything. On 2026-09-03 Activision
> updated MW3 from a 32-bit game to a 64-bit one. If you play through Steam normally, your game updated automatically,
> so you need **x64**. You only need **x86** if you deliberately kept or rolled back to the old pre-update version.
>
> **To check:** start the game, open Task Manager (Ctrl+Shift+Esc), and find MW3 on the Processes tab. If its name
> ends in **"(32 bit)"**, you're on the old game and need x86. If it doesn't, you need x64. The wrong one won't work:
> the mod's `d3d9.dll` must match the game's generation, and a mismatched one can stop the game from starting.

### x64: `v0.0.4-x64`, a stability release

- 🛡️ **No more launch crashes from long config/log lines.** The bug class that stopped the game booting six separate
  times is fixed structurally.
- 🌗 **Close-up shadows fixed** for everyone, existing installs included.
- 🔒 **The netcode security plugin is in the download for the first time on x64.** Earlier x64 zips never included it.
  Copy the `plugins` folder along with `d3d9.dll`.
- 🏃 **Multiplayer: controller Sprint, Hold Breath and auto-stand-on-sprint** (new, not yet live-tested).

Carried over from `v0.0.3-x64`: 🌋 native Vulkan rendering (default in Campaign/Survival), 🟩 opt-in NVIDIA DLSS/DLAA,
⚡ major performance fixes (up to ~3x FPS at high render scale), 🔊 the small-room reverb fix, and 🎮 controller menu
navigation in Multiplayer.

✅ **Survival** is the recommended way to use the mod (Gameplay Complete — every core control, including Predator
Missile guidance, is live-confirmed). 🟡 **Campaign** ships best-effort, and 🟡 **Multiplayer** has controller menu
navigation plus Sprint/Hold Breath, but no in-game controller movement/aiming yet (render scale and the performance
fixes also run there). 🛡️ **The netcode security fixes protect every mode**, Multiplayer included, as long as the
`plugins` folder is installed.

> [!CAUTION]
> **Still on `v0.0.3-x64` and the game won't start? Update to `v0.0.4-x64`, or reset your config.** To reset, go to your
> MW3 install folder and rename `mw3ncp_config.ini` to something like `mw3ncp_config.backup.ini` to keep it as a backup.
> Then launch the game: the mod writes a fresh default config and boots normally. The cause is a known bug in
> `v0.0.3-x64`. At launch the mod writes a summary of your config to its log using `sprintf_s`, and on some configs that
> summary outgrows its fixed-size buffer. `sprintf_s` then deliberately kills the process instead of cutting the line
> short, so the game never starts. `v0.0.4-x64` fixes this for good.

> [!WARNING]
> ⚠️ **Still early software** — expect hidden bugs and unfinished or unported features. Known gaps are listed below
> and in [`re_notes/known_issues_x64.md`](re_notes/known_issues_x64.md). AI texture upscaling (`TextureRenderRes`) is
> unfinished and ships off; leave it at `1`.

> [!IMPORTANT]
> **LTS:** `v0.0.4-x64` is the **LTS candidate** for the `0.0.x` line, eligible for promotion 2027-01-04 after a
> clean 4-week window. It is the first x64 release that ships the netcode security plugin, and it carries the
> structural fix for the launch-crash class. `v0.0.3-x64` was briefly the candidate again on 2026-12-07 but never
> shipped the security plugin. See [`LTS_POLICY.md`](LTS_POLICY.md) for the full record.

### x86: `v0.3.5-x86`, Legacy

The final build of the original 32-bit line, re-released due to very high demand. It is published exactly as built on
2026-08-29, gets **no updates, fixes or support**, and bug reports against it are not investigated. Its documentation
is preserved in [`legacy-x86-docs/`](legacy-x86-docs/).

## About

A native, from-scratch reverse-engineering platform for **Call of Duty:
Modern Warfare 3 (2011, IW5 engine)** — not a single mod, but a patch layer
covering four areas of work, all built on the same technique (code loaded
through `d3d9.dll` that hooks the game's own real engine functions directly —
never a keyboard/mouse-emulation mapper, never synthesized input where a
native call exists, never a config tweak). It ships as three files: a small
**loader** (`d3d9.dll`), the mod itself, **NCP** (`plugins\mw32011ncp.dll`),
and the netcode security patches, **NSP** (`plugins\mw32011nsp_security.dll`).
See [How it works](#how-it-works).

| Component | What you get | Status in `v0.0.4-x64` |
|---|---|---|
| **Controller support** | Analog movement and look, every button, controller button prompts, vibration, and native menu navigation — driven through the game's own engine calls, matching console behavior | ✅ **Survival: complete** — every core control live-confirmed, Predator Missile guidance included<br>🟡 **Campaign: best-effort** — playable with a controller, but not held to Survival's live-test bar<br>🟡 **Multiplayer: menu navigation, Sprint, Hold Breath** — no in-game movement/aiming yet |
| **Visual & performance** | Vulkan renderer (default in Campaign/Survival), NVIDIA DLSS/DLAA (opt-in, RTX GPUs), internal render scale, motion blur, FSR 1.0 sharpening, frame pacing, and fixes for the x64 recompile's own performance regressions | ✅ **Live-confirmed:** Vulkan, DLSS/DLAA (including above 100% render scale), render scale, motion blur, frame pacing/wait coalescing/`.iwd` read cache, and the performance fixes (up to ~3x FPS at high render scale)<br>✅ **Live-confirmed (dvar writes land):** forced anisotropic filtering and lighting<br>🟡 **Built, not yet live-confirmed:** FSR sharpening and forced shadows<br>⏸ SMAA parked — see [What works](#what-works-right-now) and [Known gaps](#known-gaps) |
| **Netcode security patches** | Fixes for real, exploitable vulnerabilities in the base game's own netcode, active in every mode | ✅ **All 4 tracked vulnerabilities resolved** (3 fixed, 1 confirmed already safe) — RCE-class holes with no known official Activision fix. 2 of the 3 fixes are confirmed firing against real MP traffic; the Spec-Ops/Survival P2P fix resolves correctly live but hasn't been observed against a real P2P session yet — see [Security](#security-netcode-vulnerability-patches) |
| **Multiplayer (`iw5mp.exe`)** | The same methodology ported to the separate MP binary | 🟡 **Partial:** controller menu navigation, Sprint and Hold Breath, render scale, the performance fixes and the netcode fixes run in MP<br>❌ **Not yet:** in-game controller movement/aiming, Vulkan/DLSS, motion blur and FSR — see [Multiplayer](#multiplayer) |

Survival controller support gates each release; Campaign ships best-effort, and the security and Multiplayer work never hold a release back (see [Status](#status)).

Plus a cross-cutting [plugin API](PLUGIN_API.md) that lets anyone extend
this mod, or build an independent MW3 sub-mod, without touching this
repo's own source — the security component itself ships as one such
plugin, "greenlit" to load by default.

**This is the same project as before, redefined, not replaced.** Through
2026-09-03 this repo was "MW32011NCP — Native Controller (and Enhancement)
Project." On 2026-09-12 it was redefined again to **Native Community
Patches** — name and repo unchanged, scope formalized to match what it had
already organically become, with the sibling `MW32011NSP` security project
folding in as this repo's own `security/` component the same day. Full
record: `CLAUDE.md`'s Version Timeline, 2026-09-03 and 2026-09-12 entries.
Controller support remains the flagship, first-shipped patch — it just
isn't the whole of what this project does anymore.

MW3 (2011) shipped on PC with **zero working controller input path** — no
`xinput`/`dinput8` import anywhere in either binary, no hidden setting to
unlock — which is where this project started. Every control, every visual
toggle, and every security fix here was found and wired up through static
reverse engineering (Ghidra) plus live verification against the running
game, not assumed.

**Why the x64 rebuild matters beyond controller support.** The 2026-09-03
recompile broke every hook this project had — a real crisis at the time —
but it also forced a from-scratch reverse-engineering pass across the
entire binary, not just the controller-input code paths this project
started with. That's the direct reason all four netcode vulnerabilities
above are now genuinely fixed: this project re-derived every one of them
against the CURRENT binary rather than reusing years-old, possibly-stale
research, and shipped real, working patches for every one still open — RCE-
class holes that had sat unpatched through this game's entire prior
history, with no known official Activision fix for most of them. The
x64 rebuild isn't just "the same mod, ported" — it's the reason this
project now closes real security gaps for the native install that existed
long before this project did, on top of everything controller-support-
related.

## ⚠ Security notice: unpatched MW3 (2011) netcode vulnerabilities — this mod fixes them

This project's own research (the [Security](#security-netcode-vulnerability-patches)
component below) identified real, network-reachable vulnerabilities in MW3
(2011)'s own base-game code — **not in this mod** — affecting both
Multiplayer and Spec-Ops/Survival co-op. These were re-confirmed present and
unpatched in the game's most recent (September 2026) update, so they are not
something you can fix by updating the game itself.

**This mod now closes all four of them.** Installing it patches the running
process in memory with real, working fixes — see
[Security](#security-netcode-vulnerability-patches) below for the current
per-finding status. **A vanilla, unmodified Steam install remains exactly as
vulnerable as before** — this is a real, meaningful reason to run this mod
even if you have no interest in its controller/visual features.

**What this means for a vanilla install**: a malicious peer, server, or
party/lobby host could potentially crash the game or worse. We are not
publishing exact technical detail while these remain unpatched at the
source — doing so before Activision has a chance to fix them would put
every MW3 player at risk, not just non-mod users. A full report has been
submitted to Activision through their official security-disclosure channel.

**If you're not using this mod**:
- Be cautious joining Multiplayer servers/lobbies you don't trust, especially
  third-party-hosted ones.
- Be cautious in Spec-Ops/Survival co-op sessions with strangers.

We'll update this notice with full technical detail once Activision ships
and verifies its own fix, per standard responsible-disclosure practice.

## Status

**Alpha, `v0.0.4-x64` line.** On 2026-09-03 MW3 received its first real
binary update in the game's history, recompiling both `iw5sp.exe`/`iw5mp.exe`
from 32-bit to 64-bit — a hard architectural break that invalidated every
hook this project had. The old 32-bit (`-x86`) line is frozen. Its final
build, `v0.3.5-x86`, is available as an unsupported Legacy release for the
pre-update 32-bit game, and its documentation is preserved in
[`legacy-x86-docs/`](legacy-x86-docs/) for reference. This release rebuilds
the project for x64 from that foundation, using the same reverse-engineering
methodology, across all four components above — **almost three weeks after
the recompile broke every prior release**, now rebuilt more resilient than
before, with real fixes and features beyond what the `-x86` line ever shipped.

**Release scope**: Survival controller support reaches the same feature
completeness the `-x86` line reached before being discontinued — every
control and the visual-enhancement suite's headline features working, not
just the input-remapping core. (The custom Options screen's own vanilla-
setting tabs are a deliberately deferred exception — see Known gaps below.)
**Campaign has never been a release gate** — same as on the `-x86` line,
where several Campaign-specific items (e.g. the AC-130 sequence) shipped
honestly marked untested rather than blocking release; Campaign controller
support ships best-effort, verified as it's touched, not held to Survival's
own live-test bar. **Survival's own controller-support scope reached
Gameplay Complete on 2026-09-22** — every core control, Predator Missile
guidance included, is live-confirmed working; further killstreak/mounted-
weapon feel and sensitivity refinement is deferred to a dedicated future
bulk pass. The pause-menu Back glyph flicker has a fix (since `v0.0.3-x64`) that is
build-verified but not yet live-confirmed (Back itself always worked). See
[`re_notes/known_issues_x64.md`](re_notes/known_issues_x64.md) issue #1 for
the live, detailed tracking of exactly what's done and what's left, and
[`re_notes/x64_feature_parity_audit.md`](re_notes/x64_feature_parity_audit.md)
for the complete, systematic audit against every `-x86` feature.

Netcode security fixes and Multiplayer support each have their own status —
see their own sections below; neither gated this release.

### What works right now

**2026-09-22: Survival's own controller-support scope is Gameplay Complete.**
Since the first real playtest (2026-09-14) found every core control except
D-pad working, a further week of live-tested fixes closed the rest: D-pad,
Predator Missile's post-fire guidance (the last core control that had never
worked on either architecture), the Survival ready-up prompt (now a full
glyph+text replacement, not just the underlying mechanism), buy-station/
use-prompt glyphs, AI-suppression's F4 toggle, several critical launch-
crashing buffer overflows, and the real root cause of the "needs a click/
input at launch" bug family. Campaign has never been a release gate (same
as on `-x86`, where it also shipped best-effort/partially untested) and
ships as-is, verified as it's touched.

#### Graphics API compatibility

`[Video] GraphicsApi` selects between `LegacyD3D9` (this project's original, always-supported native D3D9 pipeline) and `Vulkan` (DXVK-in-process translation, **default since 2026-09-26**) — SP-only, `iw5mp.exe` always uses `LegacyD3D9` regardless of this setting (real MP-specific VAC-risk research is needed before that gate is ever reconsidered; this is unrelated to, and unaffected by, SP's own default change). Almost every `[Video]` feature is implemented at the plain D3D9 API level and works identically under either backend by construction, since DXVK implements that same surface — the table below lists the real exceptions. **If a feature isn't explicitly listed here, assume it works under both backends** (this is the default/common case, not something each one needs its own row to confirm).

| Feature | `LegacyD3D9` | `Vulkan` | Note |
|---|---|---|---|
| `StreamlineEnabled` / NVIDIA DLSS | ❌ Not supported | ✅ | Genuinely Vulkan-only by design — NVIDIA's Streamline SDK has no D3D9 support at all (confirmed directly from NVIDIA's own SDK), needs DXVK's own Vulkan-interop interface underneath it |
| `ForceAnisotropicFiltering` / `ForceHighQualityShadows` / `ForceHighQualityLighting` | ✅ Anisotropic + lighting confirmed; shadows untested | ✅ Anisotropic + lighting confirmed; shadows untested | **Not a backend difference** — they use the x64 dvar write path (`dvar_write_x64.cpp`, [known_issues_x64.md issue #6](re_notes/known_issues_x64.md)); Campaign/Survival only. Every write logs an `[x64-dvarwrite]` read-back line, and the anisotropic and lighting writes read back correctly in a live session |
| `SkipRedundantShadowActivation` | ⛔ Leave off | ⛔ Leave off | **Off by default; do not enable.** It skips a call the original game always makes, so it breaks close-up shadows; its fps gain came from those shadows not rendering correctly ([known_issues_x64.md issue #4](re_notes/known_issues_x64.md)). Not a backend difference |
| `SkipRedundantMasterSequencerReactivation` | ⚠ Off, untested | ⚠ Off, untested | **Off by default since 2026-12-08.** Its signature never resolved before then, so it never ran, including the 2026-09-26 test credited with ~10% fps. Its real effect is not known yet; config v50 resets an existing `=1` once |
| `ProjectionJitterEnabled` | ⚠ Real no-op | ⚠ Real no-op (groundwork only) | Pure DLSS/temporal-accumulation groundwork — writes real jitter into the projection matrix under either backend, but nothing currently consumes it (no TAA/DLSS resolve pass exists yet), so it's a harmless, purposeless shimmer either way until that lands |

#### ✅ Confirmed live

| Feature | Note |
|---|---|
| Analog movement, analog look | |
| Fire, ADS (true hold-to-aim), Reload | A real x64-only regression (an early-return meant to skip a no-op write instead silently disabled most controls whenever the stick was centered) was found and fixed 2026-09-13 |
| Melee, Lethal, Tactical, Jump, Interact, Jump auto-stand | |
| Weapon switch (Y) | |
| Crouch/Prone (tap vs. hold), Sprint (real kbutton) | |
| Pause menu open/close | Multiple real bugs found and fixed since 2026-09-14 (Start wrongly blocked after unpause, B firing a second unwanted ESC, gameplay controls no-op'ing correctly while a menu is up and for 300-400ms after it closes) — this whole interaction area has had a full week of live-test hardening |
| D-pad actionslot (all four directions), D-pad Left's squadmate-call-in | |
| Survival ready-up | Full prompt replacement (real glyph + "Hold ... to ready up: NN" text via the client hudelem draw hook), not just the underlying mechanism — found and shipped 2026-09-19/21, correcting this file's own earlier "mechanism only" framing |
| Hold Breath (L3 while ADS'd, sniper-class) | |
| Predator Missile launch and post-fire guidance (Survival buy-station) | Guidance fixed 2026-09-22 (issue #30) — never worked on either architecture before this. Filed as "good enough," not fully polished; further killstreak/mounted-weapon feel refinement is deferred to a future bulk pass |
| DPV (Hunter Killer)/Goalpost mortar/Goalpost M2 turret aiming | Never worked on either architecture before, real shared root cause found and fixed 2026-09-14 |
| AC-130 zoom-aware look sensitivity | |
| Cutscene-skip audio (controller Start) | Fixed on both `-x86` and `-x64` 2026-09-14 |
| Campaign QTE/scripted-sequence button presses (e.g. the "Dust to Dust" elevator/chopper jump) | Real synthetic-keypress fix, same technique already proven for Survival ready-up |
| Motion blur | Real x64 trigger hook found 2026-09-13; a stepped-ghosting artifact was later fixed 2026-09-21 (8-tap → 24-tap bilinear) |
| Internal render scale (SP and MP) | ⚠ Safe above 100% only up to a point that is NOT one fixed number — see the warning under [Known gaps](#known-gaps) |
| Native controller menu/UI navigation | Main menu, pause, buy-stations |
| Buy-station / use-prompt glyph substitution | Structural template match ("Hold/Press ^N key ^7"), shipped 2026-09-21 |
| Glyph-icon substitution: Mantle, Pickup/Swap/Pickup-health, Throwback, Reload/low-ammo, five menu corner hints | Mod-wide 100ms hold + 50ms fade added 2026-09-22 to stop flicker; drawn only on the visible back-buffer pass (an earlier bug re-rasterised text at a different scale on offscreen blur passes) |
| "Needs a click/input at launch," real root cause | Genuinely a family of three separate native bugs (stuck kbuttons from a stale internal table, an unseeded mouse-delta baseline, and a missing message-queue-routed input event), each found via full decompile and fixed 2026-09-16/17, replacing the old 2026-09-04 pause/unpause automation workaround entirely. User-confirmed "seamless," including a bonus fix for a long-standing mission-restart version of the same bug |
| `[Video] FramePacingEnabled`, `WaitCoalescingEnabled`, `IwdReadAccelEnabled` | Three techniques ported from `legoliamneeson/MW3_Standalone_D3D9_Project`, credited. Confirmed live 2026-09-21; default on. Two parts of wait coalescing (the render thread's `WaitForSingleObject(1)` and the archive worker's priority restore) never resolved their call sites until 2026-12-08, so that test covered only the two `Sleep(1)` polls |
| F4 `ai_disableSpawn` debug toggle | Fixed 2026-09-21 (was a silent no-op — the dvar setter drops writes off the main thread; now queued to the gameplay tick) |
| Highlighted-item A-glyph (menu list navigation) and the F2/F3 glyph-position editor | |
| Custom mouse cursor overlay | A real gap (not showing at the true main menu specifically) was found and fixed 2026-09-14 |
| Auto-Mantle (while sprinting) — ships off by default | |
| Back (scoreboard, `+scores` key-synthesis) — correctly confirmed as a no-op in SP | |
| ADS zoom-aware look-slowdown (`AdsSlowdownStrength`/`Baseline`/close-range taper) | |

#### 🟠 One known remaining visual bug

The pause-menu **Back glyph still flickers**. It's drawn from a stored
position every frame (rather than the flickering native draw) specifically
to fix this, and buy-station Back uses a separate native-template-match path
— both went through several iterations 2026-09-21/22 — but a residual
flicker is still present as of the latest build. Purely cosmetic (Back still
works), tracked for a follow-up pass.

#### 🟡 Build-verified, awaiting live confirmation

| Feature | Note |
|---|---|
| Plugin API | Loader, hook/memory access |
| DualSense gyro-aim | Preview/WIP, same status as `-x86`, needs real hardware to test |
| FSR sharpening | Runs without crashing; not yet confirmed to produce its real visible effect the way `-x86` was |
| `[General] DisableControllerInput` ("K+M safe mode") | Hot-reloadable toggle disabling all controller/mod-side input injection while keeping every visual-enhancement feature working, shipped 2026-09-16 |
| First-launch welcome modal, launch toast, dev-build watermark | Informational/cosmetic, shipped 2026-09-22 |
| In-game update check and version status (`versions.json`) | Unreleased; tested outside the game, not yet in game |

*(The Custom Options screen's vanilla-setting tabs and AC-130 gun-type switching are genuinely-open gaps, not "verified and awaiting a live test" — see [Known gaps](#known-gaps).)*

### Known gaps

These are honestly documented as not-yet-implemented, not hidden bugs. A
**complete, systematic audit against every `-x86` feature is done** — see
[`re_notes/x64_feature_parity_audit.md`](re_notes/x64_feature_parity_audit.md)
for the full 68-item table (documentation-sourced plus a follow-up
git-history sweep) — this section lists only what's still genuinely open;
anything resolved since a prior pass has been moved up into
[What works right now](#what-works-right-now) rather than left here.

Sorted by priority — highest-impact/most-blocking first. Click a row for the
full investigation trail; nothing below has been trimmed, just moved out of
the main flow.

| # | Gap | Priority | Current status |
|---|---|---|---|
| 1 | ✔ **Internal render scale's disproportionate cost — FOUND AND FIXED (2026-09-26)** | ✅ Resolved | The real root cause was a render-scale-coupled blur/downsample loop (nicknamed "the 67 bug"), not a fixed engine limit. `PauseBlurStepCap` and `LiveBlurStepCap` (both on by default) fixed it — a real, confirmed ~3.3x FPS improvement at 250% on this project's own hardest test case, no visual regression. See full detail below |
| 2 | ⚠ **Rare black screen or crash around a display-mode switch or launch** | 🔴 High | Traced deep into a real native engine mechanism (a shared, fixed-size file-handle table this mod's own texture-upscale-cache feature likely leaks a slot from under heavy play) — not yet fully confirmed or fixed. **If you hit a black screen, just restart the game — up to 2 times if needed.** Doesn't affect your save or settings. See `re_notes/known_issues_x64.md` issue #12 |
| 3 | Pause-menu Back glyph flicker | 🟠 Medium | Cosmetic only — Back still works. Drawn from a stored position specifically to fix this, plus a separate native-template-match path for buy-station Back; several iterations landed 2026-09-21/22 but a residual flicker remains |
| 4 | Sentry/turret-placement and Campaign QTE prompt **text** | 🟠 Medium | Mechanism works — the on-screen prompt itself still renders native. Buy-station and Survival ready-up's own prompt text are both now fully replaced (see [What works](#what-works-right-now)); this is what's left. Blocked on a genuinely unresolved native offset |
| 5 | ✔ **OpenAssetTools `Unlinker` (dev tooling)** | ✅ Resolved | Rebased onto GuilhermeLobr's MW3 x64 fork (2026-12-07): 152 of 153 English zones load, including `common_survival`, `common` and `hamburg`; GSC decompile is built in |
| 6 | AC-130 gun-type switching (105/40/25mm) | 🟡 Low | Confirmed GSC/data-driven with no native hook point; correctly left unfixed rather than guessed at |
| 7 | Custom Options screen's vanilla-setting data layer (7/9 tabs) | 🟡 Low — deliberately deferred | INI config already covers everything this mod itself needs |
| 8 | Back's `+scores` scoreboard | 🟢 Low | Real gap, but a confirmed no-op in SP/Survival on every platform; matters once MP ships |
| 9 | SMAA edge smoothing | 🟢 Low — parked 2026-09-21 | Implemented but off by default and not viable yet: even a plain capture-and-redraw with no SMAA math looked worse than off and cost far more frame time, so the shared capture/redraw path is suspect independent of the SMAA shaders. See `re_notes/known_issues_x64.md` issue #2 for the staged AA/renderer roadmap |

<details>
<summary><b>1. Internal render scale's disproportionate cost — found and fixed (2026-09-26)</b> — full detail</summary>

`InternalRenderScalePercent` (the visual-enhancement suite's supersampling/
downsampling override) defaults to 100% and never clamps or restricts what
you set it to — it's uncapped by design (see issue #88). A real, severe,
sustained stutter tied to pushing this well above 100% was investigated
across two separate sessions (2026-09-23, then 2026-09-26) and the actual
root cause has now been found and fixed — it was never a fixed native
engine limit.

**The real root cause ("the 67 bug"):** a render-scale-coupled
blur/downsample loop (`FUN_14018eec0`) whose iteration count scales
directly with `InternalRenderScalePercent`. This loop runs unconditionally
every frame — including in the pause menu, where the actual visual result
it produces is largely redundant with the pause menu's own separate
Gaussian blur over the dimmed viewport — and its cost is what map-to-map
and mode-to-mode variance in the earlier investigation was actually
tracking, not a fixed hardware ceiling.

**The fix**, shipped 2026-09-26 as two related config options:
- **`PauseBlurStepCap`** (default **ON**, `[Video]`) — caps this loop's
  iteration count while the pause menu is open, where the extra work was
  pure waste. **Live-confirmed a full reversal of the pause-menu lag
  regression** — pause FPS went from 24 to over 80 on this project's own
  hardest test map, with no visible visual change (the pause menu's own
  existing blur already covers it).
- **`LiveBlurStepCap`** (on by default at `3`, `[Experimental]`) — caps the
  same loop during live gameplay. **Live-confirmed a ~3.3x FPS
  improvement** at 250% render scale on the hardest tested map (from a
  low, barely-playable framerate to 85 FPS), with no observed visual
  regression. Together, these two fixes collapsed the map-to-map FPS
  variance this setting used to produce from roughly 69% down to roughly
  18%, and playable framerates (60-90 FPS) are now achievable at 250% on
  1440p — about 25x the original game's own internal 720p base render
  resolution.

**Practical guidance now**: both caps are on by default and need no
action. `LiveBlurStepCap` is a real quality/performance trade-off value
(not a universal safe number): if shadows or ambient occlusion look
different during gameplay, raise it, or set it to `0` to turn it off.
Test it in the mode/map you actually play. See `re_notes/known_issues_x64.md`
issue #4 for the complete investigation trail, including "THE 67 BUG" and
"THE FIX" sections with the full live-test evidence.

</details>

<details>
<summary><b>2. Pause-menu Back glyph flicker</b> — full detail</summary>

This went through heavy iteration 2026-09-21/22: hardcoding the pause Back
glyph's position and drawing it from that stored value every frame (instead
of the flickering native draw) was the fix that actually stuck for the
pause menu specifically; buy-station Back went the other way — after a
hardcoded-position attempt was tried and reverted, it settled back on the
native-driven, template-text-matched approach ("Back matched by template
text at any row, drawn at the native position"), matching `-x86`'s own
original design. A mod-wide 100ms hold + 50ms fade for every hint glyph
(gameplay and menu) was also added 2026-09-22 specifically to smooth over
gaps in native-draw detection. Despite all of this, a residual flicker on
the pause-menu Back glyph specifically is still present as of the latest
build — purely cosmetic, Back still functions correctly either way.

</details>

<details>
<summary><b>3. Sentry/turret-placement and Campaign QTE prompt text</b> — full detail</summary>

Survival's ready-up prompt and the buy-station use-prompt are both now
fully replaced with real glyph + text (2026-09-19/21, via the client
hudelem draw hook `FUN_140046a30` and a structural "Hold/Press ^N key ^7"
template match respectively). What's left — sentry/turret placement and
Campaign QTE prompts — is blocked on the same genuinely unconfirmed
`Font_s`/`fontName` offset that blocked ready-up until its own hudelem
route was found (neither has a known reference-key template even on
`-x86`; a dedicated investigation tried to independently confirm this
offset via decompile and could not — a real negative result, not a skipped
step, see `re_notes/x64_migration/drawtext_hook_x64.md`'s "Stage (d)").
Sentry-Place's own reference string wasn't found anywhere in the x64 binary
either.

Separately: on-screen alignment for the glyph-icon categories (Mantle,
Pickup/Swap/Pickup-health, Throwback, Reload/low-ammo, five menu corner
hints, buy-station, pause-menu Back) is unverified beyond the ones
explicitly live-tested — no pixel-tuning nudges were ported for the rest
yet, and the Special-Ops/Friends-list suppression logic (a faithful port of
`-x86`'s own v4 sticky-state algorithm, which itself took four iterations
to get right) has never been fully live-exercised on x64.

</details>

<details>
<summary><b>4. OpenAssetTools Unlinker (dev tooling)</b> — resolved</summary>

The 2026-09-03 x64 recompile left OpenAssetTools unable to load current retail
zones. This project's own fork got 83 of the 153 English zones loading, but the
remaining failures (block overflows and out-of-range offsets) all traced back to
one wrong assumption: x64 zones store 8-byte pointers but keep the x86 alignment
of 4, and zone offsets keep their 32-bit encoding.

`tools/iw5oat` is now based on [GuilhermeLobr's MW3 x64 branch](https://github.com/GuilhermeLobr/OpenAssetTools-X64-IW5-IW4x/tree/mw3-x64-support)
(2026-12-07), which models that layout correctly. Measured on this install:
152 of 153 zones load (the one failure, `roundtrip.ff`, is a leftover test file),
and `common_survival.ff` dumps 1,060 images, 2,564 glTF models and 100 decompiled
GSC scripts with no errors. See `re_notes/x64_migration/fastfile_format_research.md`
§5.49 for the comparison.

</details>

<details>
<summary><b>5. AC-130 gun-type switching</b> — full detail</summary>

Investigated in depth 2026-09-14 — a whole-binary native string sweep
confirmed this is entirely GSC/data-driven with zero native dispatch case
to hook, and a public MP-only GSC reference couldn't be confirmed to match
Campaign/Spec-Ops's own actual mechanism. Correctly left unfixed rather
than guessed at against an already-working, live-confirmed feature this
session had no way to verify a change against. See
`re_notes/known_issues.md` issue #40.

</details>

<details>
<summary><b>6. Custom Options screen's vanilla-setting data layer</b> — full detail</summary>

The custom Options screen's real vanilla-setting tabs
(Look/Video/Audio/Voice/Advanced Video/Movement/Actions) are silently
non-functional on x64, found 2026-09-13. The screen itself opens,
navigates, and responds to mouse clicks correctly — the UI shell is
genuinely shared, arch-neutral code — but every value shown on those 7 tabs
is a stub (dvar reads and keybind reads both return nothing on x64) and
every edit is silently discarded (dvar and keybind writes are explicit
no-ops on x64, added 2026-09-04 to stop a real x86-only crash risk, never
replaced with a working x64 path). Nothing in the UI indicates this. Only
the Controller tab and the Custom Binds tab (both backed by this mod's own
config, not real game settings) actually work. See
`re_notes/x64_feature_parity_audit.md` row #64 for the full trace.

**Update, v0.0.3-x64**: the dvar half is closed in code. Dvar reads now
return real values, and writes go through the new x64 dvar write path
(`dvar_write_x64.cpp`; Campaign/Survival only, build-verified, not yet
live-confirmed). Keybind reads/writes and localized-string lookups are
still x86-only, so the keybind-backed settings remain stubs until those
are ported too.

**Lower priority than it first looked**: this whole screen never actually
finished maturing on `-x86` either (confirmed 2026-09-14 against
`legacy-x86-docs/PATCHNOTES.md` — shipped v0.3.1 as explicit preview/WIP,
off by default, and never once mentioned again as graduating past that all
the way through v0.3.5). x64's specific gap (the data layer, not the UI) is
real and worth closing eventually, but it isn't "behind a finished x86
feature" — neither line ever finished it. **Deferred, 2026-09-14 (direct
decision): explicitly NOT a priority for this release.** The INI config
(`mw3ncp_config.ini`) is a reliable, already-working settings path for
everything this mod itself controls; the custom Options screen's remaining
value is only for real VANILLA game settings, a real but genuinely
lower-value target. Not planned again until a later pass, well past the
current `-x64` parity push.

</details>

<details>
<summary><b>7. Back's `+scores` scoreboard</b> — full detail</summary>

Ported (build-verified, not yet live-tested), but this was never a real
functionality gap — confirmed live on `-x86`, including direct testimony
from actual Xbox 360 console play, that this bind is a genuine no-op in
Campaign/Survival on every platform (no scoreboard UI exists there at all).
It'll have real value once Back is wired up in Multiplayer, where a scoreboard
genuinely exists.

</details>

<details>
<summary><b>8. SMAA edge smoothing</b> — full detail</summary>

MW3 (2011) ships no working AA (the render target reports zero MSAA
samples). SMAA 1x (three passes — edge detect, blend weights via area/search
lookup textures, neighborhood blend — from the MIT-licensed iryoku reference,
credited in `LICENSE`/`README.md`) was implemented and shipped 2026-09-21,
off by default. A real bug (the blend-weight pass reading the area texture
from the wrong channels — HLSL selects `.ra`, the upload used `.rg`) was
found and fixed the same day, but even after that fix, `SmaaDebugView=3` (a
plain capture-and-redraw with no SMAA math at all) still looked worse than
off and cost far more frame time than expected — meaning the shared
capture/redraw path the full-screen passes share (also used by motion blur
and FSR) is itself suspect, independent of the SMAA shaders. **Parked**
until that's understood; not viable to ship as default-on yet. A simpler
FXAA-style pass was built the same day and removed again before release,
because it blurred the whole frame at every setting. Full staged roadmap (temporal
upscalers, path tracing, a DX12/Vulkan translation layer) in
`re_notes/known_issues_x64.md` issue #2.

</details>

Full detail, investigation trails, and current status on every item:
[`re_notes/known_issues_x64.md`](re_notes/known_issues_x64.md) and
[`re_notes/x64_feature_parity_audit.md`](re_notes/x64_feature_parity_audit.md).

## How it works

### The three parts

| Part | File in the game folder | Source | What it does | Depends on |
|---|---|---|---|---|
| **Loader** | `d3d9.dll` | [`loader/`](loader/) | The file the game loads. Passes every Direct3D 9 call through to the real one, hosts the [plugin API](PLUGIN_API.md), reads [`versions.json`](versions.json) to show this version's status and offer updates, and loads the other two parts | Nothing |
| **NCP** (the mod) | `plugins\mw32011ncp.dll` | [`proxy_d3d9/`](proxy_d3d9/) | Controller support, the visual and performance features, controller glyphs and on-screen messages, and `mw3ncp_config.ini`. Chooses which real renderer the game gets: Vulkan through DXVK, or the system Direct3D 9 | The loader |
| **NSP** (netcode security) | `plugins\mw32011nsp_security.dll` | [`security/`](security/) | Patches the base game's netcode vulnerabilities, in every mode | The loader, as a plugin |

- **NCP and NSP don't depend on each other.** Remove NCP and the security fixes still run; remove NSP and the mod still works. With both removed, the loader just passes the game's graphics calls through (and still checks for updates).
- **Load order:** the game loads `d3d9.dll` → the loader finishes any update installed last session → loads NCP → loads NSP (always) and any third-party plugins (only with `[Plugins] Enabled=1`) → checks for updates in the background.
- **Logs:** the loader writes `ncp_loader.log`; NCP writes `proxy_d3d9.log`, and NSP's lines go there too (or to `ncp_loader.log` when NCP isn't installed).
- **Which releases have this layout:** the release after `v0.0.4-x64` onward. In `v0.0.4-x64` and earlier, the loader and NCP are one `d3d9.dll` and NSP is the only plugin (included in the zip from `v0.0.4-x64`). The frozen `v0.3.5-x86` Legacy build is a single `d3d9.dll` with no NSP.

### Techniques

- **Injection**: the game loads `d3d9.dll` from its own folder before the
  system one (standard Windows DLL search order), so the loader gets code
  execution with no external injector, and forwards every real export through
  untouched.
- **Updates and version status**: [`versions.json`](versions.json) lists every
  release and its status. A workflow regenerates it from the Releases list and
  the hand-edited [`release_policy.json`](release_policy.json); the loader reads
  it at startup to show the running version's status and offer newer releases,
  which it checks against GitHub's SHA-256 and installs for the next launch.
- **Controller input**: this project links XInput itself (the game never
  did) and hooks the engine's own per-frame usercmd-build function to feed
  movement/look/buttons in natively — not synthesized keypresses.
- **Visual enhancements**: hook the engine's own render pipeline (`EndScene`/
  `Reset`) and post-process ahead of/after the native draw, or write directly
  to real, already-registered engine dvars — never a separate overlay
  renderer. (The dvar-write path specifically is currently broken on x64 —
  see [Known gaps](#known-gaps) issue #6 in `known_issues_x64.md`; render
  scale/motion blur/FSR use the D3D9-hook path instead and are unaffected.)
- **Netcode security fixes**: hook the game's own real network-message-
  parsing functions directly, validating/clamping attacker-controlled data
  to a known-safe size *before* the vulnerable original code runs — see
  [`security/`](security/) for the full technique.
- **Hook targets are found via runtime signature scanning** across every
  component — a wildcarded byte-pattern scan against the game's own main
  module, resolved once at process startup and cached for the session, not
  a continuous re-scan loop.
- **No OS-level input emulation**, with a small number of explicitly scoped,
  documented exceptions where no native trigger could be found after an
  exhaustive search — see [`CONTRIBUTING.md`](CONTRIBUTING.md).
- **`iw5sp.exe` (Campaign/Survival) and `iw5mp.exe` (Multiplayer) are
  treated as independent reverse-engineering efforts** — a fix or signature
  found in one is never assumed to carry over to the other. See
  [Multiplayer](#multiplayer) below for that binary's own status.

Full technical trail (every function found, every dead end ruled out):
[`re_notes/known_issues_x64.md`](re_notes/known_issues_x64.md) and
[`re_notes/x64_migration/README.md`](re_notes/x64_migration/README.md).

## Repository structure — nested components

The three shipped parts build from [`loader/`](loader/), [`proxy_d3d9/`](proxy_d3d9/)
and [`security/`](security/) (see [How it works](#how-it-works)).

This isn't one flat codebase. Two real, separate git histories are merged
into specific subdirectories here, each via a history-preserving
`git subtree` (not a fresh copy, not a submodule) — each one's own original
commit history is fully intact and browsable in place, and each is under
its **own** license, distinct from this repo's own root one.

| Path | What it is | Why it's here | Status | License |
|---|---|---|---|---|
| [`security/`](security/) | This project's own netcode-security-patch component — originally the separate `MW32011NSP` repo, absorbed 2026-09-12 | Finds and fixes real, exploitable vulnerabilities in MW3's own base-game netcode — Steam's VAC doesn't cover packet-level attacks from a malicious server/peer, a real gap this closes. Ships built into the mod by default (see [Security](#security-netcode-vulnerability-patches) below) | 4 of 4 confirmed vulnerabilities resolved (3 fixed, 1 already safe) | This repo's own permissive license, plus one extra responsible-disclosure clause — see [`security/LICENSE`](security/LICENSE) |
| [`tools/iw5oat/`](tools/iw5oat/) | A fork of [OpenAssetTools](https://github.com/Laupetin/OpenAssetTools), the third-party CoD modding-tool suite, based on [GuilhermeLobr's MW3 x64 branch](https://github.com/GuilhermeLobr/OpenAssetTools-X64-IW5-IW4x/tree/mw3-x64-support) since 2026-12-07 | The 2026-09-03 x64 recompile changed the zone format, and upstream OpenAssetTools does not read 64-bit MW3 zones yet (upstream draft PR #1078 is adding it). This project needs zone extraction for GSC-first reverse engineering and the texture work. **Developer/research tooling only, never shipped to players**, not part of the mod's own `d3d9.dll` | 152 of 153 zones in `zone/english` load (the one failure, `roundtrip.ff`, is a leftover test file, not a game zone); images, models and decompiled GSC dump cleanly | **GNU GPLv3**, NOT this repo's own license; see [`tools/iw5oat/LICENSE`](tools/iw5oat/LICENSE) and this repo's own [`LICENSE`](LICENSE)'s "Third-party components" section |

Each has its own README with the full story — [`security/README.md`](security/README.md)
and [`tools/iw5oat/README.md`](tools/iw5oat/README.md).

## Multiplayer

`iw5mp.exe` is a separate binary from `iw5sp.exe` and is reverse-engineered
on its own: no address or signature from Campaign/Survival carries over, and
each Multiplayer hook is verified against `iw5mp.exe` before it ships.

**What runs in Multiplayer today:**

| Feature | Since | Status |
|---|---|---|
| Controller menu navigation (D-pad + A/B, B to go back) | `v0.0.3-x64` | Live-confirmed |
| Performance fixes (blur-step caps, occlusion LOD fix and others) | `v0.0.3-x64` | Live-confirmed |
| Render scale (`InternalRenderScalePercent`) | `v0.0.2-x64` | Live-confirmed; see the caution below |
| Controller Sprint, Hold Breath, auto-stand on Sprint | `v0.0.4-x64` | Build-verified, not yet live-tested |
| Netcode security fixes | `v0.0.4-x64` (first x64 zip with the plugin) | Confirmed installing in live logs; never tested against a real attack |

**Not yet in Multiplayer:** controller movement, aiming, firing and the other
in-game actions (use keyboard/mouse for these), Vulkan/DLSS, motion blur and
FSR. Motion blur and FSR need a safety-gate signature that doesn't resolve
under `iw5mp.exe` yet. Vulkan/DLSS stay Campaign/Survival-only until
Multiplayer-specific VAC research is done.

**Method and VAC.** Multiplayer uses the same input-remapping method as
Campaign/Survival: engine-function hooks plus XInput, writing to the game's
own input structures, never reading live gameplay-entity memory. VAC is
active on `iw5mp.exe`, and that risk is real even though no user of this mod
has reported a ban. Every Multiplayer launch shows a notice saying so, and
using the mod in Multiplayer means accepting that risk. Static research
progress is tracked in [`re_notes/iw5mp_x64.md`](re_notes/iw5mp_x64.md).

**Parity standard (2026-09-15, until beta)**: since Multiplayer never gates
a release, it's explicitly allowed to lag Campaign/Survival by **2-4
releases** through the `v0.4.0-x64` beta milestone — MP doesn't need to
ship every SP-era feature/fix in lockstep, just stay within that bounded
window. This is deliberate, not neglect: real, tracked static RE progress
continues in parallel (`re_notes/iw5mp_x64.md`) specifically so MP doesn't
repeat the `-x86` line's own history of stalling out entirely. This
standard is explicitly conditional — if Campaign/Survival itself reaches
full completion (in controller-support and original-scope terms) before
`v0.4.0-x64` ships, it'll be revisited rather than mechanically applied to
a finished target.

**Render scale caution.** The same render scale that is clean in Campaign/Survival can stutter constantly in Multiplayer: a live test at 200% that was fine in SP stuttered all the time in MP. See the [Known gaps](#known-gaps) warning.

## Compatibility

Built and verified only against retail Steam MW3. See the
[wiki Compatibility page](../../wiki/Compatibility) for the full
per-client/per-mission breakdown.

**⚠ Do not use this with Plutonium multiplayer.** Plutonium's own anti-cheat
is confirmed to ban DLL injection and memory access — a 7-day ban on first
offense, permanent after. This project's entire architecture (a proxy
`d3d9.dll`, function hooking) is exactly what that system is built to catch,
regardless of this being input-only rather than a gameplay cheat. This is a
real, confirmed risk, not theoretical. Supported: retail Steam
Campaign/Survival only.

### Support policy

Steam retail only. The `-x86` line is frozen: its final build,
`v0.3.5-x86`, is available as an unsupported **Legacy** release for the
pre-2026-09-03 32-bit game and gets no updates. Cracked or pirated copies are
never supported on either architecture. Full
statement, kept current in one place: [`LTS_POLICY.md`](LTS_POLICY.md#support-scope).

## Installation

1. Requires a legitimate copy of Call of Duty: Modern Warfare 3 (2011) on
   Steam.
2. Drop `d3d9.dll` (and its companion files) **and the `plugins` folder**
   into the game's install directory, alongside `iw5sp.exe`. The `plugins`
   folder holds the netcode security fixes (and, from the next release, the
   mod itself; see [the three parts](#the-three-parts)).
3. Launch the game normally — the mod loads automatically, no separate
   injector needed.
4. Configuration lives in `mw3ncp_config.ini`, generated on first launch next
   to the DLL. See the [wiki Configuration page](../../wiki/Configuration)
   for every available key.

Download the latest `v0.0.4-x64` release from this repo's
[Releases page](../../releases/latest) or [Nexus Mods](https://www.nexusmods.com/callofdutymodernwarfare3/mods/29)
— both ship the same zip (`d3d9.dll` + `plugins\mw32011nsp_security.dll` +
`LICENSE` + `PATCHNOTES.md` + a short `README.txt`). From the next release on, the
mod itself also lives in the `plugins` folder (`plugins\mw32011ncp.dll`, with
`d3d9.dll` as a small loader), and the game checks for updates when it starts:
it shows your version's status (Latest, LTS, Supported, Archived) and offers a
newer release, which installs itself and loads the next time you start the
game. `[General] CheckForUpdates=0` turns that off. Building from source requires Windows, MSVC (Visual Studio
Build Tools or Community with the Windows 10 SDK), and MSBuild; see
[`CONTRIBUTING.md`](CONTRIBUTING.md) for the full build/RE-tooling setup.

## Security: netcode vulnerability patches

[`security/`](security/) — same reverse-engineering methodology and
proxy-DLL injection technique as the rest of this repo, finding and fixing
real, exploitable vulnerabilities in MW3's own netcode. It exists because
Steam's VAC doesn't cover packet-level attacks from a malicious server or
peer — a real gap for anyone playing Multiplayer or Spec-Ops/Survival co-op,
and the reason this component exists at all. **Complete, end to end — all 4
confirmed vulnerabilities are now resolved** (3 fixed, 1 confirmed already
safe). 2 of the 3 active fixes are independently confirmed firing against
real MP traffic; the third (SP/Spec-Ops P2P) is build-verified and resolves
correctly live, just not yet observed against a real P2P session — none
have been tested against an actual malicious packet, since that can't
safely be simulated. See [`security/README.md`](security/README.md) for the
full findings table and current fix status.

**A patch to the native install, not a separate client.** This ships as a
proxy DLL sitting next to the exact same official `iw5sp.exe`/`iw5mp.exe`
Steam already installs — same executable, same Steam launch, same native
matchmaking/P2P infrastructure, same players. Nothing about switching to a
different platform or backend (contrast third-party clients like
Plutonium, which steer players onto an entirely separate server
infrastructure instead of patching the vulnerable code directly). **One
real limitation worth being explicit about**: this only protects players
who actually have this mod installed. It patches the running process in
memory, not Activision's own shipped game files — a vanilla, unmodified
Steam install of MW3 is still exactly as vulnerable as before. Full
technical detail on all four findings has been submitted to Activision
through their official disclosure channel; only they can actually fix the
real binary for every player, modded or not.

**Originally a separate sibling repo (`MW32011NSP`), absorbed into this
one 2026-09-12** as part of the redefinition described at the top of this
file — its full commit history, including the original vendor
security-disclosure record submitted to Activision, carried over intact via
a `git subtree` merge, not a fresh copy. The former `github.com/k8se10/
MW32011NSP` repo is now archived as a read-only pointer to this location;
nothing there was lost, just superseded. Full decision record: `CLAUDE.md`'s
2026-09-12 Version Timeline entry.

This mod ships `security/`'s fixes **on by default** as NSP, the third of
its [three parts](#the-three-parts): a small, explicit "greenlit" allowlist in
the loader's plugin host (`loader/src/plugin_host.cpp`; in `v0.0.4-x64` and
earlier, the mod's own `plugin_loader.cpp`) auto-loads the security-fix plugin (built from
[`security/tools/ncp_plugin_netcode_fixes/`](security/tools/ncp_plugin_netcode_fixes/))
without requiring the normal third-party-plugin opt-in
(`[Plugins] Enabled=1`) — see [`PLUGIN_API.md`](PLUGIN_API.md) for the full
design. `security/` also still builds its own standalone DLL
([`security/proxy_d3d9/`](security/proxy_d3d9/)) for anyone who wants the
netcode fixes without the rest of this mod.

## Contributing

Contributions are welcome — see [`CONTRIBUTING.md`](CONTRIBUTING.md) for the
ground rules and [`CODE_STANDARDS.md`](CODE_STANDARDS.md) for the
production-ready bar every change is held to. Contributing to the security
component specifically? It has its own
[`security/CONTRIBUTING.md`](security/CONTRIBUTING.md) and
[`security/CODE_STANDARDS.md`](security/CODE_STANDARDS.md), extending the
root versions with responsible-disclosure requirements. See
[`PLUGIN_API.md`](PLUGIN_API.md) if you want to extend the mod (or write a
sub-mod for the game itself) without touching this repo's own source.

## Credits

This project vendors and links the following third-party library:

- **[MinHook](https://github.com/TsudaKageyu/minhook)**
  (`proxy_d3d9/third_party/minhook/`) — Copyright (C) 2009-2017 Tsuda
  Kageyu. BSD 2-Clause-style license (see
  `proxy_d3d9/third_party/minhook/LICENSE.txt`). Used for all API hooking
  (vtable and inline detours) in the proxy DLL.
- **Hacker Disassembler Engine (HDE) 32/64 C**, bundled with MinHook —
  Copyright (c) 2008-2009, Vyacheslav Patkov. Same style of license (see the
  same `LICENSE.txt`).
- **[DXVK](https://github.com/doitsujin/dxvk)** (`proxy_d3d9/third_party/dxvk/`,
  v3.1.1) — Copyright (c) 2017 Philip Rebohle and contributors, zlib/libpng
  license (see `proxy_d3d9/third_party/dxvk/LICENSE.txt`). A real, independently-
  maintained D3D9-to-Vulkan translation layer, powering the default-on, SP-only
  `[Video] GraphicsApi=Vulkan` mode (2026-09-26, following a real live-confirmed
  track record — LegacyD3D9 remains fully supported and selectable) this
  project uses to unlock native NVIDIA
  Streamline/DLSS integration — see `re_notes/x64_migration/vulkan_dlss_pipeline_research.md`
  for the full research and architecture behind this feature. Native-Windows use
  of DXVK is real but explicitly unofficial per the upstream project's own docs;
  this mod loads it directly (not layered under ReShade or any other framework)
  the same way this project already hooks the real system `d3d9.dll`.
- **[NVIDIA Streamline](https://github.com/NVIDIAGameWorks/Streamline)**
  (`proxy_d3d9/third_party/streamline/`) — Copyright (c) 2023 NVIDIA
  Corporation, MIT license (see
  `proxy_d3d9/third_party/streamline/license.txt`). Only the public SDK
  headers are committed here (not the source build system, sample code, or
  platform binaries). NVIDIA's compiled, signed runtime binaries (`sl.*.dll`,
  `nvngx_*.dll`) are not part of this project and are not covered by its
  license: they are governed by NVIDIA's own RTX SDKs License, redistributed
  unmodified in object-code form only, never committed to this repository,
  and licensed for use only on NVIDIA GPUs — see `LICENSE`'s "Third-party
  components" section. DLSS is an NVIDIA-GPU-only feature within the
  vendor-neutral `Vulkan` mode. See
  `re_notes/x64_migration/vulkan_dlss_pipeline_research.md` section 2.4 for
  the full licensing research and section 2 for the integration plan.
- **[RenderDoc](https://github.com/baldurk/renderdoc)** —
  `renderdoc_app.h` only (`proxy_d3d9/third_party/renderdoc/`), Copyright (c)
  2015-2026 Baldur Karlsson, MIT license. This is the official in-application
  API header for RenderDoc's real GPU frame-capture tool, letting the mod
  itself trigger a capture (F11, dev/RE tooling — see
  `re_notes/known_issues_x64.md` issue #4) without any external process
  attach. RenderDoc's own runtime (`renderdoc.dll`) is not vendored or
  bundled — it must be installed separately (free, renderdoc.org) for F11 to
  do anything; the mod degrades cleanly and logs clearly if it isn't found.

The x64 line's `[Video] FramePacingEnabled` frame-pacing limiter
(`proxy_d3d9/src/frame_pacing_x64.cpp`), `[Video] WaitCoalescingEnabled`
wait-coalescing/archive-priority-boost feature
(`proxy_d3d9/src/wait_coalescing_x64.cpp`), and `[Video] IwdReadAccelEnabled`
persistent `.iwd` archive read cache
(`proxy_d3d9/src/iwd_read_cache_x64.cpp`) port their algorithms from
**[legoliamneeson/MW3_Standalone_D3D9_Project](https://github.com/legoliamneeson/MW3_Standalone_D3D9_Project)**
(Copyright legoliamneeson) — that project's own README states no
redistribution license is asserted for the ported source; credited here per
its own attribution note.

The x64 line's `[Video] Smaa*` anti-aliasing passes are based on **SMAA** by
Jorge Jimenez, Jose I. Echevarria, Belen Masia, Fernando Navarro and Diego
Gutierrez (**[iryoku/smaa](https://github.com/iryoku/smaa)**, Copyright 2013,
MIT license) — reference shader, area and search lookup textures used with the
authors' license notice preserved.

This project also embeds **[Isotherm Sans](https://github.com/k8se10/isotherm-sans)**
(UI, Condensed, and Italic styles) as a private, in-process-only font — a
modernized derivative of [Manrope](https://github.com/sharanda/manrope)
(Copyright 2018 The Manrope Project Authors), SIL Open Font License 1.1 (see
`assets/fonts/IsothermSans-OFL.txt`).

Two further, larger components are absorbed as full nested repositories
(their own git history and license, each merged via a history-preserving
`git subtree`, not vendored as a plain library) — **[OpenAssetTools](https://github.com/Laupetin/OpenAssetTools)**
(`tools/iw5oat/`, GPLv3, based on [GuilhermeLobr's MW3 x64 fork](https://github.com/GuilhermeLobr/OpenAssetTools-X64-IW5-IW4x/tree/mw3-x64-support)) and this project's own former `MW32011NSP` sibling
project (`security/`, this repo's own license). See the
[Repository structure](#repository-structure--nested-components) section
above for the full story on each, and `LICENSE`'s own "Third-party
components" section for the complete, authoritative license list.

## Support this project

This is built and maintained entirely in spare time, at no cost to players —
no ads, no paywalled features, nothing ever sold (the license itself forbids
it, see below). If it's been useful to you, a donation is completely
optional but genuinely appreciated — it goes straight back into the time
this reverse-engineering work takes.

[![Support on Ko-fi](https://img.shields.io/badge/support-ko--fi-FF5E5B?logo=ko-fi&logoColor=white)](https://ko-fi.com/officialk8)

## License

The author's own code is released under a custom, permissive license —
see [`LICENSE`](LICENSE). Community and contributed code is under the BSD
2-Clause license unless its contributor chose otherwise, and never under
anything more restrictive than the author's license; third-party components
keep their own licenses. The source is fully open: free to use, modify, and
fork. The one restriction is that neither this project nor any
fork/derivative of it may ever be sold or charged for — it must stay free
for everyone. Because of that restriction, this license does not meet the
OSI's formal "open source" definition, which requires no limits on
commercial use. It does not grant any rights to Call of Duty: Modern
Warfare 3 itself — you need your own legitimate copy of the game to use this
project. `security/` has its own `LICENSE`, identical in substance with one
extra component-specific clause — see [`LICENSE`](LICENSE)'s own scope note
for exactly how the two relate.
