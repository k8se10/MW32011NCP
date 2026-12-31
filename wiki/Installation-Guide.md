# Installation Guide

> **Experimental, alpha-stage software.** This hooks directly into a live game process. Expect bugs and the occasional need to fall back to keyboard/mouse. Not affiliated with, endorsed by, or sponsored by Activision, Infinity Ward, or any of their affiliates.

## Requirements

- **Windows, x64** (matching the game's own current binaries) — there is no macOS or Linux version. It can run through Proton; see [[Compatibility]].
- **Retail Steam copy of Call of Duty: Modern Warfare 3 (2011)**. Campaign/Survival (`iw5sp.exe`) has full support; Multiplayer (`iw5mp.exe`) has partial support. See [[Compatibility]] for what is and isn't supported.
- An XInput-compatible controller (any Xbox controller), or a DualSense, which is read natively. See [[Controller Setup]].

## Installation Steps

> **Nexus Mods is sunset: no new version is uploaded there any more.** Use the [GitHub Releases page](https://github.com/k8se10/MW32011NCP/releases/latest), or the in-game update from `v0.0.5-x64` or later. Only the LTS, `v0.0.6-x64`, stays on Nexus as well.

1. Download the release zip that matches **your game's generation** from the [GitHub Releases page](https://github.com/k8se10/MW32011NCP/releases). Nearly everyone needs the latest **`-x64`** release: MW3 on Steam has been a 64-bit game since its 2026-09-03 update. The **`v0.3.5-x86`** Legacy build is only for a copy kept on the old pre-update 32-bit version. That's about the game's version, not your PC. To check, start the game and look in Task Manager's Processes tab. If MW3's name ends in "(32 bit)" you need x86, otherwise x64. A mismatched `d3d9.dll` won't work and can stop the game from starting.
2. Copy **everything in the zip** into your MW3 install folder — the same folder that contains `iw5sp.exe` (e.g. `...\SteamLibrary\steamapps\common\Call of Duty Modern Warfare 3\`).
3. Launch the game as normal, Campaign/Survival or Multiplayer. No launch options or injector are needed; the DLL loads automatically the same way the game's own `d3d9.dll` would. Multiplayer shows a short notice on each launch about what works there and about VAC.
4. A log file, **`proxy_d3d9.log`**, will appear in that same folder once the mod is running (from `v0.0.5-x64` on, the loader also writes **`ncp_loader.log`**). If something goes wrong, this is the first thing to check, and the most useful thing to attach to a bug report.

## First Launch

On first run, the project writes a fully-commented **`mw3ncp_config.ini`** next to the DLL, pre-filled with sane defaults — nothing needs to be configured by hand to get started. See [[Configuration]] for the full key reference if you want to tune sensitivity, button layout, or anything else.

## Updating

From `v0.0.5-x64` on, the game checks for updates when it starts and offers to install them: A / Enter downloads the update, B / Esc skips that version. From `v0.0.7-x64` on you wait in the main menu with a progress bar, and the game then closes and opens again by itself; before that it loaded at the next start. A release that fixes something critical for your exact version downloads without asking. A line above the bottom-right build text shows your version's status (Latest, LTS, Supported, Archived). `[General] CheckForUpdates=0` turns this off. To update by hand, copy everything in the zip of the latest release over the old files. Your `mw3ncp_config.ini` carries forward automatically — any setting you already tuned is kept, and renamed/restructured keys are migrated to their new equivalent, so there's nothing to redo by hand.

## Uninstalling

Delete `d3d9.dll`, `d3d9.pdb`, `NCPConfigurator.exe` and the `plugins`, `tools` and `custom_assets` folders from the install folder. The base game files are never touched. Optional: `mw3ncp_config.ini`, `mw3ncp_state.ini`, the logs, the `texture_upscale_cache` folder and `%LOCALAPPDATA%\MW32011NCP`.

## A Gotcha to Know About

Steam's **"Verify integrity of game files"** (or an automatic game update) may silently remove a dropped-in `d3d9.dll`, since it isn't part of the base game's file manifest. If controller input suddenly stops working after an update or a file-verification pass, this is the likely reason — just reinstall by repeating step 2 above.

## Next Steps

- [[Controller Setup]] — the full control map
- [[Configuration]] — tuning sensitivity, ADS slowdown, button/stick layout
- [[Troubleshooting]] — if something isn't working as expected
