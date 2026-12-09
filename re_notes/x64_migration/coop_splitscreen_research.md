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
