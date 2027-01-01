# Campaign on a controller: what works, what doesn't, what to change

**Status:** Research, 2026-12-30. Static only: the game was not started, nothing was changed. This is the working list for the `v0.0.10-x64` goal, the whole Campaign on a controller.

How to read the claims:

- **(script)** read in the mission's own script, taken from the retail zone files.
- **(ours)** read in our code, `proxy_d3d9/src/` at `64f1d68b1`.
- **(engine)** read in a decompile of `iw5sp.exe`.
- **(played)** the user has seen it work, with where that is written down.
- **(assumed)** a conclusion nobody has read or seen directly.

"Works by code" means that the script waits for something we do send. It does not mean that anybody has played it.

## Summary

- **Two missions can't be finished on a controller, as far as the code says.** Hunter Killer: the underwater vehicle can't be steered. Blood Brothers: carrying Soap, you can walk but not turn. **It is one cause:** both read a "camera stick" that only the mouse fills.
- **Two missions have button sequences that are broken or very hard:** the river in Persona Non Grata and the last fight in Dust to Dust. One cause: X reaches the game as "use" only after it has been held for 300 ms, so quick presses never arrive and timed ones come late.
- **The Predator drone** (Black Tuesday, Down the Rabbit Hole) steers, but no button reaches the game while the missile flies.
- Everything else a script waits for is sent today. The mortar, the turrets and the breaches are confirmed in game (issue #11).
- **Button icons are mostly done.** Since `v0.0.7-x64` the engine writes the icon itself wherever a text names a command. What is left is one prompt with a command nobody can bind, and seven texts that talk about the mouse.
- Three small changes in one function (fixes 1 to 3 below) cover both blockers and both broken sequences.

## Missions

| # | Mission | Zone | Special controls | State |
|---|---|---|---|---|
| 1 | Black Tuesday | `sp_ny_manhattan` | XM25, Predator drone, helicopter minigun, jump to the helicopter | Works by code; no buttons while the missile flies |
| 2 | Hunter Killer | `sp_ny_harbor` | Underwater vehicle, mine, boat | **Blocked: the vehicle can't be steered** |
| 3 | Persona Non Grata | `sp_intro` | UGV, river, slide | **River: quick presses are lost** |
| 4 | Turbulence | `hijack` | Zero gravity, jumps | Works by code |
| 5 | Back on the Grid | `sp_warlord` | Mortar, mounted gun, dogs, melee kills | Works; mortar and turret (played) |
| 6 | Mind the Gap | `london`, `innocent` | Truck, camcorder, skip question | Works by code |
| 7 | Goalpost | `hamburg` | Tank exit, breach, minigun | Works by code; turret (played) |
| 8 | Return to Sender | `sp_payback` | Remote helicopter gun | Works by code; its thermal view can't be switched |
| 9 | Bag and Drag | `sp_paris_a`, `sp_paris_b` | Air support marker, ledge, car chase | Works by code |
| 10 | Iron Lady | `paris_ac130` | AC-130, marker | Works by code; flying and firing (played), changing guns not |
| 11 | Eye of the Storm | `sp_prague` | Swimming, stealth, scope | Works by code |
| 12 | Blood Brothers | `prague_escape` | Carrying Soap, sniper, crawl | **Blocked: no turning while carrying** |
| 13 | Stronghold | `castle` | Parachute, wall climb, night vision | Works by code; two prompts need a look |
| 14 | Scorched Earth | `sp_berlin` | A-10, sniper, rope | Works by code |
| 15 | Down the Rabbit Hole | `rescue_2` | Predator drone, mounted gun, rope | Works by code; as mission 1 for the missile |
| 16 | Dust to Dust | `sp_dubai` | Juggernaut, helicopter jump, last fight | **Last fight: timed presses come 0.3 s late** |

The order is the one in the game's own level list (script 181 of `common`).

## What a controller sends today (ours)

All of it from `Hook_MovementTick` and `Hook_SprintTick` in `analog_input_hooks_x64.cpp`, as real binds through the game's own dispatcher unless noted.

| Control | Sent |
|---|---|
| RT, LT | `+attack`, `+speed_throw` |
| X | `+reload` at once, and `+activate` once held for `[Interact] HoldThresholdMs` (300 ms) |
| Y | `weapnext` on release; held longer than 740 ms: nothing outside Survival |
| A, B | `+gostand`, `+stance` |
| RB, LB, R3 | `+frag` / `+smoke` as laid out, `+melee_zoom` |
| L3 | `+sprint`; while aiming `+holdbreath` |
| D-pad up, right, down | `+actionslot 1` to `3` |
| D-pad left | A simulated press of the **4** key, so it only works while 4 is bound to `+actionslot 4` |
| Left stick | The forward and right bytes of the command, never `+forward` and the like |
| Right stick | View angles only |
| Start, Back | Simulated Esc, simulated Tab |

Three engine facts explain most of what follows (engine):

- `usebuttonpressed()` is true for `+activate` and `+usereload`, not for `+reload`. A tap of X is therefore invisible to scripts.
- `getnormalizedcameramovement()` reads two bytes of the command, `+0x20` (down is positive) and `+0x21` (right is positive). The game fills them from mouse movement, and only in a "submarine" vehicle or after `enablemousesteer(1)`. **Nothing in our code writes them.**
- While a player is linked with `controlslinkto`, the command is built by another function (`FUN_14007de20`). Only the Predator missile script does that. The comments at `Hook_MountedAimTick` that name the underwater vehicle, the mortar and the turret are wrong: those use the normal path.

## Mission by mission

### 1. Black Tuesday

- Aim lesson, thermite, helicopter minigun, and the jump to the helicopter wait for `+attack`, aiming, `+actionslot` and `+gostand`: sent. `ny_manhattan_code_intro`, `ny_blackhawk`, `1597` (script, ours)
- XM25: `1645:_id_44E6` waits for `+breath`, `+breath_sprint` or `+melee_breath`. We send `+holdbreath`. The measured distance isn't refreshed that way. Not needed to finish. (script, ours)
- Predator drone, `1555`: slot 4 or 2, launch with RT, steering with the left stick (played, in Survival). During the flight our button code doesn't run, so a trigger that was held at launch stays "held" for the game, and boost and abort can't be pressed. (script, engine, ours)

### 2. Hunter Killer

- **Steering the underwater vehicle:** a submarine-type vehicle takes its speed from the forward byte and its direction from bytes `+0x20`/`+0x21` (engine, `FUN_1402e62e0`). Speed works, direction doesn't. The mission can't be followed without it. (assumed: that there is no way past it by driving straight)
- `ny_harbor_code_sdv:_id_6AAB` waits for `+forward` forever, but nothing calls it. It is dead code and not a blocker.
- Boat: stick and fire work. On the carrier `ny_harbor_code_zodiac` waits for `+forward` for one second at most and then goes on. (script)
- Planting the mine: hold X. Works by code.

### 3. Persona Non Grata

- **River:** `intro_code:_id_712E` counts every new press of use and moves you on by them. Each press must be held for 300 ms to count, so mashing X does nothing. (script, ours)
- `_id_713B` waits for one press: works, 0.3 s late.
- UGV: driving, gun, `+frag`, `weapnext` for the thermal view and zoom are sent. `intro_maars`
- Sprint hint: goes away with `+sprint`, which we send.

### 4. Turbulence

- Jumps (`hijack_tarmac`, `hijack_crash`) and movement: sent.
- The script lowers the aiming speed in zero gravity (`enableslowaim`). The engine applies that to the mouse only, so the stick stays fast. Shell shock is the same. (engine, ours)

### 5. Back on the Grid

- Mortar (`28027`), mounted gun, dogs, melee kills: sent. Mortar and turret (played, issue #11).
- Entering and leaving is a use press: hold X.
- Crouch and prone hints pick their text by which key is bound; the icon is B in all cases. Prone needs B to be held, and the text says "press".

### 6. Mind the Gap

- Truck: `+gostand` to jump, stick to move, `+activate` to get in (`westminster_tunnels`): sent.
- Camcorder zoom in `innocent`: aiming. Sent.
- The question whether to skip the scene is an ordinary menu (`offensive_skip`). Menu navigation covers it by code; not seen.

### 7. Goalpost

- Leaving the tank waits for `+activate` or `+usereload` (`hamburg_a_to_b`): hold X.
- Breach, minigun and rockets: sent. The SMAW of this mission has no lock-on on any platform (see `killstreak_reference.md`).

### 8. Return to Sender

- Remote gun (`payback_1_script_d`): slot 4, stick zoom, fire, `+stance` to leave: sent.
- Its thermal view waits for `+usereload` only. We never send it. The game's default keyboard doesn't bind it either, so this isn't a controller fault, but fix 4 repairs it.
- The aiming frame follows the camera bytes, so it stays still. Cosmetic.

### 9. Bag and Drag

- Air support marker (slot 4, then fire), ledge, manhole, car chase: sent.

### 10. Iron Lady

- AC-130 (`23806`): guns with `weapnext` (Y), view with `+activate` (hold X), zoom with the left stick, fire. All sent. x64 issue #40 is right that gun changing should work since Y became a real bind; nobody has confirmed it.
- One helper (`paris_ac130_code:_id_6283`) waits for `+usereload`. It only hides the tackle hint, so that hint may stay up.

### 11. Eye of the Storm

- Movement, stance, `+smoke` and scope (slot 3): sent.

### 12. Blood Brothers

- **Carrying Soap** (`prague_escape_soap_carry:_id_7B05`): walking uses the left stick and works. Turning uses `getnormalizedcameramovement` after `enablemousesteer(1)`, which stays zero. You can only walk straight on. (script, engine, ours)
- Bell tower sniper and the airport crawl (LT and RT in turn): sent.

### 13. Stronghold

- Wall climb (stick, LT, RT), parachute (stick; LT and RT to fall faster), night vision (slot 1), silent kills: sent.
- The parachute hint tells you to move the mouse.

### 14. Scorched Earth

- A-10 (`berlin_a10`): slot 4, two points with RT, Y to leave: sent. One hint tells you to move the mouse.
- Rifle with two zoom levels (`1442`): switches with `+melee_zoom`, which R3 sends. The hint names `+changezoom`, which single player doesn't have, so it shows no key at all, on a keyboard either.

### 15. Down the Rabbit Hole

- Predator drone as in mission 1. Mounted gun: hold X to use and to leave. Rope and breach: hold X.

### 16. Dust to Dust

- Jump to the helicopter: `+gostand`, sent. This was issues #75 and #108; both are fixed by code, and the README lists the jump as confirmed.
- Pilots: melee, sent. Helicopter struggle: stick, sent.
- Hanging on in the restaurant (`dubai_code:_id_7607`): use within 2 s. Works if you hold X, and 0.3 s of the time is lost.
- **Last fight** (`dubai_finale`): `_id_7510` wants 2 or 3 separate presses of use, `_id_751C` wants them at marked moments of the animation, with tenths of a second of room. With the 300 ms delay each one comes late. Choking (LT and RT in turn) and the crawl to the gun (fire counts too) are fine.
- After the credits `+gostand` leads on: sent.

## Prompts and icons

The four hooks in `engine_glyphs_x64.cpp` replace the key name in **every** text that contains `[{command}]` or gets the key put in, and in the D-pad corner of the screen, which used to show keyboard letters. `native_bind_hint_strings.md` still describes the older overlay and says that Campaign prompts aren't covered; that is out of date.

The Campaign zones hold 254 texts that name a command (16 of those are clocks in the mission titles). Compared with the list in `TryGetGlyphAssetNameForCommandX64`:

| Text | Problem |
|---|---|
| `VARIABLE_SCOPE_SNIPER_ZOOM` (Scorched Earth, Back on the Grid) | `+changezoom` has no icon and no key. Should be the melee icon |
| `WARLORD_HINT_CROUCH`, `WARLORD_HINT_PRONE` | `gocrouch` and `goprone` have no icon. Only shown if somebody has bound them |
| `INTRO_HINT_UGV_ZOOM_TOGGLE` | `toggleads` has no icon. Only shown if bound |
| `CASTLE_HINT_PARACHUTE_STEER`, `BERLIN_DIRECT_A10_POINTS`, `NY_HARBOR_PLATFORM_HINT_DRIVE_SDV_3`, `SCRIPT_PLATFORM_STEER_DRONE` | Say "mouse" |
| `PLATFORM_CHANGE_ZOOM`, `WEAPON_AIRBURST_HINT`, `SCRIPT_FIRE_TO_SKIP` | Say "click" |
| Everything with "Press [X]" that is a use action | True only if X is held |

## Fixes, by what they unblock

| # | Change | Missions | Where | Risk |
|---|---|---|---|---|
| 1 | Write the right stick into the camera bytes (`+0x21` right, `+0x20` down) while the game would take them from the mouse: player-state flags `+0x10` bit `0x10000` (submarine) or `0x40000` (mouse steering) | 2, 12 (both blockers) | `Hook_MovementTick`, after the native call | Low. Only active in those two states. Direction has to be checked in game |
| 2 | Send `+activate` at once when nothing can be picked up, and keep the 300 ms only when a weapon is in reach | 3, 16, and every use prompt | The X block of `Hook_MovementTick`. The cursor hint is player state `+0x1b4`, 0 when there is nothing usable (engine) | Medium: it is what stopped accidental weapon swaps (issue #21). Needs the reading in game |
| 3 | Run the button block during missile flight too | 1, 15 | `Hook_MountedAimTick` | Low. The engine reads the same binds there |
| 4 | Send the notify for `+usereload` (dispatcher cases `0xb`/`0xc`) with X, without pressing the bind itself | 8, 10 | `g_notifyBindDispatch` | Low: a message to scripts, no action. Pressing the real bind would bring back issue #21 |
| 5 | D-pad left through dispatcher case `0x15` instead of the 4 key | 1, 8, 9, 10, 14 for anybody who has moved that key | `SendSyntheticActionSlot4KeyX64` | Medium: x86 needed the key for the Survival squad (issue #14). Test that first |
| 6 | Stop clearing the "controls frozen" flag (`0x800`) every tick | All scenes that freeze the player | `Hook_MovementTick`, `g_inputGateFlag` | Medium. It is the game's own freeze, so today the stick can move the view while the game thinks it is frozen; the view may jump afterwards (assumed) |
| 7 | Scale the stick by the game's own slow-aim and shell-shock factor | 4, and every explosion | Look part of `Hook_MovementTick` | Low, a matter of taste |
| 8 | Notify `+breath_sprint` (case `9`) with hold breath | 1 (XM25) | `Hook_SprintTick` | Low |
| 9 | Icon for `+changezoom`, and the seven mouse texts | 2, 13, 14 and others | `TryGetGlyphAssetNameForCommandX64`, `Hook_Localize` | Low |

None of these needs a fixed address: everything named is already resolved by signature, except the cursor hint and the two flag words. They sit at fixed distances from the player state we already resolve; that the client keeps the cursor hint at the same distance is assumed.

## What only playing can tell

- [ ] 1: does boost work if RT is pressed again during the flight? Does the XM25 show a new distance?
- [ ] 2: after fix 1, is up up? Can the vehicle follow Sandman at full stick?
- [ ] 3: after fix 2, does mashing X get you down the river?
- [ ] 4: is aiming in zero gravity too fast?
- [ ] 5: do the dogs' prompts show R3, and in time?
- [ ] 6: can the skip question be answered with the controller? With the controls not frozen, does the view jump after the first scene?
- [ ] 7: does the tank exit prompt go away?
- [ ] 8: does B leave the remote gun, and does it crouch you as well?
- [ ] 10: does Y change the gun? Does the tackle hint stay up?
- [ ] 12: after fix 1, is turning too fast at full stick (the script starts at 20%)?
- [ ] 13: does the climb hint show LT and RT?
- [ ] 16: can the last fight be won at all today, by pressing 0.3 s early? Does Start skip films with their sound (issue #98; it now sends a real Esc, the same as a keyboard)?
- [ ] All: Start, checkpoints, and going on after dying, once per mission.

## What the trackers say and what the code says

| Entry | Finding |
|---|---|
| #30 (third aiming channel) | The missile part is right and works. The part about the underwater vehicle, mortar and turret is wrong: they don't use that channel. The vehicle uses the camera bytes (fix 1) |
| #40 (AC-130 guns) | Agreed: should work, not confirmed |
| #75, #108 (Dust to Dust jump, presses) | Fixed by code for `+gostand`, `+attack` and melee. **Not** for use presses (fix 2) |
| #98 (skipping films) | Start sends a real Esc now. Same behaviour as a keyboard; the sound afterwards isn't confirmed |
| x64 #43 item 1 | Sprint trainer: fine. River: confirmed as a real fault. UGV zoom hint: fine |
| `killstreak_qte_static_analysis.md`, "all stick reads are fed" | True for movement, wrong for the camera bytes |

## Coverage

- **45 zones**, every Campaign zone of the English install with its patch zones, plus `common`, `patch`, `ui` and the two `code_*_gfx`. About 1,890 scripts.
- **Read how:** every call that reads input (command notifies, button polls, stick reads, links, freezes) was listed over all scripts, and each function that contains one was read. The rest of the scripts was searched, not read line by line.
- **Failures:**
  - `hamburg_intro` can't be decompiled (unknown opcode). An older extraction, 12 bytes shorter, was read instead.
  - Script `24478` (Iron Lady, Blood Brothers) can't be decompiled. Its content is unknown.
  - One default asset of `code_post_gfx` is damaged in the zone. Not a mission script.
  - Vehicle definitions aren't written out by the tool. What the vehicles read comes from the engine.
- Special Ops and Survival are not part of this list.
