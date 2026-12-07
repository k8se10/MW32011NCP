# Changelogs

Condensed release history. Full, itemized detail lives in [`PATCHNOTES.md`](https://github.com/k8se10/MW32011NCP/blob/main/PATCHNOTES.md) in the main repo.

## v0.0.4-x64 — Alpha (2026-12-07) — Stability release, LTS candidate

The recurring launch-crash bug class (log lines overflowing their buffer at boot, behind the "game won't start" reports on `v0.0.3-x64`) is fixed structurally. Close-up shadows are fixed for everyone, existing configs included. The netcode security plugin ships in the download for the first time on x64. Multiplayer gets controller Sprint/Hold Breath (not yet live-tested). AI texture upscaling is unfinished and stays off.

## v0.0.3-x64 — Alpha (2026-09-27)

The biggest release yet: native Vulkan rendering by default in Campaign/Survival, opt-in NVIDIA DLSS/DLAA, major performance fixes, the small-room reverb fix, and controller menu navigation in Multiplayer. It never shipped the netcode security plugin (no x64 release did before `v0.0.4-x64`).

## v0.0.2-x64 — Alpha (2026-09-23) — archived

*Archived 2026-12-07: no longer offered for download. Update to `v0.0.4-x64`.*

Internal render scale works in Multiplayer, a critical MP launch crash is fixed, and the render-scale stutter was root-caused to a native engine limit.

## v0.0.1-x64 — Alpha (2026-09-22) — archived

*Archived 2026-12-07: no longer offered for download. Update to `v0.0.4-x64`.*

The first release on the `-x64` line, rebuilt from scratch against MW3's recompiled 64-bit binaries, with the netcode security patches folded in. Survival controller support is Gameplay Complete.

## Prior line (`-x86`, frozen; `v0.3.5-x86` available as Legacy)

MW3 (2011) received its first-ever binary update on 2026-09-03, recompiling the game from 32-bit to 64-bit — a hard architectural break for every hook the prior line had found. All support for the entire `-x86` release line (every version through `v0.3.5-x86`) was discontinued the same day, and every release was subsequently archived on both GitHub and Nexus. On 2026-12-07 the line's final build, `v0.3.5-x86`, was re-released due to very high demand as a frozen, unsupported **Legacy** release for the pre-2026-09-03 32-bit game only. It gets no updates, and every other `-x86` release stays archived. That line's full changelog history is preserved in this project's GitHub repository under `legacy-x86-docs/PATCHNOTES.md`.

## See Also

- [[Home]] — current status
- [[Known Issues]] — live, per-feature detail
