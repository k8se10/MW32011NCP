# Killstreak and Campaign QTE static analysis (2026-12-12)

**Status:** Investigating. First pass done: MP killstreak input contracts and the Campaign command/poll map are written down below. Not done yet: MP native-side RE (step 4 of the plan), the QTE prompt-string table, per-streak confirmation of the SP items marked "needs live test".

## Method and rules

- **Offline only.** Scripts come from the retail zone files on disk: `Unlinker.exe` (the rebased OpenAssetTools build in `tools/iw5oat`) with `gsc-tool.exe` beside it, `--include-assets scriptfile,localize,stringtable`, output to a scratch folder outside the repo. Nothing here attaches to, reads, or dumps a running game process.
- **MP rule (user, 2026-12-12):** no live GSC-VM reads, no process memory dumps and no debugger attach against `iw5mp.exe` (VAC-secured). A web check found no source that documents VAC flagging dump APIs, and none that clears it either, so this stays a policy choice, not a confirmed ban mechanism. Reading `.ff` files from disk does not touch the process.
- Script names in the extracted trees are mostly numeric/hashed; cite by zone and file number. Decompiled script text is game content and stays out of git; this note carries identifiers and short command strings only.
- Evidence tags: **S** = read in decompiled script, **N** = needs native confirmation, **L** = needs a live SP test.

## 1. Multiplayer killstreaks (zone `common_mp`)

### 1.1 Equip and call-in (file 401, `streaknotifytracker`)

| Item | Finding |
|---|---|
| PC branch (`level.console` false) | `streakUsed1..4` on `+actionslot 4/5/6/7` (S) |
| Console branch | `toggled_up`/`toggled_down` on `+actionslot 1/2`, one shared `streakUsed` on 4-7 (S) |
| Consequence | On MP the controller D-pad must reach `+actionslot 4..7` for the four streak slots. SP's D-pad sends `+actionslot 1..4` (dispatcher case base 0xf + 2*(N-1)). The MP mapping (which physical input maps to slots 4-7) is an open design choice. The MP action-slot native function is still unresolved (`x64_migration/mp_port_plan.md`). |

All placed/carried streaks cancel on the same `+actionslot 4..7` binds, so the dispatcher must send both edges for those cases.

### 1.2 Per-streak in-use contract

| Streak (registered name, file) | Equip/use | In-use input the script waits for | Native-steered? |
|---|---|---|---|
| Predator Missile `predator_missile` (948) | Slot bind; missile is fired automatically by script (`magicbullet`), no fire press | None. `cameralinkto` + `controlslinkto` the missile; `thermalvisionon`. Steering is entirely native, same mechanism as SP guidance. | **Yes (N)** |
| AC-130 `ac130` (947) | Slot bind | `switch thermal` on `+usereload`/`+activate`; weapon cycle uses weapnext (shared with SP script 23806); fire is the normal weapon fire | Camera/aim native |
| Osprey gunner `osprey_gunner` (898), helicopter family (889) | Slot bind | `turret_fire` event drives `fireweapon`; `switch thermal` on `+usereload`/`+activate` | Aim native |
| Assault drone `remote_uav` (891) | Slot bind; carry and place: `+attack` to place, slot bind to cancel | `+attack` = tag (`remoteUAV_tag`); hold use (`usebuttonpressed`) over 0.75 s to leave | `remotecontrolvehicle`, native |
| Remote tank `remote_tank` (985) | Carry and place: `+attack` place, slot cancel | Frag button fires missiles (`fragbuttonpressed`); hold use to exit | `remotecontrolvehicle` + turret, native |
| Remote MG turret `remote_mg_turret` (984) | Carry and place: `+attack` place, slot cancel | Use to enter/exit; frag/secondary-offhand polled (exit blockers) | `remotecontrolturret`, native |
| Remote mortar / Reaper `remote_mortar` (981) | Slot bind | `attackbuttonpressed` fires (3 s gap); ADS zoom via `adsbuttonpressed` or toggle on `+toggleads_throw`/`+ads_akimbo_accessible` | Aim native |
| Sentry (900), IMS (983) | Carry and place: `+attack` place, slot cancel | Use hold to pick up (polled) | n/a |
| SAM turret (900) | As sentry | as sentry | n/a |
| Airstrikes (944), UAV family (946), EMP (945), Nuke (980), Little Bird support/flock (979, 949), vest (982), airdrops (901) | Slot bind | Location select (airstrike) uses fire; the others are instant | Mostly none |
| Escort airdrop (898), mobile mortar (1223), A-10 (1224) | Slot bind | Map-cursor location select, see 1.4 | Menu cursor |
| Juggernaut, AA strike, others (901, 1230-1231) | Slot bind | No button reads found in the script | none seen |

Predator Missile detail: `tryusepredatormissile` -> `_fire` -> `missileEyes` shows MP has no script-side fire press (unlike Survival's `launch_remote_missile`/`+attack`). So MP Predator needs only the slot bind plus the native `controlslinkto` steering path. In SP that path took the left stick as an absolute value (x64 round, 2026-09-22); the MP consumer has to be found statically in `iw5mp.exe` before assuming it behaves the same (N).

### 1.3 What this means for the input-only plan

- Every MP streak above is reachable with the bind dispatcher plus raw usercmd bits. None needs a script-state read: call-in is a slot bind, placement is `+attack`, cancel is the slot bind, in-use actions are polled buttons or `+attack`/`+usereload`/`+activate`/weapnext.
- The one real unknown is native: the steering consumer for `controlslinkto`/`remotecontrolvehicle`/`remotecontrolturret` in `iw5mp.exe` (static RE, plan step 4).
- Not decided from script alone: what the HUD shows for remote streaks, and anything keyed off GSC state (killstreak-ready indicator). Both would need live reads, which MP rules out.

### 1.4 Location-select streaks (read 2026-12-12)

Airstrikes (944), the Osprey escort airdrop (898), the mobile mortar (1223) and the A-10 (1224) all call `_beginlocationselection(..., "map_artillery_selector", ...)` and then wait on the script events `confirm_location` / `cancel_location`. That is a map-cursor UI, not a world aim: the player moves a cursor on the map and confirms. For a controller this is a menu-navigation problem (stick moves the cursor, a button confirms, B or the slot bind cancels), so it depends on the native menu path, not on a gameplay bind. How the engine turns a click into `confirm_location` is not read yet (N: static RE of the location-selection menu handler in `iw5mp.exe`). Survival's thrown-marker airstrike is a different, already-working mechanism.

## 2. Campaign command and polled-button map

### 2.1 Bind-notify gated (needs the dispatcher to send the bind)

Since 2026-12-07 (issue #22) the x64 controller layer sends real binds through the native dispatcher for Fire, ADS, Jump, Interact, Melee, Lethal, Tactical, weapnext, skip and the four action slots, so most rows below should already be satisfied (S for the script side; coverage is from the code comments, not tested per mission: L).

| Script | Command strings waited on | Covered by |
|---|---|---|
| `dubai_utils` / `hijack_tarmac` (chopper/elevator jump) | `+gostand`, `+moveup` | Jump `+gostand` (0x19) |
| `westminster_tunnels`, `ny_manhattan_code_downtown` | `+gostand` (jump) | Jump |
| `hamburg_a_to_b` | `+activate`, `+usereload` | Interact `+activate` (0x33) |
| `paris_ac130_code` | `+usereload` only (`LISTEN_interact_button_pressed`) | **Not covered:** Interact sends `+activate`; Reload now sends `+reload`. Low impact (flag only), needs a check of what reads `FLAG_interact_button_pressed`. |
| `paris_ac130_slamzoom` | `+usereload` (`stop_demo`, E3 demo branch only) | Not covered; demo-only, ignore |
| `berlin_a10` | `+actionslot 4` (toggle airstrike), `+attack` (trigger), weapnext | D-pad Left (slot 4), Fire, Y |
| `castle_parachute` | `+actionslot 1` (fake NVG) | D-pad Up |
| `paris_ac130` (script 23806) | weapnext (weapon switch), `+attack`, `+activate`/`+usereload` (vision) | Y, Fire, Interact |
| `prague_code`, `london_west_code` | `-smoke`/`+smoke` (flashbang out) | Tactical `+smoke` (0x7/0x8) |
| `prague_escape_flashback_airport_code` | `+attack`, `+toggleads_throw`/`+speed_throw`/`+speed`/`+ads_akimbo_accessible` | Fire, ADS (`+speed_throw`) |
| `berlin_util`, `prague_escape_sniper` | `+attack` (player fired) | Fire |
| `dubai_code` | `pause` and `+gostand` (`tospecops`) | `+gostand` yes; whether Start fires the `pause` bind notify is unverified (L) |
| `_cheat` slowmo (shared) | `+melee`, `+melee_breath`, `+melee_zoom` | Debug only |

### 2.2 Polled button reads (satisfied by usercmd bits/kbuttons)

`adsbuttonpressed` (berlin_a10, innocent, prague, ny_manhattan intro), `attackbuttonpressed` (rescue_2 elevators, prague_escape sniper, warlord, castle parachute sim, ny_blackhawk), `usebuttonpressed` (warlord, soap carry, intro, dubai_code, castle), `meleebuttonpressed` (warlord, castle courtyard stealth), `secondaryoffhandbuttonpressed` (castle wet wall), `fragbuttonpressed` (intro maars), and `buttonpressed("BUTTON_LTRIG")` / `buttonpressed("=")` (ny_manhattan, innocent).

- These read live button state, so the dispatcher-pressed kbuttons satisfy them (the native summer builds the same bits). L.
- **Watch item:** `buttonpressed("BUTTON_LTRIG")` in `ny_manhattan` reads the console-style trigger button name. On PC with a mod-injected controller it may or may not map; L, and a candidate native RE target (what `buttonpressed` reads).
- Scripts that call `usebuttonpressed()` in a polled loop need Interact held through the native `+activate` kbutton, which the dispatcher now sets.

### 2.3 Still unmapped

- The QTE prompt text (`fonts/objectiveFont` strings) per mission: table not built yet. Needs the `localize` dump from the same zones (already extracted to scratch) cross-referenced to the prompt-display helpers in the shared scripts.
- Which named-script QTEs use a prompt-then-poll helper (hint loops) rather than the direct calls above. The helper functions are in numeric shared scripts.

## 3. SP killstreak-type systems (script side)

- **AC-130 gun switch:** script 23806 waits on `weapnext` (`LISTEN_switch_weapons`, `LISTEN_ac130_change_weapons`). Y sends weapnext (0x42) through the dispatcher, so this is script-consistent (S); stays L until played.
- **Berlin A-10 (`berlin_a10`):** toggle on `+actionslot 4`, fire on `+attack`, ADS polled, weapnext switch. Consistent with current controls (L).
- Predator guidance, DPV, mortar, M2, UGV, SMAW: no new script evidence this pass beyond what `killstreak_reference.md` already records.

## 4. Ranked: what is determined vs what still needs a test

**Determined from script (S):** the MP slot binds, placement/cancel contract, per-streak in-use buttons (table 1.2), the MP Predator having no script fire press, and the Campaign bind/poll map (section 2).

**Needs native static RE (N, offline):** MP steering consumers for `controlslinkto`/`remotecontrolvehicle`/`remotecontrolturret`; MP weapnext (case 0x4c) and action-slot native functions.

**Needs a live SP test (L):** per-mission QTE coverage by the 2026-12-07 dispatcher change, the `pause` bind notify from Start, `buttonpressed("BUTTON_LTRIG")`, AC-130 gun switch end to end.

**Cannot be known without live MP access:** HUD/state-dependent behavior of MP streaks (ready indicator, ownership checks), anything dependent on runtime script state.

## 5. Next steps

1. Static RE in `iw5mp.exe` for the steering consumers and the two open native functions (offline Ghidra only).
2. Build the QTE prompt table from the extracted `localize` assets and the shared hint helpers.
3. Static RE of the `map_artillery_selector` menu handler (how a cursor click becomes `confirm_location`).
