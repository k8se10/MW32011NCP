# Changelogs

Condensed release history. Full, itemized detail lives in [`PATCHNOTES.md`](https://github.com/k8se10/MW32011NCP/blob/main/PATCHNOTES.md) in the main repo.

## v0.0.9-x64 — Alpha (2027-01-01) — Hotfix, current release

The game no longer freezes for good while it starts, and a settings file of the game (`players2\config.cfg`) that was damaged by a crash is moved aside instead of stopping every start. Characters take much less processor time: two steps of moving their skin were written out by hand in the 64-bit game. The log is complete when a start goes wrong and has the engine's own errors in it, more than one add-on can be installed in one start, and walking emotes go on over stairs. `v0.0.6-x64` stays the LTS.

## v0.0.8-x64 — Alpha (2026-12-30) — Hotfix

The hotfix for `v0.0.7-x64`. Plugins were only called with render scale on, so with default settings the emote wheel never opened and add-ons never ran; they work with any settings now. All emotes play after a fresh download again (VI Emotes 2.0 changed its file format), the ready-up prompt in Survival is back, notices only listen while the game is in front, a controller that reconnects is found again without a restart, a closed menu no longer keeps the controls, and characters keep all their parts in full scenes. Updates and add-ons run to the end once you said yes. You are asked which emote packs you want, with their sizes, and a download that was cut off carries on. `v0.0.6-x64` stays the LTS.

## v0.0.7-x64 — Alpha (2026-12-27) — Built into the game

The last feature release of 2026. Button icons and all of NCP's settings are drawn by the game itself, in its own text and its own Options menu (Options, NCP SETTINGS). New: an emote wheel with music and a party mode (hold B; not in Multiplayer), Vulkan in Multiplayer, a choice of graphics card, signed add-ons (how live events arrive), signed updates and Plugin API 2. Controls work from the first second of a level without a click. Vulkan needs much less memory, AI textures are kept in packs, and ray tracing is steadier (still off by default).

## v0.0.6-x64 — Alpha (2026-12-10) — Hotfix, LTS

Fixes the texture cache builder, which wrote its cache to `tools\texture_upscale_cache\` (a folder the mod never reads) instead of the game folder. Everything in `v0.0.5-x64` is included, and `v0.0.5-x64` is archived. **Long-term support (LTS) release since 2026-12-20.**

## v0.0.5-x64 — Alpha (2026-12-10) — The graphics suite release (archived)

*Archived 2026-12-10: replaced by `v0.0.6-x64`.* A new loader + plugins layout with in-game update checks and per-version status. The graphics suite: Vulkan with NVIDIA DLSS/DLAA at any render scale, render scale, FSR sharpening, motion blur, opt-in AI texture upscaling, curved surfaces (preview), a depth-aware dust pass (beta), and a configurator with a Visual Enhancements page and presets. Controller input presses the game's real binds, and there is a broad crash, freeze and stutter hardening pass; diagnostic logging, a stutter source, is now off by default.

## v0.0.4-x64 — Alpha (2026-12-07) — Stability release (archived)

*Archived 2026-12-20: no longer offered for download. Update to `v0.0.6-x64`.* The recurring launch-crash bug class (log lines overflowing their buffer at boot, behind the "game won't start" reports on `v0.0.3-x64`) is fixed structurally. Close-up shadows are fixed for everyone, existing configs included. The netcode security plugin ships in the download for the first time on x64. AI texture upscaling is unfinished and stays off. *Corrected 2026-12-12: this entry previously claimed Multiplayer Sprint/Hold Breath shipped here — the install call for those hooks has been commented out since before this release and was never restored, so that was never true; see [[Known Issues]].*

## v0.0.3-x64 — Alpha (2026-09-27)

Native Vulkan rendering by default in Campaign/Survival, opt-in NVIDIA DLSS/DLAA, major performance fixes, the small-room reverb fix, and controller menu navigation in Multiplayer. It never shipped the netcode security plugin (no x64 release did before `v0.0.4-x64`).

## v0.0.2-x64 — Alpha (2026-09-23) — archived

*Archived 2026-12-07: no longer offered for download. Update to `v0.0.6-x64`.*

Internal render scale works in Multiplayer, a critical MP launch crash is fixed, and the render-scale stutter was root-caused to a native engine limit.

## v0.0.1-x64 — Alpha (2026-09-22) — archived

*Archived 2026-12-07: no longer offered for download. Update to `v0.0.6-x64`.*

The first release on the `-x64` line, rebuilt from scratch against MW3's recompiled 64-bit binaries, with the netcode security patches folded in. Survival controller support is Gameplay Complete.

## Prior line (`-x86`, frozen; `v0.3.5-x86` available as Legacy)

MW3 (2011) received its first-ever binary update on 2026-09-03, recompiling the game from 32-bit to 64-bit — a hard architectural break for every hook the prior line had found. All support for the entire `-x86` release line (every version through `v0.3.5-x86`) was discontinued the same day, and every release was subsequently archived on both GitHub and Nexus. On 2026-12-07 the line's final build, `v0.3.5-x86`, was re-released due to very high demand as a frozen, unsupported **Legacy** release for the pre-2026-09-03 32-bit game only. It gets no updates, and every other `-x86` release stays archived. That line's full changelog history is preserved in this project's GitHub repository under `legacy-x86-docs/PATCHNOTES.md`.

## See Also

- [[Home]] — current status
- [[Known Issues]] — live, per-feature detail
