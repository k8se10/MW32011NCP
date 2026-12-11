# Safety, UNSECURED MODE and support

## UNSECURED MODE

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
- Do not hook what NCP already hooks. If you need to, say so in your docs.
- Do not use `SendKey`/`DispatchBind` for automation that plays for the player.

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
