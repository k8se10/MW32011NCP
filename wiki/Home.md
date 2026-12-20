> [!IMPORTANT]
> **Developer tooling:** [Plugin API 2](https://github.com/k8se10/MW32011NCP/tree/main/plugin_api) (full game-process and mod access, with docs and an example) and the [`mw32011ncpmcp`](https://github.com/k8se10/MW32011NCP/tree/main/tools/ncp_mcp) MCP server. Both are on `main`, not yet in a release. Plugins put the mod in UNSECURED MODE.

# MW32011NCP — Native Community Patches for MW3 (2011)

Welcome to the wiki for **MW32011NCP** — a native, from-scratch reverse-engineering platform for **Call of Duty: Modern Warfare 3 (2011, IW5 engine)**, covering **Campaign and Survival**, with partial **Multiplayer** support (see below). Not a single mod: a patch layer with four real, distinct components — real controller support (the flagship, most mature piece), a growing suite of visual/performance enhancements, native netcode security patches for the base game's own real vulnerabilities, and Multiplayer support.

It ships as three files: a small **loader** (`d3d9.dll`) that the game loads, the mod itself, **NCP** (`plugins\mw32011ncp.dll`), and the netcode security patches, **NSP** (`plugins\mw32011nsp_security.dll`). NCP and NSP each work without the other. This three-part layout arrives with the release after `v0.0.4-x64`; see [[Technical Documentation]].

MW3 (2011) shipped on PC with **zero working controller input path** — no `xinput`/`dinput8` import anywhere in the binary, no hidden setting to unlock. This project doesn't fake keyboard/mouse input under a mapper tool; it hooks the game's own real engine functions directly, so analog movement, look, and most buttons are driven through the exact same internal calls a real keyboard/mouse player uses — just fed from a controller instead. See [[Technical Documentation]] for how that actually works.

**This is the same project as before, redefined, not replaced.** Through 2026-09-03 this project was "MW32011NCP — Native Controller (and Enhancement) Project." On 2026-09-12 it was redefined again to **Native Community Patches** — name and repo unchanged, scope formalized to match what it had already organically become, with the sibling `MW32011NSP` netcode-security project folding in as this repo's own `security/` component the same day. Controller support remains the flagship, first-shipped patch — it just isn't the whole of what this project does anymore.

> **Status: ALPHA. Current release: `v0.0.6-x64` (2026-12-10). It is also the long-term support (LTS) release.** On 2026-09-03 MW3 received its first real binary update, recompiling the game from 32-bit to 64-bit, which broke every hook the original line had. The project was rebuilt for 64-bit and has shipped six `-x64` releases since 2026-09-22 (the older ones are archived). The original 32-bit line is frozen; its final build, `v0.3.5-x86`, was re-released on 2026-12-07 as an unsupported **Legacy** build for players who kept the old pre-update game. See [[Installation Guide]] for which one you need.

## Current progress

- **Survival controller support is Gameplay Complete** (2026-09-22): every core control, Predator Missile guidance included, is live-confirmed. Campaign ships best-effort.
- **Multiplayer**: controller menu navigation (`v0.0.3-x64`) only. Sprint, Hold Breath and in-game controller movement/aiming are built but held back from every release so far (movement jitter bug; see [[Known Issues]]).
- **Rendering and performance**: native Vulkan rendering by default in Campaign/Survival, opt-in NVIDIA DLSS/DLAA, major performance fixes (up to ~3x FPS at high render scale), the small-room reverb fix.
- **Graphics suite** (`v0.0.5-x64`, hotfixed by `v0.0.6-x64`): Vulkan with DLSS/DLAA at any render scale, FSR sharpening, motion blur, opt-in AI texture upscaling, curved surfaces (preview), a depth-aware dust pass (beta), and a configurator with presets. Heavy features ship off by default.
- **Stability** (`v0.0.4-x64`): the launch-crash bug class is fixed structurally, and close-up shadows are fixed for everyone.
- **Netcode security**: all four tracked vulnerabilities are fixed in the `mw32011nsp_security.dll` plugin, which ships in the release zip from `v0.0.4-x64` on. Copy the `plugins` folder along with `d3d9.dll`.
- **Not finished**: AI texture upscaling (ships off), the Custom Options screen's vanilla-setting tabs (deferred; the INI covers everything).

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

Two known regressions in `v0.0.6-x64`, fixed in the repo but not yet released: Crouch/Prone can stop responding
until another action clears a stuck flag, and the Survival ready-up prompt can disappear once a teammate readies
(holding Y still works). See [[Known Issues]].

### 🟡 Build-verified, not yet live-tested
- The plugin API, DualSense gyro aim, FSR sharpening, forced shadows

### 🟢 Opt-in
- AI texture upscaling (`TextureRenderRes`, off by default; first loads with it on are slow while the cache fills)
- Ray-traced lighting (`[Video] RayTracing*`, off by default; settings, AO and bounce light only so far)

### ⬜ Not done yet
- Multiplayer in-game controller movement, aiming, firing, Sprint and Hold Breath — built, but held back from every release so far (movement jitter bug)
- Sentry-placement and Campaign QTE prompt **text** (the controls work)
- the Custom Options screen's vanilla-setting tabs, SMAA

See [[Known Issues]] for detail and for the fixes waiting on the next release.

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
- [Support on Ko-fi](https://ko-fi.com/officialk8)
