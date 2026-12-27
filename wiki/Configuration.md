# Configuration

## Overview

Every setting lives in **`mw3ncp_config.ini`**, which the mod writes next to `d3d9.dll` the first time it runs. Each option is pre-filled with its default and a comment explaining it, so nothing needs configuring to get started.

- **Most changes hot-reload**: save the file and the mod picks the change up within about a second. A few video settings say in their comment that they need a game restart (for example `InternalRenderScalePercent` and `GraphicsApi`).
- **Configs carry forward across updates.** An internal `[Meta] ConfigVersion` marker (don't edit it) lets the mod migrate an older file. Your tuned values are kept and renamed keys are carried over. A migration can also reset a setting that turned out to be harmful: `v0.0.4-x64` turns `SkipRedundantShadowActivation` back off.
- **Invalid values** are corrected to the default, and the mod shows an on-screen report listing what it changed.

**Location:** the same folder as `d3d9.dll` (your MW3 install folder). **Format:** plain INI, `[Section]` headers, `Key=Value`, `;` comments.

## Key Reference

The player-facing keys. The file also contains developer diagnostics (mostly under `[Overlay]` and `[Developer]`, since the `[Experimental]` section was folded into `[Video]`/`[Developer]` in config v56); leave those at their defaults unless a bug report asks you to change one.

### Controls

| Section | Key | Default | What it does |
|---|---|---|---|
| `[General]` | `DisableControllerInput` | `0` | `1` turns off all controller input injection (keyboard/mouse safe mode) and keeps every visual feature |
| `[General]` | `CheckForUpdates` | `1` | Check GitHub for a newer release at startup and show your version's status; `0` = never (no network access). Since `v0.0.5-x64` |
| `[Look]` | `SensitivityHorizontal` / `SensitivityVertical` | `250` / `145` | Look turn rate at full stick deflection, degrees per second |
| `[Look]` | `AdsSlowdownStrength` | `1.75` | How much aiming down sights slows look, in proportion to zoom (`0` = off) |
| `[Look]` | `AdsSlowdownBaseline` | `0.65` | Scales the ADS slowdown at every zoom level |
| `[Look]` | `AdsCloseRangeSlowdownStrength` | `0.35` | Extra slowdown for low-zoom sights (pistols, iron sights) |
| `[Look]` | `InvertLook` | `0` | Inverts vertical look |
| `[Look]` | `AccelerationRampMs` | `33` | Milliseconds for look speed to ramp up after the stick leaves center |
| `[Stance]` | `ProneHoldThresholdMs` | `400` | B: hold time that counts as a hold (prone) rather than a tap (crouch) |
| `[Interact]` | `HoldThresholdMs` | `300` | X: hold time before Interact fires; a shorter tap reloads |
| `[Survival]` | `ReadyUpHoldThresholdMs` | `740` | Y: hold time to ready up between Survival waves; a shorter tap switches weapon |
| `[Movement]` | `AutoMantleEnabled` | `0` | Mantle automatically while sprinting into an obstacle |
| `[Bindings]` | `ButtonLayout` | `Default` | `Default`, `Tactical`, `Lefty`, `TacticalLefty` or `Custom`; see [[Controller Setup]] |
| `[Bindings]` | `StickLayout` | `Default` | `Default`, `Southpaw`, `Legacy` or `LegacySouthpaw` |
| `[Bindings]` | `FlipTriggers` | `0` | Swaps RT↔RB and LT↔LB on top of the layout |
| `[Bindings]` | `GlyphStyle` | `Xbox360` | Button-prompt art: `Xbox360`, `XboxModern` or `PlayStation`. Used only when `GlyphStyleAuto=0` |
| `[Bindings]` | `GlyphStyleAuto` | `1` | Picks the glyph art from the connected controller |
| `[CustomBinds]` | `Fire`, `Ads`, `Lethal`, … | layout defaults | Per-action button assignment, used only with `ButtonLayout=Custom`. Values: `RT LT RB LB X Y A B LS RS Start Back` |
| `[Vibration]` | `Enabled` | `1` | Controller rumble on firing and on taking damage |
| `[Vibration]` | `FireIntensity` / `FireDurationMs` | `1.0` / `180` | Strength and length of the fire pulse |
| `[Vibration]` | `DamagePerPoint` / `DamageMaxIntensity` / `DamageDurationMs` | `0.12` / `1.0` / `280` | Damage rumble scaling, cap and length |
| `[Gyro]` | `Enabled` | `0` | DualSense gyro aim (preview) |
| `[Gyro]` | `Sensitivity` / `InvertPitch` / `InvertYaw` / `OnlyWhileAds` | `0.25` / `0` / `0` / `0` | Gyro tuning |
| `[Options]` | `NativeSettingsMenu` | `1` | NCP's settings inside the game's own Options menu (Options, NCP SETTINGS). Campaign, Special Ops and Survival |
| `[Bindings]` | `EngineGlyphs` | `1` | The game draws the button icons inside its own text. `0` = the older icons on top |

### Video and performance

Unless noted, these apply to Campaign/Survival only. Multiplayer gets Vulkan, render scale and the performance fixes.

| Section | Key | Default | What it does |
|---|---|---|---|
| `[Video]` | `GraphicsApi` | `Vulkan` | `Vulkan` renders through the bundled DXVK fork (needed for DLSS); `LegacyD3D9` is the game's own renderer. Applies to Multiplayer too since `v0.0.7-x64` |
| `[Video]` | `DropTextureCopies` | `1` | Keeps each texture once instead of twice with Vulkan, which saves a lot of memory. Multiplayer too. Needs a restart |
| `[Video]` | `PreferredGpuName` | empty | Part of the name of the graphics card to use (`NVIDIA`, `4080`...), on a PC with more than one. Multiplayer too. Needs a restart |
| `[Video]` | `CurvedSurfaces` | `0` | Rounds off low-polygon surfaces (preview, needs `Vulkan`) |
| `[Video]` | `StreamlineEnabled` | `0` | NVIDIA DLSS/DLAA (RTX GPUs, needs `Vulkan`). Pick the mode with `DLSSModeX64` below |
| `[Video]` | `InternalRenderScalePercent` | `0` | Renders the 3D scene at this percentage of your resolution (`0` = off, `100` = native, above 100 supersamples). Needs a restart. Campaign/Survival **and** Multiplayer. How high stays smooth depends on the map and mode |
| `[Video]` | `MotionBlurEnabled` | `0` | Camera motion blur from any look input |
| `[Video]` | `MotionBlurStrength` / `MotionBlurCenterFalloff` | `1.00` / `1.00` | Blur amount; how much the screen center stays sharp |
| `[Video]` | `FsrSharpenEnabled` / `FsrSharpenStrength` | `0` / `0.30` | AMD FSR 1.0 RCAS sharpening (not yet live-confirmed) |
| `[Video]` | `ForceAnisotropicFiltering` | `0` | Forces 16x anisotropic texture filtering |
| `[Video]` | `ForceHighQualityLighting` | `0` | Recomputes model lighting every frame instead of reusing a cache |
| `[Video]` | `ForceHighQualityShadows` | `0` | Turns off the game's "fast sun shadow" mode (not yet live-confirmed) |
| `[Video]` | `FramePacingEnabled` | `1` | Smoother frame pacing at the game's own `com_maxfps` cap |
| `[Video]` | `WaitCoalescingEnabled` | `1` | Replaces coarse engine waits with high-resolution ones |
| `[Video]` | `IwdReadAccelEnabled` | `1` | Serves `.iwd` archive reads from memory-mapped files |
| `[Video]` | `PauseBlurStepCap` | `2` | Performance fix: caps a render-scale-dependent blur loop while paused (`0` = off) |
| `[Video]` | `SkipRedundantConsoleFontInit` / `SkipRedundantOrchestratorExtraCalls` | `1` | Performance fixes for x64-only redundant engine work |
| `[Video]` | `SkipRedundantMasterSequencerReactivation` | `0` | Another redundant-work skip. Off by default: it never actually ran before 2026-12-08 (its code address failed to resolve), so its effect is untested |
| `[Video]` | `SkipRedundantShadowActivation` | `0` | **Leave off.** It breaks close-up shadows |
| `[Video]` | `SmaaEnabled` | `0` | SMAA anti-aliasing. Parked: currently looks worse than off |
| `[Video]` | `MaxUpscaledTextureSize` | `0` | Largest side, in pixels, an upscaled texture is used at, for a card short of video memory; bigger cached copies are used one or more detail levels lower. `0` = no limit (full upscale) |
| `[Video]` | `TextureRenderRes` | `1x` | AI texture upscaling (`2x`/`3x`/`4x`), Real-ESRGAN. Opt-in, off by default; the cache fills as you play and first loads with it on are slower while it does |
| `[Video]` | `CustomAssetOverrides` | `1` | Loads replacement textures from `custom_assets\` (this is how the mod's own main-menu art is applied) |
| `[Video]` | `DLSSModeX64` | `3` | DLSS mode: `0` off, `1` Max Performance, `2` Balanced, `3` Max Quality, `4` Ultra Performance, `5` Ultra Quality, `6` DLAA. Above 100% render scale the mod switches to DLAA for that session |
| `[Video]` | `LiveBlurStepCap` | `3` | The same blur-loop cap as `PauseBlurStepCap`, during gameplay. A quality/performance trade-off; raise it or set `0` if shadows look different |
| `[Plugins]` | `Enabled` | `0` | Loads plugin DLLs from the `plugins` folder. The plugins that ship with the mod load regardless |
| `[Plugins]` | `NcpCoreEnabled` / `NetcodeSecurityEnabled` | `1` / `1` | Turn the mod or the netcode fixes off separately. Needs a restart |
| `[Plugins]` | `EmotesEnabled` | `1` | The emote wheel. Never loaded in Multiplayer. Needs a restart |

**Aim assist does not exist** in this mod. It was permanently removed on the old 32-bit line after VAC-risk research, and there is no `[AimAssist]` section.

## See Also

- [[Controller Setup]] — layout tables
- [[Known Issues]] — per-feature status
- [[Troubleshooting]] — if a setting doesn't seem to apply
