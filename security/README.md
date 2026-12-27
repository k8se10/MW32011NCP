<div align="center">

# 🛡️ MW3 Netcode Security Patch

### NSP — the netcode security component of MW32011NCP

**Real, exploitable network-reachable vulnerabilities in Call of Duty: Modern Warfare 3 (2011)'s
netcode, found by original reverse engineering and fixed in place, for anyone who installs this.**

[![Version](https://img.shields.io/badge/version-v2-2ea44f)](PATCHNOTES.md)
[![Build](https://github.com/k8se10/MW32011NCP/actions/workflows/build.yml/badge.svg)](https://github.com/k8se10/MW32011NCP/actions/workflows/build.yml)
[![Findings](https://img.shields.io/badge/findings-5%2F5%20resolved-2ea44f)](#status)
[![License](https://img.shields.io/badge/license-custom%20(free%2C%20no%20resale)-blue)](LICENSE)

**[📝 Patch notes](PATCHNOTES.md)** ·
**[🔒 Responsible disclosure](SECURITY.md)** ·
**[🏠 Parent project](../README.md)**

</div>

---

A defensive security patch for Call of Duty: Modern Warfare 3 (2011, IW5
engine) — finding and fixing real, exploitable vulnerabilities in this
game's netcode. This engine generation has a real, documented history of
network-reachable buffer-overflow bugs, and Steam's VAC (confirmed active
on `iw5mp.exe`) does not protect against any of them — VAC is signature-based
cheat detection, a completely different threat model from a malicious
server or peer sending crafted packets. That gap is why this project exists.

**This was originally a separate sibling repo (`MW32011NSP`), absorbed
2026-09-12 into [`MW32011NCP`](https://github.com/k8se10/MW32011NCP) as a
nested component** — NCP itself was redefined the same day, from "Native
Controller Project" to "Native Community Patches," formalizing that
controller support, the visual-enhancement suite, and this netcode security
work are all real, shipped scopes of one project rather than separate
efforts. This directory's own git history (including the original vendor
security-disclosure record) carried over intact via a `git subtree` merge,
not a fresh copy. Mechanically, nothing here changed: the
same real, exploitable vulnerabilities are fixed the same way, this directory
still builds its own standalone DLL, and the plugin variant ships with NCP,
signed — see
**Relationship to MW32011NCP** below for exactly how the pieces fit
together.

## Status

**Current version: `v2`** (2026-12-27, in NCP `v0.0.7-x64`). NSP ships its own independent
version numbers (`v1`, `v2`...), separate from the sibling MW32011NCP
project's own `-x64` release line — see `netcode_fixes.h`'s
`kNspVersionString` and [`PATCHNOTES.md`](PATCHNOTES.md) for the full
per-version history. Bumped whenever a finding is fixed or an existing fix
changes behavior, in all three distribution modes at once (see
**Relationship to MW32011NCP** below).

**Five findings from original reverse engineering; all five are resolved
(four fixed, one confirmed already safe).** All four were
independently re-verified present, byte-for-byte unpatched, in MW3's own
2026-09-03 binary update (its first-ever, a 32-bit to 64-bit recompile) —
the update was a real opportunity to fix them and didn't. These are real
RCE-class holes that had sat unpatched through this game's entire prior
history before this project closed them — see Full technical
trail in `re_notes/vulnerability_research.md`.

| Finding | Binary | Status |
|---|---|---|
| Steamworks P2P receive-path overflow | `iw5sp.exe` | **Fixed**, build-verified, hook installs and resolves correctly live; not yet observed firing against real P2P traffic |
| `matchdatadone` dispatcher stack overflow | `iw5mp.exe` | **Fixed**, build-verified, **confirmed firing against real MP traffic** |
| `pa_memberjoin` party-join handler overflow | `iw5mp.exe` | **Fixed**, build-verified, not yet observed firing against real traffic |
| Fragment-reassembly out-of-bounds write | `iw5mp.exe` | **Fixed**, build-verified, **confirmed firing against real MP traffic** |
| Steam-Auth (CVE-2018-20817) | `iw5mp.exe` | Checked, confirmed already safe — no fix needed |

"Confirmed firing against real traffic" means the hook is proven reachable
and active during genuine gameplay (via rate-limited activity-confirmation
logging, added specifically because malicious traffic can't safely be
simulated) — not yet a confirmed defeat of an actual attack, which would
need a real crafted-packet reproduction. Three of the four unpatched
findings were reported to Activision through their official disclosure
channel; a public, general-risk-category notice (no exploit-enabling
detail) is also live on MW32011NCP's own `README.md`, since MW3 is
affected regardless of whether that mod is installed.

**This is a patch to the native Steam install, not a separate client** —
the exact same official `iw5sp.exe`/`iw5mp.exe`, same launch, same native
matchmaking/P2P infrastructure. It protects any player who installs this
mod; it does not and cannot touch Activision's own shipped files, so a
vanilla, unmodified Steam install remains exactly as vulnerable as before.
Only Activision fixing the real binary protects every player.

## Scope

- **Primary goal: protect players joining public/untrusted servers** —
  client-side hardening, not primarily a dedicated-server-operator tool
  (though server-side findings that help operators are a natural byproduct).
- **Covers both target binaries**: `iw5mp.exe` (Multiplayer) and `iw5sp.exe`
  (Campaign/Survival/Spec-Ops — the co-op networking path shares the same
  vulnerability surface as MP, confirmed via original research, not just a
  Campaign side-effect).
- `iw5sp.exe` and `iw5mp.exe` are separately-built binaries, reverse-engineered
  independently — a fix verified in one is never assumed to carry over to
  the other without its own confirmation.

## How the fixes work

Same injection technique as the rest of MW32011NCP (code loaded through
`d3d9.dll` runs inside the game process), but hooking the real, vulnerable network-message-parsing functions
directly instead of input functions. Each fix is a pre-hook that validates/
clamps incoming attacker-controlled data to a real, known-safe size *before*
the vulnerable copy runs — the original vulnerable code path is otherwise
left completely intact, and every unrelated caller of a shared primitive
passes through unmodified (hooks are scoped by return address, not
whole-function or whole-primitive). See `proxy_d3d9/src/` for the actual
implementation and each fix module's own detailed header comment.

## Relationship to the rest of MW32011NCP

This directory sits alongside the main mod's own `proxy_d3d9/` at the repo
root — same repo, same git history, but a deliberately separate build
artifact (not compiled directly into the main mod's `d3d9.dll`), per the
2026-09-12 merge decision. The fix code ships **three ways**, all built
from the same shared source (`proxy_d3d9/src/netcode_fixes.h` and its
per-finding modules):

1. **Standalone** (`security/proxy_d3d9/`) — this component's own injected
   `d3d9.dll`, for anyone who wants the protection without the rest of
   this mod, or who doesn't use it at all.
2. **As NSP, one of MW32011NCP's parts, on by default**
   (`security/tools/ncp_plugin_netcode_fixes/`, builds to
   `plugins\mw32011nsp_security.dll`). MW32011NCP ships as a loader
   (`d3d9.dll`, `../loader/`), the mod (NCP, `plugins\mw32011ncp.dll`) and this
   plugin (NSP); NCP and NSP each work without the other. The loader's plugin
   host (`../loader/src/plugin_host.cpp`; in `v0.0.4-x64` and earlier, the
   mod's own `../proxy_d3d9/src/plugin_loader.cpp`) loads it automatically,
   because it carries this project's own signature, without requiring a
   player to have opted into arbitrary third-party plugins. See `../PLUGIN_API.md` for the
   full design. It ships in the main mod's release zip as
   `plugins\mw32011nsp_security.dll` from `v0.0.4-x64` (2026-12-07) on.
   Earlier x64 release zips did not include it, so players who installed
   from them did not have these fixes.
3. **The same DLL as #2, placed manually** — for anyone who wants it as an
   ordinary opt-in plugin on their own install without the default-on
   behavior.

**Each half of the main install can be turned off independently**, via
`mw3ncp_config.ini`'s `[Plugins]` section: `NetcodeSecurityEnabled=0` runs
the main mod with no security fixes; `NcpCoreEnabled=0` runs just this
plugin (plus the loader) on an otherwise-vanilla game, with no controller
support or visual enhancements at all. Both default to `1` (on) — this is
for anyone who specifically wants only the security fixes, or only the
rest of the mod, not a safety mechanism. Read by the loader directly,
before either part loads, so it works even though NCP's own config parser
is what normally owns this file.

If you want controller support for this game too, see the repo root
[`../README.md`](../README.md) — same proxy-DLL technique, same
reverse-engineering methodology, a different problem, now one project.

## Phased plan

1. **Patch the confirmed, documented bugs** (the table above) — all five
   resolved (four fixed, one confirmed already safe).
2. **General hardening** against undiscovered bugs of the same class — rate
   limiting, stronger connection-challenge validation, broader bounds-checking
   audits — modeled on real precedent from `CoD4x_Server` (one engine
   generation earlier, same lineage, already ships exactly this class of
   hardening). Started in `v2`: rate limits on the connection requests a host
   answers, and a bound on every other use of the copy routine the fixes hook.
   Both only log until they are turned up (`[Firewall]` in `mw3ncp_config.ini`).
3. **GSC VM security research** — lower priority, genuinely under-documented
   publicly, needs original RE work rather than a literature search. Not
   started.

## A note on responsible disclosure

This project's own `re_notes/` is, by necessity, a running record of real
vulnerabilities in the base game — documented precisely enough to verify a
fix works, not as a how-to-exploit resource. Exact addresses/offsets of a
confirmed vulnerability that isn't fixed yet are never committed to this
public repo (see `SECURITY.md`'s "Redaction policy") — a gitignored internal
file holds the real detail until a fix ships and is verified, at which point
the public doc is updated to match.

## Credits

This project vendors and links
[MinHook](https://github.com/TsudaKageyu/minhook) (Copyright © 2009–2017
Tsuda Kageyu, BSD 2-Clause-style license) for all API hooking, and the
Hacker Disassembler Engine (HDE) 32/64 C it bundles — same library, same
terms, as the main mod's own vendored copy (`../proxy_d3d9/third_party/minhook/`).

## License

See [`LICENSE`](LICENSE). Free to use, modify, and fork; neither this
project nor any derivative may be sold or placed behind a paywall. Does not
grant any rights to Call of Duty: Modern Warfare 3 itself — this is an
unofficial, fan-made security patch, not affiliated with or endorsed by
Activision or Infinity Ward.

## Contributing

See [`CONTRIBUTING.md`](CONTRIBUTING.md) and [`CODE_STANDARDS.md`](CODE_STANDARDS.md)
before opening a PR, plus this project's own responsible-disclosure norms
for anything touching a real vulnerability (`SECURITY.md`).
