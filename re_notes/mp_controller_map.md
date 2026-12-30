# Multiplayer on a controller: what works, what doesn't, what to change

**Status:** Research, 2026-12-30. Static only: the game was not started, nothing was changed. Scope as decided on 2026-12-27: `iw5mp.exe` gets full controller play in matches and Vulkan, nothing beyond that.

How to read the claims:

- **(script)** read in the game's own Multiplayer scripts, taken from the retail zone files.
- **(ours)** read in our code, `proxy_d3d9/src/` at `64f1d68b1`.
- **(engine)** read in a decompile of `iw5mp.exe`. Addresses are for finding things again, never for code; signatures are given where a hook would need one.
- **(played)** seen by the user, with where that is written down.
- **(assumed)** a conclusion nobody has read or seen directly.

## Summary

- **Today a controller does menus and nothing else in Multiplayer**, plus Start (sends Esc). No stick, trigger or button reaches a match. The only call that would install the match controls is still commented out in `dllmain.cpp` (line 1286).
- **The cause of the "stepping" that held them back is found (issue #42).** The game sends movement to the server in **four bits**: forward, back, left, right, each on or off, on from about 9% of the stick. The server turns that into full speed again. Our hook wrote the analog value into the command, so the player's own game walked at half speed in one direction while the server ran at full speed in another, and corrected it all the time. That is exactly "feels like keyboard and mouse, jittery".
- **So real analog walking is impossible in Multiplayer.** It is a limit of the game's network protocol, also for its own code. A controller can have eight directions at full speed, like a keyboard, without any stutter. Looking around is sent precisely, so aiming with the stick can be as good as in single player.
- **Everything else is easier than thought.** One function, the game's bind dispatcher, takes every control by number, including movement, weapon switch, all seven action slots and the scoreboard. It is already found with exactly one match, and no other control needs a function of its own.
- **Button icons:** none are installed there. All five places the single player icons hook into are found in `iw5mp.exe` too, each exactly once.
- Every killstreak can be played with input alone. Three need something beyond the ordinary match controls: the Predator missile (one more hook), and the map screen of the airstrike type (mouse movement).

## Controls: what reaches the game today

"Number" is the case of the bind dispatcher `FUN_1400ce950`, read in its decompile and in the bind table (press / release). None of these are the single player numbers.

| Control | Today (ours) | What it needs |
|---|---|---|
| Menus, lobby, class choice | D-pad, A, B, X, Y, Back. (played: main menus) | Nothing known. Which lobby and class screens work isn't written down anywhere |
| Pause menu (Start) | Sends Esc | Nothing |
| Move | **Nothing** | `+forward` 0x25/0x26, `+back` 0x27/0x28, `+moveleft` 0x29/0x2a, `+moveright` 0x2b/0x2c, from eight stick sectors |
| Look | **Nothing** | The two view angles, before the movement function runs. Written, not installed |
| Fire | **Nothing** | `+attack` 0x01/0x02 |
| Aim | **Nothing** | `+speed_throw` 0x0d/0x0e |
| Reload, use | **Nothing** | `+usereload` 0x0b/0x0c, or `+reload` 0x3d/0x3e with `+activate` 0x3b/0x3c. See "X" below |
| Jump, stand up, climb | **Nothing** | `+gostand` 0x1f/0x20 |
| Crouch, prone | **Nothing** | `+stance` 0x1d/0x1e, holding included |
| Sprint | **Nothing** | `+sprint` 0x45/0x46 |
| Hold breath | **Nothing** | `+holdbreath` 0x39/0x3a. The game's own key does both at once: `+breath_sprint` 0x09/0x0a |
| Melee | **Nothing** | `+melee_zoom` 0x21/0x22 |
| Lethal, tactical | **Nothing** | `+frag` 0x05/0x06, `+smoke` 0x07/0x08 |
| Switch weapon | **Nothing** | `weapnext` 0x4c (press only) |
| Action slot 1 to 7 | **Nothing** | 0x0f + 2 x (slot - 1), and one more for release |
| Scoreboard (Back) | **Nothing** | `+scores` 0x47/0x48. A real number here, no simulated Tab |
| Killcam: skip, copy class | **Nothing** | Use skips, `weapnext` copies (script 894) |
| Respawn | **Nothing** | Use (script 874) |
| Spectating: next, previous, view | **Nothing** | Fire, aim, jump. (assumed: read by the engine, not found in the scripts) |
| Voice chat | **Nothing** | `+talk` 0x49/0x4a. No free button; needs a decision |
| Text chat | Keyboard only | 0x4e and 0x4f open it, typing needs a keyboard |
| Vibration | **Nothing** | `Rumble_Install` is only called for single player |

Pressing a number also tells the scripts (`FUN_1400d1ba0` sends the notify first), so placing a sentry, skipping a killcam and the challenges all see it.

### X: reload and use

- The game's scripts read "use" as `+activate` or `+usereload`, not `+reload` (script, and the bits in `FUN_1400ce5c0`).
- C4 without the detonator and picking up a remote sentry are **double taps of use, at most half a second apart** (scripts 835, 900, 984). With the single player rule "use only after 300 ms" they can hardly be done.
- Capturing, defusing and care packages are holds. Both ways work for them.
- The old code would have pressed `+usereload` (0x0b), the console's own button. In single player that swapped a weapon on the ground at once (issue #21). Whether Multiplayer does the same isn't read yet.

### D-pad: seven slots, four directions

The PC version of the game uses slot 3 for the grenade launcher and slots **4 to 7** for killstreaks: 4 is the care package slot, 5 to 7 the three streaks (script 401 and 841). Slots 1 and 2 are only read by the console version, which has a list to scroll through. So five functions have to share four directions. This is a choice for the user. A proposal: left = launcher, up, right and down = streaks 1 to 3, and left held = slot 4.

## Killstreaks

Call-in is a slot press for all of them. "Input alone" means that nothing has to be read from the game.

| Killstreak | Control while it runs | Input alone? | Needs beyond the match controls |
|---|---|---|---|
| UAV types, EMP, M.O.A.B., helicopters, vests, juggernaut | None, or a thrown marker (fire) | Yes | Nothing |
| Sentry, SAM turret, I.M.S. | Fire places, the slot cancels, use picks up | Yes | Nothing |
| Remote sentry | Fire places, use enters, look and fire, use held leaves; double tap of use carries | Yes | The quick use press |
| Predator missile | Steering; fire = boost (assumed, from the text on screen) | Yes | **A hook on `FUN_1400d0350`**: the normal movement function doesn't run then |
| AC-130 | Look, fire, `weapnext` for the gun, use for the view | Yes | Nothing |
| Osprey and helicopter gunner | Look, fire, use for the view | Yes | Nothing |
| Reaper | Look, fire every 3 s, aim = zoom | Yes | Nothing. Aim must be `+speed_throw`; `+toggleads_throw` would switch the script to toggling |
| Assault drone | Drive, look, fire, `+frag` = missile, use held leaves | Yes | Nothing. Driving is in eight directions too |
| Recon drone | Fly, fire marks, `+gostand` up, `+sprint` down, use held leaves | Yes | Nothing |
| Airstrikes, stealth bomber, strafe run, escort airdrop, mortar, A-10 | A map with a cursor | Yes | **The cursor moves only with the mouse counters.** Left click confirms, Esc cancels, right click held sets the direction |

- The strafe run (script 949) uses the map as well; the older list didn't have it.
- While the missile is steered, its own bytes (`+0x26`, `+0x27`) are sent in full, so steering **is** analog.
- One mode, One in the Chamber, waits for `+usereload` alone to change the watched player. The default keyboard can't do that either.

## Issues: what the tracker says and what the code says

| Issue | Today |
|---|---|
| x64 #41, match controls not installed | **Still true.** The public texts are right now: the notice in the game, README, wiki and Nexus all say menus only |
| x64 #42, stepping | **Cause found, not fixed.** The three attempts so far (one player only, once per tick, set instead of add) and the later one (asking the controller more often) don't touch it. The last one is still a real improvement for looking |
| #42, "the native code leaves a residue in the movement bytes" | Wrong. `FUN_1400cfce0` sets both bytes from the keys for every command |
| #41, reload presses the wrong bind | Confirmed: that address belongs to 0x0b, `+usereload` |
| x64 #43 item 2, killstreak wiring | Open; the table above is what it needs |
| x64 #4, constant stutter at 200% render scale | Open. Limit of the engine, nothing in the Multiplayer code addresses it |
| x64 #6, forced filtering, shadows and lighting | Closed for single player. In Multiplayer they still do nothing; the public texts say Campaign and Survival only |
| x64 #3 and the start crashes of v0.0.1 and v0.0.2 | Fixed in the code |
| Menu crash of September, security plugin not loading, sprint interruptions on a keyboard | Fixed in the code, the last two confirmed by the user |
| NVIDIA's library loaded in Multiplayer (GitHub #449) | Fixed: `TryLoadVendoredDxvk` asks for the single player game |
| x86 #33, VAC research | Information, unchanged |

**Not backed by the code, in research notes only:** `mp_vac_risk_assessment.md` lists core input as "live on MP" and look, move and sprint as "partially live". `mp_port_plan.md` says "7 real working controller inputs" and that melee, jump and the like go through raw command bits. None of it is installed, and the dispatcher makes the raw bits unnecessary.

On GitHub only #420 and #421 are open for Multiplayer, both made from the tracker. No player has reported a Multiplayer fault there.

## Prompts and icons

- 154 texts name a command, and the killstreak corner of the screen prints the keys of slots 3 to 7. All show keyboard keys today.
- `EngineGlyphs_InstallX64` is only called for single player. Its five signatures each match once in `iw5mp.exe`, and the check that the options page calls the found function passes too. Whether the material it copies has the same shape there has to be read before it is switched on.
- `TryGetGlyphAssetNameForCommandX64` knows slots 1 to 4 only. It needs 5 to 7 and has to follow the D-pad layout chosen above.
- "Mouse" and "click" texts: the three of the map screen (`PLATFORM_LOCSEL_*`, `PLATFORM_USE_BUTTONMOVE_TO_POSITION`).

## Vulkan

- **In the code:** `GraphicsApi=Vulkan` is the default and has no check for the game any more, so Multiplayer uses our DXVK build. DLSS, ray tracing and curved surfaces each check for single player. `DropTextureCopies` and `PreferredGpuName` apply.
- **Seen:** the user played Multiplayer before the release of `v0.0.7-x64`; the README calls it confirmed.
- **Not written down anywhere:** several maps in one session, changing resolution or full screen in a match, tabbing out, high render scale with Vulkan, and AMD or Intel cards.
- VAC: our DXVK build is not the official one. The reasoning and its limits are in `mp_vac_risk_assessment.md`.

## Fixes, in the order that gets a player through a match

Every step is input only. What each one touches is stated because VAC is active here; nothing is rated as safe.

| # | Change | Gives | Touches | Risk of the change |
|---|---|---|---|---|
| 1 | Send every button through the dispatcher with the numbers above, instead of the separate button structures. Remove the old Fire, ADS, Reload and Sprint paths | All buttons at once | Calls one game function. Hook on the movement function `FUN_1400d0050` for the timing, as written today | Low: the same as pressing keys |
| 2 | Movement as four real binds from eight stick sectors, with a little hysteresis at the borders; drop the writing of `+0x1c` and `+0x1d` | Moving, without the stepping | Nothing new | Low |
| 3 | Install the existing look part | Aiming | Writes the two view angle values, as single player does | Low. The slowdown while aiming needs the zoom hook that is written already |
| 4 | Decide X, the D-pad and voice chat | Killstreaks, C4, launcher | - | A question of feel |
| 5 | Map screen: add the stick to the mouse counters, A sends the click, B sends Esc, LT the right button | Six killstreaks | Two counters of the game's own mouse code, or real mouse messages | Medium: new code |
| 6 | Predator: write the left stick into the two steering bytes | One killstreak | A second hook, `FUN_1400d0350` | Low, the same as in single player |
| 7 | Icons | Prompts | Four hooks in text and material lookup, drawing only | Medium until the material is read |
| 8 | Vibration | Feel | One hook at the firing of a weapon. The damage part reads the player's own health in single player and has to stay out or be solved differently | Open |
| 9 | Correct the comments and notes named above | - | - | - |

Steps 1 to 3 are a whole match on foot. They need no new research.

### Signatures

Counted in `iw5mp.exe` on disk; each matches exactly once.

| Function | Signature |
|---|---|
| Bind dispatcher `FUN_1400ce950` | `kAnchorSignatureMP` (ours) |
| Movement function `FUN_1400d0050` | `kMovementTickSignatureMP` (ours) |
| View angles | `kAngleAccumSignatureMP` (ours) |
| Zoom | `kFovApplySignatureMP` (ours) |
| Missile steering `FUN_1400d0350` | `48 8B C4 48 89 58 18 48 89 70 20 57 48 81 EC A0 00 00 00 0F 29 70 E8 48` |
| Map screen `FUN_1400d0f20` | `48 89 5C 24 20 56 48 83 EC 70 83 3D ?? ?? ?? ?? 00 48 8B DA 48 63 F1 75 1C` |
| Key handler `FUN_1400b4960` (only if the click is sent directly) | `48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20 41 54 41 56 41 57 48 83 EC 20 41 8B F0 48 63 FA 48 8B 15 ?? ?? ?? ?? 4C 8D 25` |

### Evidence for the four bits

`FUN_140289200` packs a command for the network: each of the two movement bytes becomes "over 10", "under -10" or nothing. `FUN_140288690` unpacks it on the server and writes 127, -127 or 0. View angles go as 16-bit values, buttons as 28 bits. The host of a match gets its own commands the same way (assumed).

## What only playing can tell

In a private match first.

- [ ] Is the stepping gone with real binds for movement?
- [ ] Do eight directions feel good enough, and where should the borders between them be?
- [ ] Does stick aiming feel like Survival's? Is the slowdown while aiming there?
- [ ] X: does a tap near a weapon swap it? Can C4 be set off with a double tap?
- [ ] Choosing team and class with the controller: the old build once ended in spectator mode.
- [ ] Each killstreak of the table once, the map screen above all.
- [ ] Killcam skip, respawn, end of a round, next map, host migration.
- [ ] Lobby: playlists, private match settings, class editor, friends.
- [ ] Vulkan: the five points above.

## Coverage

- **45 zones** (all 16 retail maps and the 3 downloadable ones on this PC, `common_mp`, `patch_mp` and its 18 map patches, the menu, text and `code_*` zones). Everything loaded.
- **Scripts:** 613 in the zones, 612 decompiled. Three of them failed in the batch run and were done one by one: `896` (twice) and `936`. One default asset of `code_post_gfx_mp` is damaged in the zone, and is not a game script.
- **Read how:** every call that reads input was listed over all scripts and its function read, in the patched version where there is one. The rest was searched, not read line by line.
- **Not covered:** maps from other downloads that aren't installed here (their patch zones are), and how each menu file behaves on a controller.
- In the engine: the command builder, its button, movement, missile and map parts, the dispatcher, the network packing on both sides. Not read: spectator controls, vehicle driving on the server, the weapon pick-up rule of `+usereload`.
