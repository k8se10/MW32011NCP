# Development Notes

## Development Overview

This is a from-scratch reverse-engineering project, not a config tweak. Every feature is implemented by hooking real engine functions found via runtime signature scanning and static analysis — there's no SDK, no documentation, and no dormant "enable controller" switch anywhere in the binary. See [[Technical Documentation]] for the architecture and [`re_notes/known_issues_x64.md`](https://github.com/k8se10/MW32011NCP/blob/main/re_notes/known_issues_x64.md) in the main repo for the complete, ongoing RE log.

The project is heavily developed with AI-assistant help — that's explicitly fine by this project's own standards, as long as every change is still verified live against the actual running game, not just confidently described. See [`CODE_STANDARDS.md`](https://github.com/k8se10/MW32011NCP/blob/main/CODE_STANDARDS.md) for the full production-readiness bar.

## Project Stages

The project uses a standard pre-alpha → alpha → beta → 1.0 progression, but "pre-alpha" here means something more specific than "barely started" — core systems were already confirmed working live during that stage on the prior 32-bit line, before MW3's own 2026-09-03 recompile to 64-bit forced a full rebuild.

| Stage | What it means here |
|---|---|
| **Pre-alpha** | Core systems land one at a time. |
| **Alpha** (current: `v0.0.6-x64`; LTS candidate: `v0.0.4-x64`; `v0.0.1`/`v0.0.2`/`v0.0.5-x64` archived) | Survival controller support is complete and live-confirmed; Campaign ships best-effort. Controller glyphs, native DualSense, the visual-enhancement suite, Vulkan with DLSS/DLAA, the plugin API and the netcode security fixes have all shipped on x64. Multiplayer has menu navigation only — Sprint, Hold Breath and movement are built but held back over a jitter bug. Still ahead: Multiplayer in-game controller support, the remaining prompt-text replacements, and the open items in [[Known Issues]]. Beta is `v0.4.0-x64`. |
| **Beta** | Should be practically feature-complete — remaining work is closing gaps and extending reach, not building brand-new core systems. |
| **1.0 (final)** | Feature-complete against the project's full scope, stable, treated as a real release. |

See [[Changelogs]] for what's actually shipped release-by-release.

## Developer tooling

`tools/ncp_mcp/` is `mw32011ncpmcp`, an MCP server for development. It reads config, logs, crash dumps, the issue tracker and PATCHNOTES, runs x64 builds, and wraps git, under five permission tiers (`read`, `config`, `build`, `git`, `push`) with one-time confirmation tokens for commits, pushes, release-flagged builds and UNSECURED MODE. The project's rules are enforced in code. See [`tools/ncp_mcp/README.md`](https://github.com/k8se10/MW32011NCP/blob/main/tools/ncp_mcp/README.md). The plugin API for add-on authors is in [`plugin_api/`](https://github.com/k8se10/MW32011NCP/tree/main/plugin_api).

## Testing Philosophy

**Manual, live playtesting is the only thing that counts as "confirmed working."** This project is explicit about the distinction between "build-verified" and "verified live" — a change isn't done until it's actually been tested against the running game, through normal play, not just a single happy-path pass. This is why [[Known Issues]] separates confirmed-live from build-verified-but-unconfirmed from not-yet-implemented so precisely — the project deliberately avoids overclaiming.

`iw5sp.exe` (Campaign/Survival) and `iw5mp.exe` (Multiplayer) are treated as **entirely separate reverse-engineering efforts** — a fix verified in one is never assumed to carry over to the other, since they're separately-built binaries.

## Contributing

Contributions are welcome. Ground rules, condensed (full detail in [`CONTRIBUTING.md`](https://github.com/k8se10/MW32011NCP/blob/main/CONTRIBUTING.md)):

- Native RE only — hook targets found via runtime signature scanning, no config-tweak shortcuts.
- **Hook targets are resolved via runtime signature scanning, once at process startup and cached for the session** — not hardcoded. This became the current policy after a real binary update invalidated every hardcoded address the project had previously found; a hardcode-only approach cannot survive that, a resolve-once scanner does.
- Everything gets verified live before being called done.
- `iw5sp.exe` and `iw5mp.exe` are separate efforts — don't assume parity.
- Read [`CODE_STANDARDS.md`](https://github.com/k8se10/MW32011NCP/blob/main/CODE_STANDARDS.md) before writing any code.

## Future Plans

See [[Known Issues]] for the concrete list. The main threads are:

- **Multiplayer in-game controller support** (movement, aiming, firing, killstreak controls), using the same input-remapping method as Campaign/Survival. Until beta (`v0.4.0-x64`), Multiplayer is allowed to trail Campaign/Survival by 2-4 releases.
- **The remaining prompt-text replacements** (sentry placement, Campaign QTEs) and the open bugs.
- **Rendering:** fixing the shared capture/redraw path that keeps SMAA parked, then temporal anti-aliasing and further DLSS work.

Aim assist is not on this list. It was permanently removed on the old line after VAC-risk research, and that decision carries forward.
