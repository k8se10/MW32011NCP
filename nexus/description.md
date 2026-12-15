# MW32011NCP — Native Community Patches for MW3 (2011)

[![Support on Ko-fi](https://ko-fi.com/img/githubbutton_sm.svg)](https://ko-fi.com/officialk8)

A native, from-scratch reverse-engineering platform for **Call of Duty:
Modern Warfare 3 (2011, IW5 engine)** — not a single mod, but a patch layer
with four real, distinct pieces: real controller support (the flagship,
most mature piece), a growing suite of visual/performance enhancements,
native netcode security patches for the base game's own real vulnerabilities,
and Multiplayer support (in active development). None of it works by faking
keyboard/mouse input underneath a mapper — every piece hooks the game's own
real internal engine functions directly.

## ⚠ Alpha-stage software — `v0.0.6-x64` is out now

This project hooks directly into a live game process. Expect bugs, rough
edges, and unfinished features. The `-x64` line was rebuilt from scratch
against MW3's own recompiled 64-bit binaries (the game's first-ever binary
update, a hard architectural break for every tool built on the original
32-bit executable). **Survival's own controller support is Gameplay
Complete** (2026-09-22) — every core control, including Predator Missile
guidance, is live-confirmed.

**`v0.0.6-x64` is a hotfix**: `tools\TextureCacheBuilder.exe` wrote its cache to the wrong folder (one the mod never reads); it now uses the game folder. `v0.0.5-x64` is archived — update to `v0.0.6-x64` if you're on it.

**New since `v0.0.4-x64` (the graphics suite, `v0.0.5-x64`/`v0.0.6-x64`):** Vulkan + DLSS/DLAA at any render scale, opt-in AI texture upscaling, curved surfaces (preview), depth-aware dust (beta) and the `NCPConfigurator.exe` settings window with presets, plus in-game updates and a large crash/freeze/stutter pass. Updating from `v0.0.4-x64` is a manual copy (new loader + plugins layout). Neither `v0.0.5-x64` nor `v0.0.6-x64` is an LTS candidate.

**From `v0.0.4-x64` (stability release):** the launch-crash bug class
behind the "game won't start" reports is fixed for good, close-up shadows
are fixed (existing configs included), and the netcode security plugin is in
the download for the first time on x64 (copy the `plugins` folder too).

**From `v0.0.3-x64`:** native Vulkan rendering by default in
Campaign/Survival, opt-in NVIDIA DLSS/DLAA for RTX GPUs, major performance
fixes (Dome at 250% render scale went from 23 to a 76 fps average), a fix
for world audio sounding like it's in a small room, and controller menu
navigation in Multiplayer. (Update, 2026-12-07: `v0.0.4-x64` is the LTS
candidate. See `LTS_POLICY.md`. Also re-released due to very high demand: the frozen,
unsupported Legacy 32-bit build `v0.3.5-x86`, for the pre-2026-09-03 game
only.)

**Game won't start with `v0.0.3-x64`? Update to `v0.0.6-x64`, or reset your config:** rename
`mw3ncp_config.ini` in your MW3 folder (e.g. to `mw3ncp_config.backup.ini`,
so you keep a backup) and launch. The mod writes a fresh default config and
boots. The cause is a `sprintf_s` buffer overflow at launch: the mod's
config-summary log line outgrows its fixed-size buffer on some configs, and
`sprintf_s` kills the process instead of truncating. Copy custom values back
from the backup a few at a time if needed. `v0.0.4-x64` fixes this for good.

⚠ **If you raise `InternalRenderScalePercent` above 100%, read this
first**: `v0.0.3-x64` fixed the main cause of render scale's
disproportionate cost ("the 67 bug"), but the safe ceiling is still not one
fixed number — it depends on the mode, the map and your hardware. Before
this fix, 200% was clean in Campaign/Survival but stuttered constantly in
Multiplayer, and Multiplayer hasn't been re-measured since. Test any
increase deliberately in the mode you actually play; if you see stutter,
lower it back toward 100% rather than trusting a number that was safe
somewhere else. Full detail in the mod's own README/PATCHNOTES.
Campaign has never gated release (same as on the prior 32-bit line, which
also shipped it best-effort) and ships as-is. Full live status: see this
page's Source link (GitHub) for `re_notes/known_issues_x64.md` and
`re_notes/x64_feature_parity_audit.md`.

Not affiliated with, endorsed by, or sponsored by Activision, Infinity Ward,
or any of their affiliates.

## ⚠ Unpatched MW3 (2011) netcode vulnerabilities — this mod fixes them

Real, network-reachable vulnerabilities exist in MW3's own base-game
netcode (not this mod) — re-confirmed present in the game's most recent
update, affecting Multiplayer and Spec-Ops/Survival co-op. **This mod now
closes all four tracked findings.** A vanilla, unmodified Steam install
remains exactly as vulnerable as before — a real reason to run this mod
even without interest in its controller/visual features. Exact technical
detail is withheld while these remain unpatched at the source; a full
report has been submitted to Activision through their official
security-disclosure channel. See the Source repo's `security/` component
for current per-finding status.

## What this is

MW3 (2011) shipped on PC with **zero working controller input path** — no
`xinput`/`dinput8` import anywhere in the binary, no hidden setting to
unlock. The controller side of this project is a from-scratch native
controller *and enhancement* project, not a keyboard/mouse-emulation mapper:
analog movement, look, and most buttons drive the game's own real internal
engine calls directly — the exact same fields and states a keyboard/mouse
player already uses, just fed from a controller instead.

Every other "controller support" option for this game works by faking
keyboard/mouse input underneath a mapper tool — poll, convert to a key/mouse
event, OS input queue, then the game's own input processing. This project
writes straight into the engine's real per-frame input path from inside the
game's own process, on the game's own frame tick — no OS-level input event,
no intermediate queue. That's the core advantage: input feel that matches
native console analog input, not an approximation of it.

A small number of narrow, deliberate exceptions to that rule exist
(documented, not hidden) for inputs where an exhaustive search found no
locatable native trigger — those synthesize a real keypress instead of
driving the engine directly. Everything else — including all of movement,
look, and combat — drives real engine state.

**The netcode security component** (formerly a separate project, merged in
2026-09-12) uses the same technique against a different target: it hooks
the game's own real network-message-parsing functions to fix genuine,
exploitable buffer-overflow vulnerabilities in MW3's own netcode. It ships
in this mod's download as its own plugin, on by default, and also builds as
a standalone DLL for anyone who wants the protection without the rest of
this mod.

**The download is three parts** (since `v0.0.5-x64`): a small loader
(`d3d9.dll`) that the game loads, which also checks for updates; the mod
itself (`plugins\mw32011ncp.dll`); and the netcode security plugin
(`plugins\mw32011nsp_security.dll`). The mod and the security plugin each
work without the other. Install by copying everything in the zip into the
game folder.

## Feature status

**Controller, confirmed working live**: analog movement and look, Fire,
true hold-to-aim ADS, Reload, Melee, Lethal, Tactical, Jump, Interact,
Crouch/Prone, Sprint, Hold Breath, weapon switch, D-pad (action slots and
squadmate call-in), pause menu open/close and native menu navigation,
Predator Missile launch and guidance, DPV/Goalpost mortar/M2 turret aiming,
cutscene skip, Campaign scripted button prompts, Survival ready-up (full
on-screen glyph prompt) and the interact/pickup/swap/throwback/reload/mantle
and buy-station prompts as controller button icons, plus vibration. The
"needs a click at level start" bug is only hidden by a workaround in this release; the real fix is done and ships in the next one. Crouch/Prone has a known regression in `v0.0.6-x64`
(can stop responding until another action is pressed; fixed in the repo, not yet released)
and the Survival ready-up prompt can disappear for a teammate once they ready (holding Y still
works).

**Graphics suite, confirmed live**: Vulkan rendering with NVIDIA DLSS/DLAA
(at any render scale), internal render scale, motion blur, forced
anisotropic filtering and lighting, frame pacing, wait coalescing and the
`.iwd` read cache. **New in `v0.0.5-x64`**: AI texture upscaling
(`TextureRenderRes`, opt-in), depth-aware dust on Dome (beta, off by
default), curved surfaces (preview, off by default) and the
`NCPConfigurator.exe` settings window with presets. Ray-traced lighting is
planned for `v0.0.7-x64` and stays off.

**Recommendation:** with AI texture upscaling on (`TextureRenderRes` above `1x`) and a monitor above 1080p, don't run `InternalRenderScalePercent` above `100` unless your graphics card has 18 GB of VRAM or more. At 1440p, 150% with 4x textures uses about 18 GB; what doesn't fit spills into system RAM, and the slower handoffs show up as hitching.

**Built, not yet confirmed live**: the plugin API's hook and memory access on
x64, DualSense gyro-aim (preview), FSR sharpening, forced shadows, and
keyboard/mouse safe mode (a toggle that disables all controller input while
keeping the visual features).

**Known gaps**: sentry placement and Campaign QTE prompts still show native
keyboard text (the buttons work, only the prompt text isn't replaced);
AC-130 gun switching has no native hook point; the Custom Options screen's
vanilla-setting tabs are deferred (use `mw3ncp_config.ini` or the
configurator); SMAA is parked and off; the pause-menu Back glyph can
flicker (cosmetic). With every visual enhancement on at once, expect long
first-load waits and, rarely, a GPU device loss and black screen (restart
the game). Full list: the Source link's `re_notes/known_issues_x64.md`.

**Multiplayer** (`iw5mp.exe`) is a separate binary, reverse-engineered on its
own. It currently has controller menu navigation, plus render scale, the
performance fixes and the netcode fixes. Controller movement, aiming,
firing, Sprint and Hold Breath in a match are built but held back from
every release so far over a movement jitter bug; use keyboard/mouse there
for now. VAC is active on retail
Multiplayer: no user of this mod has reported a ban, but the risk is real,
and every Multiplayer launch shows a notice saying so.

## ⚠ Do not use this with Plutonium multiplayer

Plutonium's own anti-cheat is confirmed to ban DLL injection and memory
access — a 7-day ban on first offense, permanent after. This project's
entire architecture (a proxy `d3d9.dll`, function hooking) is exactly what
that system is built to catch, regardless of this being input-only rather
than a gameplay cheat. This is a real, confirmed risk, not theoretical.
Supported: retail Steam Campaign/Survival only.

## Installation

Download the file from this page, extract it, and copy everything in it
(`d3d9.dll`, the `plugins` and `custom_assets` folders, `tools`, and
`NCPConfigurator.exe`) into your MW3 install folder (the same folder as
`iw5sp.exe`), overwriting. Keep your `mw3ncp_config.ini`. Updating from
`v0.0.4-x64` is a manual copy; from `v0.0.5-x64` the game offers updates
itself. Launch the game normally — no separate injector needed — and
check `proxy_d3d9.log` in that folder if anything looks wrong. Uninstalling
is just deleting `d3d9.dll` and the `plugins` folder — the base game files are never modified.

## Credits & License

This project bundles and links [MinHook](https://github.com/TsudaKageyu/minhook)
(Copyright © 2009–2017 Tsuda Kageyu, BSD 2-Clause-style license) for all API
hooking, and the Hacker Disassembler Engine (HDE) 32/64 C it bundles.

Released under a custom, permissive license: free to use, modify, and fork.
The one restriction — neither this project nor any fork/derivative may ever
be sold or charged for; it must stay free for everyone. Because of that
restriction this doesn't meet the OSI's formal "open source" definition, but
the source is fully open. Does not grant any rights to Call of Duty: Modern
Warfare 3 itself — you need your own legitimate copy of the game. The
netcode security component has its own license file (same terms, one extra
responsible-disclosure clause) — see the source repo's `security/LICENSE`.

## Support this project

Built and maintained entirely in spare time, at no cost to players — no ads,
no paywalled features, nothing ever sold (the license itself forbids it). If
it's been useful to you, a [Ko-fi donation](https://ko-fi.com/officialk8) is
completely optional but genuinely appreciated.

[![Support on Ko-fi](https://ko-fi.com/img/githubbutton_sm.svg)](https://ko-fi.com/officialk8)

## Links

Full source, reverse-engineering write-ups, and the complete patch history
live on GitHub — see this page's Source/Files links. Bug reports and
contributions welcome there.
