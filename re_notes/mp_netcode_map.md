# MW3 (2011) Multiplayer netcode map — usercmd pipeline, pack/unpack, movement verdict

**Status:** Static RE, 2027-01-02. Pure static analysis — the game was not launched, no
live debugger, no network capture. Everything below was read in the analyzed x64 Ghidra
project for the current retail `iw5mp.exe` (build dated 2026-09-03, the x64 recompile),
cross-checked against `iw5mp_server.exe`. Companion to `mp_controller_map.md` (issue #42/#421)
and `iw5mp_x64.md`; this document is the authoritative one for the **network wire encoding**.

How to read the claims:

- **(confirmed)** read directly in the binary this pass (decompile + raw disassembly + byte search).
- **(carried)** taken from prior project RE (`iw5mp_x64.md`/`mp_controller_map.md`) and re-checked where noted.
- **(inferred)** a reasoned conclusion not directly proven — flagged explicitly every time.

Addresses are for re-finding only; never hardcode them (this binary was recompiled once
already, 2026-09-03, which moved everything). Byte **signatures** are given for the load-bearing
functions. All offsets are file-static RVAs in the current build.

---

## 0. Headline findings

1. **The "four bits" movement theory is CONFIRMED, exactly.** The client quantizes each
   movement axis to three states and transmits them as a **4-bit field**; the server/host
   rebuilds `forwardmove`/`rightmove` as exactly **{+127, 0, -127}**. No analog magnitude
   can survive the wire, for our mod or for the game's own code. (§4, §5, §6.)

2. **There is no real dedicated server any more.** `iw5mp_server.exe` is a ~3.4 KB **dummy
   stub** — its `WinMain` does nothing but pop a `MessageBoxW` ("The Local Dedicated Server
   function for MW3 is temporarily disabled.") and return. The x64 recompile shipped no server
   logic in it at all. All server-side netcode lives inside `iw5mp.exe` and runs in the
   listen-server **host** role. (§7.)

3. **View angles are 16-bit on the wire** — plenty of precision. Stick *look/aim* can be as
   smooth as single-player; only stick *movement* is hard-quantized. (§5, §6.)

---

## 1. usercmd_t struct layout (x64 MP, confirmed)

The struct is copied as 0x28+ bytes in the unpack prologue (two `movups` of 0x10 + one
`movsd` of 8 = bytes 0x00..0x27), and the command ring stride is **0x2C** (0xB dwords).
Field meanings come from the pack/unpack field accesses plus the client movement writer.

| Offset | dword idx | Size | Field | Notes |
|---|---|---|---|---|
| +0x00 | [0] | 4 | serverTime | delta-coded against previous cmd / absolute |
| +0x04 | [1] | 4 | buttons | 28-bit bitfield on wire + 1 header bit (bit 0 split out) |
| +0x08 | [2] | 4 | viewangle A (yaw) | **wire: 16-bit** (compared as `short`, written/read as short) |
| +0x0c | [3] | 4 | viewangle B (pitch) | **wire: 16-bit** |
| +0x10 | [4] | 4 | weapon index | wire: 16-bit |
| +0x14 | [5] | 4 | offhand/equipment | wire: 24-bit |
| +0x18 | [6] | 4 | weapon/attachment | wire: 24-bit (read masked to 16) |
| +0x1c | [7] lo | 1 | **forwardmove** (signed char) | local analog byte; wire: 4-bit descriptor → {±127,0} |
| +0x1d | — | 1 | **rightmove** (signed char) | same |
| +0x1e | — | 2 | aux short | wire: 16-bit, gated by buttons bit 0x8000000 |
| +0x20 | [8] lo | 2 | aux angle/selector short | wire: 11-bit, gated by buttons bit 0x4 |
| +0x22 | — | 1 | aux byte | wire: 8-bit, gated by buttons bit 0x4 |
| +0x23 | — | 1 | vehicle/turret byte | wire: 8-bit, gated by buttons bit 0x10000 |
| +0x24 | [9] lo | 1 | vehicle/turret byte | gated by buttons bit 0x10000 |
| +0x25 | — | 1 | vehicle/turret byte | gated by buttons bit 0x10000 |
| +0x26 | — | 1 | vehicle/turret byte | gated by buttons bit 0x100000 |
| +0x27 | — | 1 | vehicle/turret byte | gated by buttons bit 0x100000 |
| +0x28 | [10] lo | 1 | vehicle/turret byte | gated by buttons bit 0x100000 |
| +0x29 | — | 1 | vehicle/turret byte | gated by buttons bit 0x100000 |
| +0x2a | — | 1 | vehicle/turret byte | gated by buttons bit 0x100000 |

Notes:
- +0x08/+0x0c are the only angle fields sent **unconditionally** every command, so they are the
  authoritative look/aim angles the server reads. Which axis is pitch vs yaw is not separated
  here (both 16-bit, same treatment). (inferred: they are viewangles, from "always sent + changes
  every frame + 16-bit + short-compared".)
- **Open/unreconciled (carried):** the client movement writer `FUN_1400d0050` folds its yaw/pitch
  accumulators into +0x20/+0x22, and `FUN_1400d0350` writes angle bytes at +0x26..+0x2a — but
  the *wire* only carries +0x08/+0x0c unconditionally. How +0x08/+0x0c get populated from the
  accumulators was not fully traced this pass. It does not change the wire verdict.

---

## 2. The two netcode endpoints (confirmed)

| Role | Function | Signature (unique, 1 match each in `iw5mp.exe`) |
|---|---|---|
| **PACK** — write-delta one usercmd into the outgoing bitstream (client→server) | `FUN_140289200` | `48 89 5C 24 10 48 89 6C 24 18 48 89 74 24 20 57 41 54 41 56 48 83 EC 30` |
| **UNPACK** — read-delta one usercmd from the bitstream (server/host reads client) | `FUN_140288690` | `48 89 5C 24 18 48 89 6C 24 20 56 57 41 56 48 83 EC 20 41 0F 10 00 49 8B F9 4D 8B F0 8B EA 48 8B F1 41 0F 11 01` |

Both take `(msg, key, fromCmd*, toCmd*)`: the previous usercmd is the delta baseline, the
current one is the value. Confirmed by the unpack prologue copying `from` → `to` wholesale
before reading deltas, and by both functions recomputing the movement descriptor from the
`from` cmd as the baseline.

**Direction confirmed by callers:**
- PACK is called only from `FUN_1400d0790`, which contains the literal string
  **"Overflow compressed msg buf in CL_WritePacket()"** → this is **CL_WritePacket** (the client
  send path). It loops over up to **32** backlogged usercmds (`cmdCount` capped at 0x20) and
  packs each delta-against-previous from the command ring at `&DAT_140e21460 + (seq & 0x7f)*0x2C`.
- UNPACK is called only from `FUN_1402ade70` (4 callers), the server-side per-client command
  reader: it indexes a large per-client (`client_t`) struct (command-sequence head/tail at
  dword 0x83a2/0x83a3, guard `0x7f < head-tail`, command ring at +0x2a2 stride 0x102 dwords),
  reads `cmdCount` then that many delta usercmds. This is SV_ReadClientMessage's clc_move handler.

---

## 3. Bitstream primitives (confirmed by reading each)

| Function | Role | Evidence |
|---|---|---|
| `FUN_140286120(msg,val,n)` | **MSG_WriteBits** (n bits) | masks `val & ~(-1<<n)`, bit-packs n bits |
| `FUN_140285760(msg,n)` | **MSG_ReadBits** (n bits) | same mask, reads n bits |
| `FUN_1400671a0(msg)` | **MSG_ReadBit** (the per-field "changed?" flag) | reads 1 bit, returns `bit>>shift & 1` |
| `FUN_1402860c0` / `FUN_140286080` | write "changed"=1 / "unchanged"=0 flag bit | paired with every delta field |
| `FUN_1402863f0(msg,v)` / `FUN_140285ca0(msg)` | **MSG_WriteShort / ReadShort** (16-bit) | writes/reads exactly 2 bytes |
| `FUN_140286300` / `FUN_1402877b0` | byte write / delta-byte read | 8-bit vehicle fields |
| `FUN_1402863c0` / `FUN_140285be0` | 32-bit write / read | serverTime, acks, eye-position |
| `FUN_140287750(msg,key,old,n)` | read n-bit delta field | used with n = 0xB, 8, 0x10 |
| `FUN_140289140` / `FUN_1402891a0` | delta writers for the 4-bit move descriptor / 16-bit angles | |
| `FUN_1403170f0` | **ClampChar** (int → signed byte, sat [-128,127]) | client stores analog move byte via this |

---

## 4. PACK: per-field encoding (client → wire) — confirmed

Delta scheme: for each field a 1-bit "changed" flag, then the value only if changed. The whole
command ends with a 3-bit tier code ({1,7}=identical-to-previous, 5=partial, etc.). Per field:

| Field | Encoding on wire |
|---|---|
| serverTime [0] | 8-bit delta vs previous if < 0x100, else full 32-bit |
| **move descriptor** (forward+right) | **4 bits** — see §5 |
| buttons [1] | `buttons >> 1` as **28 bits** (0x1C); bit 0 carried as a separate header bit |
| viewangle A/B [2]/[3] | **16 bits** each (MSG_WriteShort), changed-flag gated |
| weapon [4] | 16 bits |
| [5] | 24 bits (0x18) |
| [6] | 24 bits (0x18) |
| aux short [8] (+0x20) | **11 bits** (0xB), only if `buttons & 0x4` |
| aux byte +0x22 | 8 bits, only if `buttons & 0x4` |
| aux short +0x1e | 16 bits, only if `buttons & 0x8000000` |
| vehicle bytes +0x23,+0x24,+0x25 | 8 bits each, only if `buttons & 0x10000` |
| vehicle bytes +0x26,+0x27,+0x28,+0x29,+0x2a | 8 bits each, only if `buttons & 0x100000` |

The raw `forwardmove`/`rightmove` bytes (+0x1c/+0x1d) are **never written to the wire** — only
the derived 4-bit descriptor is.

---

## 5. The movement descriptor — exact logic (the key to issue #421)

**PACK** derives a 4-bit code from the current cmd's two move bytes (`fm` = +0x1c, `rm` = +0x1d,
both signed), thresholding at **±10**:

- forward axis → a 2-bit sub-value in bits 0..1:
  - `fm >= 11` → `1` (forward)
  - `-10 <= fm <= 10` → `0` (neutral / deadzone)
  - `fm <= -11` → `2` (back)
- right axis → two independent flag bits:
  - `rm >= 11` → set bit 2 (right)
  - `rm <= -11` → set bit 3 (left)
  - else → neither

So the 4-bit code = `[bit1 bit0]=forward-enum, bit2=right, bit3=left`. It carries 3 forward
states × 3 right states = **8 directions + neutral, full magnitude only**. The wire deadzone is
**|value| ≤ 10 out of 127 ≈ 8.7%** (matches the controller-map "on from ~9% of stick").

**UNPACK** reads that 4-bit code (`MSG_ReadBits(msg,4)`, XOR-delta against the descriptor recomputed
from the previous cmd) and reconstructs the bytes:

- `bit0` set → `forwardmove = 0x7F = +127`
- else `bit1` set → `forwardmove = 0x81 = -127`; else → `0`
- `bit2` set → `rightmove = +127`; else `bit3` set → `-127`; else → `0`

### Minor correction to the prior wording
The controller map described this as "four bits: forward, back, left, right, each on or off."
That is functionally right but slightly imprecise: the **forward** axis is a 2-bit enum
(neutral/fwd/back), while only the **right** axis uses two independent on/off bits. Net behaviour
is identical — 8 directions at full tilt, no analog.

---

## 6. Movement verdict (issue #421)

**Can true analog left-stick reach the server? No — it is architecturally impossible without
modifying every participant's binary.**

- Whatever value the client stores in `forwardmove`/`rightmove` (the client *does* store a full
  signed-byte analog value there locally, via `ClampChar` in `FUN_1400d0050`), PACK collapses it
  to 3 states per axis, and UNPACK rebuilds it as exactly `{+127, 0, -127}`. No intermediate
  magnitude exists on the wire, at any step.
- The server's Pmove then scales ±127 exactly as it scales a keyboard key — there is no
  magnitude left to recover. So the server only ever simulates full-speed-or-nothing per axis.

**This is the exact mechanism behind the "stepping/jitter" (issue #42).** Our hook wrote the raw
analog value into +0x1c/+0x1d. The client's own **local prediction** then moves at the analog
speed (e.g. half tilt = half speed), while the authoritative host moves at full ±127 — so the
position is corrected every frame. Keyboard never shows this because keyboard already writes ±127.

**What good MP controller movement takes (no new protocol, no server patch):** drive the move
bytes to **full tilt (±127) from 8 discrete stick sectors** (with a little hysteresis at sector
borders), matching exactly what the server will reconstruct, so local prediction and server agree
and the jitter disappears. Analog *feel* for movement is simply unobtainable in MP; analog *look*
is fine (16-bit angles). This is consistent with the fix already proposed in `mp_controller_map.md`
step 2, now proven at the wire level rather than inferred.

The listen-server **host** runs the identical `FUN_140288690` unpack, so a host player's own
sent commands are quantized the same way (the host both sends via CL_WritePacket and reads via
the SV path; inferred for the host's own local commands, but the code path is shared).

---

## 7. Connection / snapshot / reliable flow (high level — for NCP Live)

Enough to see what NCP Live must stand in for; not a security audit (that is the NSP project's
`vulnerability_research.md`, which mapped the x86 OOB dispatcher).

**Outgoing client packet — CL_WritePacket (`FUN_1400d0790`), confirmed structure:**
1. Connectionless/header: server id + the last two server **message sequence / reliable acks**
   (`DAT_1410e29c0`/`c4`, 32-bit each).
2. **Reliable commands**: a loop emitting `WriteBits(2,3)` (a clc opcode) + 32-bit sequence +
   the command string, for each un-acked reliable command (clc_clientCommand-equivalent).
3. **Movement block**: a 3-bit opcode, a **byte cmdCount** (≤ 32), then `cmdCount` delta usercmds
   via PACK (§2/§4), delta-chained (first vs a null/old baseline, each next vs the previous).
4. Eye/view-origin fields + an optional block (3 extra 32-bit fields gated by a flag), then a
   3-bit EOF opcode (`WriteBits(3,3)`). Overflow guarded ("...in CL_WritePacket()").

**Incoming on the server/host — `FUN_1402ade70`:** reads cmdCount, guards the per-client
command ring (`0x7f < head-tail` → drop), reads each delta usercmd via UNPACK into the ring
(stride 0x102 dwords per client slot), then eye-position + optional fields.

**3-bit opcode tiers** seen: `{1,7}` = command identical to previous (no payload), `5` = full
delta, `2` = reliable-command marker, `3` = end. (inferred opcode roles from structure; not
matched to named clc_* constants — IW5 renumbered them vs stock Q3.)

**Handshake (getchallenge/connect) and the snapshot *read* side (svc_snapshot/svc_gamestate) were
NOT freshly traced this pass.** The connectionless/OOB command dispatcher and the handshake are
documented for the (now-removed) x86 server in the NSP `vulnerability_research.md`; the x64
client's OOB dispatcher and key/command executors are in `iw5mp_x64.md` §4. NCP Live, to act as
the lobby/matchmaking/host-introduction layer, must reproduce the connectionless handshake and
host assignment — but the in-match wire format (this document) is unchanged and runs peer↔host
over the existing netchan regardless of how players are introduced.

---

## 8. Client-host vs dedicated-server differences

**There is effectively one code path, not two.** Because:

- `iw5mp_server.exe` (the "3 Dedicated Server" exe) is a **dummy**: x64, 117 KB, PDB path
  `...dummy_serverdReleaseiw5mp_server.pdb`, `.text` is ~3.4 KB, imports only
  USER32/CRT/KERNEL32. `WinMain` (at its `imgbase+0x1000`) calls `MessageBoxW(NULL, <text>, <caption>, 0x10)`
  where the text is *"The Local Dedicated Server function for MW3 is temporarily disabled."*, then
  returns 0. No sockets, no Steam, no game logic. (confirmed: disasm + strings + PDB path.)
- So all server-side netcode (the SV_ReadClientMessage / UNPACK path in §2) lives in `iw5mp.exe`
  and only ever runs in the **listen-server host** role. This matches the game's real
  P2P/host-migration model (CLAUDE.md, NSP notes). A host and a remote client run the *same*
  binary and the *same* pack/unpack; the only divergence is role selection (the `dedicated` /
  host state), not a different wire format. (inferred for the "same format" claim from the shared
  code; the host's own-command path was not separately traced.)

**Consequence:** the cross-corroboration the task asked for (client vs dedicated server) collapses
to a single binary — there is no second implementation to diff. The pack (client send) and unpack
(host receive) are two halves of the same `iw5mp.exe`, and they agree byte-for-byte on the 4-bit
move descriptor and the ±127 reconstruction (§5).

---

## 9. Signatures (re-find, never hardcode)

| What | Function | Signature |
|---|---|---|
| PACK / MSG_WriteDeltaUsercmd | `FUN_140289200` | `48 89 5C 24 10 48 89 6C 24 18 48 89 74 24 20 57 41 54 41 56 48 83 EC 30` |
| UNPACK / MSG_ReadDeltaUsercmd | `FUN_140288690` | `48 89 5C 24 18 48 89 6C 24 20 56 57 41 56 48 83 EC 20 41 0F 10 00 49 8B F9 4D 8B F0 8B EA 48 8B F1 41 0F 11 01` |

Both verified to match exactly once in the current `iw5mp.exe`. The move-writer
(`FUN_1400d0050`), CL_WritePacket (`FUN_1400d0790`) and the bind dispatcher already have
project signatures (`kMovementTickSignatureMP` etc., `mp_controller_map.md`). A hook to
influence movement should be on the **move writer** (where +0x1c/+0x1d are produced), not on
pack/unpack — changing pack/unpack cannot add information the server will act on (§6).

---

## 10. Open questions / needs live test

- [ ] **(live)** Confirm the 8-sector / full-tilt movement scheme removes the jitter, and tune the
      sector boundaries + hysteresis. The wire proves ±127 is the only useful value; feel is live-only.
- [ ] **(static, open)** Reconcile how +0x08/+0x0c (the wire viewangles) are populated vs the
      +0x20/+0x22 and +0x26..+0x2a angle writes in `FUN_1400d0050`/`FUN_1400d0350`. Does not affect
      the movement verdict.
- [ ] **(static, not done this pass)** The handshake (getchallenge/connect) and the snapshot/
      gamestate **read** side (svc_*), needed to fully scope what NCP Live reproduces. §7 covers the
      send side and high-level receive only.
- [ ] **(inferred)** That the listen-server host quantizes its *own* local commands through the
      same unpack — code path is shared but the host's own-command flow wasn't traced end to end.
- [ ] **(inferred)** Exact clc_* opcode identities for the 3-bit tier codes {1,2,3,5,7}.
- [ ] **(live)** Whether anything downstream of UNPACK on the server re-derives speed from a source
      other than `forwardmove`/`rightmove` (none seen statically; Pmove uses the ±127 byte).
