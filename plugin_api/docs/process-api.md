# Process API reference (`mw3ncp_plugin_api.h`)

Everything here operates on the game process itself, with or without the NCP core mod installed. All functions return 1 for success and 0 for failure unless stated. None throws.

| Function | Notes |
|---|---|
| `InstallHook(target, detour, &original)` | MinHook, using the loader's own MinHook instance. Creates and enables the hook. Do not hook a function NCP already hooks (the core uses a separate MinHook instance and a second hook on the same target will fail or clash). |
| `RemoveHook(target)` | Disables and removes a hook you installed. |
| `EnableHook(target, enable)` | Turns a hook you installed on or off without removing it. |
| `ReadMemory(addr, out, size)` | SEH-guarded copy. 0 for an unmapped or unreadable address. |
| `WriteMemory(addr, buf, size)` | SEH-guarded copy. Works on writable data pages. Fails on code pages (read-only), use the next one for those. |
| `WriteMemoryProtected(addr, buf, size)` | Makes the pages writable, copies, restores the old protection, flushes the instruction cache. Use this to patch `.text`. |
| `FindPattern(module, pattern, &count)` | Scans a loaded module. `pattern` is hex bytes with `??` wildcards, for example `"48 8B ?? 10 E8 ?? ?? ?? ??"`. `module` is a name like `"iw5sp.exe"` or NULL for the main executable. Returns the first match. `count` receives the number of matches: reject a pattern that matches more than once. |
| `GetModule(name)` | `GetModuleHandle`: a loaded module's base, or NULL. NULL name = the main executable. |
| `GetGameModuleBase()` | The main executable's base address. Addresses in the game are `base + RVA`. Do not hard-code absolute addresses. |
| `GetGameWindow()` | The game's `HWND` (may be NULL very early in start-up). |
| `AllocExecutable(size, nearHint)` | RWX memory, zero-filled, within about 2 GB of `nearHint` when possible (for relative jumps and code caves). |
| `FreeExecutable(addr)` | Frees it. |
| `Log(msg)` | Appends a line to `proxy_d3d9.log`. |
| `SetTextGlyphColorOverride(cb)` | Recolors every piece of text and controller icon NCP draws. One callback at a time. |
| `GetCoreApi()` | The NCP mod's own API, or NULL. See [`core-api.md`](core-api.md). |

## Optional exports

| Export | When |
|---|---|
| `int MW3NCP_PluginInit(const MW3NCP_PluginAPI*)` | Required. Once, after the DLL loads. |
| `void MW3NCP_PluginShutdown(void)` | Optional. On clean unload. |
| `void MW3NCP_OnBeforeDirect3DCreate9(void)` | Optional. Just before the game creates D3D9. |
| `void MW3NCP_OnDirect3DCreate9(void* d3d9, int isEx)` | Optional. Right after, with the real `IDirect3D9*`. |

## Finding game code that survives updates

The game is currently not updated (the last build is from 2026-09-03), but do not rely on that. Find functions by signature with `FindPattern`, check the match count, and resolve data through a `RIP`-relative operand inside a matched instruction instead of using fixed offsets. NCP does exactly this: [`core-api.md`](core-api.md) lists the addresses it has already resolved so you can reuse them with `GetNcpAddress`.

## Calling game functions

Cast the address to a function pointer with the right calling convention (x64 Windows: first four integer arguments in RCX, RDX, R8, R9). Call from a thread and a moment where the game expects that call: most of the engine is single-threaded and only safe to call from the game's own threads (a frame callback, a hook you installed). Do not call game functions from threads you created.
