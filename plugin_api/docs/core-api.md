# Core API reference (`mw3ncp_core_api.h`)

The NCP mod's own services. Get the table inside `MW3NCP_PluginInit` with `api->GetCoreApi()`. It returns NULL if `plugins\mw32011ncp.dll` is not installed, so check it. `coreApiVersion` is 6 today (v1: identity/config/live state/input/UI/events/resolved addresses; v2 added plugin intercommunication, below; v3 added the device-reset callback; v4 added NativeHookIW5, below; v5 added glyph calibration, below; v6 added the dev capture triggers, below). The table only grows at the end, so a plugin built against the v1 header keeps working unmodified — check `coreApiVersion` before calling a newer function.

All functions are plain C, never throw, and return 0 or NULL on bad input.

## Identity

| Function | Returns |
|---|---|
| `GetVersion()` | NCP's version string, for example `0.0.6-x64`. |
| `IsReleaseBuild()` | 1 for an official release build, 0 for a developer build. |
| `GetGameExecutable()` | `MW3NCP_GAME_SP` (1, `iw5sp.exe`), `MW3NCP_GAME_MP` (2, `iw5mp.exe`) or `MW3NCP_GAME_UNKNOWN` (0). Gate anything that only makes sense in one of them. |

## Config

`mw3ncp_config.ini` through `ConfigGetInt`, `ConfigGetString`, `ConfigSetString`. Section and key names are exactly as in the file. NCP re-reads the file about once a second, so a change to a hot-reloadable key applies live; some keys only apply at launch (the file's own comments say which). `ConfigSetString` rewrites the file: do not call it every frame. A plugin can also keep its own `[YourPlugin]` section in the same file.

### Temporary settings (v8)

| Function | What it does |
|---|---|
| `ConfigOverride(section, key, value)` | Lays your value over the player's own setting, in memory only. The settings file is never written for it. Returns 1 when taken |
| `ConfigOverridesClear()` | Puts the player's own settings back now |
| `StartLevelBuild(folder, levels, needMb)` | Builds levels out of the player's own game files with a recipe of yours, in the background ([level builder](../../tools/level_builder/README.md)). Signed add-ons need not call it: a `level.recipe` is enough |
| `GetLevelBuild(&percent, text, size)` | How far it is, or what went wrong |
| `CancelLevelBuild()` | Stops it |

For a mode or level that needs other settings while it runs. Call it before you load your level or in it; settings NCP re-reads while the game runs take effect within a tick. NCP puts the player's own back by itself once they are in the main menu again after a level (left, over or disconnected), or when no level was reached within two minutes. After a crash there is nothing to undo: the next launch reads the file as the player left it.

Not allowed: `[Plugins]`, `[Firewall]`, `[Developer]`, update checks, turning the controller off, and what is only read at launch (`ModZones`, `GraphicsApi`, `PreferredGpuName`). Up to 48 at a time. While any are in force NCP does not save its own settings file, and `ConfigGetInt`/`ConfigGetString` return the value in force.

## Live state

| Function | Meaning |
|---|---|
| `GetControllerState(&state)` | Fills `MW3NCP_ControllerState`: raw XInput button bits and triggers, and both sticks in [-1, 1] after NCP's deadzone and response curve. Returns 0 when no controller is connected. |
| `IsMenuActive()` | A game menu has the input. |
| `IsGameplayPaused()` | The gameplay tick has stopped (pause menu). |
| `IsInSurvivalMode()` | On a Survival map (SP). |

## Input

| Function | Meaning |
|---|---|
| `SendKey(vk, down)` | Posts a real `WM_KEYDOWN`/`WM_KEYUP` to the game window, as a keyboard would. |
| `DispatchBind(case)` | Runs one native bind-dispatcher case, as NCP's own controller buttons do (this also sends the command notify scripts wait on). SP only. The case numbers are in [`native-binds.md`](native-binds.md). Call the down case on press and the up case on release. |

## UI

`ShowToast(text, ms)` is a short on-screen message in NCP's own style. Modals block until dismissed: `ModalShow(tag, text, flags)`, then poll `ModalTakeChoice(tag)` (1 confirmed, 2 cancelled, 0 not yet) from a frame callback. Use a tag of your own at or above `0x10000`. Text can start with a control byte: `\x03` heading, `\x01` warning colour, `\x02` positive colour, as in NCP's own modals.

## Events

| Function | Callback runs |
|---|---|
| `AddFrameCallback(fn)` / `RemoveFrameCallback(fn)` | On the render thread, after NCP's overlay and just before the game's `EndScene`, while the back buffer is the render target (normally once per frame; time animations from a clock). `fn(void* IDirect3DDevice9)`. |
| `AddDeviceResetCallback(fn)` / `RemoveDeviceResetCallback(fn)` (v3) | Right before the game resets the D3D9 device, and right after it replaces it. Release every `D3DPOOL_DEFAULT` resource and state block there, or changing resolution fails. Recreate them in your next frame callback. |
| `AddGscNotifyCallback(fn)` / `RemoveGscNotifyCallback(fn)` | For every script notify with a resolvable name, on the script thread. `fn(const char* name, unsigned ownerId)`. |

There is no limit on the number of plugins, callbacks or message subscribers. A callback that faults is removed and the fault is logged, so one bad plugin cannot take every frame down. `Remove...` and `PluginMessageUnsubscribe` wait for a call already running on another thread (up to 2 seconds), so after they return your callback is not running; calling them from inside the callback returns at once. Do not hold a lock your callback needs while removing it. Keep callbacks fast: the GSC callback fires thousands of times a minute, so compare the name first and return.

`ownerId` is the script entity id the notify was sent on. Names to know: `death`, `wave_started`, `wave_ended`, `armory_open`, `armory_opened`, `armory_closed`, `survival_player_ready`, `survival_all_ready`.

NCP's policy on GSC is read and trigger, not inject: this API lets you observe script notifies. It does not let you add script bytecode.

## World space (v3, single player)

Call `RequestSceneAccess` in `MW3NCP_PluginInit` first. `examples/fun_effects` shows full-screen passes that rebuild world positions from depth, and world-space particles.

| Function | Notes |
|---|---|
| `AddScenePassCallback(fn)` / `RemoveScenePassCallback(fn)` | Once per frame after the 3D scene and before the HUD, in a level with no menu open. The render target is the scene image. |
| `GetSceneCamera(out)` | Origin, right/up/forward and half-FOV tangents. |
| `AcquireSceneDepthTexture()` | R32F linear depth along forward, in game units; 0 or very large is sky. `Release()` it before the callback returns. |

World position of the pixel at (u, v) with depth d: `origin + (forward + right * ((2u - 1) * tanHalfFovX) + up * ((1 - 2v) * tanHalfFovY)) * d`.

## The loaded map (v3, single player)

Read from the map's assets, so it covers the whole level. Call `RequestMapData` once. It needs no ray tracing. See `examples/fun_effects/map_view.h`.

| Function | Notes |
|---|---|
| `GetMapState()` | 0 no level, 1 loading (entities and lights usable), 2 ready. |
| `GetMapName(out, size)` | For example `maps/mp/mp_dome.d3dbsp`. |
| `GetMapEntityCount` / `GetMapEntity` | Class name, target names, model, origin and angles: spawn points, script points, triggers. |
| `GetMapLightCount` / `GetMapLight` | Type (1 sun, 2 spot, 3 omni), colour, position, direction, radius, cone. |
| `RaycastMap(origin, direction, maxDistance, out)` | Nearest drawn surface: position, normal, distance, world or static model. This is render geometry, not collision: invisible clip walls are not in it, and moving objects and characters are not either. |

## Resolved addresses (`GetNcpAddress`)

Addresses NCP already found by signature scan in the running game, so you do not have to repeat the scan. NULL when NCP has not resolved it (Multiplayer, or a scan failed).

| Name | What it is |
|---|---|
| `stanceDispatch` | The native bind dispatcher: `void (*)(int client, int caseNumber, int sourceId)`. What `DispatchBind` calls. |
| `kbuttonActivate` / `kbuttonDeactivate` | `void (*)(int* kbutton, int sourceId, int timestamp)`: press and release a native kbutton. |
| `pauseToggle` | The native pause toggle. |
| `fireKbutton`, `adsKbutton`, `reloadKbutton`, `sprintKbutton`, `holdBreathKbutton` | Data pointers to the real `kbutton_t` structs. |
| `timestamp` | Pointer to the game's tick time (milliseconds). |

These are NCP internals: they can change meaning between NCP versions. Check `GetVersion()` if you depend on them.

## Plugin intercommunication (v2)

One message bus and one shared blob store per game process — every loaded plugin shares the same ones, not one each. This is how plugins talk to each other (and to the mod) without needing to know who else is loaded.

**Messages.** `PluginMessagePublish(topic, data, size)` fans a message out synchronously, on your own calling thread, to every current subscriber of that exact topic plus every subscriber of the wildcard topic `"*"`. `size` is capped at 4096 bytes — call returns 0 over that, nothing is sent. Subscribe with `PluginMessageSubscribe(topic, fn)`, where `fn(const char* topic, const void* data, unsigned size, const char* senderName)`; `data`/`size` are only valid for the duration of the call, copy them if you need them afterwards. `senderName` is the publisher's own module file name (for example `"other_plugin.dll"`), or `""` if it could not be resolved. A subscriber that faults is removed, the same policy as a frame/GSC callback. Remove yours in `MW3NCP_PluginShutdown`. NCP does not interpret topics or payloads, apart from the well-known names listed at the end of this page — agree on a convention with whatever plugin you want to talk to (or publish on a topic and see who's listening).

**Shared blobs.** `SharedBlobSet(name, data, size)` / `SharedBlobGet(name, out, outSize)` are a small, named, in-memory key/value store — any number of entries, 64 KiB each, living for the game session and gone when the process exits. This is the closest thing to shared memory this API offers, without handing a raw pointer between plugins or opening real OS shared memory. `SharedBlobGet` copies into `out` (truncated to `outSize`) and returns the blob's real size, 0 if the name doesn't exist — call it once with `outSize` 0 just to get the real size, then again with a big-enough buffer. `SharedBlobSet` with `size` 0 deletes the entry.

Use messages for "something happened, and whoever's listening should react now"; use shared blobs for "here's some state another plugin might want to read later, whether or not it's loaded yet." Neither requires load-order coordination between plugins.

## Well-known bus names

These are published by first-party plugins; the shapes live in `plugin_api/include/mw3ncp_nsp_events.h`.

| Name | Kind | From | What it carries |
|---|---|---|---|
| `nsp.event` | message | `mw32011nsp_security.dll` | One `MW3NCP_NspEvent` each time a security protection acts (a P2P, lobby, member-join or fragment copy clamped or refused, an oversized copy, or a rate-limit hit). At most one per kind every 500 ms. `enforced` is 1 when the packet was really changed or dropped, 0 when it was only logged. |
| `nsp.stats` | blob | `mw32011nsp_security.dll` | One `MW3NCP_NspStats` with exact per-kind counts for the session, rewritten with each published event. |

The main mod listens to `nsp.event` itself and shows a notice (at most every 15 seconds) for enforced events. The RGB Text example plugin turns its text red for four seconds on an enforced event. Both work only while the main mod and the security plugin are loaded together; each works the same alone.

## A plugin menu

`SetUiCapture(1)`, called every frame while your window is open, stops new key and button presses reaching the game, holds its view still and pauses controller gameplay input. Triggers, buttons, the D-pad and the right stick that are still held when it ends stay ignored until the player lets go of them. It lapses after a second without a call; `SetUiCapture(0)` ends it at once. `GetUiMouse` gives the cursor, buttons and wheel.

To add settings to the shared menu instead of drawing your own, include `mw3ncp_ui_protocol.h`, answer `MW3NCP_UI_QUERY` with one `MW3NCP_UI_SECTION` per page, and apply `MW3NCP_UI_SET`. See `examples/fun_effects`.

## NativeHookIW5 (v4, single player)

`AddPmoveTickListener`/`RemovePmoveTickListener` register a listener on the engine's own per-tick movement call. MinHook allows exactly one hook per native target, and the core mod's own detour is already there -- this is the way around that. Your callback fires every real tick, twice: `phase` 0 right before the real call, `phase` 1 right after. `playerStatePtr` is the raw address of the tick's own player-state pointer-to-pointer; `ReadMemory` it to get the real base pointer, then read/write through the Process API the same way the core mod's own hooks do (`pm_type` lives at base+4). Undo anything you changed by `phase` 1, or the rest of the game keeps seeing your override past this tick. See `dev_plugins/freecam` for a full example (noclip via a forced `pm_type`), and `dev_plugins/README.md` for why this exists -- it is the intended landing spot for dev-only tooling that would otherwise need to live in the core mod itself.

## Glyph calibration (v5)

The read/write surface `dev_plugins/glyph_editor` uses for the F2/F3 drag calibration tool that used to live
in the core mod itself. The core mod keeps the real, shipped data (the calibrated-position table, the
gameplay-hint nudge values and their application every frame) and the debounced "what's really focused right
now" lookup it already needed for the shipped glyph-substitution feature; everything interactive (drag math,
hit-testing, the on-screen handles, export) is now the plugin's job.

- `GetFocusedGlyphHint(outGroupName, outGroupNameSize, outDepth, outIndex, outSiblingCount)` -- 1 when a menu
  item is genuinely, stably focused right now (debounced over several frames).
- `GetManualGlyphPosition(groupName, depth, index, siblingCount, outX, outY)` -- 1 when that item already has a
  calibrated position, so a drag can seed from it instead of starting blind.
- `GetGameplayHintDrawPosition(slotName, roleName, outTextX, outTextY, outIconX, outIconY)` -- 1 when that
  gameplay hint (`"Interact"`/`"ReadyUp"`/`"Reload"`/`"Mantle"`/`"Qte"`, `"Default"`/`"Condensed"`) drew this
  frame, with its current (already-nudged) handle positions.
- `GetGameplayHintNudge`/`SetGameplayHintNudge(slotName, roleName, ...)` -- read or write that slot's real
  nudge; a write takes effect in the core mod's own draw code the very next frame, same as a shipped
  calibration value.
- `SetSwallowMouseClicks(on)` -- while on, the real game never sees mouse input at all (move, buttons, wheel,
  plus `GetCursorPos`/`SetCapture`/`ClipCursor` isolation), so a drag click can't also reach the real menu
  underneath it; keyboard, controller and menu navigation stay unaffected. Renew every frame you want it on --
  it lapses after 1 second without a call, same shape as `SetUiCapture` (which is broader: it also holds
  keyboard/controller input).

See `dev_plugins/glyph_editor` for the full, working example.

## Dev capture triggers (v6)

The three remaining F-key dev actions that used to live directly in the core mod's own WndProc, plus the one
F4-driven dvar toggle -- moved out for the same reason as everything else in this section. Each wraps a real,
already-shipped action; the core mod does the same work it always did, just no longer decides when to do it.

- `TriggerSelfMemoryDump()` -- a full process memory dump next to the DLL (can be several GB; call it off a
  key edge, never every frame).
- `TriggerSelfSamplingProfile()` -- an in-process CPU sampling profile.
- `TriggerGpuCapture()` -- a RenderDoc frame capture, if RenderDoc is attached.
- `SetAiSpawnDisabled(on)` -- the real `ai_disableSpawn` dvar write; returns 1 on success, 0 if the write path
  isn't available (nothing is applied in that case). `GetAiSpawnDisabled()` reads the current state back.

See `dev_plugins/dev_hotkeys` (F9/F10/F11) and `dev_plugins/ai_suppress` (F4) for the full, working examples.

## The first-person pass (v7, single player)

The game draws the player's gun and hands first, into a freshly cleared depth buffer, and the world after them. The core
mod has one hook on that draw (shared with ray tracing, on or off) and raises your callback right after the gun:

| Function | Notes |
|---|---|
| `AddViewmodelPassCallback(cb)` / `RemoveViewmodelPassCallback(cb)` | Called once per frame at that moment, with the device. The render target is the game's scene target; its depth buffer holds only the gun so far. Draw with depth test and depth write on (LESSEQUAL): you end up behind the gun, and the world drawn next covers you wherever it is nearer. The game's lighting, fog and post effects do not apply to what you draw. Restore every state you change, render targets and the depth surface included. Not called while no gun is drawn, so keep a fallback (for example the scene pass). |
| `GetPassView(out)` | Only inside that callback. The game's view, projection and view-projection matrices (row-major, `mul(float4(p, 1), m)`), the camera's world position, and `cameraRelative`: the game draws relative to the camera, so when it is 1 subtract `cameraOrigin` from world positions first. Standard depth (near 0, far 1), near plane about 4 units. |
| `AcquireViewmodelMask()` | The gun and hands as an A8R8G8B8 texture, white where they are, at the game's internal render size; sample it by screen position (it lines up with a scene pass at any render scale). For effects drawn in the scene pass that must not cover the gun: turn it into a stencil or `clip()` against it. NULL until drawn; the first call switches it on, so call it once in `PluginInit`. `Release()` it before the callback returns. |
