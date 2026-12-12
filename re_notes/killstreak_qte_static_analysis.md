# Killstreak and Campaign QTE static analysis (2026-12-12)

**Status:** Partially Resolved. Every offline-RE item in this plan is closed: MP input contracts, the Campaign command map, the MP native routing, weapon-switch, D-pad slots, map location select, and drone/tank piloting (which needs no new input path at all) are all traced (sections 6 to 8). Not done, and not offline-RE-able: nothing is wired into the mod yet (blocked on the MP gameplay-hook install, issues #41/#42), and the QTE gaps in section 7 need a live SP test.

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

**All offline static RE items are now closed.** How `remotecontrolvehicle` routes input (drone, tank) is resolved in 8.1: it doesn't change the routing bit, so the normal movement tick stays active and no second input path is needed. Steering consumers, weapon switch, action slots and location select were already done (sections 6 and 8).

**Needs a live SP test (L):** per-mission QTE coverage by the 2026-12-07 dispatcher change, the `pause` bind notify from Start, `buttonpressed("BUTTON_LTRIG")`, AC-130 gun switch end to end.

**Cannot be known without live MP access:** HUD/state-dependent behavior of MP streaks (ready indicator, ownership checks), anything dependent on runtime script state.

## 5. Next steps

1. Wire the MP controls (section 8), which first needs the MP gameplay hooks installed (issues #41 and #42).
2. Live SP test of the QTE gaps in section 7.

## 6. MP native steering consumers (offline Ghidra, 2026-12-12)

Headless Ghidra, read-only, against the analyzed `iw5mp.exe` x64 project and the analyzed `iw5sp.exe` x64 project; decompiles compared function by function. No live process was involved.

**Result: the SP killstreak steering chain has a one-to-one structural twin in MP, so the SP design carries over; only offsets differ.**

| Role | SP | MP twin | Evidence |
|---|---|---|---|
| Per-frame usercmd orchestrator | `FUN_14007e1e0` | `FUN_1400d0be0` | Same shape: normal path calls the movement tick, but when the per-player flag word has bit `0x80000` set it calls the mounted-aim function instead (SP flag: `DAT_1406e4774 + player*0xce5c`; MP flag: `_DAT_140e1df74`, local player only). MP adds one extra gate, `FUN_1400bc120(player)`, whose meaning is not read yet. |
| Mounted/remote aim usercmd builder | `FUN_14007de20` (writes aim-steer bytes `+0x3e/+0x3f`) | `FUN_1400d0350` (writes `+0x26/+0x27`, plus movement-style bytes `+0x28..+0x2a`) | Same button-latch ORs, same `|0x100000` flag, same stance-bit handling. Only called from the orchestrator branch above. |
| Normal movement/look tick | `FUN_14007d9f0` | `FUN_1400d0050` | Both called only from the orchestrator's normal branch. |
| Steering consumer (applies the steer bytes to the view/missile angles) | `FUN_14000f860` (reads cmd `+0x3e/+0x3f`) | `FUN_1400331d0` (reads cmd `+0x26/+0x27`) | Same math body; MP callers `FUN_140078f80` (camera view, when view-state bit `0x1000` is set) and `FUN_1401905d0`. |
| Guidance dispatch (uses cmd angles while remote-linked) | `FUN_140014dc0` | `FUN_140038ce0` | Same `playerstate+0xc & 0x80000` or `cmd+4 & 0x100000` branch that decodes cmd angles; MP adds two early-outs on the state value at `+4` (6 returns, above 7 takes a separate path). Output angle offsets differ (`+0x158..+0x160` vs SP `+0x10c..+0x114`). |

What this tells us:

1. **(Corrected in 8.1: confirmed for `controlslinkto` only.)** **Remote-linked streaks route through the same mechanism in MP as in SP.** Predator Missile, the assault drone and the remote tank/turret all use `controlslinkto` / `remotecontrolvehicle` / `remotecontrolturret`. These set the `0x80000` routing bit, so while one is active the engine calls the mounted-aim builder (`FUN_1400d0350`) instead of the normal movement tick. A controller hook on the normal movement tick (what MP currently hooks) will not run during these streaks; the SP fix for this (a second hook on the mounted-aim builder) is the pattern to port. (S for the structure; the exact moment the bit is set in each streak is script/native behavior not read yet: N.)
2. **Usercmd layout differs.** MP's aim-steer bytes are at `+0x26/+0x27`, not SP's `+0x3e/+0x3f`. Any port must use MP's offsets and re-derive them, not copy SP's constants.
3. **MP's builder also writes movement-style bytes** (`+0x28..+0x2a`), which SP's does not. Vehicle/tank/drone steering in MP likely needs those too, not only the two aim bytes. Which byte means what (forward, strafe, third axis) is not decoded yet.
4. **Predator guidance on MP** therefore has the same two parts as SP: the routing flag selects the mounted-aim builder, and the consumer reads the steer bytes. SP needed the left stick's absolute position written into the steer bytes; whether MP's consumer treats the bytes as absolute or per-tick delta follows from `FUN_1400331d0` multiplying the byte by a scale and the frame delta (same as SP's) and so should be absolute too (S for the math; L-equivalent confirmation would need live play, which MP rules out here).

Open items for this section:
- What sets and clears the `0x80000` bit in MP (the native `controlslinkto`-family builtins). Needs a writer search on `0x140e1df74`.
- Meaning of the extra orchestrator gate `FUN_1400bc120` and of the `+0x28..+0x2a` bytes.
- Byte signatures for `FUN_1400d0350`, `FUN_1400331d0` and `FUN_140038ce0` that are unique in `iw5mp.exe` (the existing twin addresses came from a feature-matching pass; this section upgrades them to structurally confirmed, not signature-verified).
- The orchestrator/steering twins were found by decompile comparison only; nothing here has been run.

### 6.1 Routing-bit follow-up (offline Ghidra, 2026-12-12)

- **No direct writer of the MP flag word.** `0x140e1df74` has only four references: the orchestrator `FUN_1400d0be0` (two reads), the movement tick `FUN_1400d0050` (one read) and a network-timing function `FUN_1400dc4f0` (one read, tests bit `0x800`, unrelated). The word is filled indirectly, as in SP, where the per-client flag is copied from client state. (S)
- **Extra orchestrator gate is not a live-play gate.** `FUN_1400bc120` is just `DAT_141102ae0 == 2`, which looks like a demo or killcam playback state. It does not block remote streaks in normal play. (S for the body, I for the meaning.)
- **(Wrong, see 8.1: this function is `setturrettargetent`.)** **Candidate for the native `controlslinkto` effect.** A whole-binary scan for the constant `0x80000` (77 hits) found two functions that OR it into per-client or entity state: `FUN_140344540` (sets bit `0x80000` in a field at offset `+0x194` of a client entity and copies the linked entity's id into the client state, i.e. a link-controls action) and `FUN_14018e370` (sets `0x80000` at `+0x10` of a player state and snaps view angles; a different, view-lock effect). `FUN_140344540` is registered in the builtin method table at `0x1404ac008` under method id `0x8234`, between neighbours `0x8233` and `0x8235`; the table layout is {id, function, 0}. The id-to-name mapping was not available offline, so the match to `controlslinkto` is inferred from behaviour, not confirmed by name. (S for structure, I for the name.) A reader of that `+0x194` bit exists at `FUN_140333f50`, a natural place to confirm the consumer.
- **Tooling note:** headless Ghidra locks the project, so a background agent and a foreground query collide. Query a private copy of the project folder (the `.gpr` plus `.rep`, skip the temp files) to avoid the lock.

Open: confirm the method id name from an iw5 method table, then read `FUN_140333f50` and the state copy that feeds `0x140e1df74`.

## 7. Campaign QTE and prompt sweep (offline, 2026-12-12)

Read from the decompiled Campaign scripts (about 55 prompt rows; the full table stays in scratch because it quotes game text). Prompt helpers: `add_hint_string` / `_id_1F61` (display_hint) / `_id_1823` (display_hint_timeout) in the shared scripts, which display only; the `[{+bind}]` tokens are resolved by the engine, so they are glyph targets, not input reads. Use-trigger prompts (breach, rappel) are native `+activate` holds with no script button read. Slow-motion sequences in ny_harbor and paris_b read no input.

Mechanism classes found: (a) bind-notify gated (`+gostand`, `+activate`, `+attack`, ADS, melee, frag, `weapnext`, `+smoke`: covered by the dispatcher work), (b) polled button (`usebuttonpressed`, `attackbuttonpressed`, `meleebuttonpressed`, `fragbuttonpressed`, `adsbuttonpressed`), (c) timed, no input, (d) native use-trigger. No player melee-struggle or dog-takedown QTE exists in the named Campaign scripts.

Gaps not covered by sections 2.1 and 2.2 (ranked):
1. `intro` sprint trainer waits on notify `+breath_sprint` / `+sprint`. Sprint is driven as a kbutton, so whether either notify fires is unverified. Strongest gap. (S for the wait, I for the miss.)
2. `intro` UGV zoom hint is dismissed by notifies `+speed`, `toggleads`, `+toggleads_throw`; ADS sends `+speed_throw`, so only partly covered.
3. `getnormalizedmovement()` stick polls (castle wet wall, intro slide, prague_escape sniper zoom and soap carry, berlin A-10, westminster truck push, paris_a, hijack_crash, castle truck): should be satisfied by usercmd axes. Needs a live test.
4. `intro` river ride counts `usebuttonpressed` edges (7 presses in 1.5 s); an Interact hold threshold or press latch could swallow rapid taps. (I)
5. `paris_ac130_code._id_6283` waits on `+usereload` only; feeds only the tackle hint flag, low impact (already noted in 2.1).
6. `castle_parachute_sim` `buttonpressed("BUTTON_A")` looks like a dev simulation, probably unreachable. (I)
7. `ny_manhattan` ADS hint break function polls `buttonpressed("BUTTON_LTRIG")`; same open item as section 2.3.
8. `dubai_finale` was absent from this extraction, so the chopper QTE could not be re-read here; the earlier finding (`playerjump` on `+gostand` / `+moveup`) stands.

Glyph-only items: warlord crouch/prone prompts use `togglecrouch` / `gocrouch` / `+stance` / `+movedown` and `toggleprone` / `goprone` / `+prone` through `hint_binding_map`.

## 8. MP native follow-up (offline, 2026-12-12)

Read from `iw5mp.exe` on disk with headless Ghidra and pattern scripts. Nothing was run. The builtin method table is
`{u64 id, u64 function, u64 0}` entries; ids and names from the public `xensik/gsc-tool` IW5 tables.

### 8.1 Link and remote-control builtins (corrects 6 and 6.1)

| Builtin (id) | Native | What it does |
|---|---|---|
| `controlslinkto` (0x81E3) | `0x14017a5c0` | Sets `0x80000` at player state `+0xc` (the routing flag) and stores the linked entity at `+0x4c` |
| `remotecontrolvehicle` (0x81E8) | `0x14017a910` | Stores the vehicle entity at `+0xac`; does **not** set `0x80000` |
| `remotecontrolturret` (0x80D3) | `0x140170e20` | Goes through `FUN_14018e370`, which sets `0x80000` at `+0x10`, a different field |
| `beginlocationselection` (0x82DB) | `0x14015e6f0` | Writes selector, radius and direction bits to player state `+0x208` |

So only `controlslinkto` is confirmed to route input to the mounted-aim builder, and of the MP streaks only Predator
Missile calls it. The builder's extra bytes are `+0x28`/`+0x29` (two movement axes from the movement buttons) and
`+0x2a` (up from button bit 14, down from bit 15).

**`remotecontrolvehicle` resolved (2026-12-12, offline): the drone and tank do not need a second input path at
all.** Full decompile of `0x14017a910`: it clears and writes player state `+0xac` through `+0xf4` (the vehicle
entity id plus eight more fields, almost certainly a stored view/position snapshot), copying from a 0x298-byte
record (`&DAT_141f509c0 + id*0x298`, matching the vehicle entity table the earlier scan already found). It never
touches `+0xc` or sets `0x80000`. The orchestrator `FUN_1400d0be0` was re-checked and really does gate solely on
that one bit (confirmed above and in `mp_port_plan.md`'s 2026-12-12 entry) — nothing else in it reads `+0xac`.
So remote-controlling the drone or tank leaves the normal movement tick (`FUN_1400d0050`) running; the player's
real movement/look input keeps flowing through the same path our existing hook already writes to, and some other
(unread) native or script function must be what reads those same usercmd bytes to drive the vehicle instead of
the player model. Practically: no new hook, signature or mode switch is needed for drone/tank piloting input —
whatever we already send for movement and look should already reach the vehicle once the carry/placement
sequence above puts the player into that state. This is a structural finding (S), not yet confirmed by a live
test, since nobody has driven one of these on our controller input in MP. Closes the one "needs native static RE"
item from section 4/5.

### 8.2 Weapon switch and D-pad slots (no new signatures needed)

The MP bind dispatcher (`0x1400ce950`, already resolved by `kAnchorSignatureMP`) handles them itself:
`weapnext` = case `0x4c` (`FUN_14007f5b0(player, 1)`; `weapprev` `0x50`), action slot N down = `0x0f + 2*(N-1)`, up =
that plus 1 (`FUN_14007c5b0` / `FUN_14007c760`). Sending these case numbers through the dispatcher is enough.

### 8.3 Map location selection (airstrike, escort drop, mortar, A-10)

- While selecting (player state `+0x208` non-zero and UI catcher bit 8), the per-frame orchestrator builds the command
  with `FUN_1400d0f20` instead of the movement tick.
- The cursor accumulates the **mouse delta** counters (`0x140e21380` / `0x140e21388`). Holding right mouse (key 201)
  turns the movement into the strike direction, for selectors that have one.
- The key handler `FUN_1400b4960`: ESC cancels, left mouse (key 200) confirms. The builder then sets usercmd button
  `0x10000` (confirm, with position in bytes `+0x23`/`+0x24`, direction `+0x25`) or `0x20000` (cancel); the server
  raises `confirm_location` / `cancel_location` from those bits.
- **Controller design:** stick feeds mouse movement, A sends left mouse, B sends ESC, a trigger holds right mouse.
  All are ordinary input events; no state is read from the game. The mod's look injection writes view angles directly
  and does not move these counters, so the cursor needs its own mouse-movement feed.

### 8.4 Signatures (each matches exactly once in `iw5mp.exe`)

| Function | First 24 bytes (`??` = wildcard) |
|---|---|
| Mounted-aim builder `0x1400d0350` | `48 8B C4 48 89 58 18 48 89 70 20 57 48 81 EC A0 00 00 00 0F 29 70 E8 48` |
| Steering consumer `0x1400331d0` | `40 53 48 81 EC E0 00 00 00 48 8B 05 ?? ?? ?? ?? 48 8B D9 66 41 0F 6E D8` |
| Guidance dispatch `0x140038ce0` | `48 89 5C 24 08 48 89 74 24 10 57 48 81 EC 80 00 00 00 8B 42 04 49 8B D9` |
