# LTS Policy

This document explains which MW32011NCP releases carry long-term support
(LTS), how a release earns that status, and when support for an older one
ends. It exists so the policy is a stable, public commitment — not something
reconstructed from a GitHub Releases page or inferred from patch notes.

## Current status

**Current LTS: `v0.0.6-x64`** (released 2026-12-10, LTS since 2026-12-20).
It is the first LTS of the `-x64` line. The latest release is `v0.0.9-x64`
(2027-01-01), a hotfix for `v0.0.8-x64` (2026-12-30), which was the hotfix for
`v0.0.7-x64` (2026-12-27). We take reports on these four; every release before `v0.0.6-x64` is archived.

This is a direct decision by the maintainer, made ahead of the usual 4-week
window (Promotion process below): everyday features are more solid in
`v0.0.6-x64` than in `v0.0.4-x64`, and crucial problems were fixed in
between, such as tapping X swapping weapons instead of reloading, aiming
dropping out after a weapon switch, and controller input reaching the game
behind menus. It also has the in-game updater, so players on it are offered
newer releases.

**`v0.0.6-x64` stays the LTS now that `v0.0.9-x64` is out, and upgrading is still
recommended.** The LTS is for players who want nothing to change: it is never
updated, and problems in it are fixed in newer releases. We still take reports
on it.

<!-- scheduled-archival:v0.0.7-x64:start -->
**`v0.0.7-x64` is deprecated (announced 2026-12-30) and will be archived on
2027-01-06**: set to Draft on GitHub, nothing deleted. The reason: with the
default settings, live events and other add-ons don't run in it, and the emote
wheel doesn't open. From that date the
latest release is a required update for players on it: the game downloads it
without asking. The `scheduled-archival` workflow does both automatically
(`archiveOn` and `mustUpdate` in `release_policy.json`). An LTS release is
never forced to update.
<!-- scheduled-archival:v0.0.7-x64:end -->

One known issue remains: long waits at launch and level load, and a rare
black screen, with **every** visual enhancement switched on at once
(`re_notes/known_issues_x64.md` issue #30). The heavy visual features are off
by default.

**`v0.0.4-x64` is archived, effective 2026-12-20.** Its LTS candidacy ended
the same day. It was never promoted, so the 4-week handover overlap does not
apply. It is set to Draft on GitHub; nothing is deleted. Players on it should
move to `v0.0.6-x64`. That is a manual copy of the whole zip, because
`v0.0.4-x64` predates the updater's file layout.

**`v0.0.1-x64` and `v0.0.2-x64` are archived, effective 2026-12-07**
(direct decision: "0.01 and 0.0.2x64 are archived effective immediately").
They are set to Draft on GitHub and archived on Nexus. Nothing is deleted:
tags, release notes and assets remain and can be restored. Both are
superseded and unsupported, and neither ever shipped the netcode security
plugin.

**`v0.0.3-x64` was archived on 2026-12-15**, announced in advance.

**`v0.0.5-x64` was archived on 2026-12-10**, replaced the same day by its
hotfix, `v0.0.6-x64`.

History of the `v0.0.4-x64` candidacy: it was designated 2026-12-07 as the
first x64 release that actually shipped the netcode security plugin
(`plugins\mw32011nsp_security.dll`), and it carried the structural fix for the
recurring `sprintf_s` launch-crash class (`PATCHNOTES.md` v0.0.4-x64 Fixed
item 29). `v0.0.6-x64` includes both. On 2026-12-10 `v0.0.6-x64` was ruled
out as a candidate because of issue #30; the 2026-12-20 decision above
replaces that.

History of the `v0.0.3-x64` candidacy: it was designated 2026-09-27 and
withdrawn 2026-09-28, when the `LoadModConfig` config-summary log line
overflowed its `sprintf_s` buffer for the fourth time. That bug class was
treated as structural rather than an ordinary clock reset (Promotion
process step 3). It was reinstated on 2026-12-07 after about 10 weeks of
real use with no confirmed major regression. Reach at that point: over 3500
users by the maintainer's own count. Nexus alone showed 1,358 unique / 1,684
total downloads, and GitHub release assets 924 (746 on the x64 line). Later
the same day it was superseded by `v0.0.4-x64`, once it emerged that no x64
release zip up to and including `v0.0.3-x64` had ever contained the netcode
security plugin. A build that never shipped its own security fixes is not a
sound long-term anchor.

The prior `-x86` line's own LTS history (its Current LTS and LTS candidate)
was withdrawn outright when that line was discontinued following MW3's
x86→x64 recompile — see [`README.md`](README.md) and
[`legacy-x86-docs/LTS_POLICY.md`](legacy-x86-docs/LTS_POLICY.md) for that
record. The process below governs the `-x64` line going forward, starting
fresh from its first shipped release.

## Support scope

This is the authoritative statement of what this project does and does not
support — every other doc (`README.md` included) should point here rather
than restate it, so there's one place to keep current.

- **Distribution channel: Steam retail only.** This project has never
  distributed or supported any other channel. Netcode security was part of
  the original case for eventually considering broader distribution, but
  with all 4 tracked vulnerabilities now confirmed resolved (see
  [`security/`](security/)), that reason no longer applies — expect this
  project to stay Steam-only for the foreseeable future, not just today.
- **The `-x86` (32-bit) line is frozen: one Legacy build, no updates, no
  support.** `v0.3.5-x86`, the line's final build, was re-released as
  **Legacy** on 2026-12-07 due to very high demand. It is published
  exactly as built on 2026-08-29, with no rebuild or changes. It only works with
  the pre-2026-09-03 32-bit build of the game. It will receive no updates
  or fixes, and bug reports against it are not investigated. Every other
  `-x86` release stays archived (Draft). The x86 line will not be developed
  further under any name or branch; all development happens on `-x64`.
  `legacy-x86-docs/` remains the historical record of how it worked.
- **Cracked or pirated copies of the game are never supported, under any
  circumstances, on either architecture.** A legitimate Steam copy is
  required to use this project at all — see `README.md`'s Installation
  section. Reports against a non-Steam or cracked install are not
  investigated.

## Why an LTS line exists at all

Most releases in this project's `0.x` line are still active development —
new systems landing, existing ones being corrected against live testing,
config schema still shifting. That's appropriate for an alpha, but it means
most releases are not a good target for someone who just wants the mod to
work reliably for a while without tracking every change.

An LTS release is the answer to that: one deliberately chosen release that never
changes. It stays published and we keep taking reports on it after newer
releases are out, when every other older release is archived. A problem found in
it is fixed in the next release, never in the LTS itself.

## The rule

**Every `0.x` minor line designates exactly one LTS release.** Not the first
release in that line, and not automatically the last — whichever release in
that line is judged stable enough after real-world use, following the
promotion process below.

**Only one LTS is supported at a time, with a 4-week handover overlap.** When
a new LTS is promoted, the previous LTS doesn't disappear immediately — it
stays published, and we keep taking reports on it, for 4 more weeks, so anyone
still on it has a real window to move over deliberately rather than being cut
off the moment a new LTS is announced. At the end of that 4-week overlap,
support for the previous LTS ends and it's archived; from that point on, we
take reports on the current LTS and on any other release that isn't archived.

**A release doesn't become LTS on the day it ships.** A candidate has to hold
up under real play for **4 weeks post-release** with no confirmed major
regression before it's promoted. Shipping a version is not the same claim as
"this is now the stable one" — the promotion is a separate, later decision,
made after enough people have actually played it.

**A release that ships with a feature violating this project's own hard-line
policies (see `CODE_STANDARDS.md`'s "Input Validation & Security" section —
most notably, never reading live gameplay-entity memory) is permanently
ineligible for LTS status, retroactively and for good, regardless of when
that's discovered.** A version that shipped with a disqualifying feature
can't retroactively stop having shipped with it. This isn't a stability
judgment — it's a standing floor independent of how any other part of this
policy evolves.

## Promotion process

1. A release ships as a normal, current-development release — no different
   from any other `0.x` release at launch.
2. It's the **candidate** for its minor line's LTS.
3. The candidate needs **4 weeks of real-world use with no confirmed major
   regression** — reports get triaged and fixed the same as any other bug,
   but a confirmed regression severe enough to reset the clock delays
   promotion until a corrected build has its own clean 4-week window.
4. Once that window closes clean, the candidate is promoted — see **Keeping
   this document current** below for exactly what has to happen in that same
   pass.
5. If a minor line ends (development moves to the next `0.x`) before any
   release in it accumulated a clean 4-week window, that line simply has no
   LTS candidate promoted from it — the previous line's LTS keeps serving
   until a later line produces one.

## Keeping this document current

**Every time a release is designated LTS, this file is updated in the same
pass — not as separate, deferred cleanup.** Concretely, promoting a release
means, in one pass:

1. Update the **Current status** section above: the newly-promoted release
   becomes Current LTS; the previous Current LTS becomes "In handover" with
   the date its 4-week overlap ends; the LTS-candidate note is cleared or
   refilled with whatever the next candidate is.
2. Once a previous LTS's handover window actually closes, remove it from the
   status section entirely — don't leave a stale "In handover" note sitting
   past its own end date.
3. Cross-check `re_notes/known_issues_x64.md` and `PATCHNOTES.md` for
   anything that now needs the same update — a promotion is a real,
   user-facing event and belongs in the patch notes for whichever release
   triggered it.
4. Update [`release_policy.json`](release_policy.json) to match (`"status"`:
   `lts`, `lts-candidate`, `withdrawn`...). The versions-db workflow turns it
   into `versions.json`, which is what the game shows players as their
   version's status, so an installed version shows an LTS promotion without
   being changed. A critical-fix release that must reach older
   versions gets `"update": "required"` with `"requiredFor"` ranges there;
   keep an LTS line out of those ranges unless the fix applies to it, so it
   is never forced over.

A stale LTS status is worse than no status — a reader has no way to tell the
difference between "this hasn't changed" and "this was never updated," so
treat any promotion that lands without this file being touched the same way
this project treats any other doc left silently out of date.

## Archiving

Older releases are archived over time, usually because they had big problems that a newer one fixes. Archiving sets a
release to Draft on GitHub; nothing is deleted. We announce it in advance where that is possible.

**With a critical problem, updating is then required.** Whoever is still on such a version gets the latest release without
being asked, from the day it is archived; the notice says so and names the problem. For every other archived version the
update stays a question. An LTS release is never forced to update.

## Fix plugins (FP1, FP2...)

Normally a bug is fixed in the next release. A **fix plugin** is the exception, for emergencies: a small signed plugin
that carries one fix to players between releases, offered by the in-game updater. The first version that can take them is
`v0.0.7-x64`. It is never offered to an LTS release, which stays as it is.

**When.** Only when all three are true: the game crashes, does not start, loses progress or leaves players open to
attack; it affects a released version; and it cannot wait for the next release. Never for features, settings, looks or
convenience, and never because a release is more work.

**Numbering.** `FP1`, `FP2` and on, counted straight through over all versions and separate from NCP's own version
numbers. A number is never used twice and a fix is never revised: a corrected one gets the next number and the old one is
taken back. The game shows them after the version's status ("Latest + FP1").

**Every fix plugin is fully built into the next release.** No exceptions, and no release without it. A fix names the last
version it is for, and the game deletes it from the disk by itself as soon as another version runs.

**Testing.** More than for a release, not less, because it goes straight to everyone. Each fix has a record in
[`re_notes/fix_plugins/`](re_notes/fix_plugins/TEMPLATE.md) with every test done on the signed package itself: the
problem with and without it, long play in every mode, installing it through the updater, and getting rid of it again.

**Asking.** The player is always asked, and it is only used from the next start of the game. If a fix turns out to be bad it can be
taken back for everyone, and if the game closes unexpectedly twice in a row while starting, the next start leaves all
add-ons out.

These rules are built into the tools, not only written down:

| Rule | Where |
|---|---|
| Not packaged while a test is open, or without a last version, or as a second revision | `tools/package_addon.ps1` |
| Offered and loaded only in the game it is for (`-Game sp`, `mp` or `both`) | `tools/package_addon.ps1`, the loader |
| Ignored by the game without a last version; deleted on another version; taken back; left out after two crashes | `loader/src/update_checker.cpp` |
| No release while a fix that players have is not built into it | `tools/package_release.ps1` |
| All of the above tested without the game | `loader/tests/run_addon_test.bat` |

## What LTS support actually means here

- **It never changes.** An LTS release gets no updates of any kind: no features,
  no fixes, no fix plugins. What was released is what it stays.
- **We take reports on it.** Bug reports are accepted for the LTS and for any
  release that isn't archived, and for nothing else. What they lead to is fixed
  in the next release, so getting a fix means upgrading.
- **It stays published** (GitHub Releases, and Nexus, which has been sunset since
  2026-12-31 and keeps only the LTS) for as long as it is the LTS,
  and for the 4-week overlap after a successor is promoted.
- **What ends after that:** we stop taking reports on it, and it's archived
  (unpublished from the active Releases list, kept accessible on request).
  Nothing is deleted.
