# Native binds and the commands scripts wait for

Scripted sequences do not read button state. They wait for a command notify (`notifyoncommand`, `notifyonplayercommand`), which the engine sends only when a bind goes through its bind dispatcher. Setting a button bit or writing a kbutton does not wake them. `DispatchBind` calls the dispatcher, which does the bind's native work and sends the notify.

Case numbers are the position in the game's bind-name table plus one. The ones NCP's own controller code uses (SP, `iw5sp.exe`):

| Command | Down | Up |
|---|---|---|
| `+attack` (Fire) | 1 | 2 |
| `+frag` (lethal) | 0x5 | 0x6 |
| `+smoke` (tactical) | 0x7 | 0x8 |
| `+speed_throw` (hold ADS) | 0xd | 0xe |
| `+actionslot N` (D-pad, N = 1-4) | 0xf + 2 * (N - 1) | the down case + 1 |
| `+stance` (crouch/prone) | 0x17 | 0x18 |
| `+gostand` (jump) | 0x19 | 0x1a |
| `+melee_zoom` (melee) | 0x1b | 0x1c |
| `+activate` (interact) | 0x33 | 0x34 |
| `+reload` | 0x35 | 0x36 |
| `+holdbreath` | 0x31 | 0x32 |
| `+sprint` | 0x3d | 0x3e |
| `togglecrouch` | 0x48 | none |
| `toggleprone` | 0x49 | none |
| `weapnext` | 0x42 | none |
| `skip` (Survival ready-up) | 0x50 | none |

Multiplayer has a different table (for example `+sprint` is 0x45/0x46 there) and `DispatchBind` is SP only.

Commands the Campaign, Spec Ops and Survival scripts wait on, and what NCP's controller sends for each, are in [`re_notes/x64_migration/native_bind_hint_strings.md`](../../re_notes/x64_migration/native_bind_hint_strings.md).

Do not guess case numbers. A wrong case runs a different command (the x86 line once pressed `+back` this way). Read the bind-name table in the game and add one.
