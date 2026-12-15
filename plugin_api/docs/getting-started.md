# Getting started

## What you need

- Visual Studio with the C++ x64 toolchain (any recent one), or any x64 compiler that can build a DLL.
- A copy of this repo (only `plugin_api/include/` is needed to build).
- The mod installed in the game folder: `d3d9.dll` (the loader) and `plugins\mw32011ncp.dll` (the core). The Core API needs the core; the process-level API works without it.

## Build the example

From an x64 Developer Command Prompt:

```
cd plugin_api\examples\hello_ncp
build.bat
```

That produces `hello_ncp.dll`. Copy it to `<game folder>\plugins\`.

## Run it

1. In `mw3ncp_config.ini` set:

   ```ini
   [Plugins]
   Enabled=1
   ```

2. Start the game. You get the **UNSECURED MODE** warning on every launch: read it, press Enter. The build watermark also says UNSECURED MODE.
3. `hello_ncp` logs its start-up to `proxy_d3d9.log` and puts a message on screen. Check `ncp_loader.log` for `[plugin-loader]` lines if it does not load.

## Writing your own

1. Include `mw3ncp_plugin_api.h` (and `mw3ncp_core_api.h` for the NCP half).
2. Export `MW3NCP_PluginInit`. It runs once, right after your DLL loads, from the loader's start-up on the game's main thread: keep it short. Return 1 to accept, 0 to reject.
3. Optionally export `MW3NCP_PluginShutdown`, `MW3NCP_OnBeforeDirect3DCreate9` and `MW3NCP_OnDirect3DCreate9` (see `mw3ncp_plugin_api.h`).
4. Build as a 64-bit DLL, C or C++. Nothing but plain C types crosses the boundary, so any compiler or language that can export a C function works. Do not pass STL types or throw exceptions across it.
5. In `MW3NCP_PluginShutdown`, remove every callback and hook you installed.

## Debugging

- `ncp_loader.log` (beside `d3d9.dll`) says whether your DLL was found, loaded, and accepted.
- `proxy_d3d9.log` gets your `api->Log` lines. `[Developer] DiagnosticLogging=1` (very verbose, set only when asked) is read ONLY from `mw32011ncptest.ini`, never from `mw3ncp_config.ini` -- see that file's own comment header for the test-config override.
- A crash dump lands in `%LOCALAPPDATA%\CrashDumps` if Windows error reporting is set up for the game; open it with WinDbg against your DLL's `.pdb`.
- `ReadMemory`/`WriteMemory`/`FindPattern` never fault: they return 0 or NULL instead. Raw pointer use in your own code is yours to guard.
