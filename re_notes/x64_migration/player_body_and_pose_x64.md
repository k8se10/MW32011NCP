# Player body, skeleton poses and camera (x64, `iw5sp.exe`)

Found for the `vi_emotes` plugin. Static analysis only. Addresses are for base `0x140000000` and the 2026-09-03 build;
code must find them by signature (`plugin_api/examples/vi_emotes/game.hpp` has them, each matching once).

## Functions

| Address | Role |
|---|---|
| `1400558f0` | Calculate an object's pose. Runs on animation worker threads with the object's lock held. Returns the skeleton |
| `140083580` | Allocate a skeleton from the shared pool. Fatal above `0x8fff0` bytes in a frame |
| `140054de0` | Add players and other entities to the scene (client frame) |
| `1401d5840` | Add one object to the scene |
| `1401d62c0` | Add the viewmodel |
| `14006af30` | Calculate the view (camera) |
| `1402f41b0` | Set up a DObj from models |
| `140049430` | Player slot of a local client |
| `1401383c0` | Run one server entity for this frame |
| `140138670` | Run its think function when due (AI behaviour and movement for a soldier) |
| `14026a250` | Give its animation this frame's time |
| `14016a160` | Spend that time and emit animation markers; returns nonzero while more remain |
| `140288910` | Steam lobby of the current session. The game keeps the lobby open for the whole match |
| `14011f8e0` | Server: run one player's movement |
| `140056d30` | Client: predict our own movement |
| `1402c3890`, `1402c5700` | `Dvar_FindVar`, `Dvar_SetFloat` (writes only work on the main thread) |

## Data

Each is read from a sig-scanned instruction's displacement.

| Instruction | Data |
|---|---|
| add players + `0x1b` | Client entity array (+ `0x20`) |
| calc view + `0x16f` | Predicted player state |
| calc view + `0x33c` | View angles |
| calc view + `0x46a` | View origin, followed by the forward, left and up axes |
| DObj setup + `0x376` | Script string id of the empty string (u16) |

## Layouts

**Player state:** `+0` command time, `+4` movement type, `+0x1c` origin, `+0x6c` ground entity (`0x7ff` = in the air),
`+0x10c` view angles, `+0x160` health.

**Movement step (Pmove) argument:** `+0` player state, `+8` server time, `+0xC` buttons (attack `0x1`, jump `0x400`),
`+0x24` forward and `+0x25` right (signed bytes).

**Client entity** (stride `0x1a8`): `+0x18` origin, `+0x24` angles, `+0xdc` type (`0xD` = character), `+0x160` number,
`+0x18c` bit 0 valid.

**Server entity** (stride `0x2a0`): `+0x74` times the slot was freed, `+0x84` number, `+0x88` ground entity (`0x7ff` = in
the air), `+0x110` client (begins with the player state), `+0x118` actor, `+0x16c` health, `+0x1f0` link to a parent, `+0x168` next think time.

**DObj:** `+8` duplicate-bone string, `+0xD` model count, `+0xE` bone count, `+0x60` bones already calculated (24 bytes),
`+0x78` skeleton timestamp, `+0x80` skeleton, `+0x88` radius, `+0xA8` models, then one parent byte per model (`0xFF`:
share bones by name, else a bone index of the whole object).

## Behaviour worth knowing

- AI scripts fire a weapon only after a "fire" or "end" animation marker. Skipping a soldier's think, animation time and
  markers therefore stops movement, aiming and shooting together, and the soldier resumes where they left off.
- Skeleton matrices are 32 bytes: quaternion, translation, and a scale of 2. The translation is relative to the refdef's
  view offset, not to the camera origin.
- The player has no third-person body in first person, so a plugin must build its own object from the models of the level's
  characters.
- The pose function returns early when this frame's skeleton exists, so a replacement must be written once per timestamp.
- Client entities 0 and 1 are the two players; the host is 0.
- Steam peer-to-peer carries only the joiner's address at connect time, on channel 0. Gameplay uses the game's own sockets.
- In co-op the host also simulates the partner's movement, so a Pmove listener sees both players.

## Server damage (vi_emotes beam)

Single player, build of 2026-09-03; the plugin finds both functions by signature.

| What | Where |
|---|---|
| Damage function | `0x14012c280`: `(target, inflictor, attacker, float* dir, float* point, int damage, int flags, int means, int weapon, char altWeapon, int hitLocation, int model, int part)`. Returns at once when the target takes no damage |
| Means of death | 14 = explosive (accepted by vehicles), 15 = impact, 13 = trigger, 3 = explosive bullet, 2 = rifle |
| Server entity | `+0xb4` in use, `+0xd4` box middle, `+0xe0` box half size, `+0x110` client, `+0x118` actor, `+0x120` sentient, `+0x128` vehicle, `+0x130` turret, `+0x141` takes damage, `+0x16c` health |
| Teams | sentient `+8`, vehicle `+0x228`: 1 = axis, 2 = allies |
| Level time | compared at `+19` in the per-entity think function `0x140138670`; that function is a safe place to deal damage from |

None of this has been confirmed in game yet.
