# Open issues: status and planned fix for each (static pass, 2026-12-13)

**Status:** Reference. One pass over every unresolved entry in `known_issues_x64.md`, the fork's tracker and the older x86-era entries that still apply to x64. Nothing here was run in game. "Live" means it cannot be settled without playing.

## Changed during this pass

| Item | Change |
|---|---|
| GPU device loss (fork) | Dropped submissions now release their resources; query polls report the loss |
| #44 (new) | DLSS and ray tracing are switched off after the game recreates the device, instead of using the destroyed one |
| #42 MP jitter | Both dedup theories disproven; the MP tick never requested a controller sample. Fixed, inert until the hooks are restored |
| #36 glyphs | General key-name matcher added behind `[Developer] GenericKeyPromptGlyphs` (off) |
| #45 sun shadows | Renumbered from a duplicate #42; `RayTracedSunShadowsTestNoSwap` bisect switch |
| #32 Bink crash | Traced to a null reference-frame plane |
| #29 flicker | Two DLSS fixes (colour input source, image view reuse), awaiting a test |

## Next live session (cheapest first, one change at a time)

1. Jeeps flicker (#29) with the current build.
2. `SunShadowDetail=2` edges; level-start click.
3. Change a video setting with DLSS on: expect the "restart the game" notice and no crash (#44).
4. Survival co-op: ready-up prompt after a teammate readies (#37); crouch without another action first (#38).
5. `GenericKeyPromptGlyphs=1` in a Campaign mission (#36).
6. One map entry with `DiagnosticLogging=1` and `HangWatchdog=1` (#35, #9).

## Tracker entries

| # | Subject | Where it stands | Planned fix or next step | Needs live |
|---|---|---|---|---|
| 1 | x64 port umbrella | Parity items tracked in `x64_feature_parity_audit.md` | Close as an umbrella once its remaining rows have their own entries; remove x86-only code by `v0.1.0-x64` | No |
| 2 | Anti-aliasing / modern renderer | DLSS shipped; SMAA parked | DLSS already gets camera motion: the buffer is zero and `cameraMotionIncluded=false`, so Streamline derives it from depth and the engine's real matrices (`streamline_camera_x64.cpp`). Missing: projection jitter (needed for real edge anti-aliasing) and motion for moving objects. Plan: jitter first, behind a switch, checked with DLAA; object motion later | Yes |
| 4 | Stutter scaling with render scale | Main cause fixed (blur substep caps, shadow activation now opt-in) | Re-measure on the current build and close or restate | Yes |
| 6 | Force* video dvars | Writes confirmed by read-back | `sm_fastSunShadow` untested; turn `ForceHighQualityShadows` on once and compare | Yes |
| 8 | Vanilla Campaign slowdown report | Not reproducible here | Ask the reporter for a log with `FrametimeBenchmarkLogging`; `Hook_MemDetectFix` is the first thing to rule in or out | Reporter |
| 9 | Game freeze | Watchdog shipped, never fired on a real freeze | Wait for a `hangdump_*.dmp`; read the engine threads' waits | Yes |
| 10 | Audio echo theory | Diagnostic hook shipped | One combat session with `DiagnosticLogging=1`; drop the theory if no duplicate alias plays show | Yes |
| 11 | Close-range shadow quality | No RE yet | Find the sun cascade selection (`sm_sunSampleSizeNear` consumer) and check whether `SunShadowDetail` already answers it | Yes |
| 13 | Image pool | Replacement shipped and on | Status text is stale: update to say real expansion has been in use since 2026-12-08 | No |
| 25, 27 | Preloader vs the engine's image contract | #27 needs one repro | If it recurs: preload only images whose `+0xB` has the pending bit `0x4` in the level queue, and compare counts. Not changed blind, because the pump is essential | Yes |
| 28 | Asset table filled | Fixed (`FindOrLoadAsset` no longer creates) | Confirm over a long session, then close | Yes |
| 30 | Hangs / black screen with everything on | Mitigated | Device loss under tessellation: read `[curved-surfaces]` budget lines at the next loss; recovery now has both fork fixes | Yes |
| 31 | Small corner text | Watermark and cache bar have a floor | Apply `EffectiveAmbientFontPx` to the remaining corner text (perf overlay, toasts) after a screenshot at 900p | Yes |
| 32 | Bink crash | Null reference plane | See the entry | Dump |
| 34, 35 | Stutter on map entry | Not separated | One timed trace; then toggle read-ahead, preloader, upscaling one at a time. Compare a second visit to the same map (shader cache) | Yes |
| 36 | Glyph audit | List of prompts exists; general matcher off by default | Check icons and positions in Campaign; then Chaos pickups need their own match (no colour codes) | Yes |
| 37, 38 | Ready-up prompt, crouch | Fixed in code | Test | Yes |
| 41 | MP hooks not installed | Claims corrected (wiki too) | Restore in a private build only after: MP Reload offset checked against the bind-name table, and the jitter test | Yes |
| 42 | MP jitter | See above | Private-match feel test | Yes |
| 43 | Killstreaks and Campaign prompts | Offline part complete | Live SP checks listed in the entry; MP wiring waits for #41 | Yes |
| 44 | Device recreation | Guarded | Full rebind design in the entry | Yes |
| 45 | RT sun shadows break the view | Cause unknown | Two-step bisect in the entry | Yes |

## Fork tracker (`dxvk/re_notes/known_issues.md`)

| # | Subject | Next step |
|---|---|---|
| 2 | `VK_NVX_*` for DLSS | Works; add the IW5 detection gate only if a future option is IW5-specific |
| 3 | Curved surfaces | In-game check of the frame budget; the rare device loss belongs here |
| 4 | Ray query extensions | In use by the RT features; mark verified after a session with RT on |

## Older entries that still apply to x64

| `known_issues.md` | Subject | Plan |
|---|---|---|
| #57 | Co-op money sharing has no controller prompt | No bind marker in the extracted strings; capture the on-screen text once with diagnostics on, then add a matcher |
| #60 | Freeze then crash reporter on map load | Covered by the hang watchdog (#9); close if unseen since |
| #66 | Custom options screen | Vanilla-setting data layer still deferred by decision; the configurator covers the mod's settings |
| #75, #108 | Scripted sequences ignore the controller | Jump fixed by command dispatch; Campaign command list shows only `+breath`/`+breath_sprint` unsent (cosmetic). Test Dust to Dust |
| #76 | DualSense USB and gyro | Needs a tester with the pad |
| #78 | Dog/QTE prompts | Parked by decision |
| #80 | Save states | Paused by the user |
| #84 | Pause menu right panels | Needs the group name from the glyph editor on screen |
| #90 | Frame-rate tick | Parked |
| #91 | Crash on a vanilla resolution change | On x64 this is the same device recreation as #44; re-test with the guard |
| #109 | Pause popup batch | Needs a per-screen discriminator; lowest priority |
| #110 | Buy station stuck when crouched | One occurrence; if seen again capture the menu gate bit from the log |

## Gaps in bookkeeping

- The issue index at the top of `known_issues_x64.md` stops at #30, so #31 onwards are not mirrored to GitHub Issues. Adding the index lines publishes them; left for the developer to decide.
