# dev_plugins/

Dev-only tooling, shipped as plugins and never bundled into a release zip.

## Why this exists

A feature class like noclip/godmode, or a live editor that reads and writes the game's own native menu/UI state,
is useful to a developer and risky in a released, always-loaded binary -- even gated behind a `[Developer]`
config key that defaults off, the logic itself is still present in every copy of the shipped core mod, one
binary edit away from being re-enabled. Moving that class of feature here means the shipped core mod simply does
not contain it: the only way to get this behavior at all is to build and load one of these plugins yourself.

This is the standing convention for any future dev tool of this shape (2026-12-15), same treatment `fun_effects`'
own dev-only examples and this folder's `freecam` already get:

- Lives here as source only, in the project repo. Not built by the release packaging script
  (`tools/package_release.ps1`), not in a release zip, not greenlit/signed.
- Loads like any other third-party plugin: drop the built `.dll` in `<game>\plugins\` and set
  `[Plugins] Enabled=1` (puts NCP in UNSECURED MODE -- see `plugin_api/docs/safety.md`).
- Built with each plugin's own `build.bat` (plain `cl /LD`), not an MSBuild project -- keeps these decoupled from
  the core mod's own build and from each other.

## NativeHookIW5

Several of these tools need to act at the exact moment a native engine hook already fires on -- but MinHook only
allows one hook per target, and the core mod is usually already there first. `NativeHookIW5` (Core API v4,
`proxy_d3d9/src/native_hook_iw5_x64.h`) is the core mod's own answer: one real hook, relaying to a plain list of
registered listeners before and after the real call. A dev plugin registers a listener and does its own
SEH-guarded read/write through the Process API it already has (`ReadMemory`/`WriteMemory`/`WriteMemoryProtected`)
-- the core mod itself carries no feature-specific logic for whatever the listener does with it.

## Plugins here

- **`freecam/`** -- F6 toggles the engine's own noclip movement (single player). Moved out of the core mod
  2026-12-15 (previously `[Developer] FreeCamera`); uses `AddPmoveTickListener`.
- **`glyph_editor/`** -- F2 toggles drag calibration of controller-glyph positions (menu items and gameplay
  hints), F3 exports to `exported_glyph_positions.txt`. Moved out of the core mod 2026-12-15 (previously
  `[Developer] GlyphPositionEditMode`); uses `GetFocusedGlyphHint`/`GetManualGlyphPosition`/
  `GetGameplayHintDrawPosition`/`GetGameplayHintNudge`/`SetGameplayHintNudge`/`SetSwallowMouseClicks`. The real
  calibrated-position table and the gameplay-hint nudge APPLICATION both stay in the core mod -- only the
  drag/hit-test/export half moved here.
- **`dev_hotkeys/`** -- F9 (full process memory dump), F10 (CPU sampling profile), F11 (RenderDoc frame
  capture). Moved out of the core mod 2026-12-15 (previously `[Developer] DevHotkeys`, which only ever gated
  F9/F10 -- F11 had no gate at all); uses `TriggerSelfMemoryDump`/`TriggerSelfSamplingProfile`/
  `TriggerGpuCapture`. The real capture actions are unchanged, in the core mod -- only the hotkey-watching
  moved.
- **`ai_suppress/`** -- F4 toggles `ai_disableSpawn` (blocks new AI spawns; also an easy Survival round-skip).
  Moved out of the core mod 2026-12-15 (previously `[Developer] AiSpawnDisableHotkey`); uses
  `SetAiSpawnDisabled`/`GetAiSpawnDisabled`. The real dvar write is unchanged, in the core mod -- only the
  hotkey and status readout moved.
