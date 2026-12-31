# MW32011NCP — Native Community Patches for MW3 (2011)

[![Support on Ko-fi](https://ko-fi.com/img/githubbutton_sm.svg)](https://ko-fi.com/officialk8)

Real controller support, modern graphics and netcode fixes for **Call of Duty: Modern Warfare 3 (2011)** on PC, built into the game's own engine. Not a key mapper and not an overlay: every part works inside the game itself.

**The newest releases are in review here on Nexus and may not be on this page yet.** Get them from [GitHub](https://github.com/k8se10/MW32011NCP/releases/latest), or start the game: `v0.0.5-x64` and later offer the update by themselves. It's the same file.

## New in v0.0.8-x64

The hotfix for v0.0.7-x64, so that everything in it works for everybody.

- **The emote wheel and add-ons work with any graphics settings.** In `v0.0.7-x64` they only did with render scale on
- **All emotes play** after a fresh download again
- **The ready-up prompt in Survival is back**
- **A controller that reconnects** is found again without a restart
- **Characters keep all their parts** in full scenes

## From v0.0.7-x64: the last feature release of 2026

A massive one. It modernises the game, expands it, and stays faithful to it.

- **Button icons drawn by the game itself**, inside its own text, in every language
- **All of NCP's settings in the game's own Options** (**Options, NCP SETTINGS**), with sliders and a screen for the controller's buttons
- **An emote wheel with music and a party mode.** Hold **B** on the keyboard in a level; the emotes are a separate download it offers first. Not in Multiplayer
- **Vulkan in Multiplayer**, and a choice of graphics card
- **Much less memory with Vulkan:** each texture is kept once instead of twice
- **Signed add-ons**, which is how live events reach you, and signed updates
- **Controls that work from the first second of a level**, without a click
- **Plugin API 2** for people who make their own mods

From `v0.0.5-x64` or later, the game offers the update when it starts. `v0.0.6-x64` stays the long-term support (LTS) release for players who want nothing to change; upgrading is recommended.

## NCP's first live event: New Year 2027

See in the new year inside Modern Warfare 3, live over midnight in four time zones. What happens in it stays a surprise. The doors open at 11:30 pm on 31 December, the event begins at 11:54 pm, and you can still come in until 11:59:59 pm (AEDT, UK time, ET and PT). Missed it? It is replayed every hour, on the hour, for three days from 1 January, 09:00 UTC.

It needs `v0.0.8-x64` or later and is a free, separate download that the game offers. Getting everything ready takes about 10 to 15 minutes, because your PC builds the levels of the event and the hangout itself. Emotes take longer, depending on your internet connection. Do it before the evening: midnight doesn't wait. **Warning:** it contains flashing lights and is not suitable for people with photosensitive epilepsy.

**Surprise bonus: the hangout.** No need to wait until midnight: there is a place to be between the events. Wait for the next one, meet people, or just ride the trains, taxis and buses all night. It is under LIVE EVENTS in the main menu whenever no showing or replay is on, until the end of 7 January 2027. The game offers it (under 2 MB), and it brings a text chat for the event and the hangout.

## Controller

MW3 came to PC with no controller support at all. NCP feeds your sticks and buttons straight into the game's own movement, aim and button code, so analog stays analog and it feels like the consoles.

- **Survival: complete.** Every core control is confirmed in play, Predator Missile guidance included
- **Campaign: playable**, but not every mission has been checked yet. That is the goal of `v0.0.9-x64`
- **Multiplayer: menus only.** Controls in a match are built but held back over a movement stutter; use keyboard and mouse there for now
- Any Xbox or XInput controller, and DualSense without extra software. Vibration, button layouts, and Xbox or PlayStation icons

There is no aim assist, and there won't be.

## Graphics and performance

- **Vulkan renderer** by default, with **NVIDIA DLSS and DLAA** on RTX cards
- **Render scale**, motion blur, better texture filtering and lighting, and optional **AI texture upscaling**
- **Fixes for slowdowns in the 2026 64-bit update.** In our hardest test, Dome at 250% render scale, the average went from 23 to 76 FPS
- **The echo fix:** firefights no longer sound like they are in a small room
- Curved surfaces (preview), wind-blown dust that respects walls (beta) and ray-traced lighting (experimental) are there to try, all off by default

The heavy features start switched off. `NCPConfigurator.exe` turns them on with a preset.

**Render scale above 100%:** how high stays smooth depends on the map, the mode and your hardware. Raise it in steps. With AI textures on and a monitor above 1080p, stay at 100% unless your graphics card has 18 GB of memory or more.

## Netcode security

MW3's own network code has real, exploitable holes, in Multiplayer and in Spec Ops and Survival co-op. The 2026 update did not fix them. **NCP closes all four that we track**, in every mode, with nothing to set up. They have been reported to Activision, and the details are withheld while the game itself is unpatched. Without the mod, the game is as exposed as before.

## Known gaps

- With every graphics feature on at once: long first loads and, rarely, a black screen. Restart the game and use a lower preset
- What is new in this version works, but has not been tested extensively yet. `[Bindings] EngineGlyphs=0` brings the older button icons back if one looks wrong
- AC-130 gun switching probably works, but is not confirmed
- Not yet confirmed: DualSense gyro aiming, FSR sharpening, forced shadows

The full, current list is on GitHub.

## Multiplayer and anti-cheat

- **VAC is active in Multiplayer.** No user of this mod has reported a ban, but the risk is real, a notice says so at every launch, and playing with the mod means accepting it
- **Never use this mod with Plutonium.** Its anti-cheat bans DLL injection: 7 days the first time, then permanently

## Installation

1. Copy **everything in the zip** into your MW3 folder, next to `iw5sp.exe`, overwriting. Keep your `mw3ncp_config.ini`
2. Start the game from Steam as normal

You need a legitimate Steam copy of the current, 64-bit game. The old 32-bit build `v0.3.5-x86` is only for a copy kept on the version from before 3 September 2026, and is unsupported.

**Game won't start?** Rename `mw3ncp_config.ini` and try again; the mod writes a fresh one. If something looks wrong, `proxy_d3d9.log` in the game folder is the file to attach to a report.

**Uninstall:** delete `d3d9.dll`, `d3d9.pdb`, `NCPConfigurator.exe` and the `plugins`, `tools` and `custom_assets` folders. The game's own files are never changed.

## Credits and license

[MinHook](https://github.com/TsudaKageyu/minhook), [DXVK](https://github.com/doitsujin/dxvk), [VI Emotes](https://github.com/skicarver522/VI-Emotes) by skicarver522, [OpenAssetTools](https://github.com/Laupetin/OpenAssetTools), [Real-ESRGAN](https://github.com/xinntao/Real-ESRGAN) and others; the full list is in the GitHub README. DLSS uses NVIDIA's own signed files.

Free to use, modify and fork. Neither this project nor anything made from it may ever be sold or charged for. Not affiliated with or endorsed by Activision.

Built in spare time, with no ads and no paid features. If it has been useful to you, a [Ko-fi donation](https://ko-fi.com/officialk8) is optional and genuinely appreciated.

Source, research notes and full patch history are on [GitHub](https://github.com/k8se10/MW32011NCP). Bug reports are welcome here or there. For news, help and clips, join the community on Reddit: [r/MW32011NCP](https://www.reddit.com/r/MW32011NCP/).
