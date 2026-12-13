# MW32011NCP Plugin API

> [!TIP]
> Developing with an AI assistant? The [`mw32011ncpmcp`](../tools/ncp_mcp/README.md) MCP server gives it tiered permissions and enforces this project's rules.

Developer documentation for writing plugins for MW32011NCP (Native Community Patches). A plugin is a plain x64 DLL that the mod's loader (`d3d9.dll`) loads into the game process. It gets two things:

1. **The whole game process.** Hooks, memory read and write (including code pages), pattern scanning, executable memory. This is "total executable access": anything you can do in `iw5sp.exe` or `iw5mp.exe` from inside the process.
2. **The whole NCP mod.** Its settings, controller state, input injection, on-screen messages and modals, per-frame and GSC events, and the game addresses NCP has already resolved. This is the Core API.

The mod does ship first-party plugins of its own (today the netcode security plugin), signed with the project's own key (`security/signing/`) and whitelisted by name in the loader, so they run in secured mode. Third-party plugins are never shipped, and loading them puts NCP in **UNSECURED MODE** (`[Plugins] Enabled=1`, explained below). Read [`docs/safety.md`](docs/safety.md) before you write or run one.

## Secured mode and unsecured mode

**Secured mode (the default).** Only first-party plugins run, and only the ones this project ships with the mod. They are built from this repo, their file names are whitelisted in the loader's own code (the "greenlit" list), and they load even with `[Plugins] Enabled=0`. Today that is the netcode security plugin, `plugins\mw32011nsp_security.dll`. Nothing else in `plugins\` is loaded.

**Unsecured mode (`[Plugins] Enabled=1`).** The loader stops being selective: every DLL in `plugins\` is loaded, from anyone, and each one runs with full access to the game process and to this mod. This project does not vet, sign or support those plugins, and a plugin that touches game memory can put a Steam account at risk of a VAC ban. So the mod says so: a warning modal on every launch, `UNSECURED MODE` on the build watermark, and a line in the log. Switch back to `Enabled=0` to return to secured mode. The first-party plugins are not what triggers it.

## Contents

| Path | What it is |
|---|---|
| [`include/mw3ncp_plugin_api.h`](include/mw3ncp_plugin_api.h) | The process-level ABI (API version 2). Hooks, memory, scanning, `GetCoreApi()`. |
| [`include/mw3ncp_core_api.h`](include/mw3ncp_core_api.h) | The NCP-level ABI (Core API version 3). Config, controller, input, UI, events, plugin bus and blobs. |
| [`include/mw3ncp_nsp_events.h`](include/mw3ncp_nsp_events.h) | The messages and blob the security plugin publishes on the bus. |
| [`docs/getting-started.md`](docs/getting-started.md) | Build and run your first plugin. |
| [`docs/process-api.md`](docs/process-api.md) | Reference for the process-level functions. |
| [`docs/core-api.md`](docs/core-api.md) | Reference for the Core API, with the list of resolved addresses. |
| [`docs/native-binds.md`](docs/native-binds.md) | Bind-dispatcher case numbers and the commands scripts wait for. |
| [`docs/safety.md`](docs/safety.md) | Risk, UNSECURED MODE, threading rules, what is and is not supported. |
| [`examples/hello_ncp/`](examples/hello_ncp/) | A small plugin that uses both halves of the API. |
| [`examples/party_fx/`](examples/party_fx/) | Ten screen effects and five anchored in the world. Page Up / Page Down, Home off, Insert re-places. |
| [`examples/kill_party/`](examples/kill_party/) | World-space confetti and fireworks on kills and new waves. End for a test burst. |
| [`examples/map_scope/`](examples/map_scope/) | Shows the map's entities and lights in place, and the coordinates you aim at. Delete toggles. |
| [`../tools/plugin_harness/`](../tools/plugin_harness/) | Runs a plugin against a test room without the game. |
| [`../tools/example_plugin_rgb_text/`](../tools/example_plugin_rgb_text/) | "RGB Text": recolors text and glyphs, and turns red on a security event from the bus. |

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
| Core API 1 | 2026-12-11 | Config, controller state, live game state, `SendKey`, `DispatchBind`, toasts, modals, frame and GSC callbacks, `GetNcpAddress` |
| Core API 2 | 2026-12-12 | `PluginMessageSubscribe`, `PluginMessageUnsubscribe`, `PluginMessagePublish` (the message bus) and `SharedBlobGet`, `SharedBlobSet` (the blob store) |
| Core API 3 | 2026-12-13 | `AddDeviceResetCallback`, `RemoveDeviceResetCallback`; frame callbacks run only on the back buffer |

Plugin API 2 and the Core API are x64 only (the x86 line is frozen and gets no updates).
