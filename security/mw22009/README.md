# MW22009 — netcode vulnerability audit for Call of Duty: Modern Warfare 2 (2009)

**Status: CONCLUDED, no fix to make (2026-12-15).** Every tracked bug class and every open avenue
found during this audit was traced against both `iw4mp.exe` and `iw4sp.exe` (both confirmed x64)
and came back safe — correct bounds checks where NSP found MW3's equivalents broken, and no
exploitable path found anywhere this session looked. Per direct instruction ("close all open
avenues before seeing if there is even a fix to be had, if not there is no need to expand scope"),
since nothing here needs fixing, **NSP's scope does NOT expand to MW2** — no rename, no second
game in the shared security DLL, no new hooks. Full trail in `re_notes/vulnerability_research.md`.
This is a static, call-chain-driven investigation across specific paths, not an exhaustive
byte-for-byte audit, and no live testing was done — if new evidence (a public PoC, a different
build) ever surfaces, revisit rather than treat this as a permanent clean bill of health.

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

## Scope

Same four bug classes as NSP's own MW3 findings, since MW2 (IW4) and MW3 (IW5) share lineage:

1. Steam-Auth-class RCE (CVE-2018-20817's own MW3 citation; MW2 is IW4, one generation earlier —
   check whether the equivalent handler exists and whether it has the same missing bounds check).
2. Huffman/compressed-message decompression overflow (CVE-2018-10718, already confirmed for MW2
   specifically in public literature — this is the one bug class where MW2 already has a *named*
   CVE, making it the natural first target to re-verify against the current retail binary).
3. Fragment-reassembly / OOB write class (the pattern NSP's own MW3 Finding 4 fixed).
4. `joinParty`/`memberjoin`-class stack overflow (CVE-2019-20893's own MW2 citation).

Plus: whatever Activision's 2026-09-03 MW2 update changelog/patch notes actually claim, checked
against the real binary function-by-function, not taken at their word.

## Method (static-only until live access is justified, same as every other RE pass in this project)

1. Wait for the real install (Steam, downloading as of this entry) — note exact build/branch once in.
2. Diff the pre- and post-"fix" binaries if both are obtainable (old depot build vs. current) — the
   same byte-level verification technique NSP used to prove MW3's bugs survived its own recompile.
3. Ghidra decompile of the specific vulnerable functions per bug class (same technique catalogue as
   the parent project: string-anchor search, OOB-dispatcher mapping, `DumpAllStrings`/`RawStringScan`).
4. Document per finding: confirmed-still-vulnerable / confirmed-fixed / inconclusive, with the same
   status-line-first convention as `vulnerability_research.md`.
5. Any live traffic/packet-capture work follows the same rules as the rest of NSP (defensive only,
   no offensive tooling, no public how-to-exploit detail — see `security/SECURITY.md`).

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

Once the install finishes: confirm exact binary name(s)/version, pull the Huffman-class CVE's own
public technical detail first (named CVE, most concrete starting point), and do a first Ghidra pass.
