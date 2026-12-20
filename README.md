<div align="center">

# 🎮 MW32011NCP

### Native Community Patches for Call of Duty: Modern Warfare 3 (2011)

**Native controller support, visual and performance upgrades, netcode security fixes and a plugin API,
in one community patch layer for MW3 on PC.**

[![Release](https://img.shields.io/github/v/release/k8se10/MW32011NCP?label=release)](https://github.com/k8se10/MW32011NCP/releases)
[![Build](https://github.com/k8se10/MW32011NCP/actions/workflows/build.yml/badge.svg)](https://github.com/k8se10/MW32011NCP/actions/workflows/build.yml)
[![Last commit](https://img.shields.io/github/last-commit/k8se10/MW32011NCP)](https://github.com/k8se10/MW32011NCP/commits/main)
[![License](https://img.shields.io/badge/license-custom%20(free%2C%20no%20resale)-blue)](LICENSE)
[![Support on Ko-fi](https://img.shields.io/badge/support-ko--fi-FF5E5B?logo=ko-fi&logoColor=white)](https://ko-fi.com/officialk8)

**[⬇️ Download](https://github.com/k8se10/MW32011NCP/releases/latest)** ·
**[🚀 Install](#install)** ·
**[⚙️ Configure](#configuration)** ·
**[🩺 Troubleshooting](#troubleshooting)** ·
**[📖 Wiki](https://github.com/k8se10/MW32011NCP/wiki)** ·
**[📝 Patch notes](PATCHNOTES.md)** ·
**[🧠 OpenNR (new)](https://github.com/k8se10/OpenNR)**

</div>

---

> [!IMPORTANT]
> **Coming in the next release — all on `main`, not yet in `v0.0.6-x64`:**
> - **"Needs a click at level start" is fixed at its root**, the gap in every x64 release so far — the workaround (a synthetic ESC, controller sessions only) is gone, replaced by the real fix (clearing the engine's stuck "menu has input" flag), live-confirmed.
> - **Multiplayer can use Vulkan (DXVK) too.** `[Video] GraphicsApi=Vulkan` was Campaign/Survival only; that block is gone. DLSS, ray tracing and curved surfaces stay Campaign/Survival only. See [`re_notes/mp_vac_risk_assessment.md`](re_notes/mp_vac_risk_assessment.md) for the reasoning.
> - **Pick which GPU draws the game.** New `[Video] PreferredGpuName` for a multi-GPU machine (a laptop's integrated + dedicated, a dev/AI rig with several cards) — and `NCPConfigurator.exe` now shows a real dropdown of every GPU it detects, not a text box.
> - **Ray-traced lighting, a lot more solid**: fixed flickering and visibly skipped pixels on plants and moving objects (confirmed live, the moving-object share of affected pixels dropped from 44.5%/56.2% to 0.1%-4.8%), a depth-aware upsample for the AO/GI composite (fixes the squared outlining through the hand), alpha-tested foliage/wire so rays pass through see-through texels, experimental ray-traced sun shadows with denoising, and a dedicated weapon-depth mask so the weapon no longer shows traced lighting from what's behind it. `RayTracingBakedLightmaps` is now a real toggle (it was silently never read before). Still off by default, Campaign/Survival only.
> - **Curved surfaces (crack-free tessellation) get a per-frame GPU safety budget** (`[Video] CurvedSurfacesFrameBudget`) after a black-screen GPU hang from an oversized single-frame draw batch.
> - **The game tries to recover from a lost GPU device instead of staying black** (Vulkan) — detects device loss and queues the engine's own `vid_restart`.
> - **[Plugin API 2](plugin_api/README.md)**: plugins get the whole game process and the whole mod — settings, controller, input, UI, events, a message bus between plugins and a small shared blob store. Core API 3 adds world-space drawing (under the HUD, with the scene's depth) and reading the loaded map's entities/lights/geometry, both Campaign/Survival only; Core API 4/5 add a generic broker on the engine's per-tick movement call and a glyph-position calibration surface. First-party plugins (the bundled security plugin) are now signed; enabling third-party plugins puts the mod in **UNSECURED MODE**.
> - **Dev-only tooling (noclip, the F2/F3 glyph-position editor, the F4/F9/F10/F11 hotkeys) no longer ships in the core mod at all** — all of it moved to [`dev_plugins/`](dev_plugins/README.md), built and loaded as ordinary (unsigned, never-released) plugins, so the shipped `mw32011ncp.dll` carries none of that logic even dormant behind a flag.
> - **`mw32011ncptest.ini`: test your settings without touching your real config.** Drop it next to `mw3ncp_config.ini` and the mod uses it instead, with a loud on-screen "TEST CONFIG ACTIVE" notice while it exists; `NCPConfigurator.exe` has a "Save as Test Config" button. `[Developer]` keys are now read ONLY from the test config, never from the main one.
> - **Three new example plugins**: `plugin_menu` (one shared in-game settings window, F8, any plugin can add a page) and `fun_effects` (ten screen effects, kill/wave confetti and fireworks, a map entity/light viewer) and [`vi_emotes`](plugin_api/examples/vi_emotes/README.md) (an emote wheel with music, a party mode and over 1,100 optional extra emotes with props, Campaign/Spec Ops/Survival only).
> - **The security plugin's first firewall stage**: rate limits on the Multiplayer connection requests a hosting player answers for anyone (`[Firewall] Mode`).
> - **Signed updates.** The in-game updater only installs a release whose zip carries this project's own signature.
> - **A real stability pass**: no more plugin/callback count limits, a damaged texture cache file can no longer crash the game, half-installed hooks are cleaned up instead of left dangling, and overflowing `strcpy_s`/`strcat_s` calls truncate instead of crashing the game outright.
> - **[`mw32011ncpmcp`](tools/ncp_mcp/README.md)**: a permission-controlled, rule-enforcing MCP server for AI-assisted development on this project.
>
> Full detail in [`PATCHNOTES.md`](PATCHNOTES.md)'s own Unreleased section.

<a id="current-release"></a>

## 📦 Current release

There are two current releases, one per **game generation**. Pick the one that matches **your copy of the game**:

| | 🚀 **x64 (64-bit)**: current, actively developed | 🗄️ **x86 (32-bit)**: Legacy, frozen |
|---|---|---|
| **Release** | [`v0.0.6-x64`](https://github.com/k8se10/MW32011NCP/releases/latest) | [`v0.3.5-x86`](https://github.com/k8se10/MW32011NCP/releases/tag/v0.3.5) (also on [Nexus](https://www.nexusmods.com/callofdutymodernwarfare3/mods/29?tab=files), under older files) |
| **For** | MW3 as Steam ships it **today** (updated 2026-09-03) | Only a copy kept on the **older, pre-2026-09-03** game version |
| **Status** | ![Release v0.0.6-x64](https://img.shields.io/badge/release-v0.0.6--x64-2ea44f) ![LTS v0.0.6-x64](https://img.shields.io/badge/LTS-v0.0.6--x64-blue) | ![Legacy](https://img.shields.io/badge/legacy-frozen%2C%20no%20updates-lightgrey) |
| **Updates & support** | Yes, all development happens here | None. Re-released due to very high demand, as-is |

> [!NOTE]
> **`v0.0.6-x64` is the only supported x64 release.** Everything before it (`v0.0.1-x64` to `v0.0.5-x64`) is archived and
> no longer offered or supported. If you're on one of those, update to the [latest release](https://github.com/k8se10/MW32011NCP/releases/latest).
> Coming from `v0.0.4-x64` or older, copy the whole zip over your game folder by hand.

> [!TIP]
> **Not sure which one you need? Use x64.** "x86" and "x64" mean 32-bit and 64-bit. Here it is about **the game's own
> version, not your PC**. On 2026-09-03 Activision updated MW3 from a 32-bit game to a 64-bit one. If you play through
> Steam normally, your game updated automatically, so you need **x64**. You only need **x86** if you deliberately kept
> or rolled back to the old pre-update version.
>
> **To check:** start the game, open Task Manager (Ctrl+Shift+Esc), and find MW3 on the Processes tab. If its name
> ends in **"(32 bit)"**, you're on the old game and need x86. If it doesn't, you need x64. The wrong one won't work:
> the mod's `d3d9.dll` must match the game's generation, and a mismatched one can stop the game from starting.

### What's in `v0.0.6-x64`

**A hotfix for `v0.0.5-x64`, which is archived.** `tools\TextureCacheBuilder.exe` resolved its `texture_upscale_cache\` folder relative to itself, so it wrote the cache to `tools\texture_upscale_cache\`, which the mod never reads. It now uses the game folder. Everything else is the same as `v0.0.5-x64`, described below. If you ran the builder from `v0.0.5-x64`, move or delete the stray `tools\texture_upscale_cache\` folder. Updating from `v0.0.5-x64` is a copy of the zip over the game folder (the in-game updater can offer it).

### What's in `v0.0.5-x64`

**A major release, and the biggest graphical upgrade the mod has had. It completes the graphical enhancement suite**
(polish continues, but the suite is feature-complete until NVIDIA's next DLSS SDK):

- 🌋 **Vulkan + NVIDIA DLSS/DLAA**, working at any render scale, with DLSS and motion blur drawn in the right order.
- 🔍 **Render scale, FSR sharpening, motion blur, forced anisotropic filtering, shadows and lighting.**
- 🧠 **AI texture upscaling (opt-in, `TextureRenderRes`).** Real-ESRGAN upscales the game's textures to 2x-4x and caches
  them, now with parallel loading and a GPU limit so it doesn't hurt play. The cache fills as you play.
- 🌀 **Curved surfaces (preview).** GPU tessellation rounds the edges of models and world geometry.
- 🏜️ **Depth-aware dust (beta).** Dome's clipping sprite sandstorm becomes wind-driven dust that respects walls.
- 🎛️ **`NCPConfigurator.exe`**: a settings window with a Visual Enhancements page and Off/Light/Balanced/High/Ultra
  presets. Ray-traced lighting is planned for `v0.0.7-x64` and stays off.

**The new look, with every enhancement on** (in-game, Survival on Wall Street):

<p align="center">
  <img src="showcases/v0.0.5/all-enhancements-1.png" alt="Survival on Wall Street with all graphical enhancements on" width="49%">
  <img src="showcases/v0.0.5/all-enhancements-2.png" alt="Survival on Wall Street, a second view with all graphical enhancements on" width="49%">
</p>

Also new: 🔄 **in-game updates** with your version's support status (loader + plugins layout), controller buttons that
press the game's real binds, hold-Y ready-up that survives rebinding, no more controller input leaking into menus, and
a large crash, freeze and stutter hardening pass. Gameplay stutter from diagnostic logging is gone: all diagnostics and
developer tools are now off by default behind `[Developer]` keys.

Carried over from `v0.0.4-x64`: 🛡️ no more launch crashes from long config lines, 🌗 close-up shadow fix, 🔒 the netcode
security plugin, 🎮 Multiplayer controller menu navigation. Full list: [`PATCHNOTES.md`](PATCHNOTES.md).

> [!IMPORTANT]
> **LTS:** `v0.0.6-x64` is the **long-term support release** (since 2026-12-20), the first on the 64-bit line, and also
> the latest. See [`LTS_POLICY.md`](LTS_POLICY.md).

> [!WARNING]
> **Still early software.** Expect some bugs and unfinished features. Known gaps are listed
> [below](#status-and-known-gaps) and tracked in detail in [`re_notes/known_issues_x64.md`](re_notes/known_issues_x64.md).

**x86 Legacy (`v0.3.5-x86`):** the final build of the original 32-bit line, published exactly as built on 2026-08-29.
It gets **no updates, fixes or support**, and bug reports against it are not investigated. Its documentation is
preserved in [`legacy-x86-docs/`](legacy-x86-docs/). Anyone is welcome to fork the x86 source (tag
[`v0.3.5`](https://github.com/k8se10/MW32011NCP/tree/v0.3.5)) and maintain it under the license; this project
won't.

---

## 📑 Contents

- [What you get](#what-you-get)
- [OpenNR: our own neural rendering SDK](#opennr)
- [Install, update and uninstall](#install)
- [Configuration](#configuration)
  - [Controller](#controller)
  - [Graphics and performance](#graphics-and-performance)
  - [Plugins](#plugins)
- [Netcode security](#netcode-security)
- [Multiplayer](#multiplayer)
- [Status and known gaps](#status-and-known-gaps)
- [Compatibility](#compatibility)
- [Troubleshooting](#troubleshooting)
- [Roadmap: in development](#roadmap)
- [How it works](#how-it-works)
- [Contributing and support](#contributing-and-support)
- [Credits](#credits)
- [License](#license)

---

<a id="what-you-get"></a>

## ✨ What you get

MW3 (2011) shipped on PC with **no working controller support at all**: neither game binary imports XInput or
DirectInput, and there is no hidden setting to unlock. MW32011NCP adds it natively by hooking the game's own engine
functions, the same way the console versions drive input, rather than mapping buttons to keyboard keys. Every feature is found through
reverse engineering and tested against the running game; anything not yet confirmed live is marked as such below.

| Area | What it does | Status in `v0.0.6-x64` |
|---|---|---|
| 🎮 **Controller support** | Analog movement and look, every button, controller button prompts, vibration, native menu navigation, Predator Missile and mounted-weapon aiming | ✅ **Survival: complete**, every core control live-confirmed<br>🟡 **Campaign: best-effort**, playable but not held to Survival's test bar<br>🟡 **Multiplayer: menu navigation** only |
| 🖼️ **Graphics and performance** | Vulkan renderer, NVIDIA DLSS/DLAA, internal render scale, motion blur, FSR sharpening, forced texture filtering and lighting, frame pacing, and fixes for the 64-bit update's own performance problems | ✅ Vulkan, DLSS/DLAA, render scale, motion blur, frame pacing and the performance fixes live-confirmed<br>🟡 FSR sharpening and forced shadows built, not yet live-confirmed |
| 🛡️ **Netcode security** | Fixes real, exploitable vulnerabilities in the base game's network code, in every mode | ✅ 4 vulnerabilities fixed; a fifth (Steam-Auth) checked and already safe |
| 🔌 **Plugin API** | Lets anyone build add-ons for the mod, or independent MW3 sub-mods, without touching this repo | ✅ Shipped; the security fixes themselves load as a plugin |

**Survival is the recommended way to play with the mod.** It reached Gameplay Complete on 2026-09-22: every core
control, Predator Missile guidance included, is confirmed working live.

---

<a id="opennr"></a>

## 🧠 OpenNR: our own neural rendering SDK

> [!NOTE]
> **A new, connected project, not a feature of this repo.** [**OpenNR**](https://github.com/k8se10/OpenNR) is a
> separate, open-source (MIT) neural rendering SDK this project started and will be the first real host for. It is
> genuinely key infrastructure for where this mod's own graphics work is headed next — not a side link to skim past.

OpenNR is a **finisher, not a definer**: a small neural network that takes a frame your renderer already produced —
colour, depth, normals, albedo, motion, lighting and masks, all real inputs your own engine computes — and adds one
bounded correction before the HUD is drawn. With it off, the picture is already good. It targets **any GPU** (NVIDIA,
AMD, Intel) as ordinary Vulkan compute; ray tracing, DLSS and DLAA are never required to use it, and it contains no
NVIDIA files, weights, or analysis of NVIDIA binaries.

The plan is to feed it from this project's own baked ray-traced lighting and DXVK renderer work — see
[`re_notes/neural_rendering_plan.md`](re_notes/neural_rendering_plan.md) for NCP's own half of the staged plan, and
[OpenNR's own `docs/plan.md`](https://github.com/k8se10/OpenNR/blob/main/docs/plan.md) for the SDK's half. **Nothing
is built yet on either side** — this is design-stage, real infrastructure being set up deliberately before any code,
not a shipped feature. Versioned independently of this project (plain `v1`, `v2`, ... releases, same scheme as the
netcode-security component), since it depends on neither MW32011NCP nor Call of Duty specifically.

---

<a id="install"></a>

## 🚀 Install, update and uninstall

> [!NOTE]
> You need a legitimate copy of **Call of Duty: Modern Warfare 3 (2011) on Steam**. Pirated copies are not supported.
> The game folder is usually `...\steamapps\common\Call of Duty Modern Warfare 3` (in Steam: right-click the game →
> **Manage** → **Browse local files**).

### Install

1. Download `v0.0.6-x64` from the [Releases page](https://github.com/k8se10/MW32011NCP/releases/latest) or
   [Nexus Mods](https://www.nexusmods.com/callofdutymodernwarfare3/mods/29). Both ship the same zip.
2. Open the zip and copy **`d3d9.dll`** and the **`plugins` folder** into your game folder, next to `iw5sp.exe`.
3. Plug in your controller and launch the game normally from Steam. There is no injector or launcher to run.
4. You'll see a short welcome message the first time. The mod creates its settings file, `mw3ncp_config.ini`, in the
   game folder on first launch.

The zip also contains `LICENSE`, `PATCHNOTES.md` and a short `README.txt`; you don't need to copy those.

### Update

1. Download the new release.
2. Copy its `d3d9.dll` and `plugins` folder into the game folder and **overwrite** the old files.
3. Keep your `mw3ncp_config.ini`. The mod carries your settings forward automatically, even when settings are renamed.

Since `v0.0.5-x64` the game checks for updates by itself (turn off with `[General] CheckForUpdates=0`).
Updating *from* `v0.0.4-x64` or older is a manual copy, because `v0.0.5-x64` introduced the loader and plugins layout.

### Uninstall

1. Close the game.
2. Delete `d3d9.dll` (and `d3d9.pdb`, if present) from the game folder.
3. In the `plugins` folder, delete `mw32011nsp_security.dll` (and `mw32011ncp.dll` on newer releases). Delete the
   folder if it's now empty.
4. Optional: delete `mw3ncp_config.ini`, `mw3ncp_state.ini` and the `*.log` files the mod created, and the
   `%LOCALAPPDATA%\MW32011NCP` folder (the Vulkan/DLSS runtime files the mod unpacks there).

The game is back to its unmodified state. The mod never changes `iw5sp.exe`, `iw5mp.exe` or any game data file.

### Reset your settings

1. Close the game.
2. Rename `mw3ncp_config.ini` to something like `mw3ncp_config.backup.ini`.
3. Launch the game. The mod writes a fresh default config.

Copy custom values back from the backup a few at a time if you need them.

---

<a id="configuration"></a>

## ⚙️ Configuration

Every setting lives in **`mw3ncp_config.ini`** in the game folder. Open it with Notepad.

- Settings look like `[Section]` headings with `Key=value` lines under them. Each one has a short comment above it.
- **Most changes apply about a second after you save**, even while the game is running. The ones that need a game
  restart are marked 🔁 below.
- Don't edit `[Meta] ConfigVersion`.
- Every key is documented on the [wiki Configuration page](https://github.com/k8se10/MW32011NCP/wiki/Configuration).

<a id="controller"></a>

### 🎮 Controller

Xbox controllers (360, One, Series) and any other XInput controller work as soon as they're plugged in. A **DualSense
(PS5)** controller is read natively over USB or Bluetooth (Bluetooth confirmed; USB not yet confirmed by a second
tester). DualShock 4 works through Steam Input (Xbox emulation) or DS4Windows. Connect the controller before launching
or during play; to switch to a different controller, restart the game.

<details>
<summary><b>Default controls (Xbox layout)</b></summary>

| Input | Action |
|---|---|
| Left stick | Move |
| Right stick | Look |
| RT / LT | Fire / Aim down sights (hold) |
| L3 (left stick click) | Sprint; with a sniper rifle while aiming, Hold Breath |
| R3 (right stick click) | Melee |
| A | Jump (stands you up first if crouched or prone) |
| B | Tap = crouch, hold = prone; goes back in menus |
| X | Tap = reload, hold = interact (use, pick up, buy) |
| Y | Tap = switch weapon; hold between Survival waves = ready up |
| LB / RB | Tactical / Lethal |
| D-pad | Action slots: killstreaks, attachments, squadmate call-in |
| Start | Open/close the pause menu; skip cutscenes |
| Back | Scoreboard (Multiplayer only; Campaign/Survival have none) |
| D-pad + A/B in menus | Menu navigation (main menu, pause, buy stations) |

Full control map and stance details: [wiki Controller Setup](https://github.com/k8se10/MW32011NCP/wiki/Controller-Setup).

</details>

<details>
<summary><b>How to change the button layout</b></summary>

1. In `mw3ncp_config.ini`, find `[Bindings]`.
2. Set `ButtonLayout=` to `Default`, `Tactical`, `Lefty` or `TacticalLefty` (the console presets), or `Custom` to
   pick every button yourself under `[CustomBinds]` (for example `Jump=A`, `Fire=RT`).
3. Set `StickLayout=` to `Default`, `Southpaw`, `Legacy` or `LegacySouthpaw` to swap stick roles.
4. Set `FlipTriggers=1` to swap the triggers with the bumpers.
5. Save. No restart needed.

</details>

<details>
<summary><b>How to change look sensitivity or invert look</b></summary>

1. In `[Look]`, set `SensitivityHorizontal=` (default `250`) and `SensitivityVertical=` (default `145`). Higher is
   faster; both are turn speed in degrees per second at full stick.
2. Set `InvertLook=1` to invert vertical look.
3. Aiming slowdown: `AdsSlowdownStrength=` (higher = slower while zoomed in).
4. Save. No restart needed.

</details>

<details>
<summary><b>How to turn vibration on or off</b></summary>

1. In `[Vibration]`, set `Enabled=1` (on) or `Enabled=0` (off).
2. Tune strength with `FireIntensity=` (0 to 1, per shot) and `DamagePerPoint=` (per point of damage taken).
3. Save. No restart needed.

</details>

<details>
<summary><b>How to choose the button-prompt icons (Xbox or PlayStation)</b></summary>

1. In `[Bindings]`, set `GlyphStyleAuto=1` (default) to pick icons from the connected controller automatically.
2. Or set `GlyphStyleAuto=0` and choose `GlyphStyle=Xbox360`, `XboxModern` or `PlayStation` yourself.
3. Save. Auto-detection runs once per session, so restart the game after switching controllers.

</details>

<details>
<summary><b>How to use DualSense gyro aiming (preview)</b></summary>

1. In `[Gyro]`, set `Enabled=1`.
2. Adjust `Sensitivity=` (default `0.25`). If an axis feels backwards, set `InvertPitch=1` or `InvertYaw=1`.
3. For gyro only while aiming down sights, set `OnlyWhileAds=1`.
4. Save. This is a preview feature and hasn't been tested on real hardware by the developer.

</details>

<details>
<summary><b>How to turn off all controller input (keyboard/mouse safe mode)</b></summary>

If you play with keyboard and mouse and want the visual features without any controller code running:

1. In `[General]`, set `DisableControllerInput=1`.
2. Save. Takes effect immediately. Your keyboard and mouse always keep working either way.

</details>

<a id="graphics-and-performance"></a>

### 🖼️ Graphics and performance

> [!TIP]
> **For the smoothest camera, turn V-Sync off** (in game and in your GPU driver) and cap your frame rate with an
> external limiter such as RivaTuner Statistics Server (RTSS) instead. This engine's camera pacing gets visibly worse
> under V-Sync.

| Feature | Key | Default | Restart? |
|---|---|---|---|
| Renderer | `[Video] GraphicsApi` | `Vulkan` | 🔁 Yes |
| Which GPU draws the game (multi-GPU machines) | `[Video] PreferredGpuName` | empty (OS/driver default) | 🔁 Yes |
| Internal render scale | `[Video] InternalRenderScalePercent` | `0` (off) | 🔁 Yes |
| NVIDIA DLSS/DLAA | `[Video] StreamlineEnabled` | `0` (off) | 🔁 Yes |
| Motion blur | `[Video] MotionBlurEnabled` | `0` (off) | 🔁 To turn on; strength applies live |
| FSR sharpening | `[Video] FsrSharpenEnabled` | `0` (off) | 🔁 To turn on; strength applies live |
| Forced texture filtering / lighting / shadows | `[Video] ForceAnisotropicFiltering` / `ForceHighQualityLighting` / `ForceHighQualityShadows` | `0` (off) | No |
| Frame pacing, wait coalescing, `.iwd` read cache | `[Video] FramePacingEnabled` / `WaitCoalescingEnabled` / `IwdReadAccelEnabled` | `1` (on) | No |
| Blur-step performance caps | `[Video] PauseBlurStepCap`, `LiveBlurStepCap` | on (`2` paused, `3` live) | No |
| AI texture upscaling | `[Video] TextureRenderRes` | `1x` (off) | 🔁 Yes |
| Largest upscaled texture size | `[Video] MaxUpscaledTextureSize` | `0` (no limit) | 🔁 Yes |

<details>
<summary><b>How to switch the renderer (Vulkan or the game's own Direct3D 9)</b></summary>

Vulkan is the default in Campaign/Survival and is needed for DLSS. The game's original Direct3D 9 renderer is still
fully supported if Vulkan gives you trouble.

1. In `[Video]`, set `GraphicsApi=Vulkan` or `GraphicsApi=LegacyD3D9`.
2. Save and **restart the game**.

In `v0.0.6-x64` and earlier, Multiplayer always uses `LegacyD3D9`, whatever this says. The next release lifts that: `GraphicsApi=Vulkan` will apply to Multiplayer too (DLSS, ray tracing and curved surfaces stay Campaign/Survival only).

</details>

<details>
<summary><b>Picking which GPU draws the game, on a machine with more than one</b></summary>

If you have an integrated GPU alongside a dedicated one (a laptop, or an AMD iGPU with an NVIDIA card installed for
other work), or several cards in a dev/AI rig, set `[Video] PreferredGpuName` to a short piece of that GPU's own
name, case doesn't matter: `NVIDIA`, `AMD`, `4080`, `Radeon`, whatever uniquely picks it out. Leave it empty (the
default) to leave the normal choice alone.

1. In `[Video]`, set `PreferredGpuName=` to the GPU name you want.
2. Save and **restart the game**.

Works under both renderers, by two different real mechanisms: under `GraphicsApi=Vulkan` it's passed straight to
DXVK's own device filter; under `LegacyD3D9` the game's real list of D3D9 adapters is searched and whichever one
matches is used instead. If nothing matches, the normal default is used and `proxy_d3d9.log` says so.

`NCPConfigurator.exe` shows this setting as a real dropdown of every GPU it detects on your machine, not a text
box to type into — pick one by name instead of guessing a substring.

</details>

<details>
<summary><b>How to make the game sharper with render scale</b></summary>

> [!WARNING]
> **Recommendation:** with AI texture upscaling on (`TextureRenderRes` above `1x`) and a monitor above 1080p, don't run `InternalRenderScalePercent` above `100` unless your graphics card has 18 GB of VRAM or more. At 1440p, 150% with 4x textures uses about 18 GB; what doesn't fit spills into system RAM, and the slower handoffs show up as hitching.

The game draws its 3D scene smaller than your screen, which looks soft above 1080p. Render scale fixes that.

1. In `[Video]`, set `InternalRenderScalePercent=100` to render at your screen's real resolution.
2. Optional: go above 100 (for example `150`) for extra sharpness. This costs a lot more GPU time.
3. Save and **restart the game**.

> [!CAUTION]
> **How far above 100% stays smooth depends on the map and mode, not one fixed number.** A value can be fine until it
> isn't: a level change or a mode change can tip it into constant stutter. A live test at 200% that was clean in
> Survival stuttered all the time in Multiplayer. Raise it in steps and test each mode and map you actually play. If
> something stutters, lower it.

</details>

<details>
<summary><b>How to turn on NVIDIA DLSS or DLAA</b> (RTX GPUs, Campaign/Survival)</summary>

1. Make sure `[Video] GraphicsApi=Vulkan`.
2. In `[Video]`, set `StreamlineEnabled=1`.
3. In `[Video]`, pick a mode with `DLSSModeX64=`: `1` Max Performance, `2` Balanced, `3` Max Quality
   (default), `4` Ultra Performance, `5` Ultra Quality, `6` DLAA (anti-aliasing at full resolution).
4. Save and **restart the game**.

Above 100% render scale, DLSS's upscaling modes can't run, so the mod switches to DLAA automatically. DLSS does
nothing on non-NVIDIA GPUs.

</details>

<details>
<summary><b>How to turn on motion blur</b></summary>

Camera-only motion blur that follows your look movement from stick, gyro or mouse.

1. In `[Video]`, set `MotionBlurEnabled=1`.
2. Adjust `MotionBlurStrength=` (default `1.0`; `0` is no blur).
3. Save and **restart the game** the first time you turn it on. Strength changes apply live after that.

Campaign/Survival only.

</details>

<details>
<summary><b>How to turn on FSR sharpening</b></summary>

AMD FSR 1.0 RCAS sharpening over the whole image.

1. In `[Video]`, set `FsrSharpenEnabled=1`.
2. Adjust `FsrSharpenStrength=` from `0.0` (barely any) to `1.0` (maximum). Default `0.3`.
3. Save and **restart the game** the first time you turn it on.

Campaign/Survival only. Built and running, but its visual result isn't confirmed live yet.

</details>

<details>
<summary><b>How to force better texture filtering, lighting or shadows</b></summary>

1. In `[Video]`, set any of `ForceAnisotropicFiltering=1`, `ForceHighQualityLighting=1`, `ForceHighQualityShadows=1`.
2. Save.

Campaign/Survival only. Filtering and lighting are confirmed working; forced shadows aren't confirmed yet.

</details>

<details>
<summary><b>Performance options that are already on</b></summary>

- **Frame pacing, wait coalescing and the `.iwd` read cache** (`[Video] FramePacingEnabled`, `WaitCoalescingEnabled`,
  `IwdReadAccelEnabled`) smooth out frame delivery and archive loading. Leave them at `1`; set one to `0` to turn it
  off.
- **Blur-step caps** fix a hidden cost in the engine that grew with render scale. `[Video] PauseBlurStepCap` makes the
  pause menu fast again. `[Video] LiveBlurStepCap=3` gave about 3.3x the FPS at 250% render scale in testing.
  If shadows or ambient occlusion look different in gameplay, raise `LiveBlurStepCap` or set it to `0` to turn it off.
- **Leave `[Video] SkipRedundantShadowActivation=0`.** Turning it on breaks close-up shadows.

</details>

<details>
<summary><b>How to turn on AI texture upscaling</b></summary>

> [!WARNING]
> **Recommendation:** with AI texture upscaling on (`TextureRenderRes` above `1x`) and a monitor above 1080p, don't run `InternalRenderScalePercent` above `100` unless your graphics card has 18 GB of VRAM or more. At 1440p, 150% with 4x textures uses about 18 GB; what doesn't fit spills into system RAM, and the slower handoffs show up as hitching.

`[Video] TextureRenderRes` upscales the game's textures with a Real-ESRGAN model (`2x`, `3x` or `4x`) and caches the
result. It's a real, working, opt-in feature, off by default.

1. In `[Video]`, set `TextureRenderRes=2x`, `3x` or `4x`. `MaxUpscaledTextureSize` (default `0`, no limit) can cap the largest side a texture is used at, for a graphics card short of video memory; leave it at `0` to keep the full upscale.
2. Save and **restart the game**.

The cache fills as you play (captured on load and on first use, paced to about 25% of the GPU in a level and 10%
while loading, so it doesn't compete with the game). Building it the first time is genuinely slow and can cause long
waits at launch or level load — see the [known gap](#status-and-known-gaps) below. `tools\TextureCacheBuilder.exe`
(bundled in the zip) can pre-build the cache from the game's own archives with the game closed, which is much faster.

The cache is kept in packs, `texture_upscale_cache\packs\upscale_NNNN.iwd` (ordinary zip files of up to 1,000
textures each), each opened once per launch. Upscales finished while you play are added to the open pack and used the
next time the game loads that texture. Caches from before packs are moved into them automatically in the background
(paused while a level loads), or all at once by running `TextureCacheBuilder.exe` with the game closed.

</details>

<a id="plugins"></a>

### 🔌 Plugins

<details>
<summary><b>The netcode security plugin: nothing to set up</b></summary>

1. Make sure `plugins\mw32011nsp_security.dll` is in your game folder (it's in the zip from `v0.0.4-x64` on; no earlier x64 release shipped it).
2. That's it. It loads automatically in every mode, even with `[Plugins] Enabled=0`.

To confirm it loaded, look for a `[plugin-loader]` line in `proxy_d3d9.log`.

</details>

<details>
<summary><b>How to use third-party plugins</b></summary>

The mod itself ships first-party plugins (today the netcode security plugin). They are built into the release and whitelisted by name in the loader, so they run in **secured mode** with no setup. They are also signed with this project's own key (certificate in [`security/signing/`](security/signing/README.md)), and the loader checks the signature, so a renamed or tampered file is not trusted.

**Unsecured mode** is what you get when you turn on third-party plugins (`[Plugins] Enabled=1`). The loader then loads every DLL in `plugins\`, and each runs with full access to the game and to this mod. This project doesn't review or support them, and one that touches game memory can put your Steam account at risk. The mod warns you on every launch and marks the build watermark `UNSECURED MODE`. Only use plugins you trust.

1. Put the plugin's `.dll` in the `plugins` folder in your game folder.
2. In `[Plugins]`, set `Enabled=1`. This puts the mod in **UNSECURED MODE**: a warning appears on every launch and the
   build watermark says so. Set it back to `0` to leave that mode.
3. Restart the game.

Writing one? Everything for developers is in [`plugin_api/`](plugin_api/README.md): the headers, a reference for every
function (the whole game process, and the whole mod: settings, controller, input, UI, events), an example plugin and
the safety rules. [`PLUGIN_API.md`](PLUGIN_API.md) is the short version.

</details>

---

<a id="netcode-security"></a>

## 🛡️ Netcode security

MW3's own base-game network code has real, exploitable vulnerabilities that affect **Multiplayer and Spec-Ops/Survival
co-op**. A malicious server, peer or lobby host could crash the game or worse. They were confirmed still present in the
game's most recent update (September 2026), so updating the game doesn't fix them. Steam's VAC anti-cheat doesn't
protect against this kind of attack.

**This mod fixes four vulnerabilities** (a fifth, Steam-Auth, was checked and is already safe), by patching the
running game in memory before the vulnerable code can run. Two of the four fixes are confirmed active against real
Multiplayer traffic; the other two (Spec-Ops/Survival co-op and the Multiplayer party-join fix) load correctly but
haven't yet been seen handling real traffic. None can safely be tested against a real attack.

- **Protection only applies with the mod installed.** A vanilla Steam install is exactly as vulnerable as before.
- **Without the mod,** be careful joining Multiplayer lobbies or co-op sessions with people you don't trust.
- **Exact technical details are withheld** while the bugs stay unpatched in the game itself. A full report has been
  submitted to Activision through their official security-disclosure channel, and details will be published once
  they ship a fix.

How to enable it: see [the netcode security plugin](#plugins) (it's automatic). Full component details:
[`security/README.md`](security/README.md).

---

<a id="multiplayer"></a>

## 🌐 Multiplayer

`iw5mp.exe` is a separate game binary from Campaign/Survival, reverse-engineered on its own. Each Multiplayer hook is
verified against it before it ships.

| Feature | Since | Status |
|---|---|---|
| Controller menu navigation (D-pad + A/B) | `v0.0.3-x64` | ✅ Live-confirmed |
| Performance fixes | `v0.0.3-x64` | ✅ Live-confirmed |
| Render scale | `v0.0.2-x64` | ✅ Live-confirmed (see the [render scale caution](#graphics-and-performance)) |
| Netcode security fixes | `v0.0.4-x64` | ✅ Confirmed loading in live matches |
| Controller movement, aiming, firing, Sprint, Hold Breath and other in-game actions | — | ❌ Built, not installed in any release: held back for a movement-jitter bug (issue [#41](re_notes/known_issues_x64.md), [#42](re_notes/known_issues_x64.md)). Use keyboard/mouse in matches for now |
| Vulkan (DXVK) rendering | — | ✅ On `main`, not yet released: the Campaign/Survival-only restriction is gone (see [`re_notes/mp_vac_risk_assessment.md`](re_notes/mp_vac_risk_assessment.md)) |
| DLSS, motion blur, FSR, ray tracing, curved surfaces | — | ❌ Not yet: Campaign/Survival only |

> [!WARNING]
> **VAC risk.** VAC anti-cheat is active on `iw5mp.exe`. The mod only remaps input: it hooks the game's own input
> functions and writes to its input structures, and never reads live gameplay data. No user has reported a ban, but
> the risk is real. **Multiplayer controller features are on whenever the mod is installed.** Every Multiplayer launch
> shows a notice explaining the risk, and using the mod in Multiplayer means accepting it.

**How the notice works:** launch Multiplayer, read the notice and dismiss it to continue. It appears on every launch.
If you don't want the mod running in Multiplayer, uninstall it before playing Multiplayer.

> [!CAUTION]
> **Don't use this mod with Plutonium.** Plutonium's own anti-cheat bans DLL injection and memory access (7 days on
> first offense, permanent after), which is exactly how this mod works.

Multiplayer is allowed to trail Campaign/Survival by 2 to 4 releases until the `v0.4.0-x64` beta. Research progress:
[`re_notes/iw5mp_x64.md`](re_notes/iw5mp_x64.md).

---

<a id="status-and-known-gaps"></a>

## ✅ Status and known gaps

**Alpha.** Survival controller support is complete and gates every release. Campaign ships best-effort and is fixed
as it's touched. Multiplayer and the security work never hold a release back.

<details>
<summary><b>What's confirmed working live (Campaign/Survival)</b></summary>

- Analog movement and look; Fire, aim down sights, Reload, Melee, Lethal, Tactical, Jump, Interact, weapon switch,
  crouch/prone, Sprint, Hold Breath, the D-pad action slots and the squadmate call-in. Crouch/prone has a known
  regression in `v0.0.6-x64` — see the [known gap](#status-and-known-gaps) below.
- Pause menu open/close, cutscene skip, and native menu navigation (main menu, pause, buy stations).
- Survival ready-up, with its prompt replaced by a controller button icon.
- Predator Missile launch and guidance; DPV (Hunter Killer), Goalpost mortar and M2 turret aiming; AC-130 zoom-aware
  sensitivity.
- Campaign scripted button prompts (for example the "Dust to Dust" chopper jump).
- Controller button icons for interact, pickup, swap, throwback, reload, mantle and menu hints.
- Motion blur, render scale, Vulkan, DLSS/DLAA, frame pacing and the performance fixes.

Not yet confirmed live: the Survival buy-station prompt icons, the plugin API's hook and memory access, DualSense
gyro, FSR sharpening, forced shadows, keyboard/mouse safe mode. Full breakdown: [wiki Known Issues](https://github.com/k8se10/MW32011NCP/wiki/Known-Issues).

</details>

| Known gap | Impact | Notes |
|---|---|---|
| **Long waits at launch or level load, rare black screen, with every visual enhancement on (`v0.0.6-x64`)** | 🟠 Medium | The waits are normal, not a failure or freeze of the mod: the 2011 engine loads far more, and far larger, textures than it was built for and carries on by itself. Rarely the GPU is lost after heavy curved-surface tessellation and the screen goes black. **Use fewer enhancements** (`TextureRenderRes=1x`, `CurvedSurfaces=0`, or a lower preset); restart after a black screen. Mitigated: the full enhancement stack is reported running well with these fixes in; the rare GPU device loss is still unresolved. [Issue #30](re_notes/known_issues_x64.md) |
| Rare black screen or crash at launch or around a display-mode change | 🔴 High | **Restart the game, up to twice.** Saves and settings aren't affected. A root cause was fixed in `v0.0.4-x64`; report it if it still happens (`known_issues_x64.md` issue #12) |
| **Controls can need a click at level start** (every x64 release up to `v0.0.6-x64`) | 🟠 Medium | Hidden only by a workaround (a synthetic ESC press, controller sessions only). The real cause is fixed in the repo and live-confirmed, not yet released |
| Render scale above 100% can stutter on some maps and modes | 🟠 Medium | See the [render scale caution](#graphics-and-performance) |
| **Crouch can stop responding until you press another action** (`v0.0.6-x64`) | 🟠 Medium | A "this B press touched a menu" flag can stay set, so later crouch presses are ignored until an unrelated action (e.g. melee) clears it. A fix is in the repo, not yet released. [Issue #38](re_notes/known_issues_x64.md) |
| Survival ready-up prompt disappears once a teammate readies | 🟡 Low | Holding Y still readies you; only the on-screen prompt for the other player vanishes. A fix is in the repo, not yet released. [Issue #37](re_notes/known_issues_x64.md) |
| Pause-menu Back icon may flicker | 🟡 Low | Cosmetic; Back still works. A fix shipped in `v0.0.3-x64` but isn't confirmed yet |
| Sentry placement and Campaign QTE prompts still show keyboard text | 🟡 Low | The buttons work; only the prompt text is native |
| AC-130 gun switching (105/40/25mm) | 🟡 Low | The gunship script listens for the `weapnext` command, which Y sends through the game's own bind dispatcher (since `v0.0.5-x64`). Likely works; not yet confirmed in game |
| Custom Options screen: 7 of 9 tabs don't save vanilla settings | 🟡 Low | Off by default and deferred; use `mw3ncp_config.ini` |
| SMAA anti-aliasing | 🟢 Parked | Off by default; not good enough to ship yet |
| AI texture upscaling | 🟢 Opt-in | Off by default (`TextureRenderRes=1x`). First loads with it on are slow while the cache fills |
| Ray-traced lighting | 🟢 Opt-in | Settings, ambient occlusion and coloured bounce light exist (`[Video] RayTracing*`); off by default and unfinished in `v0.0.6-x64`. Fixes for its flicker and skipped pixels are in the repo, not yet released. Finishing it (sun shadows, reflections) is planned for `v0.0.7-x64` |

Every open item, with its full investigation: [`re_notes/known_issues_x64.md`](re_notes/known_issues_x64.md). The
complete feature comparison with the old 32-bit line: [`re_notes/x64_feature_parity_audit.md`](re_notes/x64_feature_parity_audit.md).

---

<a id="compatibility"></a>

## 🧭 Compatibility

| | Supported |
|---|---|
| **Game** | Call of Duty: Modern Warfare 3 (2011), Steam retail |
| **Modes** | Survival (recommended), Campaign (best-effort), Multiplayer (partial, see above) |
| **Controllers** | Xbox 360/One/Series and any XInput pad; DualSense natively; DualShock 4 through Steam Input or DS4Windows |
| **Steam Deck / Linux** | The old 32-bit line was reported working through Proton; the x64 line hasn't been tested there yet |
| **Not supported** | Pirated or cracked copies; Plutonium (see the [Multiplayer caution](#multiplayer)) |

Support scope and release lifecycle: [`LTS_POLICY.md`](LTS_POLICY.md#support-scope). Per-client and per-mission
details: [wiki Compatibility](https://github.com/k8se10/MW32011NCP/wiki/Compatibility).

---

<a id="troubleshooting"></a>

## 🩺 Troubleshooting

**First step, always:** open **`proxy_d3d9.log`** in the game folder. It's written every time the mod runs, and it's
the most useful thing to attach to a bug report.

<details>
<summary><b>The game won't start</b></summary>

- **On `v0.0.3-x64`?** Update to `v0.0.6-x64`, or [reset your settings](#reset-your-settings). `v0.0.3-x64` had a known
  bug where a long config made the mod's startup log line overflow, which deliberately stops the game. `v0.0.4-x64`
  fixes it for good.
- **Wrong download?** A `-x64` release only works on the current game, and `v0.3.5-x86` only on the old 32-bit game.
  See the [x86 or x64 check](#current-release).

</details>

<details>
<summary><b>Black screen or crash at launch or after changing display settings</b></summary>

Restart the game, up to twice. Your save and settings aren't affected. If it keeps happening, report it with
`proxy_d3d9.log` attached.

</details>

<details>
<summary><b>The controller does nothing</b></summary>

1. Check that `d3d9.dll` is in the same folder as `iw5sp.exe`, not a subfolder.
2. Check that `proxy_d3d9.log` exists. If it doesn't, the mod isn't loading. A Steam "Verify integrity of game files"
   or a game update can remove `d3d9.dll`; copy it back in.
3. Check `[General] DisableControllerInput=0`.
4. In Multiplayer, only menu navigation uses the controller so far. That's expected.

</details>

<details>
<summary><b>Stutter or low FPS</b></summary>

1. Lower `[Video] InternalRenderScalePercent` (try `100`) and restart.
2. Turn V-Sync off and use RTSS to cap your frame rate.
3. Check that `[Video] TextureRenderRes=1x`.
4. Running every visual feature at once is genuinely demanding on the GPU. Turn features off one at a time to find
   the expensive one.

</details>

<details>
<summary><b>DLSS doesn't seem to do anything</b></summary>

Check all of these, then restart: an NVIDIA RTX GPU, `[Video] GraphicsApi=Vulkan`, `[Video] StreamlineEnabled=1`, and
Campaign or Survival (not Multiplayer).

</details>

<details>
<summary><b>Keyboard or mouse feels different after installing</b></summary>

It shouldn't: the mod is meant to leave keyboard and mouse untouched. Please report it with `proxy_d3d9.log`. In the
meantime, `[General] DisableControllerInput=1` turns off all controller input code.

</details>

<details>
<summary><b>Reporting a bug</b></summary>

Post on the [Nexus Mods page](https://www.nexusmods.com/callofdutymodernwarfare3/mods/29) (Bug Reports) or open a
[GitHub issue](https://github.com/k8se10/MW32011NCP/issues). Include:

- what you were doing, what you expected and what happened;
- your `proxy_d3d9.log`;
- the mission or mode, and your controller and how it's connected.

Check the [known gaps](#status-and-known-gaps) first: listed items are already being tracked.

</details>

More: [wiki Troubleshooting](https://github.com/k8se10/MW32011NCP/wiki/Troubleshooting) ·
[wiki FAQs](https://github.com/k8se10/MW32011NCP/wiki/FAQs).

---

<a id="roadmap"></a>

## 🗺️ Roadmap: in development

Shipped in `v0.0.5-x64`: in-game updates, curved surfaces (preview), depth-aware dust (beta), the configurator, the
AI texture upscaler (opt-in), and the first real slice of ray-traced lighting (settings, a traced ambient-occlusion
pass and coloured bounce light) — all off by default; see [What's in `v0.0.5-x64`](#whats-in-v005-x64) above.

Further out:

- ☀️ **Ray-traced lighting, finished** (sun shadows, reflections, baked-lightmap rebaking, and calling the whole
  effect production-ready) through the project's own DXVK fork. Planned for `v0.0.7-x64`. `RayTracing` stays off by
  default until then.
- 🧠 **Faster first-time texture caching**: the first loads with upscaling on are the slowest while the cache fills.
- 🌐 **More Multiplayer controller support** (movement, aiming, firing) and killstreak controls.

---

<a id="how-it-works"></a>

## 🏗️ How it works

The mod loads through `d3d9.dll`: the game loads that file from its own folder before the Windows one, so no injector
is needed. From there it hooks the game's own engine functions, found by reverse engineering and located at startup
by signature scanning, and passes every real Direct3D 9 call through untouched.

| Part | File in the game folder | Source | What it does |
|---|---|---|---|
| **Loader** | `d3d9.dll` | [`loader/`](loader/) | Loads the other parts, hosts the [plugin API](PLUGIN_API.md), checks [`versions.json`](versions.json) for updates |
| **NCP** (the mod) | `plugins\mw32011ncp.dll` | [`proxy_d3d9/`](proxy_d3d9/) | Controller support, graphics features, button icons, `mw3ncp_config.ini`; picks Vulkan or Direct3D 9 |
| **NSP** (netcode security) | `plugins\mw32011nsp_security.dll` | [`security/`](security/) | Patches the base game's netcode vulnerabilities in every mode |

NCP and NSP work independently of each other. This three-part layout starts with `v0.0.5-x64`; in
`v0.0.4-x64` the loader and NCP are a single `d3d9.dll`, and the frozen `v0.3.5-x86` is a single `d3d9.dll` with no
NSP.

<details>
<summary><b>Design rules</b></summary>

- **Native calls, not emulation.** Controller input goes into the game's own per-frame input building, using XInput
  the mod links itself. Synthesized key presses are used only in a few documented cases where no native trigger
  exists (see [`CONTRIBUTING.md`](CONTRIBUTING.md)).
- **Graphics** hook the game's own render pipeline or write the game's own registered settings; there's no separate
  overlay renderer.
- **Security fixes** validate attacker-controlled data before the vulnerable original code runs.
- **Signatures resolve once at startup** and are cached for the session.
- **`iw5sp.exe` and `iw5mp.exe` are separate efforts.** Nothing found in one is assumed to apply to the other.

</details>

<details>
<summary><b>Repository layout and nested projects</b></summary>

| Path | What it is | License |
|---|---|---|
| [`loader/`](loader/), [`proxy_d3d9/`](proxy_d3d9/) | The loader and the mod | This repo's [`LICENSE`](LICENSE) |
| [`security/`](security/) | Netcode security component (formerly the separate `MW32011NSP` repo, merged with its full history 2026-09-12) | Own [`security/LICENSE`](security/LICENSE), with one responsible-disclosure clause |
| [`dxvk/`](dxvk/) | `MW32011DXVK`, this project's fork of DXVK for MW3 | zlib/libpng, see [`dxvk/README.md`](dxvk/README.md) |
| [`tools/iw5oat/`](tools/iw5oat/) | Fork of OpenAssetTools for 64-bit MW3 zone files. Developer tooling only, never shipped to players | **GPLv3**, see [`tools/iw5oat/LICENSE`](tools/iw5oat/LICENSE) |
| [`tools/ncp_mcp/`](tools/ncp_mcp/README.md) | `mw32011ncpmcp`, an MCP server for development: tiered permissions, confirmation tokens and the project rules enforced in code. Developer tooling only, never shipped to players | This repo's [`LICENSE`](LICENSE) |

Technical deep dive: [wiki Technical Documentation](https://github.com/k8se10/MW32011NCP/wiki/Technical-Documentation),
[`re_notes/known_issues_x64.md`](re_notes/known_issues_x64.md) and
[`re_notes/x64_migration/README.md`](re_notes/x64_migration/README.md).

</details>

---

<a id="contributing-and-support"></a>

## 🤝 Contributing and support

Contributions are welcome. Start with [`CONTRIBUTING.md`](CONTRIBUTING.md) and [`CODE_STANDARDS.md`](CODE_STANDARDS.md).
The security component has its own [`security/CONTRIBUTING.md`](security/CONTRIBUTING.md) and
[`security/CODE_STANDARDS.md`](security/CODE_STANDARDS.md). To report a security issue, see [`SECURITY.md`](SECURITY.md).
To build an add-on without touching this repo, see [`PLUGIN_API.md`](PLUGIN_API.md).
For AI-assisted development there is an MCP server, [`tools/ncp_mcp/`](tools/ncp_mcp/README.md), with permission tiers and the project rules built in.

Building from source needs Windows, Visual Studio (MSVC with the Windows 10 SDK) and MSBuild; see
[`CONTRIBUTING.md`](CONTRIBUTING.md) for the full setup.

This project is built in spare time and is free: no ads, no paid features, and the license forbids selling it. If
it's been useful to you, a donation is completely optional and genuinely appreciated.

[![Support on Ko-fi](https://img.shields.io/badge/support-ko--fi-FF5E5B?logo=ko-fi&logoColor=white)](https://ko-fi.com/officialk8)

---

<a id="credits"></a>

## 🙏 Credits

**Libraries and components**

- **[MinHook](https://github.com/TsudaKageyu/minhook)** (`proxy_d3d9/third_party/minhook/`): Copyright (C) 2009-2017
  Tsuda Kageyu, BSD 2-Clause-style license (`proxy_d3d9/third_party/minhook/LICENSE.txt`). Used for all function
  hooking.
- **Hacker Disassembler Engine (HDE) 32/64 C**, bundled with MinHook: Copyright (c) 2008-2009 Vyacheslav Patkov, same
  style of license (same `LICENSE.txt`).
- **[DXVK](https://github.com/doitsujin/dxvk)** (`proxy_d3d9/third_party/dxvk/`, v3.1.1, and this project's fork in
  [`dxvk/`](dxvk/)): Copyright (c) 2017 Philip Rebohle and contributors, zlib/libpng license
  (`proxy_d3d9/third_party/dxvk/LICENSE.txt`). Powers the `[Video] GraphicsApi=Vulkan` renderer and DLSS support.
  Using DXVK natively on Windows is unofficial per the upstream project. Release builds embed and load this project's fork; the stock v3.1.1 binary in `third_party` is the unmodified reference.
- **[NVIDIA Streamline](https://github.com/NVIDIAGameWorks/Streamline)** (`proxy_d3d9/third_party/streamline/`):
  Copyright (c) 2023 NVIDIA Corporation. Only the SDK headers are in this repo, under the MIT license
  (`proxy_d3d9/third_party/streamline/license.txt`). NVIDIA's signed runtime binaries (`sl.*.dll`, `nvngx_*.dll`) are
  not part of this project or its license: they're governed by NVIDIA's RTX SDKs License, redistributed unmodified,
  never committed here, and licensed for use on NVIDIA GPUs only. See [`LICENSE`](LICENSE)'s "Third-party components"
  section. NVIDIA, DLSS and RTX are trademarks of NVIDIA Corporation.
- **[RenderDoc](https://github.com/baldurk/renderdoc)** (`renderdoc_app.h` only, `proxy_d3d9/third_party/renderdoc/`):
  Copyright (c) 2015-2026 Baldur Karlsson, MIT license. Lets the mod trigger a GPU frame capture (F11, developer
  tooling) when RenderDoc is installed separately.
- **[ncnn](https://github.com/Tencent/ncnn)** (`proxy_d3d9/third_party/ncnn/`): Copyright Tencent, BSD 3-Clause
  license, and the **[Real-ESRGAN](https://github.com/xinntao/Real-ESRGAN)** x4plus model
  (`proxy_d3d9/third_party/realesrgan_models/`): Copyright Xintao Wang, BSD 3-Clause license. Used by the opt-in AI
  texture upscaling.
- **[OpenAssetTools](https://github.com/Laupetin/OpenAssetTools)** (`tools/iw5oat/`, GPLv3), based on
  [GuilhermeLobr's MW3 x64 fork](https://github.com/GuilhermeLobr/OpenAssetTools-X64-IW5-IW4x/tree/mw3-x64-support).
  Developer tooling, merged with its full history.

**Example plugins**

- **[VI Emotes](https://github.com/skicarver522/VI-Emotes)** by skicarver522, MIT license
  (`plugin_api/examples/vi_emotes/LICENSE-VI-Emotes.txt`): the clip format, wheel and behaviour ported by the
  `vi_emotes` plugin. Its emotes, icons and music are not in this repo; players get them from its own release.

**Techniques and shaders**

- **Frame pacing, wait coalescing and the `.iwd` read cache** (`[Video] FramePacingEnabled`, `WaitCoalescingEnabled`,
  `IwdReadAccelEnabled`) port their algorithms from
  **[legoliamneeson/MW3_Standalone_D3D9_Project](https://github.com/legoliamneeson/MW3_Standalone_D3D9_Project)**
  (Copyright legoliamneeson). That project's README asserts no redistribution license for the ported source; credited
  here per its own attribution note.
- **SMAA** (`[Video] Smaa*`) by Jorge Jimenez, Jose I. Echevarria, Belen Masia, Fernando Navarro and Diego Gutierrez
  ([iryoku/smaa](https://github.com/iryoku/smaa), Copyright 2013, MIT license): reference shader and lookup textures,
  used with the authors' notice preserved.
- **FSR 1.0 RCAS** sharpening (`[Video] FsrSharpenEnabled`) is ported from AMD's
  [FidelityFX-FSR](https://github.com/GPUOpen-Effects/FidelityFX-FSR) reference source (MIT license), with its license
  header preserved in `re_notes/shaders/fsr_rcas.hlsl`.

**Fonts**

- **[Isotherm Sans](https://github.com/k8se10/isotherm-sans)** (UI, Condensed and Italic styles), embedded as a
  private in-process font: a derivative of [Manrope](https://github.com/sharanda/manrope) (Copyright 2018 The Manrope
  Project Authors), SIL Open Font License 1.1 (`assets/fonts/IsothermSans-OFL.txt`).

The complete, authoritative list is in [`LICENSE`](LICENSE)'s "Third-party components" section.

---

<a id="license"></a>

## 📜 License

The author's own code is released under a custom, permissive license; see [`LICENSE`](LICENSE). Community and
contributed code is under the BSD 2-Clause license unless its contributor chose otherwise, and never under anything
more restrictive than the author's license. Third-party components keep their own licenses.

The source is fully open: free to use, modify and fork. The one restriction is that neither this project nor any
fork or derivative of it may ever be sold or charged for; it must stay free for everyone. Because of that restriction,
this license doesn't meet the OSI's formal "open source" definition, which requires no limits on commercial use.

It grants no rights to Call of Duty: Modern Warfare 3 itself: you need your own legitimate copy of the game.
`security/` has its own `LICENSE`, identical in substance with one extra component-specific clause; see
[`LICENSE`](LICENSE)'s scope note for how the two relate.

<div align="center">

*Not affiliated with or endorsed by Activision. Call of Duty and Modern Warfare are trademarks of Activision Publishing, Inc.*

</div>
