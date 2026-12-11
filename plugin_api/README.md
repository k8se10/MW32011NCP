# MW32011NCP Plugin API

> [!TIP]
> Developing with an AI assistant? The [`mw32011ncpmcp`](../tools/ncp_mcp/README.md) MCP server gives it tiered permissions and enforces this project's rules.

Developer documentation for writing plugins for MW32011NCP (Native Community Patches). A plugin is a plain x64 DLL that the mod's loader (`d3d9.dll`) loads into the game process. It gets two things:

1. **The whole game process.** Hooks, memory read and write (including code pages), pattern scanning, executable memory. This is "total executable access": anything you can do in `iw5sp.exe` or `iw5mp.exe` from inside the process.
2. **The whole NCP mod.** Its settings, controller state, input injection, on-screen messages and modals, per-frame and GSC events, and the game addresses NCP has already resolved. This is the Core API.

Plugins are never shipped with the mod, and loading them puts NCP in **UNSECURED MODE** (`[Plugins] Enabled=1`). Read [`docs/safety.md`](docs/safety.md) before you write or run one.

## Contents

| Path | What it is |
|---|---|
| [`include/mw3ncp_plugin_api.h`](include/mw3ncp_plugin_api.h) | The process-level ABI (API version 2). Hooks, memory, scanning, `GetCoreApi()`. |
| [`include/mw3ncp_core_api.h`](include/mw3ncp_core_api.h) | The NCP-level ABI (Core API version 1). Config, controller, input, UI, events. |
| [`docs/getting-started.md`](docs/getting-started.md) | Build and run your first plugin. |
| [`docs/process-api.md`](docs/process-api.md) | Reference for the process-level functions. |
| [`docs/core-api.md`](docs/core-api.md) | Reference for the Core API, with the list of resolved addresses. |
| [`docs/native-binds.md`](docs/native-binds.md) | Bind-dispatcher case numbers and the commands scripts wait for. |
| [`docs/safety.md`](docs/safety.md) | Risk, UNSECURED MODE, threading rules, what is and is not supported. |
| [`examples/hello_ncp/`](examples/hello_ncp/) | A small plugin that uses both halves of the API. |
| [`../tools/example_plugin_rgb_text/`](../tools/example_plugin_rgb_text/) | The older "RGB Text" example (text and glyph colors). |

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

Plugin API 2 and the Core API are x64 only (the x86 line is frozen and gets no updates).
