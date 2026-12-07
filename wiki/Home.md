# MW32011NCP — Native Community Patches for MW3 (2011)

Welcome to the wiki for **MW32011NCP** — a native, from-scratch reverse-engineering platform for **Call of Duty: Modern Warfare 3 (2011, IW5 engine)**, covering **Campaign and Survival** (Multiplayer is under active, separate development — see below). Not a single mod: a patch layer with four real, distinct components — real controller support (the flagship, most mature piece), a growing suite of visual/performance enhancements, native netcode security patches for the base game's own real vulnerabilities, and Multiplayer support.

MW3 (2011) shipped on PC with **zero working controller input path** — no `xinput`/`dinput8` import anywhere in the binary, no hidden setting to unlock. This project doesn't fake keyboard/mouse input under a mapper tool; it hooks the game's own real engine functions directly, so analog movement, look, and most buttons are driven through the exact same internal calls a real keyboard/mouse player uses — just fed from a controller instead. See [[Technical Documentation]] for how that actually works.

**This is the same project as before, redefined, not replaced.** Through 2026-09-03 this project was "MW32011NCP — Native Controller (and Enhancement) Project." On 2026-09-12 it was redefined again to **Native Community Patches** — name and repo unchanged, scope formalized to match what it had already organically become, with the sibling `MW32011NSP` netcode-security project folding in as this repo's own `security/` component the same day. Controller support remains the flagship, first-shipped patch — it just isn't the whole of what this project does anymore.

> **Status: ALPHA. Current release: `v0.0.4-x64` (2026-12-07). LTS candidate: `v0.0.3-x64`.** On 2026-09-03 MW3 received its first real binary update, recompiling the game from 32-bit to 64-bit, which broke every hook the original line had. The project was rebuilt for 64-bit and has shipped four `-x64` releases since 2026-09-22. The original 32-bit line is frozen; its final build, `v0.3.5-x86`, was re-released on 2026-12-07 as an unsupported **Legacy** build for players who kept the old pre-update game. See [[Installation Guide]] for which one you need.

## Current progress

- **Survival controller support is Gameplay Complete** (2026-09-22): every core control, Predator Missile guidance included, is live-confirmed. Campaign ships best-effort.
- **Multiplayer**: controller menu navigation (`v0.0.3-x64`), plus Sprint, Hold Breath and auto-stand-on-sprint (`v0.0.4-x64`, not yet live-tested). In-game controller movement/aiming is not released yet.
- **Rendering and performance**: native Vulkan rendering by default in Campaign/Survival, opt-in NVIDIA DLSS/DLAA, major performance fixes (up to ~3x FPS at high render scale), the small-room reverb fix.
- **Stability** (`v0.0.4-x64`): the launch-crash bug class is fixed structurally, and close-up shadows are fixed for everyone.
- **Netcode security**: all four tracked vulnerabilities are fixed in the `mw32011nsp_security.dll` plugin, which ships in the release zip from `v0.0.4-x64` on. Copy the `plugins` folder along with `d3d9.dll`.
- **Not finished**: AI texture upscaling (ships off), the Custom Options screen's vanilla-setting tabs (deferred; the INI covers everything).

The authoritative, always-current status is the main repo's [README](https://github.com/k8se10/MW32011NCP#readme) and [`known_issues_x64.md`](https://github.com/k8se10/MW32011NCP/blob/main/re_notes/known_issues_x64.md).

## Feature Status

> This feature breakdown is a snapshot from the first x64 playtest (2026-09-14) and is not kept item-by-item current. The README is authoritative.

Everything below is organized by real confidence level. If something isn't listed, treat it as untested.

### ✅ Confirmed live (direct playtest, 2026-09-14)
- Analog movement, analog look, Sprint, Fire, true hold-to-aim ADS, Reload
- Melee, Lethal, Tactical, Jump, Interact, weapon switch (Y)
- Crouch/Prone (tap vs. hold), pause menu open/close, auto-unstick
- Survival ready-up (mechanism; the prompt itself still renders native), Hold Breath, Predator Missile launch
- Motion blur, internal render scale, native controller main-menu navigation
- Mantle glyph-icon substitution, highlighted-item A-glyph, Auto-Mantle, Back's `+scores`, ADS zoom-aware look-slowdown

### 🟡 Build-verified, awaiting independent live confirmation
- D-pad actionslot (all four directions), D-pad Left's squadmate-call-in fix
- Plugin API (loader, hook/memory access), Custom Options screen's Controller/Custom-Binds tabs
- Predator Missile's post-fire guidance (launch is live; guidance remains genuinely open)
- AC-130 zoom-aware look sensitivity (fixed, not yet live-tested); gun-type switching (investigated, genuinely open)
- DualSense gyro-aim (preview/WIP), FSR sharpening, remaining glyph-icon categories, custom mouse cursor overlay
- DPV/Goalpost mortar/Goalpost M2 turret aiming (real shared fix, not yet live-tested)
- Cutscene-skip audio fix, Campaign QTE/scripted-sequence button presses (both fixed 2026-09-14, not yet live-tested)

### ⬜ Not yet implemented / genuinely open
- Buy-station and Survival ready-up's own on-screen hint TEXT (mechanism works; text still renders native)
- Custom Options screen's real vanilla-setting data layer (7 of 9 tabs; deliberately deferred, not a release blocker)
- Multiplayer (`iw5mp.exe`) — active static RE, no live/injection work yet, will ship opt-in only
- FXAA / forced MSAA (never built even on the old `-x86` line)

## Wiki Pages

- [[Installation Guide]] — how to install (once a release exists)
- [[Controller Setup]] — the full control map
- [[Configuration]] — every tunable setting
- [[Compatibility]] — client and mission-by-mission compatibility
- [[Known Issues]] — the honest, current breakdown of what works
- [[Troubleshooting]] — common problems and fixes
- [[FAQs]] — frequently asked questions
- [[Technical Documentation]] — how the project actually works under the hood
- [[Development Notes]] — project stages, testing philosophy, contributing
- [[Changelogs]] — condensed release history

## Links

- [GitHub Repository](https://github.com/k8se10/MW32011NCP)
- [Report an Issue](https://github.com/k8se10/MW32011NCP/issues)
- [Support on Ko-fi](https://ko-fi.com/officialk8)
