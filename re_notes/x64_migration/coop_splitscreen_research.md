# Spec Ops co-op networking and the splitscreen leftovers (iw5sp.exe x64)

Static research, 2026-12-09, from the analyzed x64 Ghidra project. Nothing here
was run in game. Addresses are for orientation only (the x64 rule applies:
anything we hook is resolved by signature scan, never by these constants).
Tracks `known_issues.md` issue #36 (local splitscreen) and GitHub Discussion
#354 (a Nucleus Co-op handler hitting a co-op desync).

## Summary

1. **Spec Ops co-op is not host-authoritative state replication.** It is a
   two-client usercmd exchange. The packet handlers read and write per-client
   circular buffers of **128 user commands (0x40 bytes each)**, with
   "archive" and "execution" sections. The tuning dvars name the model
   directly: `coop_maxFramesClientCanBeBehind`, `coop_minFramesClientCanBeBehind`,
   `coop_fastForwardThreshold`, `coop_maxFramesPerPacket`, `coop_maxPacketUserCmds`,
   `coop_backoffScheme`. Both machines run the simulation and the commands are
   what is exchanged; a client that falls behind is fast-forwarded. This
   corrects the hypothesis posted in Discussion #354 (see "Consequences").
2. **The engine already has a notion of two clients, one or both of them local.**
   The co-op client loop is `for i in 0..2` with a "is this client local" test
   (`i < DAT_1404d1b60`, or a per-slot state table when `DAT_1406446ac` is set).
   That is the shape splitscreen needs. Whether it still drives a second local
   viewport on PC is not established.
3. **Splitscreen exists as a mode in the script and UI layer.** `splitscreen`
   dvar, `forcesplitscreencontrol` / `forcenosplitscreencontrol` commands, a
   "splitscreen controls" setting that blocks saving difficulty to profiles
   (`Difficulty values cannot be saved to player profiles when splitscreen
   controls are enabled.`), `so_character_select_splitscreen`, and about 25
   `*splitscreen*` menu script builtins.

## Evidence

### The co-op packet code

- `FUN_1402688b0(serverId, serverTime)`: client-side receive. Looks up a
  per-server player-data slot (0x30-byte entries), then loops over message
  types 1 to 5:
  - 1: a block handled by `FUN_140269890`.
  - 2: reliable command with sequence number ("EXE_LOSTRELIABLECOMMANDS" when
    a gap is seen), copied into a 0x400-byte command buffer.
  - 3 and 4: both take a **client number that must be 0 or 1** (else
    `Invalid co-op packet - references invalid clientNum %i`). Type 4 carries
    an **execution list**: a count (max 0x7f, else `execution references
    invalid command count`) of command indices to execute; each marked entry
    is copied into the per-client "current usercmd" slot and
    `FUN_14011f850(clientNum)` runs it.
  - 5: end marker.
  - After the loop, for each of the 2 clients that is active it calls
    `FUN_14007bd30(client, lastCommandSeen)`.
- `FUN_140266f90(clientData, packet)`: the other direction (builds and parses
  the "archive": runs of usercmds, `archive references invalid command number
  %i` when an index passes 0x7f). `DAT_14247add3` selects host or client role,
  and the host-side branch checks `DAT_1424a2e8b`/`DAT_1424ab476` before doing
  anything. Per-client state is 0x408c bytes at `0x1424a3350 + client*0x408c`,
  and 16000-byte (4000 int) connection structs at `0x14252b638 + client*16000`.
- Both functions index two clients only (`< 2`, `* 16000`, `* 0x408c`).

### Co-op dvars and commands (x64 string table)

`coop_autoLaunch`, `coop_hosttimeout`, `coop_maxServerLoadWaitTime`,
`coop_maxFramesClientCanBeBehind`, `coop_minFramesClientCanBeBehind`,
`coop_maxFramesPerPacket`, `coop_fastForwardThreshold`, `coop_maxPacketUserCmds`
("Maximum user cmds to write per player packet in co-op"), `coop_debugPackets`,
`coop_backoffScheme`, `coop_waitWarnDelay`, `coop_waitWarnRate`, `coop_mapName`,
`coop_start`, `coop_validateData`; protocol messages `coopAccept`, `coopReject`
(`COOP_WRONGPROTOCOL`, `COOP_FULL`, `COOP_WRONGSTATE`,
`PLATFORM_COOP_REQUIRES_DLC_STEAM`), `coopInvitation`, `coopLoaded`,
`coopConnect`, `coopRestart`, `coopDis`; and "Enable singleplayer/co-op
antilag". `coop_debugPackets` is a ready-made trace switch for the exchange.

### Splitscreen

- `FUN_1402ec450` (Live init) registers the `splitscreen` dvar (flags 0x2000)
  next to `systemlink` and `xblive_privatematch`.
- `CL_CoOpRequestInvitation`, `CL_CoOpSendConnectRequest` and
  `CL_StartLobbySessionAndListenServer` all have `forcesplitscreencontrol` /
  `forcenosplitscreencontrol` variants: the "splitscreen controls" choice is
  applied when a co-op session is created or joined.
- UI: `waypointSplitscreenScale`, `friendlyNameFontSizeSplitscreen`,
  `coopNameFontSizeSplitscreen`, `con_gameMsgWindow%dSplitscreenScale`, plus
  menu builtins `splitscreenplayercount`, `splitscreenactivegamepadcount`,
  `getsplitscreencontrollerclientnum`, `isguestsplitscreen`,
  `allsplitscreenprofilesaresignedin`, `issplitscreenonlinepossible`, and the
  `*splitscreen*` profile/unlock getters.
- The renderer still carves the frame into sub-rectangles around exclusion
  zones (`FUN_140194130`, the per-viewport arrays indexed by `+0x41a30`..), the
  same machinery splitscreen would use (see issue #96/#97 and the renderer maps).

## Consequences

- **For the Nucleus handler (Discussion #354).** Because both instances run the
  simulation and only commands are exchanged, "identical seeds, healthy
  packets, different state" does not point at a missing server. It points at
  commands being applied differently on the two sides (a dropped, reordered or
  late usercmd, a fast-forward that diverges), or at something that makes the
  simulation itself non-deterministic (frame-rate dependent logic, local-only
  input such as the second instance feeding extra or different usercmds,
  different settings or files). The first instance is still the one that must
  be the co-op host and the second must join it through the real
  `coopInvitation`/`coopConnect` flow; two independent single-player runs would
  also diverge, but so can a correctly joined pair.
  `coop_debugPackets` and the `coop_*Frames*` dvars are the first things to
  look at.
- **For splitscreen.** The two-client structure is already there, with a local
  test per slot. The open questions are (a) what happens when both slots are
  local: is the usercmd exchange skipped and both commands executed in process,
  (b) where the second local view, camera and HUD (`cg_t`/viewport) come from
  on PC, and (c) how `splitscreen` and `forcesplitscreencontrol` change input
  routing. Suggested next steps: decompile `FUN_14011f850`, `FUN_14007bd30`,
  `FUN_1402659a0` and the writer of `DAT_1404d1b60` and `DAT_1406446ac`; find
  where `forcesplitscreencontrol` is consumed; check whether the client/view
  arrays used by the renderer have a second entry on PC. A live test (setting
  `splitscreen` and `coop_debugPackets`) needs the game and the user at the PC.

## Second pass (2026-12-09): the lockstep model confirmed, with the checksum and role plumbing

Static only (headless Ghidra on `iw5sp.exe` x64). Function names are the
decompiler's `FUN_` addresses; roles are inferred from what they read and write.

### Mode and role globals

| Global | Meaning | Written by |
|---|---|---|
| `DAT_1406446ac` | co-op session active | set to 1 by the host start (`FUN_140082ac0`, tagged `CL_StartLobbySessionAndListenServer`) and by the client connect request (`FUN_14007fe50`, tagged `CL_CoOpSendConnectRequest`); cleared by the co-op teardown functions (`FUN_140265200`, `FUN_140265370`, `FUN_140265ee0`) |
| `DAT_14247add3` | this machine is the co-op host | 1 in the host start and in `FUN_140264b90` (the host-side accept path); 0 in `FUN_140264160` (the client-side accept handler) and on every teardown |
| `DAT_1404d1b60` | number of players in the game (not "local players") | `FUN_140135420` (game init) sets it to 1, or to `DAT_14248ee58` when co-op is active; the host seeds `DAT_14248ee58 = 1`; the client takes the count out of the host's accept packet (`FUN_140264160`) |
| `DAT_14248ee58` | co-op player count at game init | host start (1), `FUN_140264b90` (grows it as clients are accepted) |

`FUN_1402659a0(i)` and the same inline test in `FUN_140263900`, `FUN_140265e50`,
`FUN_140269d30`, `FUN_140266ae0` all read as "is player `i` an established
player": `i < DAT_1404d1b60` outside co-op, `peerTable[i].state == 2` in co-op
(peer table at `0x140647a00`, 0x99c dwords per entry, two entries).

### Both machines run the full game

- `FUN_140135420` (the game-init function, with `g_main.cpp` asserts at lines
  0x7a7 and 0x7fc-0x7fe) always sizes the client array for **two** slots
  (`DAT_141140c80 = 2`, 0xb0d8 bytes each), in every mode. The second slot
  exists even in a solo game.
- In co-op it forces the per-frame time to a fixed 10 instead of reading the
  dvar (`DAT_141140c9c = 10`), and turns on the determinism checksum.
- Each peer registers **itself as slot 0 over loopback** (127.0.0.1 is built
  into the address passed to `FUN_140249a50(0, ...)` on both host and client)
  and the other machine as the remote entry. The exchange code is therefore
  symmetric: a machine does not special-case "my own commands".
- Handshake commands seen in the OOB handler (`FUN_140267f40`): `coopInvitation`
  /`coopLaunch` (via the `coopLaunch` function table), `coopConnect`,
  `coopAccept`/`coopReject`, `coopLoaded` (marks a peer slot loaded: state 2),
  `coopRestart` (triggers `fast_restart`), `coopDis`, `stats`/`statsAck`
  (profile and loadout data blobs, resent every 200 ms until acknowledged,
  `FUN_140269b10`), plus the two checker messages below.

### Determinism is actively checked

- `FUN_1402654e0(value, file, line)` is a checksum accumulator:
  `DAT_1424a2e8c += value * 0xae7 + 0xae7`, active only after
  `FUN_1402654c0()` sets `DAT_1424ab478`. It is fed from game init (the player
  and level setup values) and from the per-entity think function
  (`FUN_1401383c0`, `g_main.cpp` lines 0xcee-0xcf2: entity state byte, a
  16-bit field, a 32-bit field, two vectors) for entity types 1, 9 and 13.
- `FUN_140267d70` snapshots that checksum once per frame into a 20-entry ring
  (index `DAT_1424a2e80`, entries of 0x30 bytes holding the frame number
  `DAT_14252b5c4`, the checksum, and a message buffer) and writes it, the frame
  id and the validate mode into the outgoing packet. The receiver
  (`FUN_1402688b0`) matches it against its own history.
- `FUN_140266ae0(maxBehind)` walks that ring and returns "the slowest
  established peer is at least `maxBehind` frames behind". It is the pause and
  unpause test for the `coop_maxFramesClientCanBeBehind` (default 10) and
  `coop_minFramesClientCanBeBehind` (default 5) dvars. `FUN_140269d30` is the
  host's per-frame driver: it re-sends on a backoff (`coop_backoffScheme`),
  gives up after `coop_hosttimeout` (10 s), and waits up to
  `coop_maxServerLoadWaitTime` (90 s) for everyone to finish loading.
- `coop_validateData` (0 off, 1, 2; default 0; described by the game as the
  "network-crippling validation") makes the peers exchange `chkint` and
  `chkfloat` messages. The receiver compares the sender's value to its own and
  on a mismatch calls `FUN_140265e50`, which raises an error event (0x815) from
  the peer table. A companion dvar, `coop_dvarWarnings` (default 1), warns when
  the simulation reads a dvar that is not flagged as affecting determinism.
  Together these are the developers' own desync finders.

### What this means

1. **Model, final:** Spec Ops co-op is deterministic lockstep. Both machines
   run the whole simulation; the wire carries usercmds, reliable commands
   (sequenced, with a hard error on loss) and a per-frame checksum. It is not
   host-authoritative state replication, and my first reply on Discussion
   #354 got that wrong.
2. **A Nucleus-style pair desyncs when the two simulations are not
   bit-identical**, not because a server is missing. Everything the
   simulation reads must match on both instances: map and start state, the
   `stats` blobs (profile, loadout), dvars flagged as determinism-affecting,
   files and mods (an extra `.iwd`, different weapon files, a mod that changes
   game logic on one side only), the fixed 10 ms frame time, and the usercmd
   stream. A solo launch (co-op flag 0) never creates the second peer at all,
   so the second instance would be an independent game.
3. **The quickest definitive test** is on the user's side: set
   `coop_validateData 2` (and `coop_debugPackets 1`) on both instances before
   the match starts. The game will then report the first mismatching value
   itself, and the checksum ring shows the first frame where the two sides
   differ. That turns "they desync" into "the first divergence is X".

### Splitscreen implications (open items answered where possible)

- Answered: the second client slot always exists (see above), so a local
  second player does not need a new array. The "established player" test is
  `i < DAT_1404d1b60` outside co-op, which is exactly the shape of a
  local-players count.
- Answered: the two `force*splitscreencontrol` strings are console commands with
  a caller tag. The host start sends `forcenosplitscreencontrol` and the client
  connect request sends both (net effect: off). Network co-op therefore
  explicitly turns the single-controller-two-players control mode **off**, so
  that mode is a separate switch from the co-op machinery. (Inference from the
  call sites; the command handler itself is not decompiled yet.)
- Still open: the consumer of the `splitscreen` dvar and of those two
  commands (input routing and the second view), and whether the renderer's
  per-client viewport arrays have a second populated entry on PC outside the
  co-op path. Pairing local-only mode (`DAT_1406446ac = 0`, `DAT_1404d1b60 = 2`)
  with an in-process feed for slot 1 is the cheapest candidate design, because
  everything downstream of the usercmd buffers already supports two clients.

## Splitscreen feasibility pass (2026-12-09, third pass, static only)

Question: could one process run two local players with two views (native local
co-op splitscreen)? Headless Ghidra on `iw5sp.exe` x64; nothing run in game.
Addresses are for orientation only (x64 rule: anything we hook is sig-scanned).

### What is compiled out or dead on PC

- **The local-client draw loop is gone.** The per-frame screen function
  (`FUN_140083700`) calls the cgame frame, `FUN_140068ed0` (this is
  `CG_DrawActiveFrame(localClientNum, ...)`), **once, with a literal 0**. There is
  no loop over local clients.
- **A controller-to-client mapping is stubbed.** `FUN_140009eb0` and
  `FUN_140009ea0` are bodies that just return 0. They are called wherever the
  console build asked "which client does this controller drive / is this
  splitscreen" (for example `-(FUN_140009eb0() != 0) & 2` in the screen
  function, and the per-client key-binding reset `FUN_14008bd20`).
- **The four splitscreen-control commands are no-ops.** `incnosplitscreencontrol`,
  `decnosplitscreencontrol`, `forcenosplitscreencontrol` and
  `forcesplitscreencontrol` are registered (`FUN_14008df50`) with the same
  one-instruction `ret` handler (`0x1400045f0`). The flag they would set
  (`DAT_140717484`, "splitscreen controls") and the client index next to it
  (`DAT_140717488`) have **no writer anywhere**; they are only read, so both are
  always 0. That also means the "Difficulty values cannot be saved ... when
  splitscreen controls are enabled" branch can never trigger.
- **The `splitscreen` dvar is never read.** It is registered once
  (`FUN_1402ec450`, session-type group next to `systemlink`) and has exactly one
  reference in the whole binary, the registration.
- **cgame state is a single instance.** `FUN_14003a4d0` passes a fixed
  global address for the refdef (`&DAT_140534e48`), not an array element indexed
  by local client, and the cg and cgs state live at fixed addresses in a region
  of roughly 300 KB (`0x140500000` to `0x140550000`; rough estimate from the
  addresses seen, not measured). `CG_DrawActiveFrame` still takes
  `localClientNum`, but most of what it touches is not indexed by it.

### What is still there and would help

- `CG_DrawActiveFrame` is still written for `localClientNum != 0`: client 0 does
  the once-per-frame world work (`if (param_1 == 0) { ... }`) and any other
  client takes a shorter `else` branch. The structure is the console's.
- The scene call takes a per-view rectangle. `FUN_140078f80`
  (`R_RenderScene(localClientNum, refdef, ...)`) hands the refdef to `FUN_1401d83a0`,
  which reads x, y, width and height from it and scales them into render pixels.
  Only client 0 stores the audio listener position (`if (param_1 == 0)`).
- The view builder `FUN_1401d8ca0` already crops the projection to a sub-window
  (`r_subwindow`: left, right, top, bottom, default 0, 1, 0, 1). That is the
  frustum-crop mechanism a splitscreen view needs.
- The game side already holds two players (co-op): the client array is sized for
  two slots in every mode, and the co-op code executes the second player's
  usercmds from a buffer.
- A few arrays are indexed by local client (stride `0x717c` for per-player
  settings and bindings, `0x54` and `0x88` for others). Their length on PC is
  not known; they may only hold one entry.

### Reading

The renderer can draw a rectangle and crop the frustum, and the game already
simulates two players, so a second view of the world is not far-fetched. The
hard part is the client side: cgame, the client input state (kbuttons, view
angles, `clientActive_t`), the HUD and the weapon viewmodel are all single
instance. Making that two-instance means one of:

1. **State swapping.** Around a second `CG_DrawActiveFrame(1, ...)` call, copy
   the single-instance cg and client state in and out for each local client, and
   feed player 2's usercmds locally (from a second controller) in place of the
   ones co-op would receive. Cheap in bytes (a few MB per swap at most, if the
   state is contiguous) but unknown in reach: any pointer, static or cache that
   is not in the swapped region will leak between players. Best guess is weeks of
   work with a real crash risk. It cannot be validated statically.
2. **A world-only second view** (render the scene again from player 2's
   entity position into the second rectangle). Much smaller, but player 2 would
   have no weapon, no HUD and no cgame effects of their own.

Neither is a small, safe change. Not shown by this pass: whether the console
code path for local client 1 would run correctly if forced, and what the real
size of the client state is.

### Suggested next steps (only if splitscreen stays on the plan)

1. Measure the state: find the writers of the fixed cg and client globals and
   size the region, plus the other per-client arrays (are the `0x717c`, `0x54`
   and `0x88` arrays two entries long?).
2. A cheap live probe, with the user at the PC: set `r_subwindow 0 0.5 0 1` in
   the console during a mission and see whether the view is cropped to the left
   half. That confirms the crop path works on PC.
3. Decide between swapping and world-only before writing any hook.

### Requirement added 2026-12-09 (user): multi-monitor play

Local co-op must support one player per monitor, and ideally four players over
two monitors.

- **Player count.** (User, 2026-12-09: Survival supports 2 players and Multiplayer
  supports 4. The findings below are for `iw5sp.exe` only; `iw5mp.exe` is a
  separate binary and none of this has been checked there.) Everything found in
  the `iw5sp.exe` co-op code is sized for exactly two
  players: the client array has two slots in every mode, the co-op packet
  handlers reject a client number above 1 (`Invalid co-op packet - references
  invalid clientNum`), and the peer table has two entries. Four local players
  would mean raising the engine's player limit in the simulation, not just
  adding views, and is not something this pass found any support for. Treat
  two players as the ceiling for Spec Ops and Survival until shown otherwise.
- **Monitors.** The renderer draws into one D3D9 device and one window. The
  simplest mapping is a borderless window spanning both monitors (a
  custom-resolution override, related to GitHub issue #3), with each player's
  view rectangle covering one monitor. A second swap chain or window per
  monitor would be cleaner but is a bigger change, and mixed refresh rates or
  resolutions would need handling either way. The per-view rectangle in the
  scene call (see above) is what would carry the monitor split.

## Splitscreen check on `iw5mp.exe` (2026-12-09, fourth pass, static only)

Headless Ghidra on the MP analyzed project. Same method as the SP pass. These
are `iw5mp.exe` addresses; none of them are the SP ones.

- **The local-client abstraction is stubbed to exactly one client.**
  `FUN_1400bb8d0()` ("how many local clients are active") returns the constant 1.
  `FUN_1400bb900(i)` ("is local client i active") returns `i < 1`. The same
  `i < 1` stub exists in `iw5sp.exe` (`FUN_14008df40`).
- **The four splitscreen-control commands are no-ops here too.**
  `incnosplitscreencontrol`, `decnosplitscreencontrol`,
  `forcenosplitscreencontrol` and `forcesplitscreencontrol` are registered
  (`FUN_1400bb940`) with the same one-instruction `ret` handler (`0x14001e110`).
- **The engine still treats more than one local client as an error.**
  `FUN_1400d62d0` (the local connect path) calls the client-count stub and, when
  the count is above 1, raises `Too many active clients.  You may be missing a
  "nosplitscreen" in a menu.` With the stub fixed at 1 this can never fire. The
  message shows the original design: several active local clients were legal,
  and menus had to opt out with a "nosplitscreen" tag.
- **Per-client state array is one entry.** The same function scans a client-state
  array in 0x1e0-byte steps from `0x140e1dd81` and stops past `0x140e1df60`, so it
  visits one element. (Read from the loop bounds; not checked against other
  users of the array.)
- **The `splitscreen` dvar is used, but for matchmaking naming.** It is read by
  name in `FUN_1402f0760` (and registered in `FUN_140349f10`) next to
  `onlinegame` to pick a `_splitscreen` playlist or map-rule suffix. It does not
  control local input or views.
- **The view crop exists here too.** `r_subwindow` is consumed by
  `FUN_1401dac30` (MP's view builder, called from `FUN_1401e1ad0` and
  `FUN_1401e2120`).

Reading: MP matches SP. The renderer-side crop and the original local-client
design are still there, and the local-client count has been compiled down to one
by stubs and a one-entry state array. Nothing in this pass shows MP's local-client
limit being 4 (the user states Multiplayer supports four players; that may be the
console feature, but on PC the count is fixed at one in this binary). Not checked
for MP: how large the single-instance client and cgame state is, and the
cgame-frame function that would run per local client.

## State-size measurement on iw5sp.exe (2026-12-09)

Method: `RefHistogramAround.java` (new, `re_notes/ghidra_scripts/`) histograms every code reference
to a data address within -0x80000/+0x100000 of the refdef global `DAT_140534e48`, per 4 KB page.
Static only, no live process.

- `.data` is 0x3f780b4 bytes (about 66 MB), so most of the engine's mutable state is one section.
- References around the refdef are dense in `0x140534000`-`0x140552000` (about 120 KB, 5 clusters of
  100-700 refs each), then almost nothing until `0x140622000`. The dense block is the directly addressed
  part of the client/cgame state (refdef, view, snapshot fields).
- The gap `0x140552000`-`0x140622000` (about 840 KB) has no direct references. That is what a large
  array reached through computed indexes looks like (entity or snapshot arrays), so the true
  single-instance footprint may be near 1 MB, not 120 KB.
- Both are still one instance. Swapping state per local player means copying roughly 0.12-1 MB per
  swap, twice a frame, which is cheap. The risk is not size. It is every pointer into that block held
  elsewhere (render command queue, hooks that cache addresses), and any state that sits outside the block.

Conclusion: state swapping is not ruled out by size. It is a correctness-audit problem. The world-only
second view (render the same world from player 2's camera, no cgame swap) stays the cheaper first
spike. No decision taken; needs a live `r_subwindow` probe to go further.
