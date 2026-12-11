# Troubleshooting

## First Step, Always

Check **`proxy_d3d9.log`** in your MW3 install folder (created next to `d3d9.dll` once the project's DLL is running). From `v0.0.5-x64` on, `ncp_loader.log` sits beside it and covers the loader (`d3d9.dll`): which files loaded and the update check. `proxy_d3d9.log` logs hook installation results, config values loaded at startup, and diagnostic output — it's the single most useful thing to check yourself, and the most useful thing to attach to any bug report. Detailed diagnostic lines are off by default (they can reach hundreds of MB in a play session). If a developer asks for them, set `[Developer] DiagnosticLogging=1` in `mw3ncp_config.ini`, reproduce the problem, then set it back to `0`.

## Common Issues

### The game won't start (crashes on launch) with `v0.0.3-x64`

Reset your config. Go to your MW3 install folder and rename `mw3ncp_config.ini` to something like `mw3ncp_config.backup.ini` to keep it as a backup, then launch the game. The mod writes a fresh default config and boots normally.

The cause is a known bug in `v0.0.3-x64`. At launch the mod writes a summary of your config to its log using `sprintf_s`, and on some configs that summary outgrows its fixed-size buffer. `sprintf_s` then deliberately kills the process instead of cutting the line short, so the game never starts. A fresh config keeps the summary short enough. Copy any custom values back from your backup a few at a time if you need them. `v0.0.4-x64` fixes this for good: every `sprintf_s` in the mod now truncates instead of crashing.

### Controller input isn't working at all

- Confirm `d3d9.dll` is actually present in the same folder as `iw5sp.exe`, not a subfolder.
- Check whether `proxy_d3d9.log` exists at all. If it doesn't, the DLL likely isn't loading — Steam's **file-integrity verification** or an automatic game update can silently remove a dropped-in `d3d9.dll` (see [[Installation Guide]]) since it isn't part of the base game's manifest. Reinstall by copying it back in.
- In **Multiplayer** (`iw5mp.exe`), controller support currently covers menu navigation, Sprint and Hold Breath only. Movement, aiming and firing in a match need keyboard/mouse. That is expected, not a fault.
- Match the download to your game: a `-x64` release for the current game, `v0.3.5-x86` only for a copy kept on the old 32-bit version. A mismatched `d3d9.dll` cannot load. See [[Installation Guide]].

### Black screen or crash at launch or after changing display settings

A rare, known issue that isn't fully root-caused yet. Restart the game, up to twice. Your save and settings are not affected. If it keeps happening, report it with `proxy_d3d9.log` attached.

### The netcode security fixes don't seem to load

Check that the `plugins` folder (with `mw32011nsp_security.dll` inside) sits in the game folder next to `d3d9.dll`. It loads automatically; `[Plugins] Enabled` does not need to be on. `proxy_d3d9.log` shows a `[plugin-loader]` line when it loads. Releases before `v0.0.4-x64` did not include the plugin.

### A specific button/feature doesn't work

Check [[Known Issues]] first — a real, honest breakdown of exactly what's confirmed working, build-verified-but-unconfirmed, or not yet implemented on the current line. If something's listed there as not yet done, that's expected for this alpha, not a bug you need to report.

### Keyboard/mouse feels affected after installing

Keyboard/mouse is meant to stay strictly additive and unaffected — if you notice a real regression, please report it with your `proxy_d3d9.log` attached; this is treated seriously since it's not supposed to happen.

### The game crashes or gets stuck

- Grab `proxy_d3d9.log` immediately — for a crash, the log often shows hooks installing successfully followed by an abrupt stop, which is a real, useful signature for diagnosing the cause.
- Note what you were doing right before it happened (which mission/mode, which button, ADS or not, etc.) — as specific as possible.
- If you enabled a feature explicitly marked build-verified-only in [[Known Issues]] and hit a crash, mention that explicitly — those are the least-tested parts of the current build.

### Reporting a Bug

The best place for player-facing bug reports and feedback is the project's **Nexus Mods forum** (Bug Reports topic) — that's the channel actively watched for community reports. You can also open an issue on the [GitHub repository](https://github.com/k8se10/MW32011NCP/issues) if you prefer. Either way, please include:
- What you were doing, what you expected, and what happened instead.
- Your `proxy_d3d9.log` file, especially if the game crashed or got stuck.
- Which mission/mode (Campaign mission name, or Survival) if relevant.
- Your controller type and connection.

See [`CONTRIBUTING.md`](https://github.com/k8se10/MW32011NCP/blob/main/CONTRIBUTING.md) on GitHub if you'd like to help fix something yourself.

## See Also

- [[Known Issues]]
- [[FAQs]]
- [[Compatibility]]
