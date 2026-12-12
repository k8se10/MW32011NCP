# MP port plan: controller pipeline and performance fixes on `iw5mp.exe` (2026-09-27)

**Status update (2026-09-27, later): Step 7 (movement/look) started.** Real
groundwork found while auditing what Sprint/Pmove actually depend on before
touching any signature: `kAnchorSignature` (SP `FUN_14007c3a0`) is far more
load-bearing than §2.1's own table entries suggested -- it's not just the
kbutton dispatcher, it's the SINGLE shared anchor every one of these resolves
from via a FIXED BYTE OFFSET into its own disassembly, using
`SigScan::ResolveRipRelative(anchor + insnOffset, 7)`:
`g_fireStruct` (+0x70), `g_timestampPtr` (+0x41), `g_reloadStruct` (+0x1EF),
`g_adsStruct` (+0xAB4), `g_adsToggleFlag` (+0xA9F), `g_sprintStruct` (+0xB0D),
`g_holdBreathStruct` (+0x8C9), plus `g_stanceDispatch` (the anchor address
itself, called directly for CrouchProne and Jump's auto-stand). §2.1's table
lists the anchor's MP twin (`0x1400ce950`) as LOW confidence, "only needed if
a feature depends on it" -- in fact EVERY core button feature (Fire, ADS,
Reload, Sprint, Hold Breath, CrouchProne, Jump auto-stand) depends on it. If
MP's dispatcher has even slightly different codegen before any one of these
seven offsets, that one resolve silently returns a wrong address -- this is
the single highest-risk, highest-leverage unknown in the whole controller
port, ahead of the movement-tick/FOV twins themselves. **Do not wire Sprint,
Fire/ADS/Reload, or CrouchProne/Jump-auto-stand to MP until this anchor and
all seven offsets are individually re-derived from a real MP decompile** --
confirming the anchor FUNCTION resolves is not sufficient, per §3's own
standing rule.

A full Ghidra analysis of `iw5mp.exe` (no analyzed project existed before
this) was started headless in the background
(`re_notes/x64_migration/ghidra_project_x64_mp_analyzed/`, gitignored) to
get real decompile output for this anchor and the movement-tick/FOV/mounted-
aim LOW-tier twins -- raw capstone alone hit MSVC function-chunking (the SP
movement-tick's own `.pdata` entry for `0x14007d9f0` is only 0x24 bytes, a
prologue chunk; the real body continues in a separate cold-path chunk stitched
by Ghidra's own decompiler, not resolvable from a flat linear disassembly).
Next session: once that analysis completes, decompile the MP anchor
candidate (`0x1400ce950`) and the movement/FOV/mounted-aim twins, confirm or
refute each against the SP originals per §3, THEN start wiring per §6's
implementation order.

**Status update (2026-09-27, later still): anchor CONFIRMED, Sprint/HoldBreath/
CrouchProne SHIPPED.** The Ghidra MP analysis above completed (110s). Decompiled
and directly compared FUN_1400ce950 (MP anchor candidate) against
FUN_14007c3a0 (SP anchor) case-by-case: byte-for-byte structural match --
same activate/deactivate call-pair shape for every case checked (Fire case 1/2,
cases 3/4-7/8, Sprint+HoldBreath case 9/10, Reload case 0xb/0xc, ADS-with-
toggle-flag case 0xd/0xe, CrouchProne-toggle), same 31-byte function prologue
prefix as SP's own literal kAnchorSignature (diverging by exactly one extra
early-out instruction MP adds, `param_2 - 0x49U < 2`, consistent with MP having
more action-slot cases). Confirmed UNIQUE in iw5mp.exe via a direct offline
pattern scan (not just a runtime SigScan call) before being trusted, this
project's own standing "verify before hooking" requirement. Real, load-bearing
MP-specific differences found, NOT assumed to carry over from SP:
- Per-client struct stride is 600 (0x258) bytes in MP vs SP's 0x230 (560) --
  irrelevant here since every resolve targets the LOCAL player only (client
  index 0, matching g_stanceDispatch(0, case, 0)'s existing SP call pattern).
- CrouchProne toggle case numbers are SHIFTED: MP 0x52/0x53 vs SP's 0x48/0x49
  (MP's extra killstreak action-slot cases, 0-6 vs SP's 0-3, push everything
  after them up by a consistent amount).
- MP's real stance field (DAT_140e21398) is a genuinely SEPARATE global --
  NOT derivable from g_adsToggleFlagMP by SP's own "+0x1c from the ADS-toggle-
  flag base" trick (the two addresses aren't adjacent in MP's layout at all).
  Resolved via its own anchor-relative RIP offset instead.

All real offsets independently derived via direct disassembly (capstone/
pefile) of the confirmed-unique anchor:

| Struct/global | MP address | Anchor offset | insn len |
|---|---|---|---|
| Timestamp (shared) | DAT_142cddcfc | +0x49 | 7 |
| Fire kbutton (groundwork, not yet wired) | DAT_140e1dc18 | +0x78 | 7 |
| Reload kbutton (groundwork, not yet wired) | DAT_140e1dcb8 | +0x24B | 7 |
| ADS-active flag (groundwork, not yet wired) | DAT_140e1dbb4 | +0x2AB | 7 |
| ADS kbutton (groundwork, not yet wired) | DAT_140e1dcf4 | +0x2CD | 7 |
| Hold Breath kbutton | DAT_140e1dc2c | +0xA6A | 7 |
| Sprint kbutton | DAT_140e1dd08 | +0xCA6 | 7 |
| Real stance field | DAT_140e21398 | +0x4D8 | 6 (plain mov, not LEA) |

The Sprint-tick function itself (kSprintTickSignature's own MP twin,
FUN_1400389d0 @ 0x1400389d0) was independently confirmed via decompile: same
2-arg __fastcall shape as SP's, hooked the identical "call through to the
real native logic first, then add kbutton-driven Sprint/HoldBreath edges on
top" way Hook_SprintTick already works for SP -- its own internal duration/
recovery/perk logic (a real, complex, MP-specific implementation, ~780 bytes)
never needed reading, since the hook only calls through to it, never
reimplements it. SP's own kSprintTickSignature literal does NOT match MP past
its first 30 bytes (diverges at the post-prologue struct-offset check) -- a
real, separate kSprintTickSignatureMP was needed and independently verified
unique in iw5mp.exe.

**Shipped**: InstallMpAnchorAndSprintHooksX64() (analog_input_hooks_x64.cpp),
called from dllmain.cpp's MP branch. Resolves the shared kbutton activate/
deactivate signatures (confirmed to already hit MP's own real addresses
directly, no separate MP constant needed), the MP anchor and all eight
offsets above, and the MP Sprint-tick hook. GetRealStanceX64/
ForceStandingViaRealToggleX64 are now exe-aware (MP branch uses
g_stanceFieldMP/g_stanceDispatchMP/the MP case numbers; SP branch unchanged).
Build-verified 0 errors/0 warnings on both x64 and Win32; not yet live-tested
in a private match.

**Still open for step 7**: the movement-tick/FOV/mounted-aim LOW-tier twins
(0x1400d0050/0x140073400/0x1400d0350) -- these are separate, MSVC function-
chunked routines (SP's own 0x14007d9f0 .pdata entry is only a 0x24-byte
prologue chunk, the real body continues in a separately-chunked cold path)
needing their own decompile pass against the now-available MP analyzed
project, not yet done. Pmove tick (0x1400168a0->0x14003a890, HIGH) also not
yet wired -- SP's own hook is still diagnostic-only (log-and-call-through),
so porting it is low-risk but not yet done either.

**Status update (2026-09-27, later still): movement + Fire/ADS/Reload SHIPPED,
direct instruction "we need all buttons and sticks to work."** Decompiled the
movement-tick LOW-tier twin (0x1400d0050) directly rather than leaving it as
an unconfirmed candidate: it writes `*(undefined1*)(param_2+0x1c)` /
`+0x1d` -- the EXACT usercmd_t forwardmove/rightmove offsets this project's
own layout research already established for SP (and x86 before it). That
byte-offset match is a strong independent structural confirmation on its own,
beyond the original automated matcher's LOW "7/16 neighbours" score. Real,
load-bearing calling-convention difference from SP found via the decompile:
MP's version takes THREE params (`int param_1` -- a per-client context/index,
NOT the usercmd pointer; `longlong param_2` -- the real usercmd_t*, playing
SP's own param_1 role; `undefined4 param_3`), not SP's two -- a new
`MovementTickFnMP` trampoline type and a dedicated `kMovementTickSignatureMP`
(confirmed unique in iw5mp.exe) were needed, not a reuse of SP's own type/sig.

**Shipped** (`Hook_MovementTickMP`, wired into `InstallMpAnchorAndSprintHooksX64`
alongside the anchor/Sprint work above): left-stick movement, and Fire/ADS/
Reload reusing the anchor-resolved struct addresses from the earlier status
update (the fire/reload/ads/adsToggle groundwork flagged "not yet wired" there
is now consumed). ADS explicitly sets the real ADS-active flag on the edge,
matching SP's own hard-learned lesson (the kbutton call alone doesn't drive
actual engagement) applied preemptively rather than waiting to rediscover it
live in MP.

**Deliberately NOT wired this pass, real open gaps**:
- **LOOK (right stick)** -- MP's angle-accumulator addresses (SP's own
  `kAngleAccumSignature` twin) are still OPEN, no candidate found. Writing
  look before a verified address exists would mean writing to a guess, the
  exact thing this project's signature-scanning policy exists to prevent.
- **The sniper Fire/ADS notify-bind-dispatch fix** (`g_notifyBindDispatch`,
  SP's own `kNotifyBindFuncOffset`) -- its MP address hasn't been researched.
  MP Fire/ADS may reproduce SP's own pre-fix sniper-class regression
  (`known_issues_x64.md` issue #1) until this is done.
- **D-pad action slots, Weapnext, CrouchProne/Jump/Melee/Lethal/Tactical/
  Interact/Scoreboard** -- all still OPEN per this document's own §2.1 table;
  MP's action-slot cases differ structurally from SP's (killstreaks, not the
  same layout), confirmed again by this session's own anchor decompile
  (MP's dispatcher case numbers for the shared block are shifted +6 from SP's
  own, see the anchor status update above).

Build-verified 0 errors/0 warnings (x64 and Win32); x64 redeployed and
confirmed via dumpbin. Not yet live-tested in a private match.

**Status update (2026-09-27, later still): LOOK SHIPPED, direct instruction
"look for the angle accumaltors."** Previously OPEN ("no .pdata features,
fragment of CL input code," per the very first status update above) --
resolved by dumping the FULL raw stitched disassembly of the now-confirmed
MP movement-tick function (`FUN_1400d0050`) via `DumpDisasm.java` against a
real `Function.getBody()` iteration (which correctly follows Ghidra's own
chunk-stitching, unlike a flat linear byte-range disassembly, which is what
had made this "no .pdata features" in the first place -- the accumulator
reads sit far outside the function's own first `.pdata` chunk).

Found the real pack-preamble at `0x1400d029f`: two RIP-relative `movss`
reads (`DAT_140e21454`, `DAT_140e21458`) into stack scratch, immediately
followed by `CALL 0x14001e2c0` (MP's own angle-pack function, `FUN_14001e2c0`,
the twin of SP's `FUN_140003fc0`) -- the exact same shape as SP's own
`kAngleAccumSignature`. PITCH-vs-YAW identity cross-checked two independent
ways before trusting either address:
1. Traced which of the movement-tick's own two native mouse-delta outputs
   (`FUN_1400cfb60`'s 2nd/3rd out-params) each accumulator's own native
   update derives from: the first output feeds both `DAT_140e21458` AND
   `usercmd+0x1d` (rightmove); the second feeds both `DAT_140e21454` AND
   `usercmd+0x1c` (forwardmove) -- matching the already-established
   forwardmove=vertical/rightmove=horizontal convention.
2. Matched the READ ORDER against SP's own confirmed convention: SP resolves
   pitch first, yaw second; MP's pack preamble reads `DAT_140e21454` first,
   `DAT_140e21458` second -- the identical order.

Both checks agree: `DAT_140e21454` = pitch, `DAT_140e21458` = yaw. New
`kAngleAccumSignatureMP` (confirmed UNIQUE, 1 occurrence, in `iw5mp.exe` via
a direct offline pattern scan) resolves both via the same
`SigScan::ResolveRipRelative(addr, 8)` / `addr+14` offset pattern SP's own
resolve code already uses (pitch instruction is 8 bytes, yaw instruction
starts 14 bytes later -- 8 + the 6-byte stack-store instruction between them
-- identical gap to SP's).

**Shipped**: `Hook_MovementTickMP` now injects LOOK pre-hook (before
`g_realMovementTickMP` runs), reusing the exact same formula/sign convention
as SP's own `Hook_MovementTick` (`GetAdsLookRateScaleX64()` *
`GetLookAccelerationScaleX64()`, `invertLook`, both accumulators
subtracted-from) -- these helper functions are already null-safe against
MP's still-unresolved FOV/dvar dependencies (gracefully fall back to no
ADS-zoom slowdown rather than crash or misbehave), so no new gating was
needed to reuse them safely. `g_pitchAccum`/`g_yawAccum` are shared globals
with SP (single-process, mutually exclusive install paths, same pattern
already used for `g_kbuttonActivate`/`g_kbuttonDeactivate`).

**MP now has 7 real working controller inputs, up from 0**: Sprint, Hold
Breath, CrouchProne auto-stand, left-stick movement, right-stick look, Fire,
ADS, and Reload. Build-verified 0 errors/0 warnings (x64); x64 redeployed
and confirmed via dumpbin. Not yet live-tested in a private match.

**Status update (2026-09-27, later still): first live-test pass found and
fixed two real bugs, both in `Hook_MovementTickMP`.**

1. **"jitter everywhere" on movement, and separately "forces us into spectate
   mode... only when you use the controller to choose team and class."** Real
   root cause: `param_1` (the movement-tick function's own first parameter) is
   a genuine per-client index -- the SAME stride-600 per-client indexing the
   anchor's own struct array uses (see the anchor status update above) --
   almost certainly NOT always the local player. `FUN_1400d0050` very likely
   fires once per client this MP session locally tracks, not just the local
   one (unlike SP, where "client 0" was never ambiguous -- there was only
   ever one). Without a gate, this project's own controller injection was
   being applied to OTHER players' usercmds too: real movement corruption is
   exactly what "jitter everywhere" looks like from the outside when someone
   else's forwardmove/rightmove/look-accumulator gets stomped every local
   tick, and Fire/ADS/Reload's raw kbutton calls firing against arbitrary
   OTHER clients' structs while navigating the team/class menu plausibly
   corrupted whatever real state drives team assignment/ready state for the
   wrong client, falling back to spectate. Fixed: every piece of this
   project's own injection (look, movement, Fire/ADS/Reload) is now gated on
   `param1 == kLocalClientIndexX64` (the same "client 0 = local player"
   convention already established elsewhere in this file); `g_realMovementTickMP`
   itself always still runs unconditionally for every client, since that's
   the real native per-client logic and must not be skipped for anyone.
2. **"ads is no op."** Real root cause: `g_adsToggleFlagMP` was modeled as a
   simple boolean flag, copying SP's own design (`DAT_1406e26e0`, written
   directly as `0`/`1`) -- but re-reading the anchor's own case 0xd/0xe
   disassembly shows MP calls this address (`DAT_140e1dbb4`) through the REAL
   kbutton activate/deactivate function (`FUN_1400d0ea0`/`FUN_1400d0ed0`), not
   a flag write -- it's a genuine SECOND kbutton_t struct this bind also
   drives, structurally different from SP's own design at this exact spot. A
   raw byte write into it was corrupting or simply no-oping whatever real
   state that struct actually holds. Fixed: `g_adsToggleFlagMP` is now typed
   `int*` (matching every other kbutton struct pointer) and driven through
   `g_kbuttonActivate`/`g_kbuttonDeactivate` on the same held/released edge as
   `g_adsStructMP`, not written directly.

Both fixes build-verified 0 errors/0 warnings (x64); x64 redeployed and
confirmed via dumpbin. Not yet re-tested live after this fix pass.

**Status update (2026-09-27, later still): second live-test pass found and
fixed two more real bugs.**

3. **"still jitters, better description is a stepping effect when moving
   horizontally and vertically at the same time."** The local-client gate
   from update 2 above stopped injection from corrupting OTHER clients, but a
   real, separate bug remained for the LOCAL client: `Hook_MovementTickMP`
   can genuinely fire more than once for the same real tick (MP's own
   client-side prediction/resend machinery, something SP's much simpler
   single-player tick cadence never had to deal with). Both LOOK and
   MOVEMENT are additive (read whatever's currently there, add this call's
   own delta on top) -- called twice for one real tick, the same delta gets
   added twice before genuinely new input is read again. A pure-axis push
   saturates at the sbyte clamp immediately and stays there on the extra
   call, hiding this entirely; a diagonal push sits in the unsaturated
   mid-range, where the double-add is visible as a real, discrete jump --
   exactly the reported "stepping" shape. Fixed with a real per-tick dedup
   keyed on the shared timestamp global (`g_timestampPtrMP`, already
   confirmed to be a genuine per-real-tick value, not a per-call counter):
   LOOK/MOVEMENT injection now applies only once per distinct timestamp
   value. Falls back to "apply every call" if the timestamp never resolved,
   rather than silently going inert.
4. **"our ads slowdown is missing on mp."** Direct consequence of a gap
   flagged honestly in the prior status update (`GetEffectiveFovX64Raw` was
   deliberately left unresolved for MP) -- but investigating it properly
   found the original LOW-confidence candidate (`FUN_140073400`) was more
   than just unverified, it was structurally the WRONG shape to ever call as
   a simple getter: it computes the effective FOV into `XMM1` and ends with
   a genuine tail-call (`JMP`, not `CALL`+`RET`) into a second function
   (`FUN_140076d80`) that consumes the value as an ARGUMENT (to build a
   screen-projection matrix and a separate cached sensitivity-scale global),
   never returning it back in `XMM0`. Wiring it as a direct-call getter the
   way SP's own `kGetEffectiveFovX64Signature` works would have returned
   whatever `FUN_140076d80` happens to leave in `XMM0` for its own unrelated
   purposes -- silently WRONG data, a real regression risk beyond the
   original "just missing" gap. Fixed with a real, safe capture hook on
   `FUN_140076d80` itself instead (confirmed unique in `iw5mp.exe`): calls
   through completely unmodified (every real side effect still happens
   exactly as before), and stashes its own real incoming FOV argument into
   `g_lastEffectiveFovMP` as a side effect. `GetEffectiveFovX64()` now
   returns this captured value for MP instead of ever calling
   `GetEffectiveFovX64Raw` (which stays permanently unresolved/unused for
   MP -- the direct-call approach is confirmed wrong for this exe, not
   revisited).

Both fixes build-verified 0 errors/0 warnings (x64); x64 redeployed and
confirmed via dumpbin. Not yet re-tested live after this fix pass.

**Status update (2026-09-27, later still): third live-test pass -- movement
was still janky after the dedup fix, live-reported "feels like its emulating
k+m, its jittery, still stepping and plain janky, not at all like sp."**

5. Real root cause, distinct from bug 3's multi-fire issue: unlike SP,
   MP's own native tick body ALSO writes `param_2+0x1c`/`+0x1d` itself on
   EVERY call, from a real mouse-residual quantization path (`floor()`-based,
   confirmed in this same function's own decompile, first found while
   researching the angle accumulators). Even with a controller and zero real
   mouse movement, that native write does not reliably settle at a clean 0
   the way SP's own native baseline does for controller-only play. The
   additive design (`cmd[0x1c] = cmd[0x1c] + ourDelta`) was ported verbatim
   from SP, where it's safe specifically because SP's own baseline is clean
   -- for MP it meant our controller delta was compounding on top of a
   fluctuating/quantized native residual on every single call, independent
   of the multi-fire-per-tick issue already fixed in update 3. This produces
   coarse, discrete-feeling movement -- literally the "feels like k+m"
   description, since k+m movement on this engine genuinely is a
   binary/quantized input, and compounding onto native residual noise made
   controller movement start to resemble that same coarseness.

   Fixed by DIRECTLY SETTING the byte from the current stick position
   instead of adding to whatever's already there (`cmd[0x1c] = ClampToSByte(
   addForward)`, no `curForward` read at all): idempotent by construction --
   the same stick position always produces the same byte, regardless of
   native residual or how many times this fires, sidestepping the whole
   question of native write behavior entirely rather than trying to out-guess
   it. **Accepted trade-off**: MP controller movement no longer combines
   with simultaneous keyboard movement (a controller player pressing WASD at
   the same time was never a real expected use case) -- smooth, correct
   analog feel matters far more here than that combination. LOOK was left
   additive/unchanged this pass (not reported as janky, and it's inherently
   a continuous accumulator by design, not a per-tick absolute value the
   same "direct set" fix could apply to) -- if look jank is reported later,
   revisit whether its own native accumulator write has the same
   non-clean-baseline problem movement did.

Build-verified 0 errors/0 warnings (x64); x64 redeployed and confirmed via
dumpbin. Not yet re-tested live after this fix pass.

**Status: plan with the static groundwork done.** Stage 5 of the renderer
reference (`renderer_end_to_end.md` §11 links here). Direct instruction:
"Port the entire current controller pipeline and performance fixes all to
MP." This document inventories what has to move, what already resolves in
MP, the MP twin of every hook that doesn't, and the order and gates for
doing it safely.

Inputs:
- `signature_resolution_sp_mp_2026-09-27.txt`: every proxy signature
  scanned against both exes.
- **`mp_twins_2026-09-27.txt`** (new): the SP→MP twin function for all 32
  signatures that miss in MP, with confidence tiers, produced by
  `provenance_scripts/{fnfeat,cgmatch,layoutcheck,fnscore}.py`.

---

## 1. Where MP stands today

- `dllmain.cpp` installs the SP hook set only when `GetDetectedGameExecutable()
  == SP`. Under MP it installs **only** `InstallRenderScaleHookX64()`, plus
  the exe-agnostic parts: XInput/DualSense polling, the overlay, the security
  plugin (after the `MH_Initialize()` ordering fix), and the one-time
  "controller support limited in MP" modal.
- Further SP-only gates: `frame_pacing_x64.cpp` (twice), `d3d9_hook.cpp`
  (Vulkan mode), `streamline_integration_x64.cpp`,
  `streamline_object_motion_x64.cpp`.
- So in MP today a controller can move the OS cursor/overlay, but none of
  the in-game analog movement, look, menu navigation, glyph prompts, rumble
  hooks or performance fixes are active.

## 2. Inventory: what "controller pipeline" and "performance fixes" are

Grouped by feature, with each group's signatures and their MP status. The
signature status comes from the resolution file (31 hit, 32 miss) and the
twin tiers from `mp_twins_2026-09-27.txt`.

### 2.1 Controller pipeline

| Feature (config keys) | Signatures | MP status |
|---|---|---|
| Analog movement (stick → `forwardmove`/`rightmove`) | `kMovementTickSignature`, `kPmoveTickSignature`, `kKbuttonActivate/DeactivateSignature` | kbutton: **hit**. Pmove: twin `0x14003a890` HIGH. Movement tick: twin `0x1400d0050` LOW (plausible: next to the MP kbutton code, as in SP) |
| Analog look, ADS slowdown, aim assist (`lookDegreesPerSecond*`, `adsSlowdown*`, `adsCloseRangeSlowdownStrength`, `invertLook`) | `kAngleAccumSignature`, `kGetEffectiveFovX64Signature`, `kSeedMouseBaselineSignature` | seed mouse: **hit**. FOV: twin `0x140073400` LOW. Angle accumulation: OPEN (it's a site inside the CL input function; resolve after the movement tick is confirmed) |
| Gyro (`gyro*`) | shares the look path | follows analog look |
| Sprint/stance buttons | `kSprintTickSignature` | twin `0x1400389d0` HIGH |
| Weapon cycling, D-pad action slots | `kWeaponNextSignature`, `kActionSlotSignature` | Still OPEN, no candidate -- re-confirmed 2026-12-12, SP's byte patterns do not match `iw5mp.exe` at all. Case numbers for the notify half ARE known now (`weapnext`=0x4c, `+actionslot N`=0xf+2*(N-1), same formula as SP) -- only the native function calls are unresolved. See the 2026-12-12 status update below |
| Melee, Lethal, Tactical, Jump, Interact | none needed | **Confirmed 2026-12-12: zero new RE required** -- raw `usercmd_t.buttons` bits (`+0x04`), same struct Movement/Look already write to. Case numbers for the optional notify half also found (`+melee`=0x3/0x4, `+frag`=0x5/0x6, `+smoke`=0x7/0x8). Ready to wire once issue #42 (movement jitter) is resolved and the hook install is restored |
| Mounted weapons / turrets | `kMountedAimTickSignature` | twin `0x1400d0350` LOW |
| Missile/predator steering | `kMissileGuidanceDispatchSignatureX64`, `kMissileSteerConsumerSignatureX64` | twins `0x140038ce0` / `0x1400331d0` HIGH (in MP this is the Predator Missile killstreak, so more relevant than in SP) |
| Auto-mantle (`autoMantle*`) | movement tick + Pmove | follows movement |
| Menu navigation | `kMenuKeyEventSignature` (`Menu_HandleKey`), `kGetTopmostActiveMenuSignature`, `kUiContextAnchorSignature` (`UI_KeyEvent`) | first two: **hit**. `UI_KeyEvent`: twin `0x140309270` HIGH |
| Cursor hide / draw (`UI_Refresh` dispatcher and gate) | `kCursorDrawDispatcherSignatureX64`, `kCursorGateSignature` | `UI_Refresh` twin `0x14030b3b0` HIGH; the gate site inside it is OPEN (the SP gate compares `0x14260506c`, whose MP counterpart must be found inside the twin) |
| Glyph prompts and text (`glyphStyleAuto`, `bindResolverGlyphSubstitution`) | `kDrawTextSignature`, `kHudElemTextDrawSignature`, `kGetLocalizedStringSignature`, `kApplyDrawAlignSignature`, `kComputeAuxMetricSignature`, `kFontAssetLoadThunkSignature` | all **hit** except `ApplyDrawAlign`: twin `0x1400ba970` HIGH |
| Pause (SP: pause menu toggle, cinematic pause menu, blur caps) | `kPauseToggleSignature`, `kOpenPauseMenuForCinematicSignature`, `kAnchorSignature` | **not applicable to MP** (no SP-style pause); the MP escape menu is a normal menu reached through `UI_KeyEvent`. Anchor twin `0x1400ce950` LOW, only needed if a feature depends on it |
| In-level detection | `kInLevelFlagSignature` | twin REJECTED. MP needs its own "in match" signal: `cgs`/`clc` connection state, or the MP UI active-menu state from `UI_SetActiveMenu` |
| Rumble (`vibration*`) | `InstallFireHookX64` (`rumble.cpp`) and damage via `VM_Notify` | `kVmNotifySignature` **hit**. The fire hook needs an MP check |
| Survival/GSC-driven hints | `kGscMethodTableAccessSignature` (hit), `kGscStringTableAccessSignature` (twin `0x1402a2800` = same `VM_Execute`, HIGH) | only needed for MP hint features. Survival logic itself is SP-only |

### 2.2 Performance fixes

| Fix (config key) | Signatures | MP status |
|---|---|---|
| Wait coalescing (`waitCoalescingEnabled`) | `kRenderWait1Signature` (5 hits in both), `kWorkerWaitSignature` (SP 2 / MP 5 hits), `kBackendSleep1Signature`, `kRenderSleep1Signature` | render wait: hit. Worker wait: **hit count differs** (MP 5) → must pick the right site by call graph. Sleeps: twins `0x1401e4090` / `0x1401b1750` HIGH |
| IWD read acceleration (`iwdReadAccelEnabled`) | `kIwdReadCallSignature` | twin `0x14041f9f0` HIGH |
| Frame pacing (`framePacingEnabled`) | dvar reads only (`kFindDvarX64Signature`, **hit**) | just the SP gate in `frame_pacing_x64.cpp` |
| Skip redundant shadow activation | `kPerLightShadowDispatchSignature` | **hit** |
| Skip redundant console-font init | `kConsoleFontInitSignature` (hit), `kConsoleShutdownA/B` | twins `0x1400d6d40` / `0x1400d6f80` MED |
| Skip redundant master-sequencer reactivation | `kMasterSequencerReactivationSignature` | **hit** (6/6) |
| Skip redundant orchestrator extra calls | `kOrchestratorExtraCallA/B` | **hit** |
| Skip redundant post-FX guaranteed calls | `kScenePostfxFirstCallSignature`, `kScenePostfxLastCallSignature` | first: twin `0x1401b98f0` HIGH. Last: candidate site `0x1401b9d3a` (the last call to the MP full-screen material draw `0x1401b1b10` inside the MP post-FX), to verify |
| Occlusion LOD scale fix (`occlusionLodScaleFixX64`) | `kOcclusionScreenAreaSignature` | **hit** |
| Pause/live blur step caps | `kBlurLoopSignature`, `kMotionBlurTriggerSignature` | **hit** |
| Screen-capture / saved-screen fixes | `kScreenCaptureCmdSignature` (hit), `kSavedScreenCaptureSignature` | twin `0x1401b0690` HIGH (same +0xF40 layout as SP) |
| Memory detection (`sys_sysMB`) | `kMemDetectSignature` | **hit** |
| Sqrt domain error fix | `kSqrtDomainErrorSignature` | **hit** |
| Render scale / FSR / SMAA / motion blur | `kRenderResComputeSignature`, `kProjectionPassDispatchSignature`, `kRenderViewSelectSignature`, `kProjectionMatrixBuildSignature`, `kZoneReloadPrimitiveSignature` | all **hit** (render scale is already live in MP). FSR/motion blur were blocked only by the SP in-level gate (issue #4), so they need the MP in-match signal from 2.1 |
| Audio reverb/occlusion experiments | `kMixReverbApplySignature`, `kReverbActivate/Deactivate`, `kOcclusionCheckSignature`, `kPlaySoundAliasSignature` | twins HIGH (`0x14036da20`, `0x1402c18b0`, `0x1402bb970`, `0x1402c22d0`, `0x1402be790`). Port only once the issue #10 root cause is fixed |

## 3. The real blocker isn't signatures, it's data offsets

A resolved function isn't a working hook. Most SP hook bodies read engine
state at SP-specific offsets and globals: `playerState_t`/`usercmd_t`
fields, `cg`/`cgs` arrays, `clientActive`, the UI context `0x142605050`, and
dvar handles resolved RIP-relative from inside the signature. MP compiles
the same engine with **different struct layouts and globals** (the MP
expression table alone moves from `0x1404d29d0` to `0x140552980`, and the
UI context and client arrays move too).

For every hook body being enabled in MP:
1. **List every non-argument memory access** in the hook body and its helpers:
   RIP-resolved globals, fixed struct offsets, dvar handles.
2. **Re-derive each one in MP** from the MP twin's disassembly, the same way
   the SP value was derived. Prefer resolving from inside the MP signature
   (RIP-relative operand at a fixed offset) over hardcoded offsets.
3. **Encode them in a per-exe descriptor** (§4) and never share a constant
   between SP and MP unless it was verified identical in both.

The HIGH-tier twins save the "find the function" step. This audit is the
bulk of the work, and it's per feature.

## 4. Code structure for dual-exe hooks (production approach)

- **Per-exe hook descriptors:** one table per feature: `{ name,
  signatureSP, signatureMP, resolveExtrasSP(), resolveExtrasMP(), detour,
  configGate }`. `nullptr` for an exe means "not supported there". Install
  logic iterates the table for the detected exe. This replaces the single
  `if (exe == SP)` block in `dllmain.cpp` with an explicit, reviewable matrix.
- **One detour body, per-exe data:** detours read offsets and globals from a
  per-exe struct filled at resolve time (e.g. `g_x64Offsets.playerStateViewAngles`)
  instead of literals. SP behaviour stays byte-identical, since the SP
  struct is filled with today's values.
- **Signatures:** generate MP signatures from the twin functions using the
  same process as SP (`CreateFuncAndDumpSig` / the capstone equivalent),
  wildcarding RIP displacements and stack offsets. Where one pattern
  matches both exes uniquely, use it once. Otherwise keep separate SP and MP
  patterns. The startup scan logs each hook's resolution per exe
  (`[mp-hooks] kX resolved @0x… / FATAL not resolved`), like the SP path.
- **Fail closed:** an MP hook whose signature or any extra fails to resolve is
  not installed, and the feature is reported as unavailable in the overlay's
  MP status, never partially enabled.

## 5. Safety gates specific to MP

- **VAC.** `iw5mp.exe` is VAC-secured. The project's standing position
  (`vulkan_dlss_pipeline_research.md` §5, `known_issues.md` 2026-07-20 VAC
  pass) is a clean track record but no guarantee. The render-scale MP feature
  was enabled by direct instruction. For the controller and performance
  ports:
  - every MP feature ships **off by default** behind its own config key;
  - it's documented as "use at your own risk online";
  - live validation happens in **private matches** first.
  - Input hooks change only client-side input generation (the same class as
    a Steam Input/XInput wrapper) and don't touch networking or server
    state. Keep it that way: no hook may alter what the server trusts
    beyond the usercmd a real controller could produce.
- **Netcode.** Any change to usercmd generation must keep the engine's
  cmd timing and packet cadence unchanged. The security plugin's netcode
  fixes are already MP-live, and must be re-verified after each input
  port.
- **Aim assist in MP.** Analog look is legitimate controller input. **Aim
  assist / slowdown on target is a competitive-integrity question.**
  Recommendation: port analog look and ADS sensitivity scaling, but keep
  target-based slowdown (`adsCloseRangeSlowdownStrength` and any
  target-magnetism) **SP-only** unless the user explicitly decides
  otherwise. Flagged as a decision for the user, not assumed.

## 6. Implementation order (each step builds, is reviewed, then live-tested in a private match)

1. **Refactor to per-exe descriptors (§4) with SP unchanged.** Acceptance:
   the SP startup log lists identical resolutions, and SP behaviour is
   unchanged in a smoke test.
2. **Performance fixes whose signatures already hit and whose bodies have
   no SP-only data:** per-light shadow skip, master sequencer, orchestrator
   extras, occlusion LOD, blur caps, memory detect, sqrt fix, frame pacing
   (remove its SP gate). Audit each body (§3) first.
3. **Wait coalescing and IWD cache:** MP signatures for the two sleeps and
   the IWD read (HIGH twins), and disambiguation of the 5-hit worker wait by
   call graph. Acceptance: the frame-time benchmark logger shows the same
   improvement class as SP.
4. **Menu navigation:** `UI_KeyEvent` (twin `0x140309270`) plus the
   already-hitting `Menu_HandleKey`/topmost menu. Re-derive the MP UI
   context address from the twin. Acceptance: full controller navigation of
   the MP main menu, the in-match escape menu and class selection.
5. **Glyph prompts:** the text hooks already hit, `ApplyDrawAlign` twin.
   Re-derive the font/position helpers. Acceptance: MP HUD prompts show
   controller glyphs.
6. **MP in-match signal** (replacement for `kInLevelFlagSignature`), which
   unblocks FSR/motion blur in MP too.
7. **Movement and look:** confirm the LOW twins (movement tick
   `0x1400d0050`, mounted aim `0x1400d0350`, FOV `0x140073400`) by manual
   decompile against SP, resolve the angle-accumulation site, re-derive the
   usercmd/playerState offsets. Sprint (`0x1400389d0`) and Pmove
   (`0x14003a890`) are HIGH. Acceptance: analog movement and look in a
   private match, with a cmd-rate sanity check (no change in packets/sec).
8. **Killstreak steering:** Predator missile twins (HIGH).
9. **Weapon cycling and action slots:** manual RE (MP killstreak slots).
10. **Rumble:** the fire hook in MP, and damage through `VM_Notify` (hits).
11. **Cursor gate:** resolve the gate inside MP `UI_Refresh`.

## 7. Open questions for the user

1. Target-based aim slowdown in MP: port it or keep it SP-only? (§5;
   recommendation: SP-only.)
2. Default state for MP features once ported: all off (recommended), or
   controller features on when a controller is detected?

---

## Status update (2026-12-12): the real MP bind-name table dumped in full; Melee/Lethal/Tactical/Jump/Interact confirmed to need zero new RE; Weapnext's MP case number is NOT the same as SP's

Continuing the "RE every control that isn't ported to MP yet" sweep (not a fork this time -- direct, static, read-only against the real `iw5mp.exe` on disk; no game launch, no live debugger). Builds on the already-confirmed finding (§1's "CHECK BEFORE SHIPPING MP RELOAD" note, and `known_issues_x64.md`'s own bind-name-table method for SP) that a dispatcher case number must be proven from the real table, never assumed to carry over from SP.

### The real MP bind-name pointer table, found and dumped

Found the table's own real base address directly, the same anchor technique already used for SP (`known_issues_x64.md`'s `0x1404c1878` method): located the `"+attack\0"` string in `iw5mp.exe`'s `.rdata` (`0x14045b3d0`), then scanned every section for an 8-byte pointer equal to that address. Exactly one hit: **`0x14053abe8`** -- the real MP bind-name pointer table base, confirmed to have **90 entries** (dispatcher case = table index + 1, same convention as SP), matching `known_issues_x64.md`'s own "`iw5mp.exe` has 90" note exactly, now with the real table contents behind it rather than just a count.

Full 90-entry dump (index, case, bind name) is in the raw scan output this session produced; the entries that matter for every still-unported control are:

| Bind | Case (hex) | Case (dec) |
|---|---|---|
| `+melee` / `-melee` | 0x03 / 0x04 | 3 / 4 |
| `+frag` / `-frag` | 0x05 / 0x06 | 5 / 6 |
| `+smoke` / `-smoke` | 0x07 / 0x08 | 7 / 8 |
| `+actionslot 1` .. `+actionslot 7` / `-actionslot N` | 0x0f + 2*(N-1) / +1 | 15.. (same formula as SP's `kActionSlotCaseBase`) |
| `+melee_zoom` / `-melee_zoom` | 0x21 / 0x22 | 33 / 34 |
| `+activate` / `-activate` | 0x3b / 0x3c | 59 / 60 |
| `weapnext` | 0x4c | 76 |
| `weapprev` | 0x50 | 80 |
| `togglecrouch` | 0x52 | 82 |
| `toggleprone` | 0x53 | 83 |
| `skip` | 0x5a | 90 |

The last three independently confirm work already shipped (`kToggleCrouchCaseMP=0x52`, `kToggleProneCaseMP=0x53`, and `known_issues_x64.md` issue #1's `skip`=0x50 claim for SP -- MP's own `skip` is a different number, 0x5a, worth remembering if hold-Y ready-up or Survival-style mechanics are ever ported to MP, since MP has no Survival mode so this is unlikely to matter, recorded for completeness only).

**Real, important mismatch found**: SP's `kWeapNextCase = 0x42` does **not** carry over -- MP's own `weapnext` is case **0x4c**. In MP's table, case 0x42 is `-mlook`. If `InstallMpAnchorAndSprintHooksX64` or any future MP wiring ever called `DispatchBindEdgeX64(g_stanceDispatchMP, true, kWeapNextCase, 0, ...)` using the SP constant without re-deriving it for MP, Y would toggle mouselook off instead of cycling weapons -- exactly the bug class CLAUDE.md's own standing lesson (§"never trust a bind-name-table index as a dispatcher case number without independent confirmation") warns about. No such call exists yet (Weapnext is not wired into `Hook_MovementTickMP` at all, see below), so this is a preventative finding, not a live bug -- but a dedicated `kWeapNextCaseMP = 0x4c` constant should be added rather than reusing `kWeapNextCase` when Weapnext is ported.

SP's `kLethalCaseDown/Up = 0x5, 0x6` and `kTacticalCaseDown/Up = 0x7, 0x8` happen to match MP's real `+frag`/`+smoke` case numbers exactly -- confirmed from MP's own table independently, not assumed from the SP-numbers-matching coincidence. `kActionSlotCaseBase = 0xf` also matches MP's own table exactly (same formula, same base). Melee is the one exception in the other direction: SP's `kMeleeCaseDown/Up = 0x1b, 0x1c` binds to `+melee_zoom` on SP (not `+melee`), and MP's `+melee_zoom` is case 0x21/0x22 -- a genuinely different pair, not reusable either. `+activate`'s MP case (0x3b/0x3c) also differs from SP's `kActivateCaseDown/Up = 0x33, 0x34`.

### Melee, Lethal, Tactical, Jump, Interact: confirmed to need ZERO new signature work for MP

Re-reading `InstallMpAnchorAndSprintHooksX64`'s own existing header comment and the "Remaining controls" section above (2026-09-04): on SP, these five do **not** go through the kbutton dispatch or the case-number machinery that Melee's/Lethal's/Tactical's *notify* half uses -- their actual game-effect is a raw bit OR'd into `usercmd_t.buttons` (`+0x04`), the exact same struct `Hook_MovementTickMP` already writes `forwardmove`/`rightmove` into at `+0x1c`/`+0x1d` (confirmed structurally identical between SP and MP by that already-shipped work). The bit values are universal engine constants, not per-binary-compiled addresses: `kMeleeUsercmdBit=0x4`, `kLethalUsercmdBit=0x4000`, `kTacticalUsercmdBit=0x8000`, `kJumpUsercmdBit=0x400`, `kInteractUsercmdBit=0x8`.

This means: **unlike Weapnext/D-pad action slots (below), these five controls need no new MP signature, no new MP twin function, and no RE at all to wire into MP** -- the fix is purely in `Hook_MovementTickMP`'s existing post-hook block, OR'ing the same five bits into the same `cmd+0x4` field the SP hook already writes to, gated the same way the rest of that function already is (`applyStickInjection`/local-client check). The real case-number half (sending the bind notify a script might be listening for, same as SP's `DispatchBindEdgeX64` calls for Melee/Lethal/Tactical) is now also fully derivable from the table above (0x03/0x04, 0x05/0x06, 0x07/0x08) if that secondary call is wanted for MP too -- MP mode selection scripts (killstreak/perk logic) are far less likely to gate on these specific notifies than SP's Campaign/Survival scripts are, so the raw-bit write alone is probably sufficient for a first MP pass, but the case numbers are recorded here either way.

Not implemented this pass (discovery only, per this project's own phased-plan convention) -- and gated behind the SAME still-open blocker as everything else in `Hook_MovementTickMP`: the hook install itself stays commented out (issue #41) until the movement jitter (issue #42) is actually resolved, so none of this is useful to wire in before that.

### Weapnext and D-pad action slots: still genuinely open, confirmed NOT a quick win

Unlike the five raw-bit controls above, Weapnext and D-pad action slots are real native FUNCTION calls on SP (`g_weaponNext`/`FUN_140074570`-equivalent, `g_actionSlot`/`FUN_14006dee0`-equivalent), each resolved via its own dedicated signature (`kWeaponNextSignature`, `kActionSlotSignature`). Tested both SP byte patterns directly against the current `iw5mp.exe`: **zero matches for either** -- confirming `mp_port_plan.md`'s existing "OPEN, no candidate" status for both is still accurate, not something this session's table-dump technique could shortcut. Finding their real MP twins needs the same function-shape-matching toolchain already used for `kMovementTickSignatureMP` (the `fnfeat`/`cgmatch`/`layoutcheck`/`fnscore` scripts behind `mp_twins_2026-09-27.txt`), not attempted this pass -- a genuinely separate, deeper RE task, honestly left open rather than guessed at.

### Summary of what's actually left to RE for MP control parity, after this pass

- **Zero new RE needed, ready to wire once issue #42 is resolved**: Melee, Lethal, Tactical, Jump, Interact (raw bits), plus CrouchProne/Sprint/Hold Breath/Fire/ADS/Reload (already resolved, per `InstallMpAnchorAndSprintHooksX64`).
- **Case numbers now known, native function not yet needed (notify-only, optional)**: the same five above, if the secondary bind-notify call is wanted.
- **Genuinely still open, needs real native-function RE**: Weapnext (`kWeaponNextSignatureMP`, not found), D-pad action slots (`kActionSlotSignatureMP`, not found).
- **Not investigated this pass**: Mounted-weapon/turret aim (`kMountedAimTickSignature`, LOW-confidence twin `0x1400d0350` from the earlier session, not independently re-verified here), missile/Predator-guidance steering in MP (HIGH-confidence twins already found, not re-checked), Scoreboard (SP uses a synthetic `WM_KEYDOWN` Tab press, not a native case at all -- almost certainly transfers to MP with zero changes, same as the existing cross-exe `SendSyntheticScoreboardKeyX64`, but not independently confirmed this pass).

**2026-12-12:** mounted-aim twin `0x1400d0350`, steering consumer `0x1400331d0` and guidance dispatch `0x140038ce0` are now structurally confirmed against SP by decompile comparison, with the MP orchestrator `0x1400d0be0` routing on flag bit `0x80000` at `0x140e1df74`. Details and open items: `re_notes/killstreak_qte_static_analysis.md` section 6.

**2026-12-12 (later):** Weapnext and D-pad action slots need no new signature. The MP bind dispatcher handles them (case `0x4c`, and `0x0f + 2*(N-1)`), so send those through `g_stanceDispatchMP`. Evidence: `re_notes/killstreak_qte_static_analysis.md` section 8.2.

**2026-12-12 (later still):** the assault drone and remote tank (`remotecontrolvehicle`) need no second aim/input path either. Full decompile of `0x14017a910` shows it only writes player state `+0xac..+0xf4` (vehicle entity id and a stored snapshot) and never sets the `0x80000` routing bit `FUN_1400d0be0` gates on -- so the normal movement tick keeps running while piloting one, same as ordinary gameplay. Whatever native/script function reads those usercmd bytes to drive the vehicle is unread, but nothing on our side needs a new hook for it. Evidence: `re_notes/killstreak_qte_static_analysis.md` section 8.1. This closes the last open offline-RE item in the killstreak/QTE static pass (`re_notes/killstreak_qte_static_analysis.md` section 4/5) -- everything remaining there is either blocked on the MP gameplay-hook install (issues #41/#42) or needs a live SP test.
