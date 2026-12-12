# Killstreak Reference

Two different kinds of content in this file, kept clearly separated:

1. **Campaign killstreak-type weapon systems (below)** — real,
   first-party controller-support status from this project's own live
   playtesting (`known_issues.md` issue #27) and its own GSC trace work
   (task #7, `iw5sp.md`). This IS an actionable status list — cross-check
   `known_issues.md`/`compatibility_matrix.md` for the underlying bug
   detail behind anything marked ⚠️/❓.
2. **Multiplayer killstreaks (further down)** — a canonical reference
   list sourced from public web research, for forward-planning only. MP
   work hasn't started at all, so nothing in that section reflects any
   tested or implemented status — see that section's own header for the
   sourcing caveat.

Don't conflate the two — a weapon system appearing in both sections (e.g.
Predator Missile, SMAW) means it exists in both Campaign and MP contexts,
not that this project has verified anything about the MP version.

**Numbering note (added 2026-08-01):** this file's own internal "task #N"
numbers (the working-session task list) are a completely separate sequence
from `known_issues.md`'s "issue #N" numbers — they collide (e.g. "task #29"
below refers to the SMAW lock-on bug, while `known_issues.md` **issue #29**
is a totally different topic, the Fire/Predator-Missile-launch kbutton
rewrite). When cross-referencing, check which prefix ("task" vs. "issue")
is actually being cited before assuming the numbers line up.

## Campaign killstreak-type weapon systems — live-tested this session, real controller-support status

**This is the actionable list for this project's current SP-first scope** —
mounted/support weapon systems actually encountered and controller-tested
during the 2026-07-18 Campaign playtest session (`known_issues.md` issue
#27), each Campaign-unique unless noted otherwise. Real, first-party test
data, not web research.

| Weapon system | Mission | Controller status | Notes |
|---|---|---|---|
| DPV (Diver Propulsion Vehicle) | Hunter Killer | ⚠️ Partial (x86) / 🔧 Fix implemented, not yet live-tested (x64, 2026-09-14) | Movement works, aiming doesn't (bug #1) on x86 — never fixed there. On x64, root cause confirmed (the engine routes DPV/mortar/turret aim through `FUN_14007de20`, a function this project's normal look hook never ran on) and a fix shipped in `analog_input_hooks_x64.cpp`'s `Hook_MountedAimTick` — see `known_issues.md` issue #30's 2026-09-14 entry. Campaign-unique. |
| Boat | Hunter Killer | ✅ Working | Movement and aim both fully working. Campaign-unique. |
| UGV (minigun + grenade launcher) | Persona Non Grata | ✅ Working | Fully working, no fallback needed. Campaign-unique. |
| Mortar | Goalpost *(mission attribution has bounced between Goalpost/`hamburg.ff` and "Back on the Grid"/`dubai.ff` across multiple prior sessions and is NOT conclusively settled — see `known_issues.md` issue #27 Bug #5's own REOPENED 2026-07-20 entry; not re-investigated this pass, see the status note below)* | 🔧 Fix implemented, not yet live-tested (x64, 2026-09-14) | The INPUT-MECHANISM root cause (missing aim-precision channel) is now confirmed and fixed on x64 regardless of which mission this sequence actually lives in — see `known_issues.md` issue #30's 2026-09-14 entry, `analog_input_hooks_x64.cpp`'s `Hook_MountedAimTick`. x86: never fixed. Campaign-unique. |
| Mounted Browning M2 (vehicle turret) | Goalpost *(same unresolved mission-attribution caveat as Mortar above)* | 🔧 Fix implemented, not yet live-tested (x64, 2026-09-14) | Same `FUN_14007de20`/`Hook_MountedAimTick` fix as DPV/Mortar above — Hypothesis A (missing aim-precision channel) confirmed as the real root cause; Hypothesis B (scripted regen buff) stays refuted. x86: never fixed. Campaign-unique. |
| Helicopter door gun (Remote Turret) | Return to Sender | ✅ Working | Fully working, no fallback needed. **Shares its real name ("Remote Turret") with an MP Support Strike Package killstreak below — same weapon-system concept, not confirmed to be the same underlying code.** |
| SMAW | Goalpost | ✅ Working (dumb-fire only, by design) | **RESOLVED 2026-09-14 (bug #8, task #29): confirmed NOT a bug.** Goalpost's SMAW is a distinct native weapon asset, `weapons/smaw_nolock`, with `lockonSupported\0`/`guidedMissileType\None` set directly in its own weapon-data file — lock-on is structurally absent from this specific weapon variant, not gated by any GSC script or entity flag, and applies identically regardless of input device (controller or keyboard). Free-fire against ground targets (T-90 tanks) and the aircraft encounter both correctly dumb-fire-only; no fix needed or applicable. **Real-name/MP-status note updated**: this project's own asset dumps also contain a separate `weapons/iw5_smaw_mp` file with `lockonSupported\1`/`guidedMissileType\Sidewinder` — a genuinely different, lock-on-capable weapon config sharing the same display name, which sits in tension with this row's previous "dumb-fire only in MP, no lock-on" public-research claim below. Not independently resolved which is correct for actual live MP behavior (this task's scope was Campaign-only, MP not touched) — flagged here as a real discrepancy for any future MP-scoped session to check, not asserted as a correction. Full trail: `known_issues.md` issue #27 Bug #8's final round. |
| Predator Missile (`remote_missile`) | Down the Rabbit Hole (Act 3, not yet separately playtested in Campaign — Survival confirmed, see below) — **CORRECTION 2026-07-18: "Black Tuesday" was never confirmed to use this killstreak; a research pass checked the best zone candidates and found nothing, likely a mistaken assumption from an earlier session — see `known_issues.md` issue #29 for detail** | ⚠️ Partial (x86) / ⚠️ Partial, new diagnostic build-verified not yet live-tested (x64, 2026-09-14) | Camera/view control confirmed working (shares the real UAV-control system). **Fire — FIXED and LIVE-CONFIRMED 2026-07-18/19 (see the Survival roster table below for the full fix detail): the real `+attack` kbutton call alone was necessary but not sufficient — delivery to `notifyonplayercommand`'s native listener additionally needed an explicit bind-table index argument on the queued client command (`"n 1"`, not bare `"n"`). Since Down the Rabbit Hole (`rescue_2.ff`) runs the literal same compiled `1554.gscbin`/`1555.gscbin` scripts as Survival, this fix applies here too** — not yet SEPARATELY live-tested in this specific Campaign mission, but high confidence given the byte-identical scripts. One mission-specific difference: Campaign's equip slot is `+actionslot 2`, not Survival's slot. Separately, live-reported and still OPEN on x86: the post-fire missile-guidance sequence (controlling the flying missile) is where **movement/aim breaks on controller**. Native mechanism fully traced 2026-07-19 (`FUN_004554d0` → `FUN_006423d0`, reading `pml+0xc/+0x10/+0x14`, writing `clientStruct+0x10c/+0x110/+0x114`) but x86's own diagnostic hook was disabled the same day after a live Hold Breath regression and never re-enabled or live-tested. **x64, 2026-09-14**: full native chain independently re-mapped (`FUN_14011f8e0`→`FUN_140016620`→`FUN_1400168a0`→`FUN_140014dc0`, the last a compiler-fused equivalent of x86's `FUN_004554d0`+`FUN_006423d0`, byte-identical struct offsets), plus a genuinely new finding — unlike DPV/Mortar/Turret above, missile guidance's `controlslinkto` flag is a structurally different field from the flat `+0x1094`-equivalent bit that skips `Hook_MovementTick` for those three, so this project's own look injection likely keeps running normally throughout guidance, meaning the bug may already be partially/fully fixed by the existing look pipeline — genuinely not yet known either way. A new, safer diagnostic (`Hook_MissileGuidanceDispatchX64`) is build-verified (x64 `/t:Rebuild` 0 errors, x64 machine/timestamp confirmed, Win32 regression 0 errors) and deployed, NOT yet live-tested — GSC re-verification from the current x64 zone content was attempted but blocked by an OpenAssetTools Unlinker crash affecting real-content zones project-wide (see `known_issues_x64.md`). See `known_issues.md` issues #7/#29/#30 (2026-09-14 x64 round) and `known_issues_x64.md`'s own 2026-09-14 "Predator Missile guidance" entry. **Also a real MP killstreak — see below.** |

Turret and AI-squadmate call-ins (D-pad Left in Survival) are a related
but structurally separate system from any of the above — see
`known_issues.md` issues #13/#14 for that trace, not this file.

## Campaign killstreak-type weapon systems — live-tested, real controller-support status (continued)

| Weapon system | Mission | Controller status | Notes |
|---|---|---|---|
| AC-130 gunship | Iron Lady (Act 2) / Special Ops "Fire Mission" | ⚠️ Partial | **CONFIRMED WORKING 2026-07-23 (user live playtest, task #7):** flight/camera control and firing both fully work on controller, no fallback needed. **Gap 1: switching gun type (105mm/40mm/25mm) does not work on controller** — investigated in depth 2026-09-14 (GSC-first per direct instruction); real native trigger still not confirmed — this project's own GSC-extraction toolchain (OpenAssetTools) is currently broken for every large current retail zone including `paris_ac130.ff`, a real project-wide blocker, not specific to this mission. A public MP-only reference script (`_ac130.gsc`) shows the MP killstreak uses real native weapon-inventory switching (the same mechanism/function this project's Y button already calls) — whether SP/Spec-Ops matches that design is unconfirmed, so no code was changed. **Gap 2: FIXED 2026-09-14, build-verified, NOT yet live-tested** — look sensitivity now scales with the AC-130 camera's real native zoom (confirmed via disassembly that the same FOV query this project's ADS slowdown already uses generically covers turret/mounted-camera zoom too, not just weapon ADS); the fix only widens WHEN that existing formula is applied, not the formula itself. See `known_issues.md` issue #40's 2026-09-14 round for the full trail on both. |

## Survival buy-station killstreak roster — real, CSV-verified (2026-07-18)

**Corrects an earlier assumption.** A prior session's "killstreak-crate
table" lead (found in one script's precache list, not the actual economy
data) wrongly implied 6 purchasable killstreak items. Re-extracting
`sp/survival_armories.csv` directly (the real buy-station economy table)
shows **only 4 real, purchasable Survival killstreaks exist**:

| Item | Cost | Wave gate | Real input mechanism | `notifyonplayercommand`-gated? |
|---|---|---|---|---|
| `remote_missile` (Predator Missile) | 2500 | 0 | Camera takeover (shares real UAV-control system); fire via `notifyonplayercommand("launch_remote_missile", "+attack")` | Yes — **FIXED and LIVE-CONFIRMED 2026-07-18/19 (superseding the "currently broken" status this row previously had).** The real `+attack` kbutton call (issue #29) was necessary but not sufficient on its own — a dedicated Ghidra trace of the full delivery chain (`FUN_0044bb50`→`FUN_0053b1f0`→`Cmd_Argv(1)`→`FUN_00738683`/`atol()`) found the queued client command needs an explicit decimal bind-table index as a second token: `"n 1"` (index 1 = `+attack` in the real 81-entry bind-name table at `0x00929fa0`), not bare `"n"`, which left `Cmd_Argv(1)` empty and never matched. Pushed via `FUN_00428a70` (confirmed plain `__cdecl`, safe to call directly) on Fire's down-edge, gated behind the new `[Experimental] FireNotifyQueueKick` config toggle (default on). **Launch itself confirmed working live** — see `known_issues.md` issue #29 for the full bytecode-to-delivery trace. Post-fire missile-guidance aim is a SEPARATE, still-open bug — see issue #30. |
| `precision_airstrike` | 2500 | 3 | ✅ **CONFIRMED FULLY WORKING on controller in Survival (2026-07-18, live-confirmed by the user).** Real mechanism, per the user's own direct correction: it's a smoke-grenade-style THROWN marker, not a HUD/cursor-based placement system like MP's version — aim with the look stick, throw with Fire, same as a normal grenade throw. This explains why it "just works": both aiming (the look-stick hook) and throwing (the real `+attack` kbutton, or the underlying grenade-throw input) are inputs this project already drives correctly, with no separate confirm/placement-UI step needed at all. Corrects the earlier `beginlocationselection`/`confirm_location`-based theory below, which was closer to MP's cursor-based version, not Survival's actual grenade-throw mechanic. | No |
| `friendly_support_delta` (AI squadmates) | 3000 | 13 | ✅ **CONFIRMED WORKING** via D-pad Left's key-synthesis fix (see `known_issues.md` issues #13/#14) — `notifyoncommand("friendly_support_called", "+actionslot 4")`, identical spawn logic to riotshield below | Yes |
| `friendly_support_riotshield` | 5000 | 20 | ✅ **CONFIRMED WORKING**, same mechanism as delta above — the two are functionally identical in GSC (only a cosmetic HUD icon differs); a prior hypothesis that a per-type code divergence explains why squadmate call-ins fail is **refuted** — see `known_issues.md` issue #14's updated trail | Yes |

`stealth_airstrike`/`carepackage_c4`/`carepackage_ammo` — **do not exist as
purchasable Survival items**, confirmed absent from the real economy CSV.
They only ever appear in one script's precache list alongside other unused
assets — dead/vestigial content, not reachable in retail Survival. Drop
these from any future tracking.

`sentry`/`sentry_gl` (turret) and `iw5_riotshield_so` are a separate
`equipment`-category buy, not `airsupport` — already working via the
existing D-pad key-synthesis fix, not re-traced this pass.

## Multiplayer killstreak status (offline analysis, 2026-12-12)

Nothing is wired into the mod. Details and evidence: `killstreak_qte_static_analysis.md`.

| Group | How a controller would drive it | State |
|---|---|---|
| Call-in (all streaks) | D-pad as `+actionslot 4..7`, dispatcher cases | Traced; needs MP hooks installed (issues #41, #42) |
| Placed streaks (sentry, IMS, turrets, drones) | Fire to place, slot bind to cancel | Traced from script |
| Predator Missile | Routing flag set, then steer bytes from the stick | Native twins found, not run |
| AC-130, Osprey and helicopter gunners, Reaper | Normal fire, aim, ADS, `weapnext`, use | Traced from script |
| Assault drone, remote tank | Remote vehicle movement | Routing unconfirmed |
| Airstrikes, escort drop, mortar, A-10 | Stick moves map cursor, A confirms, B cancels | Traced; needs a mouse-movement feed |
| UAV, EMP, nuke, support drops | Call-in only | No extra input seen |

## Multiplayer killstreaks — full reference, NOT currently actionable

> 2026-12-12: per-streak input contracts read from the MP zone scripts (offline) are in `killstreak_qte_static_analysis.md`.

**This project has not started Multiplayer (`iw5mp.exe`) work at all** (see
README's "Known limitations") — the list below is pure forward-planning
reference, not a to-do list to start working through yet. MW3 MP
introduced a 3-package killstreak system (a genuine departure from earlier
CoD titles' single-list model):

### Assault Strike Package (killstreak resets on death — offensive)
| Kills | Reward |
|---|---|
| 4 | UAV |
| 4 | Care Package |
| 5 | I.M.S. (Intelligent Munitions System) |
| 5 | Predator Missile |
| 5 | Sentry Gun |
| 6 | Precision Airstrike |
| 7 | Attack Helicopter |
| 9 | Strafe Run (5 Attack Helicopters) / Little Bird Guard / Reaper *(exact ordering/naming inconsistent across sources at this tier — needs cross-checking)* |
| 10 | Assault Drone |
| 12 | AC-130 |
| 12 | Pave Low |
| 15 | Juggernaut |
| 17 | Osprey Gunner |

### Support Strike Package (killstreak persists through death — defensive/utility)
| Kills | Reward |
|---|---|
| 4 | UAV |
| 5 | Counter-UAV |
| 5 | Ballistic Vests |
| 8 | SAM Turret |
| 10 | Recon Drone |
| 12 | Advanced UAV |
| 12 | Remote Turret |
| 14 | Stealth Bomber |
| 18 | Escort Airdrop |

### Specialist Strike Package
No killstreak rewards at all — instead grants additional perks at 2/4/6
kills (up to 3 extra perk slots stacked onto the player's loadout).

### Universal (any package)
| Kills | Reward |
|---|---|
| 25 (not counting Strike Package kills) | MOAB (Mother of All Bombs) |

Sources: [The Complete Guide To MW3's Killstreak Rewards - Game Informer](https://gameinformer.com/b/features/archive/2011/11/05/the-complete-guide-to-modern-warfare-3-39-s-killstreaks.aspx), [Support Strike Package research via web search, multiple sources cross-checked (Habbox Forum archive, Altered Gamer, GameRant)]

## Open follow-up

- **Unverified reframing hypothesis (2026-07-23, user-stated, no source
  cited):** some killstreak/vehicle-control systems on this list may have
  been rebalanced or had their input mechanism reimplemented specifically
  for PC, rather than being a straight console port missing only a
  controller-input hook. If true, the systems most likely affected are the
  ones already flagged buggy above (Predator Missile guidance, Mortar fire,
  Mounted M2 turret feel, DPV aiming, ~~SMAW lock-on~~, AC-130 gun-type
  switching) — worth keeping in mind during future RE passes on any of
  them, since it would mean "find the missing native kbutton" may not be
  the right fix shape for every one of these. See `known_issues.md` issue
  #41 for full detail. Not confirmed for any specific item yet. **SMAW
  lock-on struck 2026-09-14** — resolved as a native weapon-data capability
  flag (`lockonSupported\0`), not an input-mechanism question of any kind;
  doesn't fall under this reframing hypothesis. See `known_issues.md`
  issue #27 Bug #8.

- Locate this install's own real killstreak-definition asset (very likely a
  CSV/GDT table similar to `sp/survival_armories.csv` already found for the
  buy-station system) to independently confirm exact kill thresholds and
  resolve the tier-9 Assault Package naming inconsistency noted above.
- ~~Cross-reference this list against whatever Survival mode's own
  buy-station killstreak set actually offers~~ **RESOLVED 2026-07-18** — see
  the new "Survival buy-station killstreak roster" section above. Survival's
  real roster is a 4-item subset (`remote_missile`, `precision_airstrike`,
  `friendly_support_delta`, `friendly_support_riotshield`), all sharing
  names with real MP killstreaks in the table below.
