# MW22009 — netcode vulnerability audit for Call of Duty: Modern Warfare 2 (2009)

**Status: CONCLUDED, no fix to make (2026-12-15).** Every tracked bug class and every open avenue
found during this audit was traced against both `iw4mp.exe` and `iw4sp.exe` (both confirmed x64)
and came back safe — correct bounds checks where NSP found MW3's equivalents broken, and no
exploitable path found anywhere this session looked. Per direct instruction ("close all open
avenues before seeing if there is even a fix to be had, if not there is no need to expand scope"),
since nothing here needs fixing, **NSP's scope does NOT expand to MW2** — no rename, no second
game in the shared security DLL, no new hooks. **The user's own separate research reports
Activision's "MW2 is fixed" claim holds** — the user's own words, not independent third-party
corroboration and not a re-check performed by this project's own tooling. That agrees with this
audit's own static-RE conclusion, and raises a real, unresolved question this project can't
answer: both titles were updated the same day (2026-09-03), MW3's update included substantial
real engineering work of its own, yet MW3's tracked netcode bugs survived it unfixed while MW2's
equivalents did not — see the final round in `re_notes/vulnerability_research.md` for the full
note. Full trail there. This is a static,
call-chain-driven investigation across specific paths, not an exhaustive byte-for-byte audit, and
no live testing was done — if new evidence (a public PoC, a different build) ever surfaces, revisit
rather than treat this as a permanent clean bill of health.

## What this is

A nested component of NSP (`MW32011NSP`, itself nested inside `MW32011NCP`'s `security/`),
checking whether the netcode vulnerabilities this project already proved **still present,
unpatched, in MW3 (2011)'s own x64 recompile** (see the parent `re_notes/vulnerability_research.md`
"x64 recompile verification" section) were actually fixed in MW2 (2009, IW4 engine) — a sibling
engine generation Activision updated **on the same day** as MW3's 2026-09-03 x64 recompile, with
public claims that security issues had been addressed.

**Why we doubt that claim, before touching a single byte of the binary:** MW3's own update that same
day was a real, substantial audio-backend/platform recompile (x86→x64) — the kind of change that
touches a huge amount of code — and we independently confirmed, via our own decompile, that every
one of our tracked MW3 netcode bugs survived it byte-for-byte. If Activision's "fixed" claim for MW2
was accurate, we'd expect a comparable, real code change in the specific vulnerable functions.  Given
MW3 (same publisher, same code lineage, same announcement day) did NOT get those fixes, there's a real
possibility MW2 is in the same position — this component exists to check, not to assume either way.

## Scope and outcome

Same four bug classes as NSP's own MW3 findings, since MW2 (IW4) and MW3 (IW5) share lineage. All
four were checked against the real current binaries (both confirmed x64); **every path actually
traced came back safe** — see `re_notes/vulnerability_research.md` for the full trail per item:

1. **Steam-Auth-class RCE** (CVE-2018-20817's own MW3 citation; MW2 is IW4, one generation earlier).
   **Checked, SAFE** — `iw4mp.exe`'s real Steam-Auth receiving handler has a correct bounds check.
2. **Huffman/compressed-message decompression overflow** (CVE-2018-10718, already confirmed for MW2
   specifically in public literature — the one bug class with a *named* CVE naming MW2 directly).
   **Checked, SAFE** — the real server-receive path (a connecting client's packet) has a correctly
   implemented reliable-sequence/ack window guard, unlike MW3's broken equivalents in this same bug
   class. One unclamped "warn but don't enforce" length check was found on the opposite direction
   (client parsing a server message), traced to both real callers, and found very likely
   unreachable in practice.
3. **Fragment-reassembly / OOB write class** (the pattern NSP's own MW3 Finding 4 fixed). **No
   distinct mechanism of this shape found in either MW2 binary** after two separate structural
   leads — the working theory is IW4's reliable-command system may not need one at all (each UDP
   packet appears to carry whole reliable-command strings rather than splitting one logical message
   across packets by byte offset). Not an exhaustive negative — see the caveat above.
4. **`joinParty`/`memberjoin`-class stack overflow** (CVE-2019-20893's own MW2 citation). **Checked,
   SAFE** on both binaries — `iw4mp.exe`'s real `joinParty`/`memberJoin` receiving handlers have
   correct bounds checks; `iw4sp.exe`'s own `joinParty` handler only ever copies fixed, compile-time
   command text into a correctly-bounded per-party queue, never attacker-controlled data.

Also checked: Activision's 2026-09-05 "all known vulnerabilities" statement (TweakTown) names no
CVEs and gives no technical detail — not taken at their word, checked against the real binary
function-by-function per item above instead.

## Method used (static-only, same as every other RE pass in this project)

1. Confirmed the real install (Steam app 10180, build 25374375) and that both `iw4mp.exe`/
   `iw4sp.exe` are x64 via direct PE header Machine-field reads, not trusted from Ghidra's generic
   "x86" family label.
2. Ghidra decompile of the specific vulnerable functions per bug class (same technique catalogue as
   the parent project: string-anchor search, OOB-dispatcher mapping, `DumpAllStrings`/`RawStringScan`,
   `DecompileAt`/`FindCallersAt`/`FindStringXrefs`/`FindConstantRefs`/`DescribeRefs`).
3. Documented each finding as confirmed-safe / confirmed-vulnerable / inconclusive, status-line-first,
   in `re_notes/vulnerability_research.md`.
4. No live traffic/packet-capture work was needed or done — every path was resolved statically.
   Had it been needed, the same rules as the rest of NSP would apply (defensive only, no offensive
   tooling, no public how-to-exploit detail — see `security/SECURITY.md`).

## Relationship to NCP/NSP

- **One shared security DLL covers both games (direct decision, 2026-12-15): "one dll two games
  covered."** Any MW2 fix this component ships lands in the SAME security plugin NSP already
  ships for MW3, not a second DLL. The existing `game_exe_detect.h`/`.cpp` exe-identity gate
  (already distinguishing `iw5sp.exe` from `iw5mp.exe`) gets extended to also recognize
  `iw4mp.exe`/`iw4sp.exe`; each fix's hooks install only under the exact game/binary they were
  found and verified against — a MW2-specific signature/fix must never install against MW3 or
  vice versa, same standing exe-gating policy as the rest of this project family.
- **The DLL itself gets renamed to `iw_security_patch.dll` once it genuinely covers more than one
  game (direct decision, same day), with an in-project list of which games it currently supports.**
  `mw32011nsp_security.dll` is the right name while this is MW3-only; once a real MW2 fix ships in
  it, the name should say "IW engine" rather than name one specific title. Framed directly by the
  user as the first concrete step of a broader plan already on record for NCP to expand beyond MW3
  to other IW-engine titles in the future — this security component becomes the first real
  foothold for that, not a one-off. Not yet renamed — do this once a real MW2 fix actually ships,
  not before (renaming an empty promise is worse than doing it at the real milestone). **Outcome
  (2026-12-15): this audit concluded with no MW2 fix to ship — the rename and shared-DLL extension
  stay exactly where they were, pending a future finding that actually needs them.**
- **No dependency on MW3/IW5 code otherwise.** This studies a different game/engine; MW3's own
  findings are reference material (same bug CLASSES, not shared code) not a library this links against.
- **Independent status per finding.** A finding here being fixed or unfixed in MW2 says nothing
  about MW3's own status, and vice versa — report each on its own evidence.
- **Redaction policy unchanged**: exact vulnerable addresses/offsets for anything still unpatched
  stay out of public docs, same as the parent `SECURITY.md` policy — use an internal, gitignored
  note file (`INTERNAL_mw22009_*.md`) for that detail, mirroring the existing `INTERNAL_*` convention.
- **Community motivation, stated directly by the user (2026-12-15):** this is "for the mw2 community"
  — MW2 (2009) has its own large, separate active community (much of it on third-party/community
  servers, e.g. Plutonium/IW4x-style projects, similar to MW3's own current P2P/community reality).
  If Activision's claimed fix didn't actually land, that community is carrying real, undisclosed risk
  it was told had been addressed.

## Next step

None queued. This audit is concluded with no fix to ship (see the Status line above). Revisit only
if new evidence surfaces — a public PoC against the current build, a different/older build to diff
against, or a genuine report of exploitation — rather than treating this as a permanent clean bill
of health.
