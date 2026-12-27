# Security Policy

**Found a vulnerability in the base game's own netcode** (a crash/RCE-class
bug reachable from a malicious server or peer, not a bug in this project's
own code)? That's a different document — see
[`security/SECURITY.md`](security/SECURITY.md), which has its own
responsible-disclosure process for that exact class of report (including
coordination with Activision). This file covers vulnerabilities in this
project's *own* code specifically — read on only if that's what you found.

## Supported Versions

Security fixes go to the latest `-x64` release and `main`; see [`README.md`](README.md) and
[`LTS_POLICY.md`](LTS_POLICY.md) for which release that is. The `-x86` line (through `v0.3.5-x86`) is frozen and gets
no fixes; its documentation is in [`legacy-x86-docs/`](legacy-x86-docs/).

## What the software does (threat model)

NCP is native code running inside the game process with the game's privileges. It is much more than an input layer:

| Part | What it can do |
|---|---|
| Loader (`d3d9.dll`) | Forwards Direct3D 9, loads plugins, checks for updates over HTTPS and installs them |
| Core mod | Hooks engine and Windows functions, reads and writes game memory, injects input, replaces textures, changes renderer state, extracts and loads the DXVK and NVIDIA Streamline libraries |
| Netcode security plugin | Hooks network message handling |
| Emote wheel (single player program only) | Reads and poses the game's characters; downloads emotes from GitHub after the player accepts, checked by SHA-256 |
| Plugin API | Gives a loaded plugin hook installation, arbitrary memory access and executable memory. It is **not** a sandbox |
| Tools | The texture cache builder reads the game's archives; the developer MCP server can build, commit and push |

Trust controls: first-party plugins must carry a valid ECDSA P-256 signature; anything else loads only with
`[Plugins] Enabled=1` (shown in game as UNSECURED MODE). The updater checks a download against the size and SHA-256
digest GitHub publishes, then against a first-party signature of the zip made with a key that is not on GitHub, and
installs nothing without it. `v0.0.6-x64` and earlier check the digest only. Signed add-ons (first-party plugins released
between versions, listed in `addons.json`) go through the same checks, are only downloaded when the player accepts, and
may only add their own plugin and files in subfolders of `plugins\`. The list itself is not signed: changing it can
offer an older signed package again, but not an unsigned one. An add-on found to be bad can be taken back from every PC
through the same list, and one that has expired is deleted from the disk at the next start of the game. Emergency fixes also travel this way (`LTS_POLICY.md`, "Fix plugins").

## A note on VAC (Valve Anti-Cheat)

This is a proxy-DLL/code-injection project and Multiplayer's `iw5mp.exe` has VAC active. That is a real, non-zero risk
to the user, not a code vulnerability in the sense below. See `re_notes/mp_vac_risk_assessment.md`.

## What counts as a security issue here

- **Memory-safety bugs in this project's code** that game data, network data or a file (texture cache, archive, config,
  update package) could trigger, especially anything that could become code execution.
- **Trust bypasses**: an unsigned or third-party plugin loading without UNSECURED MODE, or an update installing
  something other than the published release.
- **Supply-chain concerns**: a release artifact that doesn't match its source, or a way to trick a user into loading a
  malicious `d3d9.dll` believing it is this project's.
- **The developer tooling** doing something its permission tier should forbid.

**Not in scope** (file as ordinary issues): crashes from incomplete features, gameplay bugs, and what a third-party
plugin does once the user has deliberately enabled it.

## Reporting a Vulnerability

Please email **k8se10@gmail.com** rather than opening a public issue.
Include:

- What you found and why you believe it's a security issue (not just a bug)
- Steps to reproduce, if possible
- Which commit you tested against

You should get an acknowledgment within a few days. This is a solo,
from-scratch reverse-engineering project worked on outside of full-time
hours, so response and fix time will vary — but security reports will be
prioritized over regular feature/bug work.

## Scope note: this is not the game itself

This project has no affiliation with Activision, Infinity Ward, or Call of
Duty: Modern Warfare 3 itself. Vulnerabilities in the base game are out of
scope for this repository — please report those through the game
publisher's own channels.
