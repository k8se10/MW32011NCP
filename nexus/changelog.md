# Changelog

Condensed from `PATCHNOTES.md` in the source repo — see there for the full,
itemized detail behind each entry.

## v0.0.8-x64 — Alpha (2026-12-30) — Hotfix for v0.0.7-x64

The hotfix for `v0.0.7-x64`. Plugins were only called with render scale on, so with default settings the emote wheel never opened and add-ons never ran; they work with any settings now. All emotes play after a fresh download again (VI Emotes 2.0 changed its file format), the ready-up prompt in Survival is back, notices only listen while the game is in front, a controller that reconnects is found again without a restart, a closed menu no longer keeps the controls, and characters keep all their parts in full scenes. Updates and add-ons run to the end once you said yes. You are asked which emote packs you want, with their sizes, and a download that was cut off carries on. `v0.0.6-x64` stays the LTS.

## v0.0.7-x64 — Alpha (2026-12-27) — Built into the game

The last feature release of 2026, and a massive one. Button icons and all of NCP's settings are now drawn by the game itself, inside its own text and its own Options menu (**Options, NCP SETTINGS**). There is an emote wheel with music and a party mode (hold **B** in a level; the emotes are a separate download it offers first; not in Multiplayer), Vulkan in Multiplayer, a choice of graphics card, signed add-ons, which is how live events will reach you, and Plugin API 2. Controls work from the first second of a level without a click, crouch no longer gets stuck, and a rare crash during the intro video is fixed. From `v0.0.5-x64` or `v0.0.6-x64`, the game offers the update when it starts.

Also: much less memory on Vulkan, AI textures in packs that load faster, steadier ray tracing (still off by default), fix plugins for emergencies (FP1, FP2...), and Set as Default on the main screen. `v0.0.6-x64` stays the LTS.

## v0.0.6-x64 — Alpha (2026-12-10) — Hotfix for v0.0.5-x64

Hotfix for the texture cache builder: tools\TextureCacheBuilder.exe wrote its cache to tools\texture_upscale_cache\, a folder the mod never reads. It now uses the game folder. v0.0.5-x64 is archived.

**Update (2026-12-20):** v0.0.6-x64 is now the long-term support (LTS) release, and v0.0.4-x64 is archived. On v0.0.4-x64? Copy the whole v0.0.6-x64 zip over your game folder and keep your `mw3ncp_config.ini`.

## v0.0.5-x64 — Alpha (2026-12-10) — The graphics suite release

**A major release and the biggest graphical improvement to date, completing the graphical enhancement suite.**
Vulkan with NVIDIA DLSS/DLAA at any render scale, render scale, FSR sharpening and motion blur, **AI texture upscaling**
(opt-in, `TextureRenderRes`) with a parallel-loading cache, **curved surfaces** (preview) and a **depth-aware dust
pass** (beta, Dome). Ray-traced lighting is parked for v0.0.7-x64 and stays off.

**`NCPConfigurator.exe`** is a settings window with a Visual Enhancements page and Off/Light/Balanced/High/Ultra presets.

**In-game updates and version status.** The mod is now a small loader (`d3d9.dll`) plus `plugins\mw32011ncp.dll` and the
security plugin. It checks for new releases at startup and shows whether you're on Latest, LTS, Supported or Archived.
Updating *from* v0.0.4-x64 is a manual copy because of the new layout.

**Controller:** buttons now press the game's real binds, hold-Y ready-up survives rebinding, no more input leaking
into menus, vibration only for controller play. **Hardening:** a large crash, freeze and stutter pass, and all
diagnostics and developer tools are now off by default (gameplay stutter from diagnostic logging is gone).

*Archived 2026-12-10: replaced by v0.0.6-x64.*

## v0.0.4-x64 — Alpha (2026-12-07) — Stability release

*Archived 2026-12-20: no longer offered for download. Update to v0.0.6-x64.*

**Launch crashes fixed for good.** At boot, the mod writes several log lines
into fixed-size buffers with `sprintf_s`, which kills the process if a line
doesn't fit. That stopped the game starting six separate times, including
the "won't start" reports on v0.0.3-x64. Every `sprintf_s` in the mod now
truncates instead of crashing.

**Close-up shadows fixed.** `SkipRedundantShadowActivation` is now off by
default, and existing configs are reset to `0` once. Set it back to `1` if
you prefer the extra FPS over close-up shadow quality.

**The netcode security fixes are actually in the download now.** They live
in `plugins\mw32011nsp_security.dll`, which no earlier x64 zip included.
Copy the `plugins` folder into the game folder along with `d3d9.dll`.

AI texture upscaling is unfinished and stays off; leave `TextureRenderRes`
at `1`. *Corrected 2026-12-12: this entry previously claimed Multiplayer
Sprint/Hold Breath/auto-stand shipped here — the install call for those
hooks was never restored after being held back over a movement jitter
bug, so that was never true. Multiplayer still has menu navigation only.*

## v0.0.3-x64 — Alpha (2026-09-27)

The biggest release in this project's history.

**Native Vulkan rendering and NVIDIA DLSS/DLAA.** Campaign/Survival now
render through Vulkan by default, using this project's own bundled DXVK
fork (built into `d3d9.dll`, nothing extra to install; set
`GraphicsApi=LegacyD3D9` for the old path, and Multiplayer always uses
D3D9). On top of it, DLSS/DLAA via NVIDIA Streamline is working end to end
as an opt-in for RTX GPUs (`StreamlineEnabled=1`), including above 100%
render scale, where it switches to DLAA automatically for that session.
Known gaps: bloom and depth of field aren't applied to the DLSS image above
100% render scale yet, and moving objects don't have their own motion
vectors yet.

**Major performance fixes, all on by default.** The biggest is "the 67
bug": a blur/downsample loop whose cost grew with render scale, and the
cause of the long-standing "the pause menu runs worse than gameplay"
problem. Fixing it took Dome at 250% render scale from 23 fps to a 76 fps
average, and the pause menu now runs faster than gameplay. A lost
shadow-quality check, three redundant per-frame render-view setups and a
repeated console-font reload (all introduced by Activision's own 64-bit
recompile) are skipped too, each with a measured gain.

**World audio no longer sounds like it's in a small room.** The reverb
bug where everything except your own gun echoed like an enclosed space is
fixed and on by default (`ReverbWetScale=0.5`; `1.0` restores the old mix).

**Multiplayer:** controller menu navigation (D-pad + A/B, B back) now
works in MP's menus, and the performance fixes above also run there.
In-game controller movement/aiming in MP is not supported yet.

Also: the forced anisotropic filtering/shadow/lighting options and the
Custom Options screen's vanilla settings finally have a real write path on
x64 (not yet live-tested); the pause-menu Back glyph flicker has a fix
(not yet live-tested); motion blur works again for controller as well as
mouse; and new built-in diagnostics (F9/F10/F11) make performance reports
far easier to investigate.

**Update (2026-12-07):** v0.0.4-x64 is now the LTS candidate. It is the
first x64 release that includes the netcode security plugin, and it fixes
the crash class behind the 2026-09-28 withdrawal. Also re-released x86
0.3.5 due to very high demand: `v0.3.5-x86` is available as a frozen,
unsupported Legacy build for the pre-2026-09-03 32-bit game only.

**Game won't start with v0.0.3-x64? Update to v0.0.4-x64, or reset your config:** rename
`mw3ncp_config.ini` in your MW3 folder (e.g. to `mw3ncp_config.backup.ini`,
so you keep a backup) and launch. The mod writes a fresh default config and
boots. The cause is a `sprintf_s` buffer overflow at launch: the mod's
config-summary log line outgrows its fixed-size buffer on some configs, and
`sprintf_s` kills the process instead of truncating. Copy custom values back
from the backup a few at a time if needed. v0.0.4-x64 fixes this for good.

**Update (2026-09-28):** the planned development break and v0.0.3-x64's
LTS candidacy were both withdrawn. A recurring crash class (log lines
overflowing a fixed-size buffer at launch) made it unsuitable as a
long-term anchor; development continues normally and a fix is coming in
the next release (see `LTS_POLICY.md` on GitHub). Please keep reporting
bugs.

## v0.0.2-x64 — Alpha (2026-09-23) — archived

*Archived 2026-12-07: no longer offered for download. Update to v0.0.6-x64.*

**Internal render scale now works in Multiplayer** — the first
visual-enhancement feature to ship there, on by default, no VAC-risk
opt-in needed (it never touches gameplay input or entity memory).
⚠ **Important**: this release also confirms the render-scale stutter
investigated below is content-dependent, not one fixed safe percentage
— the exact same 200% that's completely clean throughout Campaign/Survival
causes constant lag in Multiplayer. See the mod's own README/PATCHNOTES for
the full detail; the practical takeaway is to test any increase above 100%
deliberately in the mode you actually play, rather than assuming a number
that's safe in one mode is safe everywhere.

Fixed a critical Multiplayer launch crash (a hardcoded address, valid only
in Campaign/Survival's own binary, that was being reached for the first
time under Multiplayer) and a severe, sustained render-scale-gated stutter
was investigated in real depth — root-caused to a genuine native engine
stability limit at large render-target sizes, not a bug in this mod, with
a real on-screen warning now firing at the tested 200% boundary. Two
genuine native engine bugs were also found and fixed along the way (a
hardcoded 3GB system-memory detection cap, and a mod-side crash from this
session's own new diagnostics).

**Motion blur is no longer controller-only** — it now reacts to real
per-tick look movement from any input device, including mouse/keyboard.

Real reverse-engineering groundwork: a first map of the native 3D
renderer's own architecture (prep for a future renderer replacement),
including the complete render-target table (shadow maps included, closing
a gap open since 2026-08-29) and a genuine, previously-undocumented native
SSAO implementation sitting dormant in the game's own binary. Also caught
and corrected a real documentation bug: the forced anisotropic
filtering/shadow/lighting-quality toggles have been silent no-ops on x64
since the port — not crashing, just doing nothing — despite being
previously listed as working.

## v0.0.1-x64 — Alpha (2026-09-22) — archived

*Archived 2026-12-07: no longer offered for download. Update to v0.0.6-x64.*

The first release on the `-x64` line, rebuilding this project from scratch
against MW3's recompiled 64-bit binaries. **Survival's own controller
support is now Gameplay Complete (2026-09-22)** — every core gameplay
control is confirmed working live: analog movement/look, Jump, Interact,
Fire, true hold-to-aim ADS, Reload, Melee, Lethal, Tactical, weapon switch,
Crouch/Prone, Sprint, D-pad, pause menu open/close, Hold Breath, Predator
Missile launch and post-fire guidance (the last core control that had never
worked on either architecture), DPV/mortar/turret aiming, cutscene-skip
audio, and Campaign QTE button presses.

A full feature-parity audit against the prior 32-bit line's final build
found and closed several real gaps, most notably Sprint silently running an
old, deprecated mechanism and vibration never having been wired in at all.
Also now confirmed live: Survival ready-up (a full on-screen glyph+text
prompt, not just the mechanism), buy-station/use-prompt glyphs, native
D-pad+A/B menu/UI navigation, vibration/rumble, the visual-enhancement
suite's headline features (render scale, motion blur), and the ported
frame-pacing/wait-coalescing/IWD-read-cache performance techniques (all
default-on). DualSense gyro-aim and FSR sharpening remain build-verified
only.

**This release also folds in netcode security patching**, previously a
separate project, now merged in as this repo's own `security/` component —
real fixes for all four tracked, genuine, exploitable vulnerabilities in
the base game's own netcode, shipping built into this mod by default.

One known cosmetic bug remains: the pause-menu Back glyph still flickers
(Back itself still works). Not yet implemented / genuinely open: sentry/
turret-placement and Campaign QTE prompt *text* (the mechanism works, only
the on-screen text still renders native); the Custom Options screen's real
vanilla-setting tabs (deliberately deferred); AC-130 gun-type switching
(confirmed GSC/data-driven, no native hook point); SMAA (implemented,
parked off by default); and Back's scoreboard button (a real gap, but a
confirmed no-op in Campaign/Survival even on the prior line's own final
build — no scoreboard UI exists there).

Campaign has never gated this release (same as on the prior `-x86` line,
which also shipped it best-effort/partially untested); it ships as-is,
verified as it's touched.

The prior `-x86` line's full changelog history is preserved in this project's
GitHub repository under `legacy-x86-docs/nexus/changelog.bbcode.txt`.
