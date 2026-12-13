# Native on-screen prompts that carry a key binding (ground truth for the glyph audit)

**Status:** Reference, built 2026-12-11. Source: the game's own localized strings, extracted read-only from `common.ff` and `common_specialops.ff` with the rebased OpenAssetTools build (the game was not launched). This is the full list of English strings that contain a `[{command}]` marker, so it is every prompt where the engine swaps in a key name. It feeds `known_issues_x64.md` issue #36 (full glyph audit). Only string keys and commands are recorded here, not the full text.

How the engine draws these: the marker is replaced by the player's key name, so the on-screen text reads like "Press ^3F^7 to ...". `^3` and `^7` are colour codes around the key. x64's text hook finds the highlighted span between them and swaps in a controller icon.

## What x64 handles today

| Key (zone) | Command | x64 status |
|---|---|---|
| `SO_SURVIVAL_READY_UP` (common_specialops) | `skip` | Handled: ready-up prompt |
| `SO_SURVIVAL_PARTNER_READY` (common_specialops) | `skip` | Handled since 2026-12-11. Same prompt with a first line, "Teammate ready", set when the other player readies. This is the string change that made the prompt vanish |
| `SO_SURVIVAL_READY_UP_WAIT` (common_specialops) | none | Not a key prompt; native text is left alone |
| `SO_SURVIVAL_ARMORY_USE_AIRSUPPORT` / `_EQUIPMENT` / `_WEAPON` | `+activate` | Handled: "Hold ^N<key>^7 to use ..." use-prompt, interact icon |
| Turret placement (`SENTRY_PLACE`, not in these two zones) | `+attack` | Handled: "to place ..." use-prompt, Fire icon (fixed 2026-12-11) |
| `SCRIPT_MANTLE` and the pickup / swap / throwback prompts | `+gostand`, `+activate` | Handled through their own `PLATFORM_*` templates |

## Not handled on x64 (candidates for the glyph audit)

| Group | Keys | Command | Notes |
|---|---|---|---|
| Survival Chaos pickups | 46 `SO_SURVIVAL_CHAOS_PICKUP_*` and `SO_SURVIVAL_CHAOS_BONUS_*` | `+activate` | These have **no `^3` colour codes** around the marker, so the highlight-span matcher cannot find the key. They need a different match |
| Dog and hyena grab prompts | `NEW_DOG_*`, `NEW_HYENA_*`, `SCRIPT_PLATFORM_DOG_*` | `+melee` | Parked on x86 too (x86 issue #78) |
| Campaign scripted hints | `SCRIPT_C4_USE`, `SCRIPT_COOP_REVIVE`, `SCRIPT_LEARN_*`, `SCRIPT_PLATFORM_*` (breach, plant explosives, drop, exit tank, flashbang, minigun, snowmobile, zodiac, AC-130 hints) | `+activate`, `+melee`, `+smoke`, `+attack`, `+speed`, `+actionslot N`, `+stance`, `+usereload`, `+speed_throw`, `weapnext` and others | Shown only in Campaign missions. Same "Press ^3<key>^7 to ..." shape |
| Spec Ops lobby | `SPECIAL_OPS_PRESS_TO_START`, `SPECIAL_OPS_PRESS_TO_CANCEL`, `SPECIAL_OPS_REVIVE_NAG_HINT` | `+gostand`, `+stance`, `weapnext` | Spec Ops menus and revive prompt |
| Dead-quote tips | `DEADQUOTE_*` | `+smoke`, `+actionslot N` | Death-screen tips |
| Grenade tips | `SCRIPT_GRENADE_SUICIDE_*` | `+frag` | Two-line tip |

**2026-12-13:** the general matcher now exists behind `[Developer] GenericKeyPromptGlyphs` (default 0). It covers prompts of the form "Press|Hold ^3<key>^7 to ..." whose key name is in the default bind table. Not tested in game. The Chaos pickups (no colour codes), dog prompts and the death-screen tips are still not covered. Next: turn it on in a few Campaign missions, check each icon and its position, then make it the default.

## Why this matters

- A general fix is possible: x64 already has `TryGetGlyphAssetNameForKeyName(keyName)` (used by the ready-up prompt), so a prompt of the form "Press|Hold ^N<key>^7 ..." can resolve its icon from the highlighted key name instead of a hard-coded action. That would cover most of the Campaign hints in one change. It has not been done, because each prompt also needs its position checked in game.
- The Chaos pickups are the one group that needs new matching work, because of the missing colour codes.

## How to regenerate

Run `tools/iw5oat/build/bin/Release_x64/Unlinker.exe --include-assets localize -o <dir> <game>\zone\english\<zone>.ff` (and `scriptfile` to get decompiled scripts when `gsc-tool.exe` sits next to it). Extracted output is game data: keep it in a scratch folder, never in the repo.

## Commands the scripts wait for (checked 2026-12-11)

Scripted sequences do not read button state. They wait for a command notify (`notifyoncommand` / `notifyonplayercommand`), which the engine sends only when a bind is pressed through its bind dispatcher. Controller input has to go through `DispatchBindEdgeX64` for a script to see it. Commands found in the decompiled Survival (`common_survival`) and AC-130 (`paris_ac130`) scripts, and the controller action that sends each on x64:

| Command | Used by | Controller action on x64 |
|---|---|---|
| `skip` | Survival ready-up (PC) | Hold Y (native `skip` bind, case 0x50) |
| `+stance` | Survival ready-up (console), Predator Missile abort | B (case 0x17) |
| `weapnext` | AC-130 gun switch, sentry cancel, Predator abort | Y tap (case 0x42) |
| `+attack` | Predator Missile launch, AC-130 fire | RT (case 1) |
| `+activate` | AC-130 thermal toggle, armory use | Hold X (case 0x33) |
| `+usereload` | AC-130 thermal toggle (alternate) | Not sent. X tap now presses `+reload` (0x35), but `+activate` covers the same toggle |
| `+gostand`, `togglecrouch`, `toggleprone` | Predator Missile abort | A (case 0x19); crouch/prone through the `+stance` case |
| `+actionslot N` | Predator switch, sentry cancel, picture-in-picture cycle, squadmate call | D-pad (case 0xf + 2 * (N - 1)) |

### Campaign scripts (checked 2026-12-11)

Decompiled from `common`, `dubai`, `hamburg`, `berlin`, `castle`, `hijack`, `intro`, `london`, `ny_harbor`, `ny_manhattan`, `paris_a`, `paris_b`, `payback`, `prague`, `prague_escape` and `rescue_2` (some scripts of each zone fail to decompile). Every command the Campaign scripts wait on, by number of uses: `+attack` 10, `+gostand` 7, `+attack_akimbo_accessible` 7, `weapnext` 4, `+usereload` 3, `+activate` 3, `+actionslot 1` 3, `toggleprone` 2, `togglecrouch` 2, `+smoke` 2, `-smoke` 2, `+stance` 2, `+moveup` 2, `+melee_zoom` 2, `+melee_breath` 2, `+frag` 2, `+actionslot 4` 2, and one each of `pause`, `+toggleads_throw`, `+sprint_zoom`, `+speed_throw`, `+speed`, `+melee`, `+breath_sprint`, `+breath`, `+ads_akimbo_accessible`.

All of the common ones are sent by controller input through the dispatcher (Fire, Jump, weapnext, Interact hold, D-pad, Melee, Lethal, Tactical, B). Gaps found:

| Command | Waited on by | Controller on x64 |
|---|---|---|
| `+breath`, `+breath_sprint` | `ny_manhattan` sniper script (hides the on-screen breath hint after you hold breath) | Not sent. Hold Breath sends `+holdbreath` (case 0x31) and Sprint sends `+sprint` (0x3d); the default Shift bind is `+breath_sprint` (case 9). Cosmetic: the hint may stay up |
| `+usereload` | flare button, turret dismount | Not sent, but both scripts also accept `+activate`, so hold X works. Tapping X now sends `+reload` |
| `pause` | `dubai_code`, the victory screen after the credits ("tospecops", also accepts `+gostand`) | A sends `+gostand`, so the screen can be dismissed; whether Start sends the `pause` notify is unchecked and does not matter |
| `+attack_akimbo_accessible`, `+ads_akimbo_accessible` | accessibility alternates of Fire/ADS | Not needed: the scripts also wait on `+attack` |

### Spec Ops missions (checked 2026-12-11)

Decompiled from the 13 non-Survival Spec Ops zones and `common_specialops`. Commands waited on: `+attack`, `+attack_akimbo_accessible`, `weapnext`, `+actionslot 2/3/4`, `+usereload`, `+activate`, `+stance`, `togglecrouch`, `toggleprone`, `+gostand`, and a few stance and breath variants. The controller sends all the main ones. Two special cases:

- `so_littlebird_payback` waits for any crouch command (`+stance` among them) to let you drop off the helicopter. B sends `+stance`, so it works.
- The `+breath` / `+breath_sprint` / `+melee_breath` breath-hint script (same as `ny_manhattan`) also ships in `so_littlebird_payback`. Same cosmetic gap as above.
