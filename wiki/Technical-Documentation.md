# Technical Documentation

## Overview

MW3 (2011) ships on PC with **zero working controller input path** — confirmed via the binary's own PE import table: no `xinput*.dll`, no `dinput8.dll`, no `DirectInput8Create`/`GetRawInputData` call anywhere. This isn't a hidden setting to unlock; the code to read a controller simply isn't there. This project supplies it, by hooking the game's own real internal engine functions directly and feeding them from XInput.

## Why Native, Not an Emulator

Every other "controller support" option for games like this works by faking keyboard/mouse input (synthetic key taps, injected mouse deltas) underneath a mapper tool — poll → convert to a key/mouse event → OS input queue → the game's own keyboard/mouse-delta processing. That's a real, measurable translation layer.

This project instead writes straight into the engine's real per-frame input path — the `usercmd_t` movement/button bytes, the raw pitch/yaw angle accumulators, and (where the engine requires it) the real internal button-state calls the game's own code reads — from inside the game's own process, on the game's own frame tick. No OS-level input event, no intermediate queue, no keyboard/mouse pipeline to pass through.

**A small number of narrow, deliberate exceptions** exist where an extensive search found no locatable native trigger for a specific input, and a real keypress is synthesized instead — everything else, including all of movement/look/combat, drives real internal engine state directly. See [`re_notes/known_issues_x64.md`](https://github.com/k8se10/MW32011NCP/blob/main/re_notes/known_issues_x64.md) for the specific reasoning behind each.

## Architecture

### The parts

| Part | File in the game folder | Source | What it does | Depends on |
|---|---|---|---|---|
| **Loader** | `d3d9.dll` | [`loader/`](https://github.com/k8se10/MW32011NCP/tree/main/loader) | The file the game loads. Passes every Direct3D 9 call through to the real one, hosts the [plugin API](https://github.com/k8se10/MW32011NCP/blob/main/PLUGIN_API.md), reads [`versions.json`](https://github.com/k8se10/MW32011NCP/blob/main/versions.json) to show this version's status and offer updates, and loads the other parts | Nothing |
| **NCP** (the mod) | `plugins\mw32011ncp.dll` | [`proxy_d3d9/`](https://github.com/k8se10/MW32011NCP/tree/main/proxy_d3d9) | Controller support, the visual and performance features, controller glyphs and on-screen messages, and `mw3ncp_config.ini`. Chooses which real renderer the game gets: Vulkan through DXVK, or the system Direct3D 9 | The loader |
| **NSP** (netcode security) | `plugins\mw32011nsp_security.dll` | [`security/`](https://github.com/k8se10/MW32011NCP/tree/main/security) | Patches the base game's netcode vulnerabilities, in every mode | The loader, as a plugin |
| **Emote wheel** (from `v0.0.7-x64`) | `plugins\vi_emotes.dll` | [`emotes/mw3/`](https://github.com/k8se10/MW32011NCP/tree/main/emotes/mw3) | Emotes with music and a party mode, in Campaign, Special Ops and Survival. Never loaded in Multiplayer. `[Plugins] EmotesEnabled=0` turns it off | The loader and NCP |

- **NCP and NSP don't depend on each other.** Remove NCP and the security fixes still run; remove NSP and the mod still works. With both removed, the loader just passes the game's graphics calls through (and still checks for updates).
- **Load order:** the game loads `d3d9.dll` → the loader finishes any update installed last session → loads NCP → loads the plugins signed by this project (NSP, the emote wheel and signed add-ons) and any third-party plugins (only with `[Plugins] Enabled=1`) → checks for updates in the background.
- **Logs:** the loader writes `ncp_loader.log`; NCP writes `proxy_d3d9.log`, and NSP's lines go there too (or to `ncp_loader.log` when NCP isn't installed).
- **Which releases have this layout:** `v0.0.5-x64` onward. In `v0.0.4-x64` and earlier, the loader and NCP are one `d3d9.dll` and NSP is the only plugin (included in the zip from `v0.0.4-x64`). The frozen `v0.3.5-x86` Legacy build is a single `d3d9.dll` with no NSP.

### Developer tooling

`tools/ncp_mcp/` (`mw32011ncpmcp`) is an MCP server for development with permission tiers, confirmation tokens and the project rules enforced in code. Add-on authors use [`plugin_api/`](https://github.com/k8se10/MW32011NCP/tree/main/plugin_api) instead.

### How a launch flows

```
iw5sp.exe / iw5mp.exe (unmodified game logic, x64)
    │  loads d3d9.dll from its own directory first (standard Windows DLL search order)
    ▼
LOADER  d3d9.dll                      ← real injection point, ships beside the exe
    │  forwards all real d3d9 exports (to DXVK or the system d3d9.dll)
    │  hosts the plugin API, checks versions.json for status and updates
    ├──► NSP  plugins\mw32011nsp_security.dll
    │        hooks the vulnerable network-message functions (every mode)
    ▼
NCP  plugins\mw32011ncp.dll (the mod)
    │  picks the real d3d9 (DXVK for GraphicsApi=Vulkan, else the system one)
    │  hooks IDirect3D9::CreateDevice to subclass the real device's window
    ▼
XInput poll (linked by us — the game has none) → deadzone + response curve
    ▼
Two per-frame injection points, since they run at different times:
    │  the gameplay-simulation tick (halts while paused)
    │      — movement, look, buttons, ADS, Sprint, Reload, weapon switch, stance
    │  a WndProc subclass + timer (keeps running even while paused)
    │      — the pause menu's own open/close
    ▼
Real internal engine calls: button-state (down/up) calls for Fire/ADS/Reload/
Sprint; real case dispatch for stance/D-pad actionslots/weapon switch
```

**Every hook target is resolved via runtime signature scanning** — a wildcarded byte-pattern scan against the game's own main module, resolved once at process startup and cached for the session. This is the current policy, adopted after the game's own 2026-09-03 recompile from 32-bit to 64-bit invalidated every hardcoded address the project had previously found — a hardcode-only approach cannot survive a binary update; a resolve-once, cache-for-the-session scanner does. See [`re_notes/known_issues_x64.md`](https://github.com/k8se10/MW32011NCP/blob/main/re_notes/known_issues_x64.md) for the complete reverse-engineering log: every function found, every dead end ruled out, and why.

## Other components

- **Native DualSense backend** (`dualsense_input.cpp`): reads a DualSense over raw HID, bypassing Steam Input, including gyro.
- **Controller glyphs and cursor:** hooks on the game's own text-draw and HUD paths swap keyboard prompts for controller art and draw a custom cursor in menus.
- **Rendering:** a full-screen capture/composite pipeline hosts motion blur, FSR sharpening and SMAA. Internal render scale overrides the engine's own render-resolution input. With `GraphicsApi=Vulkan` the game renders through a bundled fork of DXVK (`MW32011DXVK`), which is what lets NVIDIA Streamline provide DLSS/DLAA.
- **NSP, the netcode security plugin** (`mw32011nsp_security.dll`): validates the input of the game's vulnerable network-message functions before the original code runs. It carries this project's signature, so it loads regardless of `[Plugins] Enabled`, and works with or without NCP.
- **Loader updates:** the loader reads [`versions.json`](https://github.com/k8se10/MW32011NCP/blob/main/versions.json) at startup to show the running version's status and offer newer releases, which it downloads, checks against GitHub's SHA-256 and this project's signature, installs, and then restarts the game. `versions.json` is regenerated by a workflow from the Releases list and `release_policy.json`.
- **Background threads:** controller polling, vibration writes, config hot-reload and log flushing each run on their own event-driven thread, so none of them block the game's frame.

## Reverse Engineering Approach

- **Tools**: Ghidra for static analysis/decompilation, a debugger for live verification, and raw byte-pattern scanning for building the signatures the shipped mod resolves at runtime.
- **`iw5sp.exe`** (Campaign/Survival) and **`iw5mp.exe`** (Multiplayer) are separately-built binaries — a function or signature found in one is never assumed to carry over to the other. At startup the mod checks which executable loaded it and installs only the hooks verified for that binary. Multiplayer so far has menu navigation, Vulkan, render scale and the performance fixes; Sprint, Hold Breath and movement hooks exist in the code but their install call is commented out (held back over a movement-jitter bug) in every release so far.
- **Verify live, always.** A hook isn't considered "done" until it's confirmed working during actual play — "build-verified" and "confirmed working" are treated as two different, separately-tracked states throughout this project's own documentation.

## Where to Go Deeper

- [`re_notes/known_issues_x64.md`](https://github.com/k8se10/MW32011NCP/blob/main/re_notes/known_issues_x64.md) — the full research trail behind every open issue, including raw signatures and disassembly notes.
- [[Development Notes]] — the project's own contribution/testing standards.
