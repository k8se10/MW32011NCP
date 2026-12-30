# Plugin API

The full developer documentation is in [`plugin_api/`](plugin_api/README.md): the headers, a reference for every function, getting-started steps, the native bind numbers, an example plugin and the safety rules. This page is the short version, plus the loader's rules.

A plugin is a plain x64 DLL that `d3d9.dll` (the loader) loads from the `plugins` folder at startup. It gets:

- **The whole game process:** hooks, memory read and write (including code pages), pattern scanning and executable memory. This is the *process API* (`mw3ncp_plugin_api.h`, version 3).
- **The whole mod:** settings, controller state, key and bind input, on-screen messages and modals, per-frame and script-notify events, and the game addresses NCP has resolved. This is the *Core API* (`mw3ncp_core_api.h`, version 10).
- **Each other:** a message bus and a shared blob store, so plugins can talk to each other and to the mod without knowing who else is loaded.

The API only exists on x64. The x86 line is frozen and gets no updates.

## Secured and unsecured mode

`[Plugins] Enabled=0` (the default) is **secured mode**: the `plugins` folder is not scanned, apart from the first-party plugins (the netcode security fixes and the emote wheel), which load by themselves. `[Plugins] Enabled=1` is **UNSECURED MODE**: every DLL in `plugins\` is loaded, a warning modal appears on every launch, and the build watermark reads `... - UNSECURED MODE`.

Third-party plugins are never shipped with the mod, are not vetted, and can read and write any game memory. That can put a Steam account at risk of a VAC ban whether or not you are online. If you do not know why a plugin needs that access, do not run it. This project makes no safety, correctness or VAC-risk claim about any plugin; that sits with whoever wrote it and whoever enabled it. Read [`plugin_api/docs/safety.md`](plugin_api/docs/safety.md) before you write or run one.

### First-party plugins

A plugin signed by this project loads even with `Enabled=0` ([`loader/src/plugin_host.cpp`](loader/src/plugin_host.cpp)). It carries a `<dll>.sig` file: a 64-byte ECDSA P-256 signature over the DLL's SHA-256, made with the project's own key (the public half is embedded in the loader, the private half is never in the repo). A swapped DLL or a missing or forged signature means the DLL is treated as third-party and only loads in unsecured mode.

Two are in the release zip. The first is `plugins\mw32011nsp_security.dll`, the netcode security fixes (built from [`security/tools/ncp_plugin_netcode_fixes/`](security/tools/ncp_plugin_netcode_fixes/)). It is defensive only: bounds checks on real vulnerable code paths and a rate-limiting firewall, never a read of gameplay-entity state. It ships from `v0.0.4-x64`.

The second, from `v0.0.7-x64`, is `plugins\vi_emotes.dll`, the emote wheel (built from [`emotes/mw3/`](emotes/mw3/README.md)). It reads and poses the game's characters, so the loader only loads it into `iw5sp.exe` (Campaign, Special Ops and Survival), signed or not, and never into Multiplayer. `[Plugins] EmotesEnabled=0` turns it off. No emotes are bundled: the player accepts their download in game or supplies a zip.

Nothing else is bundled. Signed add-ons, released separately, are offered in game by the updater and load the same way.

## Enabling plugin loading

```ini
[Plugins]
Enabled=1
```

Put plugin `.dll` files in a `plugins` folder next to `d3d9.dll`, in the game install root beside `mw3ncp_config.ini`. Every DLL there is scanned at startup (the mod itself, `mw32011ncp.dll`, is loaded separately); anything exporting `MW3NCP_PluginInit` is initialised. The loader writes `[plugin-loader]` lines to `ncp_loader.log`; a plugin's own `api->Log` lines go to `proxy_d3d9.log`. Three more loader-only keys, `NcpCoreEnabled`, `NetcodeSecurityEnabled` and `EmotesEnabled`, turn the mod, the security plugin and the emote wheel on or off separately.

## Writing a plugin

Include the headers from [`plugin_api/include/`](plugin_api/include/) and export:

```c
#include "mw3ncp_plugin_api.h"
#include "mw3ncp_core_api.h"

__declspec(dllexport) int MW3NCP_PluginInit(const MW3NCP_PluginAPI* api)
{
    if (!api || api->apiVersion < 2) return 0;       // 0 = reject, the host unloads you
    const MW3NCP_CoreAPI* core = api->GetCoreApi();  // NULL if the NCP mod is not installed
    api->Log("hello from my plugin");
    return 1;
}
__declspec(dllexport) void MW3NCP_PluginShutdown(void) {} // optional
```

Also optional: `MW3NCP_OnBeforeDirect3DCreate9(void)` and `MW3NCP_OnDirect3DCreate9(void* d3d9, int isEx)`, raised right before and after the game's `Direct3DCreate9` call.

The ABI is a plain C function-pointer struct on purpose: no STL or virtual classes cross the DLL boundary. Structs only grow at the end, so a plugin built against an older header keeps working; test the version before using a newer field. Callbacks run on the game's own threads, so keep them fast and never block.

## What the API offers

| Part | Functions |
|---|---|
| Process API 1 | `InstallHook`, `RemoveHook`, `ReadMemory`, `WriteMemory`, `Log`, `GetGameWindow`, `GetGameModuleBase`, `SetTextGlyphColorOverride` |
| Process API 2 | `WriteMemoryProtected`, `FindPattern`, `GetModule`, `EnableHook`, `AllocExecutable`, `FreeExecutable`, `GetCoreApi` |
| Process API 3 | Several plugins can hook one function; `GetLoadedPlugin`, `IsUnsecuredMode` |
| Core API 1 | Identity, config read and write, controller and game state, `SendKey`, `DispatchBind`, toasts, modals, frame and GSC-notify callbacks, `GetNcpAddress` |
| Core API 2 | `PluginMessageSubscribe` / `Unsubscribe` / `Publish` (the bus) and `SharedBlobGet` / `SharedBlobSet` (the blob store) |
| Core API 3 | `AddDeviceResetCallback` / `RemoveDeviceResetCallback`, so a plugin with GPU resources survives a video-mode change; frame callbacks run only on the back buffer |
| Core API 4 | `AddPmoveTickListener` / `RemovePmoveTickListener` -- "NativeHookIW5," a pre/post relay on the engine's per-tick movement call for dev-only plugins that would otherwise need their own hook on a target the core mod already owns |
| Core API 5 | `GetFocusedGlyphHint`, `GetManualGlyphPosition`, `GetGameplayHintDrawPosition`, `GetGameplayHintNudge` / `SetGameplayHintNudge`, `SetSwallowMouseClicks` -- the glyph-position calibration surface `dev_plugins/glyph_editor` uses |
| Core API 6 | `TriggerSelfMemoryDump`, `TriggerSelfSamplingProfile`, `TriggerGpuCapture`, `SetAiSpawnDisabled` / `GetAiSpawnDisabled` -- the real actions behind the F9/F10/F11/F4 dev hotkeys that used to live in the core mod's own WndProc, now used by `dev_plugins/dev_hotkeys` and `dev_plugins/ai_suppress` |
| Core API 7 | `AddViewmodelPassCallback` / `RemoveViewmodelPassCallback`, `GetPassView`, `AcquireViewmodelMask` -- draw inside the game's frame behind the first-person gun, and keep later effects off it. Single player. |
| Core API 8 | `ConfigOverride` / `ConfigOverridesClear` -- settings of your own over the player's while your level runs, in memory only, put back by NCP |
| Core API 9 | `StartLevelBuild` / `GetLevelBuild` / `CancelLevelBuild` -- levels built on the player's PC out of their own game files, with a recipe of yours (`tools/level_builder/README.md`) |
| Core API 10 | `SetMovesWithCamera` -- keeps DLSS from smearing things that move along with the camera. Frame callbacks now come at any size the game draws at; `v0.0.7-x64` only called them with render scale on |

There is no limit on the number of plugins, callbacks or subscribers. A callback that faults is removed instead of crashing the game. Entity data is deliberately not exposed through the Core API.

### Plugins talking to each other

The first-party plugins use the bus. The security plugin publishes `nsp.event` each time a protection acts (a malformed packet clamped or dropped, a rate limit hit) and keeps exact session counts in the `nsp.stats` blob. The mod listens and shows a notice, and the RGB Text example plugin turns its text red. Each works without the other. The names, payload shapes and rules are in [`plugin_api/include/mw3ncp_nsp_events.h`](plugin_api/include/mw3ncp_nsp_events.h) and [`plugin_api/docs/core-api.md`](plugin_api/docs/core-api.md).

## Examples

- [`plugin_api/examples/hello_ncp/`](plugin_api/examples/hello_ncp/): a small plugin that uses both halves of the API.
- [`plugin_api/examples/plugin_menu/`](plugin_api/examples/plugin_menu/) and [`plugin_api/examples/fun_effects/`](plugin_api/examples/fun_effects/): one shared in-game settings window (F8), and a plugin that fills it with effects, all off by default.
- [`tools/example_plugin_rgb_text/`](tools/example_plugin_rgb_text/): "RGB Text" rainbow-cycles every piece of text and glyph the mod draws, and reacts to security events on the bus. Build the `x64` configuration, copy `rgb_text_plugin.dll` into `plugins\`, set `[Plugins] Enabled=1`. It is a demo you build yourself and is not in the release zip.

## `dev_plugins/`

A separate convention, not examples: [`dev_plugins/`](dev_plugins/README.md) holds developer tooling that used to live directly in the core mod (noclip, the F2/F3 glyph-position calibration editor) behind a `[Developer]` config key. Moving it out means the shipped `mw32011ncp.dll` carries none of that logic at all -- not even dormant behind a flag -- since the only way to get it back is to build and load the plugin yourself. Same loading rules as any other plugin (`[Plugins] Enabled=1`, UNSECURED MODE); never built by the release packaging script, never greenlit.
