# MW32011NCP Plugin API

> [!TIP]
> Developing with an AI assistant? The [`mw32011ncpmcp`](../tools/ncp_mcp/README.md) MCP server gives it tiered permissions and enforces this project's rules.

Developer documentation for writing plugins for MW32011NCP (Native Community Patches). A plugin is a plain x64 DLL that the mod's loader (`d3d9.dll`) loads into the game process. It gets two things:

1. **The whole game process.** Hooks, memory read and write (including code pages), pattern scanning, executable memory. This is "total executable access": anything you can do in `iw5sp.exe` or `iw5mp.exe` from inside the process.
2. **The whole NCP mod.** Its settings, controller state, input injection, on-screen messages and modals, per-frame and GSC events, and the game addresses NCP has already resolved. This is the Core API.

The mod does ship first-party plugins of its own (the netcode security plugin and the emote wheel), signed with the project's own key (`security/signing/`), so they run in secured mode. Third-party plugins are never shipped, and loading them puts NCP in **UNSECURED MODE** (`[Plugins] Enabled=1`, explained below). Read [`docs/safety.md`](docs/safety.md) before you write or run one.

## Secured mode and unsecured mode

**Secured mode (the default).** Only first-party plugins run: the ones signed with this project's own key. They load even with `[Plugins] Enabled=0`. Two ship with the mod: the netcode security plugin, `plugins\mw32011nsp_security.dll`, and the emote wheel, `plugins\vi_emotes.dll` (never loaded in Multiplayer). Signed add-ons, released separately and offered in game by the updater, work the same way. Nothing else in `plugins\` is loaded.

**Unsecured mode (`[Plugins] Enabled=1`).** The loader stops being selective: every DLL in `plugins\` is loaded, from anyone, and each one runs with full access to the game process and to this mod. This project does not vet, sign or support those plugins, and a plugin that touches game memory can put a Steam account at risk of a VAC ban. So the mod says so: a warning modal on every launch, `UNSECURED MODE` on the build watermark, and a line in the log. Switch back to `Enabled=0` to return to secured mode. The first-party plugins are not what triggers it.

## Contents

| Path | What it is |
|---|---|
| [`include/mw3ncp_plugin_api.h`](include/mw3ncp_plugin_api.h) | The process-level ABI (API version 3). Hooks, memory, scanning, `GetCoreApi()`. |
| [`include/mw3ncp_core_api.h`](include/mw3ncp_core_api.h) | The NCP-level ABI (Core API version 10). Config, controller, input, UI, events, plugin bus and blobs, drawing in the world and behind the gun, the loaded map, temporary settings, level building. |
| [`include/mw3ncp_nsp_events.h`](include/mw3ncp_nsp_events.h) | The messages and blob the security plugin publishes on the bus. |
| [`docs/getting-started.md`](docs/getting-started.md) | Build and run your first plugin. |
| [`docs/process-api.md`](docs/process-api.md) | Reference for the process-level functions. |
| [`docs/core-api.md`](docs/core-api.md) | Reference for the Core API, with the list of resolved addresses. |
| [`docs/native-binds.md`](docs/native-binds.md) | Bind-dispatcher case numbers and the commands scripts wait for. |
| [`docs/safety.md`](docs/safety.md) | Risk, UNSECURED MODE, threading rules, what is and is not supported. |
| [`examples/hello_ncp/`](examples/hello_ncp/) | A small plugin that uses both halves of the API. |
| [`examples/plugin_menu/`](examples/plugin_menu/) | One settings window (F8) for every plugin that speaks [`mw3ncp_ui_protocol.h`](include/mw3ncp_ui_protocol.h). |
| [`examples/fun_effects/`](examples/fun_effects/) | Screen and world effects, kill and wave celebrations, a map viewer. All off by default; set from the menu or `fun_effects.ini`. |
| [`../emotes/mw3/`](../emotes/mw3/README.md) | The emote wheel that ships with NCP. Shows drawing your own character, posing others, a camera and holding movement. Campaign, Spec Ops and Survival only. |
| [`../tools/plugin_harness/`](../tools/plugin_harness/) | Runs a plugin against a test room without the game. |
| [`../tools/example_plugin_rgb_text/`](../tools/example_plugin_rgb_text/) | "RGB Text": recolors text and glyphs, and turns red on a security event from the bus. |
| [`../dev_plugins/`](../dev_plugins/README.md) | Developer tooling moved out of the core mod entirely (noclip, the glyph-position editor) -- never built for release, never greenlit. |

## The shape of a plugin

```c
#include "mw3ncp_plugin_api.h"
#include "mw3ncp_core_api.h"

__declspec(dllexport) int MW3NCP_PluginInit(const MW3NCP_PluginAPI* api)
{
    if (!api || api->apiVersion < 2) return 0;          // 0 = reject, the host unloads you
    const MW3NCP_CoreAPI* core = api->GetCoreApi();     // NULL if the NCP core mod is not installed
    api->Log("hello from my plugin");
    return 1;
}
__declspec(dllexport) void MW3NCP_PluginShutdown(void) {} // optional
```

Put the DLL in `plugins\` beside `d3d9.dll` and set `[Plugins] Enabled=1` in `mw3ncp_config.ini`. The loader writes `[plugin-loader]` lines to `ncp_loader.log`, and your `api->Log` lines go to `proxy_d3d9.log`.

## Versions

The structs only grow at the end, so a plugin built against an older header keeps working on a newer host. Check the version before using a newer field.

| API | Since | Adds |
|---|---|---|
| Plugin API 1 | 2026-08-25 | `InstallHook`, `RemoveHook`, `ReadMemory`, `WriteMemory`, `Log`, `GetGameWindow`, `GetGameModuleBase`, `SetTextGlyphColorOverride` |
| Plugin API 2 | 2026-12-11 | `WriteMemoryProtected`, `FindPattern`, `GetModule`, `EnableHook`, `AllocExecutable`, `FreeExecutable`, `GetCoreApi` |
| Plugin API 3 | 2026-12-27 | Several plugins can hook one function; `GetLoadedPlugin`, `IsUnsecuredMode` |
| Core API 1 | 2026-12-11 | Config, controller state, live game state, `SendKey`, `DispatchBind`, toasts, modals, frame and GSC callbacks, `GetNcpAddress` |
| Core API 2 | 2026-12-12 | `PluginMessageSubscribe`, `PluginMessageUnsubscribe`, `PluginMessagePublish` (the message bus) and `SharedBlobGet`, `SharedBlobSet` (the blob store) |
| Core API 3 | 2026-12-13 | `AddDeviceResetCallback`, `RemoveDeviceResetCallback`; frame callbacks run only on the back buffer |
| Core API 4 | 2026-12-15 | `AddPmoveTickListener`, `RemovePmoveTickListener` ("NativeHookIW5," a pre/post relay on the engine's per-tick movement call, for dev-only plugins that would otherwise need their own hook on a target the core mod already owns) |
| Core API 5 | 2026-12-15 | `GetFocusedGlyphHint`, `GetManualGlyphPosition`, `GetGameplayHintDrawPosition`, `GetGameplayHintNudge`, `SetGameplayHintNudge`, `SetSwallowMouseClicks` (the glyph-position calibration surface `dev_plugins/glyph_editor` uses) |
| Core API 6 | 2026-12-15 | `TriggerSelfMemoryDump`, `TriggerSelfSamplingProfile`, `TriggerGpuCapture`, `SetAiSpawnDisabled`, `GetAiSpawnDisabled` (the real F9/F10/F11/F4 dev actions, now used by `dev_plugins/dev_hotkeys` and `dev_plugins/ai_suppress`) |
| Core API 7 | 2026-12-21 | `AddViewmodelPassCallback`, `RemoveViewmodelPassCallback`, `GetPassView`, `AcquireViewmodelMask` (draw behind the first-person gun; single player) |
| Core API 8 | 2026-12-27 | `ConfigOverride`, `ConfigOverridesClear` (temporary settings, in memory only) |
| Core API 9 | 2026-12-27 | `StartLevelBuild`, `GetLevelBuild`, `CancelLevelBuild` (levels built from the player's own game files) |
| Core API 10 | 2026-12-30 | `SetMovesWithCamera` (DLSS). Frame callbacks now come at any size the game draws at; v0.0.7 only called them with render scale on |
| Core API 11 | 2027-01-01 | `SetScenePassInMenus`: what a plugin draws into the world stays while the pause menu is open |

Plugin API 2 and the Core API are x64 only (the x86 line is frozen and gets no updates).
