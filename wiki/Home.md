> [!IMPORTANT]
> **Surprise bonus: the hangout.** A place to be between the events, with other players: LIVE EVENTS in the main menu, then HANGOUT. The game offers it when it starts (under 2 MB), and it brings a text chat for the event and the hangout (T). [More about it](https://github.com/k8se10/MW32011NCP#live-event).
>
> **NCP's first live event is New Year 2027**, live over midnight in four time zones, with replays for three days. Times and how to join: [README](https://github.com/k8se10/MW32011NCP#live-event). It needs `v0.0.8-x64` or later (the game offers the update). **Get ready before the day:** update, get the event and the hangout, and let your PC build their levels. Count on about 10 to 15 minutes in all, and 6 GB of free space. Emotes come on top, and how long they take depends on your internet connection. **Warning:** it contains flashing lights and is not suitable for people with photosensitive epilepsy.

# MW32011NCP — Native Community Patches for MW3 (2011)

Welcome to the wiki for **MW32011NCP** — a native, from-scratch reverse-engineering platform for **Call of Duty: Modern Warfare 3 (2011, IW5 engine)**, for **Campaign, Special Ops and Survival**, with partial **Multiplayer** support (see below). Not a single mod: a patch layer with four real, distinct components — real controller support (the flagship, most mature piece), a growing suite of visual/performance enhancements, native netcode security patches for the base game's own real vulnerabilities, and Multiplayer support.

It ships as a few files: a small **loader** (`d3d9.dll`) that the game loads, the mod itself, **NCP** (`plugins\mw32011ncp.dll`), and the netcode security patches, **NSP** (`plugins\mw32011nsp_security.dll`). NCP and NSP each work without the other. Since `v0.0.7-x64` there is also an emote wheel (`plugins\vi_emotes.dll`), which is never loaded in Multiplayer. This layout started with `v0.0.5-x64`; see [[Technical Documentation]].

MW3 (2011) shipped on PC with **zero working controller input path** — no `xinput`/`dinput8` import anywhere in the binary, no hidden setting to unlock. This project doesn't fake keyboard/mouse input under a mapper tool; it hooks the game's own real engine functions directly, so analog movement, look, and most buttons are driven through the exact same internal calls a real keyboard/mouse player uses — just fed from a controller instead. See [[Technical Documentation]] for how that actually works.

**This is the same project as before, redefined, not replaced.** Through 2026-09-03 this project was "MW32011NCP — Native Controller (and Enhancement) Project." On 2026-09-12 it was redefined again to **Native Community Patches** — name and repo unchanged, scope formalized to match what it had already organically become, with the sibling `MW32011NSP` netcode-security project folding in as this repo's own `security/` component the same day. Controller support remains the flagship, first-shipped patch — it just isn't the whole of what this project does anymore.

> **Status: ALPHA. Current release: `v0.0.9-x64` (2027-01-01), a hotfix. `v0.0.6-x64` is the long-term support (LTS) release; upgrading is recommended.** On 2026-09-03 MW3 received its first real binary update, recompiling the game from 32-bit to 64-bit, which broke every hook the original line had. The project was rebuilt for 64-bit and has shipped nine `-x64` releases since 2026-09-22 (the older ones are archived). The original 32-bit line is frozen; its final build, `v0.3.5-x86`, was re-released on 2026-12-07 as an unsupported **Legacy** build for players who kept the old pre-update game. See [[Installation Guide]] for which one you need.

## Current progress

- **Survival controller support is Gameplay Complete** (2026-09-22): every core control, Predator Missile guidance included, is live-confirmed. Campaign is playable; checking every mission is the goal of `v0.0.10-x64`.
- **Multiplayer**: controller menu navigation (`v0.0.3-x64`) only. Sprint, Hold Breath and in-game controller movement/aiming are built but held back from every release so far (movement jitter bug; see [[Known Issues]]).
- **Rendering and performance**: native Vulkan rendering by default (in Multiplayer too since `v0.0.7-x64`), opt-in NVIDIA DLSS/DLAA, major performance fixes (up to ~3x FPS at high render scale), the small-room reverb fix.
- **Built into the game** (`v0.0.7-x64`): button icons inside the game's own text, all of NCP's settings in the game's own Options (Options, NCP SETTINGS), an emote wheel with music, signed add-ons, Vulkan in Multiplayer, and much less memory with Vulkan. The last feature release of 2026.
- **Hotfix** (`v0.0.9-x64`): the game no longer freezes while it starts, a damaged settings file no longer stops it, and characters take much less processor time.
- **Hotfix** (`v0.0.8-x64`): the emote wheel and add-ons work with any graphics settings (in `v0.0.7-x64` only with render scale on), all emotes play after a fresh download, the ready-up prompt is back, a controller that reconnects is found again, and characters keep all their parts in full scenes.
- **Graphics suite** (`v0.0.5-x64`, hotfixed by `v0.0.6-x64`): Vulkan with DLSS/DLAA at any render scale, FSR sharpening, motion blur, opt-in AI texture upscaling, curved surfaces (preview), a depth-aware dust pass (beta), and a configurator with presets. Heavy features ship off by default.
- **Stability** (`v0.0.4-x64`): the launch-crash bug class is fixed structurally, and close-up shadows are fixed for everyone.
- **Netcode security**: all four tracked vulnerabilities are fixed in the `mw32011nsp_security.dll` plugin, which ships in the release zip from `v0.0.4-x64` on. Copy the `plugins` folder along with `d3d9.dll`.
- **Not finished**: AI texture upscaling (ships off) and ray tracing (experimental, off).

The authoritative, always-current status is the main repo's [README](https://github.com/k8se10/MW32011NCP#readme) and [`known_issues_x64.md`](https://github.com/k8se10/MW32011NCP/blob/main/re_notes/known_issues_x64.md).

## Feature Status

The main repo's [README](https://github.com/k8se10/MW32011NCP#readme) is authoritative. In short:

### ✅ Confirmed live
- **Controls:** analog movement and look, Fire, hold-to-aim ADS, Reload, Melee, Lethal, Tactical, Jump (with auto-stand), Interact, weapon switch, Crouch/Prone, Sprint, Hold Breath, D-pad action slots, pause menu, native controller menu navigation
- **Survival:** hold-Y ready-up with its own prompt, buy-station prompts, Predator Missile launch and guidance
- **Campaign:** DPV and Goalpost mortar/turret aiming, AC-130 zoom-aware look, scripted-sequence (QTE) button presses, cutscene skip
- **Controller glyphs:** in-game hints, menu corner hints, highlighted-item glyph, custom cursor
- **Visual and performance:** Vulkan rendering, NVIDIA DLSS/DLAA, internal render scale, motion blur (all look inputs), forced anisotropic filtering and lighting, frame pacing, the x64 performance fixes
- **Vibration**, plus native DualSense stick input (Bluetooth confirmed)
- **Built into the game:** button icons in the game's own text, NCP's settings in the game's own Options, choosing the graphics card
- **Updates and add-ons:** the in-game updater, signed add-ons, the emote wheel and the plugin API it is built on

`v0.0.7-x64` also fixed the click some levels needed before controls worked and crouch getting stuck. See [[Known Issues]] for what `v0.0.8-x64` and `v0.0.9-x64` repair.

### 🟡 Build-verified, not yet live-tested
- DualSense gyro aim, FSR sharpening, forced shadows

### 🟢 Opt-in
- AI texture upscaling (`TextureRenderRes`, off by default; first loads with it on are slow while the cache fills)
- Ray-traced lighting (`[Video] RayTracing*`, off by default; settings, AO and bounce light only so far)

### ⬜ Not done yet
- Multiplayer in-game controller movement, aiming, firing, Sprint and Hold Breath — built, but held back from every release so far (movement jitter bug)
- SMAA

See [[Known Issues]] for detail.

## Wiki Pages

- [[Installation Guide]] — how to install, update and uninstall
- [[Controller Setup]] — the full control map
- [[Configuration]] — every tunable setting
- [[Compatibility]] — client and mission-by-mission compatibility
- [[Known Issues]] — the honest, current breakdown of what works
- [[Troubleshooting]] — common problems and fixes
- [[FAQs]] — frequently asked questions
- [[Technical Documentation]] — how the project actually works under the hood
- [[Development Notes]] — project stages, testing philosophy, contributing
- [[Changelogs]] — condensed release history

## Links

- [GitHub Repository](https://github.com/k8se10/MW32011NCP)
- [Report an Issue](https://github.com/k8se10/MW32011NCP/issues)
- [Reddit community](https://www.reddit.com/r/MW32011NCP/): news, help and clips
- [Support on Ko-fi](https://ko-fi.com/officialk8)
