#pragma once

// MW32011NCP Plugin API -- 2026-08-25.
//
// This header is the public, stable ABI a THIRD-PARTY (or your own, separately
// built) plugin DLL includes to talk to this mod. It is plain C, deliberately --
// no C++ types (STL containers, virtual classes) cross this boundary, since those
// aren't ABI-stable across separately compiled DLLs or different compiler
// versions. This project already treats a plain C function-pointer struct as the
// right shape for a cross-boundary API (see overlay_hud.h's own MenuGfx_* Phase 3
// forwarders, built the same way for tools/ui_harness).
//
// Developer documentation lives in plugin_api/ (README.md and docs/). This file is the ABI; read it with
// mw3ncp_core_api.h, which describes the NCP-level half of the API (api->GetCoreApi()).
//
// SHIPPING SCOPE, READ THIS FIRST: the plugin-LOADING infrastructure (this header,
// plugin_loader.h/.cpp) is part of the main mod itself and ships in every release
// of d3d9.dll. The project's own first-party plugins (today the netcode security
// plugin) DO ship with the mod and are whitelisted by name in the loader, so they
// run in secured mode. Every OTHER plugin DLL -- anything that includes this header
// and exports MW3NCP_PluginInit -- is NOT shipped, is not vetted or reviewed by this
// project, and this project makes NO safety/VAC-risk claim about what it does.
// Loading those is strictly opt-in (UNSECURED MODE:
// [Plugins] Enabled=1 in mw3ncp_config.ini, default 0) -- see PLUGIN_API.md for
// the full design and an explicit risk statement before enabling this.
//
// WHY THIS EXISTS AS A SEPARATE SURFACE FROM THE MAIN MOD: this project's own
// aim-assist feature was permanently REMOVED (not just disabled) specifically
// because reading live gameplay-entity memory in the MAIN mod is mechanically
// identical to a soft-aimbot regardless of intent (re_notes/known_issues.md issue
// #33). That hard-line policy is about what the main mod's own default code paths
// do -- it does not, and was never intended to, forbid an explicitly separate,
// opt-in, not-shipped extension point for a player's own plugin code to do more.
// Enabling plugin loading, and whatever a specific plugin then does with the
// memory read/write access below, is the user's own deliberate choice each time,
// not something this project defaults to or ships pre-loaded.

#ifdef __cplusplus
extern "C" {
#endif

// API version history. The struct only ever grows at the end, so a plugin built against an older version keeps working.
//   1  (2026-08-25) hooks, memory read/write, log, window/module base, text and glyph color override.
//   2  (2026-12-11) executable memory (protected writes, allocation), pattern scanning, module lookup, hook enable,
//                   and GetCoreApi(): full access to the NCP mod itself (mw3ncp_core_api.h).
//   3  (2026-12-27) GetLoadedPlugin and IsUnsecuredMode. InstallHook now lets several plugins share one function.
#define MW3NCP_PLUGIN_API_VERSION 3u

// One loaded plugin (GetLoadedPlugin).
typedef struct MW3NCP_LoadedPlugin {
    char fileName[64]; // "my_plugin.dll"
    int firstParty;    // 1: carries this project's own valid signature, checked before it was loaded
} MW3NCP_LoadedPlugin;

struct MW3NCP_CoreAPI; // mw3ncp_core_api.h

// Text/glyph color override -- called once per draw for every piece of text or
// controller-glyph icon this mod renders (see SetTextGlyphColorOverride below for
// exactly which draws that covers). Receives the color this mod would otherwise use
// (packed ARGB, 0xAARRGGBB, matching this mod's own internal color convention) and
// returns the color to actually use instead -- return the input unchanged to leave a
// specific draw untouched. Called from the game's own render thread, once per draw
// call -- keep this fast (no blocking, no heavy work), same rule every other hook
// callback in this mod is already held to.
typedef unsigned long (*MW3NCP_ColorOverrideFn)(unsigned long defaultColorArgb);

typedef struct MW3NCP_PluginAPI {
    unsigned int apiVersion; // = MW3NCP_PLUGIN_API_VERSION at the time this struct
                              // was populated. Check this before touching any other
                              // field -- a future host version may add fields after
                              // this one, but never reorder/remove existing ones,
                              // so an older plugin built against an earlier
                              // apiVersion stays safe to use against a newer host.

    // Hook installation -- thin wrappers around this project's own already-
    // initialized MinHook instance (the host calls MH_Initialize() once itself;
    // plugins reuse that same instance rather than each bringing their own, so two
    // plugins -- or a plugin and the host -- can't silently stomp each other's
    // hooks by running independent MinHook instances against the same process).
    // Returns 1 (true) on success, 0 (false) on failure -- never throws/crashes.
    // Since API 3 several plugins may hook the same function, one hook each: the newest runs first, and calling its
    // original runs the next older one, the last of which runs the game's code. RemoveHook and EnableHook act on the
    // calling plugin's own hook only, so call them from your own DLL.
    int (*InstallHook)(void* target, void* detour, void** outOriginal);
    int (*RemoveHook)(void* target);

    // Direct process memory read/write. Since a plugin runs IN-PROCESS (loaded
    // into the same address space as the game and this mod), this is a thin,
    // SEH-guarded wrapper around a plain memory copy -- safe to call against any
    // address, including one that turns out to be unmapped/protected: returns 0
    // (false) instead of crashing the game. This is the capability class this
    // project's own main mod deliberately never uses on itself -- see this file's
    // own header comment above.
    int (*ReadMemory)(const void* addr, void* outBuffer, unsigned long size);
    int (*WriteMemory)(void* addr, const void* buffer, unsigned long size);

    // Shared logging -- writes to the SAME proxy_d3d9.log this mod's own hooks
    // already write to, so a plugin's diagnostic trail lives in one place instead
    // of a second, separate log file.
    void (*Log)(const char* msg);

    // Convenience accessors -- the game's own real HWND and this process's own
    // module base address, so a plugin doesn't need to re-derive either itself.
    void* (*GetGameWindow)(void);
    void* (*GetGameModuleBase)(void);

    // Registers (or clears, if callback is NULL) a color-override callback applied
    // to every piece of TEXT and controller-glyph ICON this mod renders anywhere --
    // gameplay hints (Interact/ReadyUp/Reload/Mantle), menu corner hints, the
    // highlighted-item glyph, the custom Options screen's own text, and every real
    // button-prompt icon. Does NOT affect solid-color UI chrome (progress bars,
    // sliders, panel backgrounds) or the custom cursor -- this is specifically the
    // "text and glyphs" surface, general mod-wide cosmetic reskinning, not a general
    // rendering hook. Only one override can be registered at a time; a second
    // plugin calling this replaces the first's callback. See the bundled "RGB Text"
    // example plugin (tools/example_plugin_rgb_text/) for a real, working use of
    // this exact call.
    void (*SetTextGlyphColorOverride)(MW3NCP_ColorOverrideFn callback);

    // ---- Added in version 2. Check apiVersion >= 2 before using any of these. -------------------------------------

    // Like WriteMemory, but first makes the target pages writable (VirtualProtect), then restores the old
    // protection and flushes the instruction cache. Use this to patch code in the game's .text section, which
    // WriteMemory cannot (code pages are read-only and execute-only). Returns 1 on success, 0 on failure.
    int (*WriteMemoryProtected)(void* addr, const void* buffer, unsigned long size);

    // Scans a loaded module for a byte pattern. pattern is hex bytes separated by spaces, with ?? or ? as a
    // wildcard: "48 8B ?? 10 E8 ?? ?? ?? ??". moduleName is a DLL/EXE name such as "iw5sp.exe", or NULL for the
    // game's main executable. Returns the address of the first match, or NULL for no match or bad input.
    // outMatchCount (optional) receives the total number of matches, so you can reject an ambiguous pattern.
    // Scans only readable image memory and is SEH-guarded.
    void* (*FindPattern)(const char* moduleName, const char* pattern, int* outMatchCount);

    // GetModuleHandle for a module already loaded in the process (NULL for the main executable). Returns NULL if
    // it is not loaded. Does not load anything.
    void* (*GetModule)(const char* moduleName);

    // Enables (enable != 0) or disables a hook you installed with InstallHook, without removing it.
    int (*EnableHook)(void* target, int enable);

    // Allocates size bytes of readable, writable and executable memory (code caves, trampolines, generated code),
    // zero-filled, preferably within +-2 GB of nearHint (pass NULL for anywhere). Returns NULL on failure.
    void* (*AllocExecutable)(unsigned long size, const void* nearHint);
    void (*FreeExecutable)(void* addr);

    // The NCP mod's own services (config, controller, input, UI, events). Returns NULL when the NCP core mod is not
    // installed or does not export the Core API. Include mw3ncp_core_api.h to use the table.
    const struct MW3NCP_CoreAPI* (*GetCoreApi)(void);

    // ---- API 3 (2026-12-27) ----------------------------------------------------------------------------------------
    // The plugins that are loaded, index from 0; returns 0 past the end. NCP itself is not in the list. During
    // MW3NCP_PluginInit it only holds the ones loaded before yours: ask again later (a frame callback, say).
    int (*GetLoadedPlugin)(int index, MW3NCP_LoadedPlugin* out);
    // 1 in UNSECURED MODE ([Plugins] Enabled=1 when the game started): third-party plugins were allowed to load.
    int (*IsUnsecuredMode)(void);
} MW3NCP_PluginAPI;

// Every plugin DLL must export a function with EXACTLY this name and signature:
//
//   __declspec(dllexport) int MW3NCP_PluginInit(const MW3NCP_PluginAPI* api);
//
// Called once, synchronously, right after the plugin DLL is loaded (during this
// mod's own DllMain DLL_PROCESS_ATTACH -- keep this fast and non-blocking, same
// rule this project already holds every other hook callback to). Return 1 to
// accept, 0 to reject (e.g. api->apiVersion is higher than this plugin knows how
// to use) -- the host logs the result either way and does not retry.
typedef int (*MW3NCP_PluginInitFn)(const MW3NCP_PluginAPI* api);

// Optional. If a plugin DLL also exports a function with this exact name/signature,
// the host calls it once during its own DLL_PROCESS_DETACH, before tearing down:
//
//   __declspec(dllexport) void MW3NCP_PluginShutdown(void);
//
// Not required -- a plugin that skips this simply gets no shutdown notification.
typedef void (*MW3NCP_PluginShutdownFn)(void);

// Optional D3D9 events (2026-12-08, added with the loader split -- no apiVersion change, since nothing in the API
// struct changed and a plugin that doesn't export these is unaffected). The loader (d3d9.dll) raises them around the
// game's call to Direct3DCreate9, on the core mod and on every loaded plugin that exports them:
//
//   __declspec(dllexport) void MW3NCP_OnBeforeDirect3DCreate9(void);
//       Right before the real Direct3DCreate9 runs.
//   __declspec(dllexport) void MW3NCP_OnDirect3DCreate9(void* d3d9, int isEx);
//       Right after it returns a non-null interface; d3d9 is the real IDirect3D9*. isEx is reserved (always 0 today).
//
// Called on the game's thread that creates D3D9; keep them fast.
typedef void (*MW3NCP_OnBeforeDirect3DCreate9Fn)(void);
typedef void (*MW3NCP_OnDirect3DCreate9Fn)(void* d3d9, int isEx);

#ifdef __cplusplus
} // extern "C"
#endif
