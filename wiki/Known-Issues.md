# Known Issues

A plain-language summary of the `-x64` line's status for players, current as of `v0.0.6-x64` (2026-12-10, plus fixes in the repo that are not released yet). The full reverse-engineering trail behind each item is in [`re_notes/known_issues_x64.md`](https://github.com/k8se10/MW32011NCP/blob/main/re_notes/known_issues_x64.md), and the main repo's [README](https://github.com/k8se10/MW32011NCP#readme) is the authoritative status page.

## Fixed in the repo, not released yet (`v0.0.7-x64`)

Only the first one has been confirmed in game so far.

| Problem in `v0.0.6-x64` | Fix |
|---|---|
| Controls can need a click (or a key press) at level start | The engine's stuck "a menu has input" flag is now cleared when a level starts. Confirmed in game |
| Crouch can stop responding until you press another action (the "needs a knife" bug is back) | A leftover "this B press touched a menu" flag is now cleared on a fresh B press |
| Survival ready-up prompt disappears once a teammate readies, while holding Y still works | The prompt now also draws for the teammate-ready version, with its first line |
| The turret placement prompt shows the interact button icon instead of Fire | It now shows the Fire icon |
| An overflowing text copy could crash the game at launch | Every string copy in the mod now truncates instead of crashing |
| Corner text (build watermark, texture-cache bar) is unreadably small below 1080p | The text has a minimum drawn size |

## Fixed in `v0.0.5-x64` and later

These shipped in `v0.0.5-x64` and are carried by `v0.0.6-x64`. None of them have been live-tested.

| Problem in `v0.0.4-x64` | Fix |
|---|---|
| Tapping X near a dropped weapon swaps it instantly instead of reloading | Controller Reload now presses the game's real reload bind (it was pressing "use or reload") |
| ADS can drop out after a weapon switch while LT is still held | ADS now uses the game's hold-to-aim button, not its toggle |
| Holding Y to ready up in Survival fails if F5 was rebound | Hold-Y now presses the game's own ready-up bind directly |
| In co-op, the sticks and buttons still move and fire the player while the non-pausing pause menu or the armory is open | Controller look, movement and gameplay buttons stop while a menu is open |
| Controller rumble fires when shooting or taking damage on mouse/keyboard | Fire rumble only for controller-fired shots; damage rumble only while the controller is the active input |

## Open issues

| Issue | What to know |
|---|---|
| **Stutter when the game compiles shaders or loads a map** | The first minute after entering a map can stutter, and a map you have not played yet with AI upscaling on can stutter more. Not caused by the upscaler; being investigated. |
| **Hangs with every visual enhancement on** | Normal long waits on map load as the 2011 engine works through a lot of data; not a mod freeze. See the README known gaps. |
| **Some prompts and menu screens still lack controller icons** | A full pass over every screen is planned for `v0.0.7-x64`. |
| **Rare black screen or crash around launch or a display-mode switch** | Not fully root-caused. If you hit a black screen, restart the game (up to twice). Your save and settings are not affected. |
| **Pause-menu Back glyph flickers** | Cosmetic only; Back still works. |
| **Campaign QTE prompts still show keyboard text** | The controls themselves work; only the on-screen prompt text is the game's original. Buy-station and Survival ready-up prompts are already replaced. |
| **Main-menu glyph alignment** (GitHub issue #3, item 5) | Deferred to later work. |
| **AC-130 gun switching (105mm/40mm/25mm)** | The gunship script switches guns on the `weapnext` command, which Y has sent through the game's own bind dispatcher since `v0.0.5-x64`. Likely works; not confirmed in game. |
| **Custom Options screen: 7 of 9 tabs show placeholder values** | Off by default and deliberately deferred. The Controller and Custom Binds tabs work; `mw3ncp_config.ini` covers every setting this mod controls. |
| **SMAA** | Built, but off and parked: even its plain capture-and-redraw path looked worse than off. |
| **AI texture upscaling** | Opt-in, off by default (`TextureRenderRes=1x`). First loads with it on are slow while the cache fills; `tools\TextureCacheBuilder.exe` can pre-build it with the game closed. |
| **The "You are hurt, get to cover" warning text is missing** | This is a bug in Activision's own 2026-09-03 update. It is missing with this mod fully uninstalled too. |
| **Multiplayer: no in-game movement, aiming, firing, Sprint or Hold Breath on controller** | Multiplayer currently has controller menu navigation only. Those others are built but held back from every release so far over a movement jitter bug. Use keyboard/mouse for everything else. See [[Compatibility]]. |

## Do not enable

- **`[Video] SkipRedundantShadowActivation`** breaks close-up shadows. Its earlier fps gain came from those shadows not rendering. `v0.0.4-x64` resets it to off for every existing config.

## Build-verified, awaiting live confirmation

| Feature | Note |
|---|---|
| Plugin API | Loader, hook and memory access |
| DualSense gyro aim | Preview; needs testing on real hardware |
| FSR 1.0 sharpening | Runs without crashing; visual effect not yet confirmed |
| `[Video] ForceHighQualityShadows` | Forced anisotropic filtering and forced lighting are confirmed working |
| `[General] DisableControllerInput` (keyboard/mouse safe mode) | Turns off all controller input injection and keeps every visual feature |

Everything else on the [[Controller Setup]] control map is confirmed in live play.

## Netcode security

MW3's own base-game netcode has real, network-reachable vulnerabilities affecting Multiplayer and Spec Ops/Survival co-op. They are still present after the game's most recent update. This project fixes all four that it tracks, in the `mw32011nsp_security.dll` plugin. That plugin ships in the release zip from `v0.0.4-x64` on; no earlier x64 zip included it. Copy the `plugins` folder along with `d3d9.dll` to be protected. The fixes have not been tested against a real attack. See the main repo's [`security/README.md`](https://github.com/k8se10/MW32011NCP/blob/main/security/README.md).

## Keyboard and mouse

Keyboard and mouse must keep working exactly as they do without the mod. Controller features get the most thorough live testing, but a keyboard/mouse regression is treated as a real bug. Please report one if you find it.

## See Also

- [[Compatibility]] — clients, modes and missions
- [[Troubleshooting]] — common problems and fixes
- [Full RE trail on GitHub](https://github.com/k8se10/MW32011NCP/blob/main/re_notes/known_issues_x64.md)
