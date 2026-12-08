# Known Issues

A plain-language summary of the `-x64` line's status for players, current as of `v0.0.4-x64` (2026-12-07). The full reverse-engineering trail behind each item is in [`re_notes/known_issues_x64.md`](https://github.com/k8se10/MW32011NCP/blob/main/re_notes/known_issues_x64.md), and the main repo's [README](https://github.com/k8se10/MW32011NCP#readme) is the authoritative status page.

## Fixed for the next release (`v0.0.5-x64`, not released yet)

These are fixed in the code but not in any download yet. None of them have been live-tested.

| Problem in `v0.0.4-x64` | Fix |
|---|---|
| Tapping X near a dropped weapon swaps it instantly instead of reloading | Controller Reload now presses the game's real reload bind (it was pressing "use or reload") |
| ADS can drop out after a weapon switch while LT is still held | ADS now uses the game's hold-to-aim button, not its toggle |
| Holding Y to ready up in Survival fails if F5 was rebound | Hold-Y now presses the game's own ready-up bind directly |
| In co-op, the sticks and buttons still move and fire the player while the non-pausing pause menu or the armory is open | Controller look, movement and gameplay buttons stop while a menu is open |
| Controller rumble fires when shooting or taking damage on mouse/keyboard | Fire rumble only for controller-fired shots; damage rumble only while the controller is the active input |
| The Multiplayer notice says controller support is "menu navigation only" | Now also lists Sprint and Hold Breath |

## Open issues

| Issue | What to know |
|---|---|
| **Rare black screen or crash around launch or a display-mode switch** | Not fully root-caused. If you hit a black screen, restart the game (up to twice). Your save and settings are not affected. |
| **Pause-menu Back glyph flickers** | Cosmetic only; Back still works. |
| **Sentry/turret placement and Campaign QTE prompts still show keyboard text** | The controls themselves work; only the on-screen prompt text is the game's original. Buy-station and Survival ready-up prompts are already replaced. |
| **Main-menu glyph alignment** (GitHub issue #3, item 5) | Deferred to later work. |
| **AC-130 gun switching (105mm/40mm/25mm)** | Not available on controller. The switch is driven by game script and data with no native hook point found. |
| **Custom Options screen: 7 of 9 tabs show placeholder values** | Off by default and deliberately deferred. The Controller and Custom Binds tabs work; `mw3ncp_config.ini` covers every setting this mod controls. |
| **SMAA** | Built, but off and parked: even its plain capture-and-redraw path looked worse than off. |
| **AI texture upscaling** | Unfinished. It stays off by default (`TextureRenderRes=1x`); leave it there. |
| **The "You are hurt, get to cover" warning text is missing** | This is a bug in Activision's own 2026-09-03 update. It is missing with this mod fully uninstalled too. |
| **Multiplayer: no in-game movement, aiming or firing on controller** | Multiplayer currently has controller menu navigation, Sprint and Hold Breath. Use keyboard/mouse for everything else. See [[Compatibility]]. |

## Do not enable

- **`[Video] SkipRedundantShadowActivation`** breaks close-up shadows. Its earlier fps gain came from those shadows not rendering. `v0.0.4-x64` resets it to off for every existing config.

## Build-verified, awaiting live confirmation

| Feature | Note |
|---|---|
| Multiplayer Sprint, Hold Breath and auto-stand on Sprint | New in `v0.0.4-x64` |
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
