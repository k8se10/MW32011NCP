# Multiplayer VAC risk assessment — per-feature-category synthesis, and the real parity question (2026-12-12)

Direct question this document answers: **given everything this project has already
found about VAC across individual investigations, is there a structural reason
Multiplayer (`iw5mp.exe`) could never reach Singleplayer/Survival (`iw5sp.exe`)-level
feature parity, or is the gap purely a matter of doing the remaining RE/testing work?**

This is a synthesis of existing, already-cited research — `CLAUDE.md`'s own VAC
sections (the 2026-07-20 correction and research arc, the 2026-08-21/2026-12-08 MP
scope decisions, the 2026-09-16 GSC reversal), `re_notes/known_issues.md` issue #33
(the deepest single VAC research thread in this project, multiple forks/passes),
`re_notes/gsc_interaction_risk_assessment.md`, `re_notes/x64_migration/mp_port_plan.md`
§5, `re_notes/x64_migration/vulkan_dlss_pipeline_research.md` §5, and
`security/re_notes/vulnerability_research.md` §3/`security/SECURITY.md`. No new RE or
web research beyond what's cited was needed — this project has already done the
primary research; what was missing was a single document putting every feature
category side by side against it. **No independent new facts are asserted here that
aren't already sourced to one of the documents above** — this is deliberately a
synthesis pass, not a fresh investigation, per this project's own "Defensive, Not
Offensive," no-speculation documentation convention.

**Scope note on "VAC" as used throughout**: `iw5mp.exe` has two independent systems
in play — Valve's VAC (signature-based, usermode-only, confirmed active) and
Demonware's own `bdAntiCheat` (a separate, older, less-understood challenge-response
system, also present in `iw5sp.exe` and gated on "network state == 2," i.e. an active
online session — see issue #33's own dedicated sub-investigation). Both are
considered below where relevant; "VAC" alone is used loosely in most of this
project's own prior research to mean "the online-anti-cheat exposure of `iw5mp.exe`
generally," and this document follows that convention while flagging the two
systems explicitly where the distinction matters.

---

## 1. The one fact every category below inherits: the risk axis is SURFACE, not FEATURE

This project's own existing cross-surface risk matrix (`known_issues.md` issue #33,
"Full cross-surface risk matrix," 2026-07-20) already established the single most
load-bearing fact for this whole question, and every category assessed below is a
restatement of it in a specific feature's terms, not a new finding:

| Surface | Risk tier | Why |
|---|---|---|
| Solo offline Campaign | Near-zero | Valve's own partner docs: VAC "does nothing for single player games." |
| Survival/Spec-Ops online co-op | Low (near solo, not near MP) | MW3's own Steam Community FAQ: a VAC-banned account can still play "Campaign and Spec Ops... with no restrictions" — VAC's enforcement doesn't reach this mode at all, not just lightly. |
| MP, retail matchmaking (host or client) | Real, non-theoretical, confirmed active | VAC is confirmed active and automatic here; host-vs-client role gives no risk reduction (VAC cares whether the code runs on your machine, not your P2P role). |

**This means the honest unit of risk in this project is never "a feature," it's
"a feature running on `iw5mp.exe` specifically."** A feature that is zero-risk on
`iw5sp.exe` does not inherit that zero-risk status just by being ported to
`iw5mp.exe` — each port is a new exposure, not a formality. This is why every
category below is scored independently for MP even where it's already shipped
risk-free on SP.

A second, cross-cutting fact, from the same research and independently corroborated
by `vulkan_dlss_pipeline_research.md` §5: **ban-wave delay is real (~3-4 weeks
typical, Valve's own deliberate design to prevent correlation)**, and VAC re-scans
repeatedly through a session, not just at connect. This means **a clean short-term
track record is weak evidence**, and that weakness compounds for every category that
hasn't individually had a comparable multi-month MP track record — most of the
categories below have had none, since most are either SP-only today or not yet built
at all.

---

## 2. Feature-category assessment

### 2.1 Core input remapping (XInput → `usercmd_t`/`kbutton_t` writes)

**Already shipped on MP, already has the deepest real-world track record of any
category in this project.** Writes real values into real input structures, never
reads live gameplay-entity memory — this project's own foundational technique, and
the one with the clearest documented precedent (x360ce's multi-year clean VAC record
on a near-identical "DLL swap via normal search order" technique; RTSS/OBS/MSI
Afterburner hooking the identical D3D entry points via Microsoft Detours at massive
scale with no bans). Per CLAUDE.md's 2026-12-08 entry, this has been live on MP since
v0.0.3-x64 (Sprint/Hold Breath/auto-stand) and v0.0.3 (menu navigation) with no
reported ban in approximately three months per one user account's own report — a
real, if small and single-account, data point (`known_issues.md` issue #33, ninth
pass).

**The one honest caveat this project's own research already surfaces and must not be
dropped**: the decisive ENB-vs-ReShade finding (issue #33, same thread) places this
exact technique closer to ENB's risk category (direct `usercmd_t`/`kbutton_t` struct
writes into live engine state) than ReShade's (visual-buffers-only, no proven ban
history). The clean track record is real evidence about THIS game's specific,
likely-stale VAC signature set — not evidence the underlying technique sits in a
low-risk category by design. Both facts are true together and the DLSS research doc
(§5) already states this correction explicitly; it applies identically here.

**Risk tier for MP: Low, with real (if time-limited) precedent.** No structural
reason this can't be fully at parity with SP — it already functionally is. This is
the one category where the honest answer is "mostly RE/testing work remaining," not
"structurally capped."

### 2.2 Analog look/movement/sprint/stance via native kbutton/dispatcher calls

Same underlying technique as 2.1, but MP's own port status (per
`mp_port_plan.md` and `known_issues_x64.md` issues #41/#42) is genuinely incomplete
as of 2026-12-12: `InstallMpAnchorAndSprintHooksX64()`'s install call has been
commented out since 2026-09-27 over movement "stepping" jitter (issue #41), with a
promising but unconfirmed new lead (issue #42) about the per-tick dedup logic
dropping genuinely distinct cmds. The same session immediately preceding this
document found Melee/Lethal/Tactical/Jump/Interact need **zero new RE** for MP (raw
`usercmd_t.buttons` bits, identical struct to Movement/Look — `mp_port_plan.md`'s
2026-12-12 status update), while Weapnext and D-pad action slots remain genuinely
unresolved (SP's byte signatures don't transfer to MP at all, and MP's own real
bind-name table gives different dispatcher case numbers for several binds, e.g.
`weapnext` = 0x4c on MP vs. 0x42 on SP).

**This is squarely a "remaining RE/testing work" gap, not a VAC-structural one.**
`mp_port_plan.md` §5 already states the right standing safety gate explicitly:
"Input hooks change only client-side input generation (the same class as a Steam
Input/XInput wrapper) and don't touch networking or server state... no hook may
alter what the server trusts beyond the usercmd a real controller could produce."
That constraint is satisfiable for every control in this category — nothing about
Weapnext or D-pad action slots requires reading entity memory or sending anything
the server wouldn't accept from a real controller. The blocker is purely that the
addresses/case numbers haven't been found yet.

**One sub-item flagged by the project's own `mp_port_plan.md` §5 as a real, separate
decision, not a technical blocker**: target-based ADS slowdown/magnetism
(`adsCloseRangeSlowdownStrength` and any future target-magnetism-style mechanic) is
explicitly recommended SP-only "unless the user explicitly decides otherwise" — this
is a competitive-integrity question, not a VAC-detection one (the removed aim-assist
feature's own closure was about reading live entity/aim-target memory specifically;
analog look/ADS sensitivity scaling that doesn't read entity data is a different,
lower-risk mechanism and is already fine to port). This item is explicitly NOT
closed by this document — it stays a standing, flagged decision point for the user,
unchanged from `mp_port_plan.md`'s own framing.

**Risk tier for MP: Low** (same technique class as 2.1). **Parity blocker: pure
RE/engineering work (two unresolved bind cases, one jitter bug), not VAC.**

### 2.3 Visual-enhancement suite (render scale, FSR sharpening, motion blur, forced AF/shadows/lighting, curved surfaces, depth-aware dust)

**Already partially on MP by direct precedent.** `InternalRenderScalePercent` was
explicitly extended to MP on 2026-09-23 by direct user instruction — the first real
case of a visual-enhancement feature being actively greenlit for MP specifically,
after independently re-verifying its hook signature against `iw5mp.exe` with a clean
match and confirming its own hook body has no SP-only dependency. Motion blur and FSR
stay SP-only not because of VAC, but because their required in-level safety gate
(the lesson paid for twice already, issues #103/#104 on the x86 line — shipping
without all three proven-necessary gates crashes/hangs) has **zero signature matches
under `iw5mp.exe`** — a pure RE gap, not a risk-policy one.

These features do not read gameplay-entity memory, do not alter what the server
trusts, and operate entirely within the rendering pipeline — structurally the
ReShade category (visual-only), not the ENB/input-remapping category. **This is the
single cleanest category in this whole assessment from a VAC-risk-by-technique
standpoint.**

**Risk tier for MP: Low**, and in fact lower by technique than category 2.1/2.2
(pure rendering-pipeline writes, not live input-structure writes). **Parity blocker:
finding the missing MP-side safety-gate signatures for motion blur/FSR; render scale
is already there.** No structural VAC reason this category can't reach full parity.

### 2.4 DXVK/Vulkan (`GraphicsApi=Vulkan`) + DLSS/Streamline

**This is the one category with the most thorough, dedicated, and sobering VAC
research in this entire project** (`vulkan_dlss_pipeline_research.md` §5) — and the
one place the project's own research explicitly identified a **new, categorically
different** risk axis, not a graduated version of an old one.

The key distinction, already reasoned through in that document and not repeated
freshly here: every other category in this document still loads the real, genuine
system `d3d9.dll` and only redirects specific vtable slots or installs code-cave
detours — the module's own on-disk identity, as VAC would observe it, stays the
real one. `GraphicsApi=Vulkan` substitutes the `d3d9.dll` module itself for DXVK's
own, structurally different implementation — "the `d3d9.dll` itself would no longer
be the real one at all." DXVK's own maintainers (PR #4223, cited directly in that
doc) explicitly decline to extend the Steam Deck/Proton safety precedent to native
Windows use: "On Windows, you are still using at your own risk... Some games may
simply refuse to launch when DLL replacement is detected. Others may allow it at
first, but posteriorly kick or ban the user mid-match." This is a real, primary-
source statement from the people who best understand DXVK's own detectability, not
an inference.

**This is already correctly implemented as SP-only, by direct instruction
(2026-09-23), with two independent, redundant enforcement points** — not a
placeholder gate, a real one, confirmed build-verified. The project's own stated
reasoning for the gate is exactly right and doesn't need revision here: it keeps
this feature off the one surface (MP) where VAC or `bdAntiCheat` can act on
anything, while SP accumulates its own track record first.

DLSS/Streamline inherits this gate entirely (it's Vulkan-only, SP-only, and not yet
even build-verified as of the last recorded status) — no separate MP consideration
exists yet because the prerequisite (Vulkan mode itself on MP) hasn't been decided.

**Risk tier for MP: not yet assessed for MP specifically, and should not be — this
is explicitly flagged in the source research as needing "its own explicit, separate
decision and acknowledgment step... not covered by extending the existing
MP-controller-input opt-in policy automatically."** This is the one category in this
document where the right answer today is genuinely "don't extend to MP without a
fresh, dedicated decision," not "just needs more RE." **This is a real, if not
necessarily permanent, structural caution** — distinguishable from the aim-assist
exclusion (which is permanent-by-policy) because DXVK's own stance is "detection
risk, not a guarantee of detection," and SP's own future track record could someday
inform a dedicated MP decision the way the input-remapping track record did for 2.1.
It should not be read as foreclosed the way aim-assist is; it should be read as
genuinely gated pending its own decision, which is exactly what the source document
already says.

**Real-world precedent check, added 2026-12-12 (direct instruction: "we should look
if people have used dxvk on mw3... and if vac history with it"), genuinely new
evidence not in the source document above — doesn't overturn 2.4's own "needs its
own dedicated decision" conclusion, but meaningfully informs it.** Web research
found:

- **Every Linux/Steam Deck player of a D3D9 game, including this one, already runs
  through DXVK by default** — Valve's Proton compatibility layer uses DXVK as its
  own D3D9-to-Vulkan translation for any D3D9 title, not a niche choice. This is
  the same real-world precedent already cited for the input-remapping categories
  (2.1/2.2's "hardware input device" analogy) but for the rendering layer
  specifically: it is not a hypothetical risk category with zero real-world mileage,
  it is the DEFAULT path for an entire platform Valve itself ships.
- **MW3 (2011) itself, Steam appid `42680`, has real, multiple, independent
  community reports of players running its actual online Multiplayer through Proton
  (and therefore DXVK) successfully** — ProtonDB rates the title "Silver" overall
  (most players need workarounds for something, not necessarily MP-specific) but
  carries individual reports rating online play "Excellent" on recent Proton/
  Proton-GE builds, including one that explicitly describes playing MP with a
  friend "perfectly." **No report found, across this search, of a VAC ban tied to
  Proton/DXVK use on this specific title** — the only anti-cheat-related Steam
  Community finding was the already-known, unrelated fact that an account
  VAC-banned for any reason permanently loses MW3 MP access, not a new ban caused
  by Proton/DXVK itself.
- **GamingOnLinux's own VAC-compatibility tracker lists Counter-Strike 2 — a
  VAC-secured, actively-maintained, far higher-profile title than MW3 (2011) —
  as working under Proton (and therefore DXVK) with VAC active**, with no
  confirmed ban history tied to that combination.
- **The one anti-cheat engine with an actual, confirmed, documented ban history
  tied to DXVK specifically is EA's own anti-cheat (Battlefield V, reported January
  2020), not VAC.** EA's system reportedly signature-detected DXVK's own D3D DLLs
  directly. No equivalent VAC-specific case was found in this search, for any
  title — consistent with, not contradicting, this project's own prior research
  that VAC's signatures are real but comparatively stale/narrow for this engine
  generation (CLAUDE.md's 2026-07-20 correction).
- **One real caution worth carrying forward**: a single anecdotal CS2 report
  (Bazzite/Proton-GE) describes VAC warning about "modified files" when using a
  community Proton-GE build specifically, even after a file-integrity verify,
  while the OFFICIAL Proton build caused no such warning. If this generalizes, it
  suggests the specific DXVK BUILD/PROVENANCE matters (official/stock vs. a
  community or custom fork) more than the DXVK technique itself — directly
  relevant to this project's own `MW32011DXVK` fork, which is neither the stock
  vendored binary this mod already ships nor an off-the-shelf Proton build, and is
  exactly the kind of "custom fork" this one anecdotal report's distinction would
  flag. Not independently confirmed, not treated as established fact — recorded as
  a real, specific lead for the eventual MP decision, not as a reason to delay it
  indefinitely.

**Net effect on the verdict**: this is genuine, real-world, non-hypothetical
evidence that the underlying TECHNIQUE (D3D9-to-Vulkan translation reaching a
VAC-secured game's actual netcode-adjacent rendering path) has a long, large-scale,
apparently clean track record via Proton specifically — a materially stronger
precedent than this project had on record before today. It does not, by itself,
clear `MW32011DXVK` specifically: the fork is a different, custom build from a
different distribution channel than stock Proton/DXVK, the one anecdotal
build-provenance caution above is a real unresolved variable, and DXVK's own
maintainers' Windows-specific warning (quoted above) was never about Proton's
Linux/Steam Deck use in the first place — it's specifically about native Windows
DLL replacement, which is exactly what this project's own `GraphicsApi=Vulkan`
mode does. The "needs its own dedicated MP decision" conclusion stands; this
section just gives that future decision real, cited, favorable-but-not-conclusive
evidence to weigh, where before there was none.

### 2.5 Ray tracing (`[Video] RayTracing*`, DXVK fork's `enableRayQueryInterop`)

**No dedicated VAC research exists for this category at all** — a real, honest gap,
not an oversight in this document. Ray tracing is built entirely on top of the
DXVK/Vulkan pipeline (category 2.4) via the `MW32011DXVK` fork's own
`dxvk.enableRayQueryInterop` option and is currently SP-only, off by default, and
parked for a future release (`v0.0.6-x64`+ per CLAUDE.md's 2026-12-10 timeline
entries) pending its own stability work (the viewmodel/depth-mask ghosting bug found
2026-12-10).

**This category inherits category 2.4's risk profile entirely and has no
independent risk surface of its own** — it cannot run without the DXVK module
substitution already assessed above, and introduces no new memory-read/write
behavior beyond what DXVK's own ray-query extension already does inside the
rendering pipeline. There is no plausible path for ray tracing to reach MP before
Vulkan mode itself does, since it has no mechanism of its own independent of that
gate.

**Risk tier for MP: inherits 2.4's "needs its own dedicated decision, not yet made"
status, with the added honest note that no one has specifically looked at RT's own
case yet.** Not a new or separate blocker; simply never decoupled from 2.4's.

### 2.6 Texture upscaling (ESRGAN/ncnn, local cache)

**No live-memory read or write of any kind, no network-facing behavior, and no
interaction with the game's own anti-cheat-relevant systems at all.** This feature
operates entirely on local asset data: captured texture bytes (from the game's own
normal `IDirect3DDevice9::SetTexture`/`CreateTexture`/image-load calls, already
legitimately visible to any D3D9 hook), run through an offline-equivalent neural
upscaler, and served back via the same `custom_assets`/cache-substitution mechanism
that already serves hand-made asset swaps (the main-menu logo substitution,
2026-09-28). This is architecturally identical in risk shape to any texture-pack
mod — a category with a long, clean history across many VAC-secured titles,
including this one's own predecessors, because texture replacement touches neither
gameplay state nor process memory `bdAntiCheat`/VAC watch.

**No dedicated research exists specifically asking "is a local texture-pack-style
asset swap safe on VAC-secured MP," but this is a case where the project's own
existing, broader VAC architecture research (issue #33's `danielkrupinski/VAC`-
sourced finding that VAC's detection is signature-scanning of process memory against
known-cheat byte patterns, not a generic behavioral system) already answers it by
implication: there is no process-memory signature for "a different-looking texture
got loaded." This is the lowest-risk category in this entire document by
construction, not by precedent alone.**

The real blocker to MP parity here is **entirely engineering, not VAC**: bulk
pre-cache reads SP's own `main\*.iwd`/zone files (not currently gated to SP, but
also never tested against MP's own different zone/archive layout), and the feature
is currently flagged in CLAUDE.md as "unfinished... stays off" even for SP pending
its own major fixes (the 2026-12-10 note: "upscaling wasnt finished and as such
stays off"). There is no reason visible in this project's own research that this
category would need to stay SP-only once it's finished — it was never gated for
VAC reasons on SP in the first place.

**Risk tier for MP: Low**, same tier as texture-pack mods generally. **Parity
blocker: the feature isn't finished for SP yet, nothing MP-specific.**

### 2.7 Plugin API (v1 → v2/Core API, process-level hooks, intercommunication, UNSECURED MODE)

**This category needs explicit reassessment, not inherited framing, because it has
materially changed shape since the original "different risk category" argument was
made.** The original 2026-08-25 framing (`CLAUDE.md`'s Plugin API section) drew the
risk-category distinction on the basis that the MAIN MOD's own default code paths
don't do deep memory read/write — a separate, explicitly opt-in, not-shipped plugin
a player chooses to load was treated as a different risk category "by design," since
nothing in the main mod's own shipped behavior changed.

**That framing was built when the API surface was v1 (`InstallHook`/`RemoveHook`,
`ReadMemory`/`WriteMemory`, logging, a text/glyph color-override point) — genuinely
narrow, developer-facing, and the only shipped plugin was a cosmetic rainbow-text
example.** The v2/Core API (per the 2026-12-11 timeline entry) is substantially
broader: `WriteMemoryProtected`, `FindPattern`, `GetModule`, `EnableHook`,
`AllocExecutable`/`FreeExecutable`, plus a Core API exposing config, controller
state, game state, `SendKey`, `DispatchBind`, toasts, modals, frame/GSC-notify
callbacks, and a new intercommunication layer (message bus + shared blob store)
between plugins. **This is now, in substance, a general-purpose arbitrary-code
execution and process-manipulation platform running inside the same process as
`iw5mp.exe`, not a narrow extension point.**

The risk-category distinction the original framing drew (main-mod-default vs.
opt-in-plugin) still holds structurally — nothing here changes what the SHIPPED
main mod does by default, and that's the correct axis to hold onto — but it is no
longer true that this is a low-ceiling, narrow surface. **UNSECURED MODE
(`[Plugins] Enabled=1`), gated behind a per-launch warning modal, is the honest
acknowledgment of exactly this**: a plugin loaded under UNSECURED MODE has, by this
project's own design, "total executable access" (per the 2026-12-11 entry's own
wording) — meaning a malicious or poorly-written third-party plugin loaded this way
on `iw5mp.exe` could do absolutely anything, including the exact class of live
entity-memory reads/writes this project's main mod has permanently excluded for
itself. **This project does not, and per the existing "no aim assist, no external
plugin support" feedback-memory precedent should not, treat third-party plugins as
a supported or VAC-vetted surface — this is already the project's own standing
position** ("community plugins allowed but non-standard and unsupported (VAC
reason)"), and this assessment agrees with and reinforces it rather than revising
it: the risk-category separation is correct PROVIDED it continues to be communicated
honestly as "this surface is unsupported and the user accepts open-ended risk by
using UNSECURED MODE," not softened into "plugins are just a different, safer
category."

**The greenlit/signed security (NSP) plugin is a different matter and does NOT
carry this risk** — it loads regardless of `[Plugins] Enabled`, is authored and
vetted by this project itself, is cryptographically signed, and its own behavior
(network-fix hooks only, no entity-memory reads) is independently assessed in 2.9
below.

**Risk tier for MP, main-mod-shipped plugin LOADER itself: Low** (same shape as
2.1's hook infrastructure — it's dormant unless a plugin is loaded, and the signed
default plugin is low-risk per 2.9). **Risk tier for any THIRD-PARTY plugin a user
chooses to load under UNSECURED MODE on MP: unbounded, by design, and explicitly
out of this project's own ability to assess or vouch for** — this is not a parity
gap to close, it's a deliberately unsupported door the project leaves open with a
warning on it, the same posture already established for plugins generally.

### 2.8 GSC-VM read/trigger access (the 2026-09-16 reversal)

**The 2026-09-16 reversal's own reasoning was never MP-specific, and re-reading the
dedicated `gsc_interaction_risk_assessment.md` confirms this explicitly, not by
omission.** That document's own scope note states it covers "GSC-VM interaction in
general," and its Class A/B/C framework (read-only inspection; triggering existing
script functions via real native `Scr_LoadScript`/`Scr_GetFunctionHandle`/
`Scr_ExecThread` calls; injecting genuinely new bytecode) is a technique-class
taxonomy, not a surface-specific one. The reversal itself — unblocking Class A and B
for the main mod — was motivated by Survival/SP investigation work (the ready-up/
buy-station wall) and justified by "people using mods know the risks associated and
we always state there is a risk," a general informed-consent framing that applies
identically to every surface this project ships on, not one scoped to SP.

**However, the risk assessment's own Section 4 ("Context this project's specific
use case has that generic community warnings don't cover") already flags, honestly
and explicitly, that this general reasoning was evaluated against an SP/Survival
use case, and that MP's own applicability was left as an open, unchecked question**:
"Whether VAC's live monitoring is even meaningfully active during offline/co-op
Survival sessions (as opposed to `iw5mp.exe`'s own confirmed-active VAC) is a
genuinely open, NOT yet independently checked question... flagged here as a real,
distinct factor that could materially change the practical risk picture for this
exact use case, separate from (and not resolving) the existing standing MP VAC
research." **This document treats that open flag as still open — it has not been
independently resolved since 2026-09-16, and this assessment does not resolve it
either; it is restated here because it's the single most important unresolved
question for this category's own MP extension.**

The community-sourced risk evidence in that document is itself surface-specific in
exactly the way the project's own cross-surface matrix (2.1 above) would predict:
every real "100% VAC banned" warning that document found is specifically about
public injectors used against **live, official, VAC-secured matchmaking** — i.e.
the MP surface. Class C (new bytecode injection) is excluded from this project's
own plans either way, so that specific warning doesn't directly indict Class A/B —
but it is real, direct evidence that VAC's live monitoring during MP specifically
is sufficiently active that a widely-distributed Class-C tool used there does get
banned, which weighs against any assumption that MP GSC interaction is automatically
as low-risk as SP GSC interaction just because the technique (Class A/B, real native
calls, no new bytecode) is identical.

**Real, concrete MP consequence flagged by direct instruction (2026-12-12): this
is a potential blocker specifically for MP killstreak features.** This isn't a
hypothetical downstream effect -- killstreak RE/implementation was a named,
explicit driver for wanting MP support in the first place (CLAUDE.md's 2026-08-21
MP scope decision: "`iw5mp.exe`'s killstreak-call-in/killstreak-control code is a
real, separate RE target... a genuine driver of the MP work"). Correction after a
code audit (see the audit paragraph below): no SP killstreak feature depends on
GSC-VM access today, so this is a prospective limit, not an existing dependency.
The nearest SP precedents are Survival's ready-up/armory detection (a Class A
`VM_Notify` read hook) and the AC-130 gun-switch root cause, which was found by
reading decompiled script content offline, not through the live VM. Any MP
killstreak feature that needs to detect a killstreak-ready/available state, read
which killstreak is equipped, or trigger an existing killstreak-call-in script
function the same way controller Y already triggers weapon-switch notifies on SP,
would need this exact Class A/B capability on MP -- and per the open question
above, that capability has not been extended there, and whether it's even safe to
extend has not been independently checked. **This means: unlike DXVK/Vulkan (2.4,
just unlocked for MP this same session on real evidence), GSC-VM access is NOT
unlocked for MP, and MP killstreak work that needs more than raw input-remapping
(the already-proven-safe technique class that resolved DPV/mortar/turret aim and
Predator Missile steering on SP) should expect to hit this exact wall.** Not every
killstreak feature necessarily needs Class A/B -- the SP Predator Missile and
mounted-turret fixes were pure input-remapping, no GSC access at all -- but any
that need script-state awareness (e.g. knowing a killstreak is ready to call in,
or reading loadout-specific killstreak identity) likely do, and should be
evaluated against this specific gap before being attempted on MP, not assumed
automatically covered by the DXVK/Vulkan unlock above.

**The blocker is the reverse engineering itself, not just a shipped feature (user,
2026-12-12): working out how MP killstreaks behave would have needed live reads of
the GSC VM during a match, which on MP is itself grounds for a ban, whatever ends up
shipped.** So for MP killstreak work the gap is a research method, not only a
feature gate. What stays available without touching the live VM: offline extraction
and decompilation of `iw5mp.exe`'s zone scripts with the rebased OpenAssetTools
build and `gsc-tool` (the method that traced the AC-130 gun switch, with no
debugger and no running game), static RE of the binary, and input-only controls
(raw `usercmd_t.buttons` bits and the bind dispatcher). What it rules out is
watching killstreak state change in a live MP session, as the `VM_Notify` hook did
for Survival ready-up on SP.

**Code audit of what GSC-VM access is actually used for today (2026-12-12, after the
user said it was "pretty much dev tooling and killstreak stuff... dynamic text" and
told me to look myself):** in `proxy_d3d9/src` the only GSC-VM code is one read-only
hook on `VM_Notify` (Class A, log-and-call-through, `Hook_VmNotify` in
`analog_input_hooks_x64.cpp`, installed beside the Pmove diagnostic hook) plus its
relay to plugin callbacks (`core_plugin_api_x64.cpp`). It classifies seven Survival
notify names (`wave_started/ended`, `armory_open/opened/closed`,
`survival_player_ready/all_ready`) into three timestamp/flag accessors that nothing in
the gameplay code consumes yet, and runs HUD-element scans and `settext`/`sethintstring`
builtin lookups, which are diagnostics and the dynamic-text reverse engineering. **No
Class B code exists at all (no `Scr_ExecThread`/`Scr_LoadScript` calls): the
"trigger existing script functions" half of the 2026-09-16 reversal was never built.**
**No killstreak code uses GSC-VM access today**; killstreak controls on SP are raw
input (Predator Missile steering, mounted-weapon aim). So the user's description is
right that this is not a dependency of the core controller, visual or netcode
features, but the killstreak link is prospective (a future feature that would need
script state), not an existing dependency. Leaving it SP-only today therefore costs
nothing that exists on SP-side killstreaks; it limits what MP killstreak work could
later do.

**Risk tier for MP: genuinely unresolved, not merely untested.** Class A/B's
technique itself (real native calls, no new bytecode, same "synthesize nothing new"
philosophy already trusted elsewhere in this project) is structurally sound and
consistent with every other low-risk category in this document — but this category
is the one place in this whole assessment where the open question is not "has the
RE work been done" but "has the surface-specific risk even been checked," and this
document's own answer is: not yet, by this project's own prior admission. **Before
any GSC-VM Class A/B feature is extended to MP, this needs the same kind of
dedicated, explicit decision category 2.4 (DXVK) already got — not an automatic
inheritance from the SP-justified reversal.**

### 2.9 Netcode-fix security plugin (NSP) under MP

**The cleanest category in this entire document, and already live on MP by
design.** This plugin patches real, confirmed, pre-existing vulnerabilities in the
game's own netcode (buffer-overflow-class bugs in packet/fragment handling,
`security/re_notes/vulnerability_research.md`) — it is a pure defensive hardening
layer: it never reads gameplay-entity memory, never alters input generation, and
its only effect is to reject or clamp malformed data the game's own unpatched code
would otherwise mishandle. `security/SECURITY.md` explicitly scopes this work as
distinct from "memory/aimbot-style cheats," which it states plainly is "VAC's
domain" and not this plugin's concern.

Per CLAUDE.md's 2026-09-15 entries, this plugin's hooks are confirmed installing and
firing correctly under live MP play (real-traffic activation logging confirmed a
genuine installer-gating bug the same day, since fixed) — this is the one category
with its own direct, specific MP live-fire confirmation, not just inference from a
similar SP case.

**Risk tier for MP: Low**, for the same reason ReShade's category is low: no
gameplay-state manipulation, no competitive advantage, a hardening/defensive patch
operating purely on untrusted input validation. If anything, this category's VAC
exposure profile is *better* than category 2.1's, since it never writes to
`usercmd_t`/`kbutton_t` or any other gameplay-relevant structure at all — it only
ever refuses or clamps data the server/peer sent. **No structural MP-vs-SP gap
exists here; it is already at parity.**

### 2.10 Everything else: aim assist (permanently removed) and entity-memory-adjacent work generally

**Aim assist is the one category in this entire document that is not a parity
question at all — it is a closed, categorically excluded feature on every surface,
including SP, not just MP.** CLAUDE.md's 2026-07-20 entry is unambiguous that this
was reversed and **permanently removed**, not parked, specifically because it read
live entity/aim-target memory out of process — the exact technique class the issue
#33 research places closest to ENB's real-ban-history category, and which the
project's own standing "never read live gameplay-entity memory in the main mod"
policy forecloses regardless of any future precedent's strength (explicitly
reaffirmed even after the original ENB citation was later found to be
mis-sourced — the policy's own categorical nature, not that one citation, is what
keeps it closed). **This means MP cannot reach "parity" with a feature that doesn't
exist on SP either — there is no parity gap here, there is a shared, permanent
exclusion.** The same reasoning would apply to any future feature in this general
shape (live entity-position reads, aim magnetism, wallhack-adjacent visibility
reads) regardless of which binary it targeted.

No other entity-memory-adjacent feature currently exists or is planned in this
project outside the already-assessed GSC-VM category (2.8) and the plugin API's
own UNSECURED MODE escape hatch (2.7), both already covered above.

---

## 3. Summary table

| # | Category | MP status today | VAC risk tier (technique) | Real parity blocker |
|---|---|---|---|---|
| 2.1 | Core input remapping | **Live on MP** | Low (real, if time-limited, precedent) | None — already at parity |
| 2.2 | Analog look/move/sprint/stance | Partially live (jitter bug, 2 unresolved binds) | Low (same technique) | Pure RE/engineering (issue #41/#42, Weapnext/D-pad case numbers) |
| 2.3 | Visual-enhancement suite | Render scale live; motion blur/FSR SP-only | Low (rendering-only, no entity reads) | Pure RE (missing MP signatures for the safety gates) |
| 2.4 | DXVK/Vulkan (base) | **UNLOCKED for MP, 2026-12-12** — `IsGraphicsApiVulkanModeAllowed()`/`TryLoadVendoredDxvk()`'s SP-only checks removed | Real-world Proton/DXVK track record (incl. VAC-secured CS2, and MW3 itself via Proton) judged sufficient; not independently proven, a reasoned decision on real evidence | None for the base backend — decision made. DLSS/ray tracing/tessellation keep their OWN separate SP-only gates, untouched |
| 2.5 | Ray tracing | SP-only, parked, inherits 2.4 | Same as 2.4 (no independent surface) | Inherits 2.4's decision gate; also unfinished for SP |
| 2.6 | Texture upscaling | Not yet finished even for SP | Low (local asset swap, no memory/network interaction) | Pure engineering — feature isn't done yet, nothing MP-specific |
| 2.7 | Plugin API loader (shipped infra) | Live (dormant unless a plugin loads) | Low (same as 2.1's hook infra) | None for the loader itself |
| 2.7b | Third-party plugins (UNSECURED MODE) | Available, unsupported | **Unbounded, by design** | Not a parity gap — a deliberately unsupported, open-ended surface |
| 2.8 | GSC-VM Class A/B (read/trigger existing) | Not yet extended to MP | **Genuinely unresolved** — surface-specific check never done | Needs a dedicated MP-specific risk check before any extension, not RE alone — **a real, named blocker for any MP killstreak feature needing script-state awareness, not just a theoretical gap** |
| 2.9 | Netcode-fix (NSP) plugin | **Live and confirmed firing on MP** | Low (pure defensive validation, no gameplay-state writes) | None — already at parity |
| 2.10 | Aim assist / entity-memory reads | Permanently removed on **every** surface | N/A — categorically excluded | Not a parity question; shared permanent exclusion |

---

## 4. Verdict

**There is no single structural reason MP could never reach SP-level feature
parity as a category — most of what's missing today is RE/engineering debt, not a
VAC wall.** Categories 2.1, 2.2, 2.3, 2.6, and 2.9 — core input remapping, analog
look/movement/stance, the visual-enhancement suite, texture upscaling, and the
netcode-fix plugin — collectively cover the large majority of this project's actual
feature surface, and every one of them is either already at parity or blocked by
ordinary unfinished RE work (missing signatures, an unresolved jitter bug, two
unmatched bind cases) that this project's own existing methodology is already
equipped to close. None of them carry a VAC-specific reason to stay capped at SP.

**One of the two exceptions this document originally flagged has since been
resolved; one real exception remains open, and conflating it with the general
"just needs more RE" picture would be dishonest to this project's own research:**

1. **DXVK/Vulkan's base backend — RESOLVED, unlocked for MP (2026-12-12),
   same day as this document's own real-world precedent addendum above.**
   This category originally carried a genuinely different, elevated risk class
   specific to MP, because it replaces the `d3d9.dll` module's own identity
   rather than hooking within the real one. Real evidence (Proton uses DXVK by
   default for every D3D9 title, including VAC-secured CS2 and MW3 itself, with
   real community reports of MW3 MP played online through Proton/DXVK and no
   VAC ban found tied to it) was judged sufficient to make this call: "for that
   reason id say dxvk is probably safe, vac almost certainly has whitelists for
   vulkan," confirmed as the actual decision rather than just a recorded lean.
   `d3d9_hook.cpp`'s `IsGraphicsApiVulkanModeAllowed()` and `dllmain.cpp`'s
   `TryLoadVendoredDxvk()` no longer gate on SP — `GraphicsApi=Vulkan` now
   applies to MP too. **This is a reasoned judgment call on real but
   non-conclusive evidence, not an independently-confirmed fact** — VAC's own
   whitelist behavior for Vulkan translation layers was inferred from the
   absence of contrary reports, not stated by Valve directly. If a future
   session finds concrete evidence against it, this should be re-tightened the
   same way any other locked decision in this project gets reopened. **DLSS,
   ray tracing, and curved surfaces (tessellation) each keep their OWN separate
   SP-only gates, untouched by this decision** — they're newer, less-tested,
   and the real-world precedent above is specifically about the base D3D9-to-
   Vulkan translation technique, not those additional features built on top of
   it.
2. **GSC-VM Class A/B access has a real, specific, currently-unanswered open
   question about whether its SP-justified reasoning transfers to MP at all** — not
   because the technique is unsound (it mirrors this project's own proven-safe
   "real native calls, synthesize nothing new" philosophy), but because the one
   piece of evidence this project has that's specific to live, monitored matchmaking
   (the community's own "100% VAC banned" warnings) is concentrated exactly on that
   surface, and this project's own risk assessment explicitly left the MP-specific
   check undone rather than assuming it through. This is a research gap, not a
   closed door, but it is a gap this project's own documentation has already
   flagged once and should not quietly treat as resolved by the SP reversal alone.
   **This is not an abstract gap — it is a real, named blocker for MP killstreak
   work specifically** (2.8's own addendum above), one of the explicit original
   reasons MP support was wanted at all, since any killstreak feature needing
   script-state awareness (knowing a killstreak is ready, reading which one is
   equipped, triggering an existing call-in script function) would need this
   exact capability on a surface where it currently stops at SP.
3. **Third-party plugins under UNSECURED MODE are not a parity question at all** —
   they're a deliberately unsupported, unbounded-risk escape hatch, consistent with
   this project's own standing "no external plugin support" position, and should
   never be described as something MP could "reach parity" on, because there is no
   vetted ceiling to reach.

**Framed against the project's own existing policy toolkit** — informed consent via
the per-launch MP notice, the categorical GSC Class C exclusion, the permanent
aim-assist/entity-memory closure, and the ENB/ReShade-informed understanding that
depth-of-modification (not loading mechanism) is the real risk axis — the honest
answer to "could MP ever be on par with SP" is: **yes, for nearly everything this
project actually builds, and the real work left is RE and testing, not policy.** The
one remaining live exception (GSC-VM Class A/B specifically on MP) is not evidence
against that answer — it's the one place this project's own research already drew a
deliberate, evidence-based line rather than assuming one technique's safety
transfers to a different surface. The other (DXVK-family rendering) was resolved on
2026-12-12, same day as this document's own real-world precedent addendum: unlocked
for the base backend, on real but non-conclusive evidence, with DLSS/ray
tracing/tessellation keeping their own separate SP-only gates. GSC-VM stays "still
needs its own decision" rather than either "obviously fine" or "permanently closed,"
and is now the single most consequential open item for MP killstreak work
specifically.

---

## Sources

- `CLAUDE.md` — Project Overview, "Aim-assist target," "CORRECTED 2026-07-20," MP scope decision (2026-08-21, updated 2026-12-08), Plugin API section (2026-08-25, 2026-09-16 reversal, 2026-12-11 v2/UNSECURED MODE), Version Timeline entries for 2026-09-05, 2026-09-15 (×3), 2026-09-23, 2026-12-11.
- `re_notes/known_issues.md` issue #33 — "Multiplayer feasibility research," all research passes (technical RE, `bdAntiCheat`, VAC mechanism research, cross-surface risk matrix, ban-wave-delay findings, ninth pass).
- `re_notes/gsc_interaction_risk_assessment.md` — full document, in particular §3's Class A/B/C taxonomy and §4's unresolved MP-applicability flag.
- `re_notes/x64_migration/mp_port_plan.md` §5 ("Safety gates specific to MP") and the 2026-12-12 status update.
- `re_notes/x64_migration/vulkan_dlss_pipeline_research.md` §5 ("VAC/ban risk for `Vulkan` mode") in full.
- `security/SECURITY.md`, `security/re_notes/vulnerability_research.md` §3 ("VAC scope vs. this project's threat model").
- `feedback_no_aim_assist_no_external_plugin_support` (auto-memory) — the standing position on plugin support this assessment's §2.7 agrees with and reinforces.
