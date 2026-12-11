# Plugin API

**The full developer documentation moved to [`plugin_api/`](plugin_api/README.md) (2026-12-11).** It has the headers, a reference for each function, getting-started steps, the native bind numbers, an example plugin and the safety rules. This page is the short version.

MW32011NCP loads plugin DLLs from a `plugins` folder at startup. From plugin API 2 a plugin gets **the whole game process** (hooks, memory read and write including code pages, pattern scanning, executable memory) and **the whole mod** (its settings, controller state, input, on-screen messages and modals, per-frame and script-notify events, and the game addresses it has resolved).

## UNSECURED MODE

`[Plugins] Enabled=1` puts the mod in **UNSECURED MODE**. A warning modal is shown on every launch, the build watermark reads `... - UNSECURED MODE`, and every DLL in `plugins\` is loaded. `Enabled=0` (the default) is the normal mode: the folder is not scanned, apart from the bundled first-party netcode security plugin, which always loads.

This project ships its own first-party plugin (the netcode security plugin) with the mod, whitelisted in the loader's code and signed with the project's own key (the loader verifies the signature), so it runs in secured mode. Third-party plugins are never shipped with the mod, are not vetted, and can read and write any game memory. That can put a Steam account at risk of a VAC ban whether or not you are online. Read [`plugin_api/docs/safety.md`](plugin_api/docs/safety.md) before enabling it. The rest of this file is the original (version 1) text, kept for the risk statement and the greenlit-plugin notes.

---

MW32011NCP can load third-party (or your own) plugin DLLs at startup, giving
them hook-installation and direct process-memory read/write access, plus a
small set of mod-specific extension points (currently: overriding the color
of every piece of text/glyph this mod renders). Build-verified working on
the current x64 line — the loading infrastructure itself is fully
architecture-neutral plain C.

**This is a general MW3 (2011) extension point, not limited to extending
this mod specifically.** `InstallHook`/`ReadMemory`/`WriteMemory` operate on
the game process itself — a plugin can hook or touch any part of
`iw5sp.exe`/`iw5mp.exe`, not just this mod's own internal state. In practice
this makes MW32011NCP double as a lightweight loader/platform for MW3
sub-mods, with this mod's own controller layer as the first (and currently
only) real consumer of that surface. Worth keeping in mind for anyone
evaluating this project, or writing a plugin: you're not limited to
reskinning this mod's own UI.

**Read this whole file before enabling plugin loading.** This is a real
capability class, not a toy.

## Scope — what ships, what doesn't

- **The plugin-loading infrastructure itself** (`mw3ncp_plugin_api.h`, the
  `[Plugins] Enabled` config key, and the host: `loader/src/plugin_host.cpp`
  on x64, where `d3d9.dll` is a small loader that loads the mod and plugins
  side by side, or `plugin_loader.cpp` in the frozen x86 build) **ships in
  every release**.
- **Actual plugin DLLs do not ship with the main mod's release.** Nothing is
  bundled, nothing is pre-loaded. The one exception — the "RGB Text" example
  plugin (`tools/example_plugin_rgb_text/`) — is a dev/demo build you compile
  yourself from this repo; it is not included in the mod's own release zip
  either.

## Risk statement — read this before setting `Enabled=1`

A loaded plugin runs with full access to the game process: it can install
its own hooks (reusing this mod's own MinHook instance) and read/write
arbitrary process memory. **This is exactly the capability class the main
mod's own code deliberately never uses on itself** — this project has a
hard-line, permanent policy against ever reading live gameplay-entity memory
in its own default code paths (see `CODE_STANDARDS.md`'s "Input Validation &
Security" section). That policy is unchanged and does not apply to plugins
the same way, because:

- Plugin loading is **strictly opt-in, off by default**. A fresh install, or
  anyone who never sets `[Plugins] Enabled=1`, is completely unaffected —
  the plugin directory is never even scanned.
- A plugin is **your own choice each time you enable this**, not something
  this project ships pre-loaded or defaults to.
- This project **makes no safety, correctness, or VAC-risk claim about what
  any plugin does.** That responsibility sits entirely with whoever wrote
  and whoever enabled the plugin — the same as any other injected DLL or
  memory-editing tool.

If you don't know why a specific plugin needs memory read/write access,
don't run it.

## Greenlit (trusted) plugins — an exception to opt-in, not a loosening of it

A small, explicit allowlist of exact plugin filenames (see
`kTrustedPluginFilenames` in `loader/src/plugin_host.cpp`) load **unconditionally**,
regardless of `[Plugins] Enabled` — this is a real, narrow exception to the
opt-in rule above, not a change to it. Every other plugin still needs
`Enabled=1` exactly as before; this allowlist doesn't touch that path at
all. The first (and currently only) entry is `mw32011nsp_security.dll` —
this project's own netcode security-fix plugin (built from
[`security/tools/ncp_plugin_netcode_fixes/`](security/tools/ncp_plugin_netcode_fixes/),
originally a separate sibling repo, absorbed 2026-09-12 — see
`CLAUDE.md`'s Version Timeline for the full record), which patches real,
confirmed network vulnerabilities in the base game. It ships built into
this mod by default specifically because it's first-party, defensive-only
(bounds-check gates on real vulnerable code paths, never a memory read of
gameplay-entity state), and protects players regardless of whether they'd
otherwise think to opt into third-party plugins at all. It ships in the
release zip as `plugins\mw32011nsp_security.dll` from `v0.0.4-x64` on;
earlier x64 release zips did not include it.

**Real caveat, read this before assuming more than is actually true**:
filename matching is **not cryptographic**. Nothing stops a
differently-sourced DLL from being named `mw32011nsp_security.dll` to ride
this same allowlist — there is no code-signing or hash verification here,
just a string comparison. This does not introduce a NEW trust-boundary
problem, though: whatever sits in a player's own `plugins/` folder, they
put there themselves — the same physical-access trust boundary the rest of
this plugin system already rests on (see the Risk statement above). The
allowlist is a **default-behavior convenience** ("this one specific,
first-party, defensive-only plugin doesn't need the same
risk-acknowledgment step as an arbitrary third-party one"), not a security
guarantee that the file at that name is genuinely what it claims to be.

The mechanism itself is generic — a future first-party plugin from this
project could be added to the same allowlist, this isn't hardcoded to know
anything about NSP specifically. It's currently a one-entry list because
NSP's security plugin is the first and only plugin that has earned this
treatment.

## Enabling plugin loading

In `mw3ncp_config.ini`:

```ini
[Plugins]
Enabled=1
```

Then place plugin `.dll` files in a `plugins` folder next to the deployed
`d3d9.dll` (i.e. in the game install root, alongside `mw3ncp_config.ini`).
Every `.dll` in that folder is scanned at startup (except `mw32011ncp.dll`,
the mod itself, which the loader loads separately); anything exporting
`MW3NCP_PluginInit` is loaded and initialized. Check `proxy_d3d9.log` for
`[plugin-loader]` lines to confirm what was found/loaded/rejected. A plugin
DLL must be built for the same bitness as the host — **x64**, matching the
current game binaries.

## Writing a plugin

Include `proxy_d3d9/src/mw3ncp_plugin_api.h` (the full ABI reference — read
that file's own comments for the complete contract) and export:

```c
extern "C" __declspec(dllexport) int MW3NCP_PluginInit(const MW3NCP_PluginAPI* api)
{
    if (!api || api->apiVersion < MW3NCP_PLUGIN_API_VERSION) return 0; // reject
    // ... use api->InstallHook / api->ReadMemory / api->WriteMemory / api->Log /
    // api->GetGameWindow / api->GetGameModuleBase / api->SetTextGlyphColorOverride
    return 1; // accept
}
```

Optionally also export `MW3NCP_PluginShutdown(void)` — called once during the
host's own `DLL_PROCESS_DETACH`, before it tears down.

Also optional, on x64: `MW3NCP_OnBeforeDirect3DCreate9(void)` and
`MW3NCP_OnDirect3DCreate9(void* d3d9, int isEx)`, raised by the loader right
before and right after the game's `Direct3DCreate9` call (the second gets the
real `IDirect3D9*`; `isEx` is always 0 today). This is how the mod itself
hooks device creation; a plugin can use the same events. No API version
change: a plugin that doesn't export them is unaffected.

The plugin ABI is a plain C function-pointer struct, deliberately — no C++
types (STL, virtual classes) cross this boundary, since those aren't
ABI-stable across separately compiled DLLs or compiler versions.

### API surface (v1)

| Function | What it does |
|---|---|
| `InstallHook(target, detour, &original)` | Installs a MinHook detour, using the host's own already-initialized MinHook instance (on x64, the loader's). |
| `RemoveHook(target)` | Removes a previously installed hook. |
| `ReadMemory(addr, outBuffer, size)` | SEH-guarded raw memory read — returns 0 instead of crashing on an inaccessible page. |
| `WriteMemory(addr, buffer, size)` | SEH-guarded raw memory write, same safety guarantee. |
| `Log(msg)` | Writes to `proxy_d3d9.log`, beside the mod's own lines (to `ncp_loader.log` if the mod itself isn't installed). |
| `GetGameWindow()` | The game's real `HWND`. |
| `GetGameModuleBase()` | This process's own module base address. |
| `SetTextGlyphColorOverride(callback)` | Registers a callback (`unsigned long (*)(unsigned long defaultColorArgb)`) called once per draw for every piece of text and controller-glyph icon this mod renders anywhere (gameplay hints, menu corner hints, the highlighted-item glyph, the custom Options screen's own text, every button-prompt icon). Does not affect solid UI chrome or the cursor. Pass `NULL` to clear. Only one override is active at a time. |

Callbacks run on the game's own render thread — keep them fast, no
blocking calls, same rule every other hook callback in this mod is held to.

## Example: RGB Text (`tools/example_plugin_rgb_text/`)

A real, working plugin that smoothly rainbow-cycles every piece of text and
glyph this mod draws, using the exact hue-cycle math the mod's own toast
notifications already use (`OverlayAnimStyle::Rainbow`). This is both a
usable dev-test/novelty plugin and this project's own live-verification
vehicle for the plugin API itself. Build the project (`x64` configuration),
copy `rgb_text_plugin.dll` into your `plugins` folder, set
`[Plugins] Enabled=1`.

## Roadmap

The current API surface is deliberately minimal and developer-facing — hook
install, raw memory access, one cosmetic extension point. A friendlier,
higher-level API (more extension points, less "here's a raw memory pointer,
good luck") is a real intended direction for later, once real plugins exist
to learn from — not designed speculatively ahead of that.
