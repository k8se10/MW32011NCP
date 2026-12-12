# Controller Setup

## Supported Controllers

- **Xbox controllers (360, One, Series) and any other XInput controller** work out of the box.
- **DualSense (PS5)** is read natively over USB or Bluetooth (raw HID, no Steam Input needed). Its stick input is confirmed over Bluetooth; USB has not been confirmed by a second tester. Gyro aim is a preview feature, off by default (`[Gyro] Enabled`).
- **DualShock 4 and other pads** work through an XInput wrapper such as Steam Input (Xbox emulation) or DS4Windows.

There's no pairing screen: plug the controller in before or during play.

**Button-prompt glyphs** switch to controller art when a controller is in use. `[Bindings] GlyphStyleAuto=1` (default) picks Xbox 360, Xbox One/Series or PlayStation art from the connected pad; set it to `0` and choose `GlyphStyle` yourself to override.

## Control Map (Xbox layout, default preset)

Status is for Campaign/Survival on the x64 line. See [[Known Issues]] for detail.

| Input | Action | Status |
|---|---|---|
| Left stick | Move (analog) | ✅ Confirmed live |
| Right stick | Look (own sensitivity per axis, acceleration ramp) | ✅ Confirmed live |
| Right trigger (RT) | Fire | ✅ Confirmed live |
| Left trigger (LT) | Aim down sights (hold to aim) | ✅ Confirmed live |
| Left stick click (L3) | Sprint; while aiming with a sniper rifle, Hold Breath | ✅ Confirmed live |
| A | Jump (stands up first if crouched or prone) | ✅ Confirmed live |
| B | Crouch/Prone (tap = crouch, hold = prone, ladder below); goes back in menus | ✅ Confirmed live. Known regression in `v0.0.6-x64`: can stop responding until another action clears a stuck flag; fixed for the next release |
| X | Tap = Reload, hold = Interact (use, pick up, buy) | ✅ Confirmed live. In `v0.0.4-x64`, tapping X near a dropped weapon swaps it instantly; fixed for the next release |
| Right stick click (R3) | Melee | ✅ Confirmed live |
| Left bumper (LB) | Tactical | ✅ Confirmed live |
| Right bumper (RB) | Lethal | ✅ Confirmed live |
| Y | Tap = weapon switch; hold (Survival, between waves) = ready up | ✅ Confirmed live. Known cosmetic bug in `v0.0.6-x64`: the on-screen prompt can disappear once a teammate readies (holding Y still works); fixed for the next release |
| D-pad | Action slots: killstreaks, attachments, squadmate call-in (loadout-dependent) | ✅ Confirmed live |
| Start | Opens and closes the pause menu; skips cutscenes | ✅ Confirmed live |
| Back | Scoreboard (does nothing in Campaign/Survival, which have no scoreboard) | ✅ Works as the game does |
| D-pad + A/B in menus | Native menu navigation (main menu, pause, buy stations) | ✅ Confirmed live |

**Multiplayer:** menu navigation only. Movement, aiming, firing, Sprint, Hold Breath and the other in-game buttons need keyboard/mouse there for now — those are built but held back from every release so far over a movement jitter bug.

**Stance ladder (B):**

| Current stance | Tap | Hold |
|---|---|---|
| Standing | → Crouched | → Prone |
| Crouched | → Standing | → Prone |
| Prone | → Crouched | → Standing |

"Hold" fires the instant the press crosses the threshold; "tap" only fires on release, and only if the hold threshold was never reached.

## Button Layout Presets

Reconstructed from the unchanged CoD4→MW2→MW3 console control scheme. Set via `ButtonLayout` in `mw3ncp_config.ini`; see [[Configuration]]. `ButtonLayout=Custom` lets you assign any button to any action in the `[CustomBinds]` section instead.

| Action | Default | Tactical | Lefty | TacticalLefty |
|---|---|---|---|---|
| Fire | RT | RT | LT | LT |
| ADS | LT | LT | RT | RT |
| Lethal | RB | RB | LB | LB |
| Tactical | LB | LB | RB | RB |
| Crouch/Prone | B | RS | B | LS |
| Sprint | LS | LS | RS | RS |
| Melee | RS | B | LS | B |

A separate `FlipTriggers` option independently swaps RT↔RB and LT↔LB, on top of whichever layout is active.

## Stick Layout Presets

Set via `StickLayout` in `mw3ncp_config.ini`.

| Layout | Left stick | Right stick |
|---|---|---|
| Default | Move | Look |
| Southpaw | Look | Move |
| Legacy | Forward/back + turn (horizontal) | Look up/down + strafe (horizontal) |
| LegacySouthpaw | Look up/down + strafe (horizontal) | Forward/back + turn (horizontal) |

## Recommended Settings

The shipped defaults (`SensitivityHorizontal=250`, `SensitivityVertical=145`, `AdsSlowdownStrength=1.75`, `AccelerationRampMs=33`) were live-tested on real hardware to feel close to console CoD. They are a good starting point, not something you need to change. See [[Configuration]] for what each value does if you want to adjust to taste.

## Input Behaviour

- **Movement/Look**: driven directly through the game's real per-frame input path, not mouse/keyboard emulation — see [[Technical Documentation]] for why that matters for feel/latency.
- **Buttons**: mapped to the game's real internal button-state calls, same mechanism a real keyboard press uses.
- **Triggers**: read as analog (0–255) for deadzone purposes, but Fire/ADS themselves are simple held/not-held digital binds, matching how the base game itself treats them.
