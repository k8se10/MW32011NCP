# Safety, UNSECURED MODE and support

## Secured mode and UNSECURED MODE

**Secured mode (the default).** Only first-party plugins run: the ones signed with this project's own key. They load even with `[Plugins] Enabled=0`. Two ship with the mod: the netcode security plugin, `plugins\mw32011nsp_security.dll`, and the emote wheel, `plugins\vi_emotes.dll` (never loaded in Multiplayer). Signed add-ons, released separately and offered in game by the updater, work the same way. Nothing else in `plugins\` is loaded.

To make this hard to get around, each first-party plugin also carries a signature (`<plugin>.dll.sig`, ECDSA P-256 over the file's SHA-256) made with the project's own signing key. The loader verifies it against a public key compiled into `d3d9.dll`, and a plugin without a valid signature is treated as third-party, whatever its name. See [`security/signing/README.md`](../../security/signing/README.md).

**Unsecured mode (`[Plugins] Enabled=1`).** The loader stops being selective: every DLL in `plugins\` is loaded, from anyone, and each one runs with full access to the game process and to this mod. This project does not vet, sign or support those plugins, and a plugin that touches game memory can put a Steam account at risk of a VAC ban. So the mod says so: a warning modal on every launch, `UNSECURED MODE` on the build watermark, and a line in the log. Switch back to `Enabled=0` to return to secured mode. The first-party plugins are not what triggers it.

## UNSECURED MODE in detail

Setting `[Plugins] Enabled=1` in `mw3ncp_config.ini` puts the mod in **UNSECURED MODE**:

- A warning is shown on **every launch**, in Campaign, Survival and Multiplayer, and has to be dismissed.
- The build watermark in the corner reads `... - UNSECURED MODE` for the whole session.
- `proxy_d3d9.log` records the mode.
- Every DLL in `plugins\` is loaded, not just the first-party ones.

With `Enabled=0` (the default) none of that happens and the folder is not scanned. The bundled netcode security plugin, `mw32011nsp_security.dll`, loads either way: it is first-party, ships in the release zip and only protects.

## What a plugin can do

Anything the game process can do. It can read and write any memory, hook any function, send input, read your settings and controller state, and draw on screen. That includes reading live gameplay state, which NCP's own code never does for aiming or targeting, and which can get a Steam account banned by VAC whether you are online or not.

## Rules for plugin authors

- **Do not ship anything that gives an unfair advantage in multiplayer.** No aim assist, no wallhacks, no reading enemy positions. NCP has no aim assist and will not host plugins that add one. The Core API does not expose entity data on purpose.
- Say plainly in your plugin's description what it reads and writes.
- Be a good guest. Remove your hooks and callbacks in `MW3NCP_PluginShutdown`. Keep callbacks fast. Never block on the game's threads.
- Do not hook what NCP already hooks. If you need to, say so in your docs. For the one case this project itself has needed (acting at the exact moment of the engine's per-tick movement call, which the core mod's own detour already owns), use `AddPmoveTickListener`/`RemovePmoveTickListener` ("NativeHookIW5," Core API v4) instead of trying to install a second hook on the same native target -- MinHook only allows one.
- Do not use `SendKey`/`DispatchBind` for automation that plays for the player.

## `dev_plugins/`

Some first-party developer tooling (noclip, the F2/F3 glyph-position calibration editor) used to live directly inside the core mod, behind a `[Developer]` config key that defaulted off. It has since moved to [`dev_plugins/`](../../dev_plugins/README.md), built and loaded exactly like any other plugin (subject to every rule on this page), specifically so the shipped `mw32011ncp.dll` carries none of that logic at all -- not even dormant behind a flag that a modified copy of the release DLL could flip. It is not greenlit and not built by the release packaging script.

## Threading

| Where | Thread |
|---|---|
| `MW3NCP_PluginInit` | The game's main thread, during start-up. Short and non-blocking. |
| Frame callbacks | The render thread. |
| GSC notify callbacks | The script thread. |
| Hooks you install | Whichever thread the game calls the hooked function on. |

The Core API functions are safe to call from any of these. A game function you call yourself is only safe where the engine would call it.

## Support

The API is supported. Individual plugins are not: this project does not review, vet, sign or ship any plugin, and makes no claim about what one does. A bug report that only happens with a plugin loaded should be reproduced without it first. The version history and what is stable is in the README's table; structs only grow at the end.
