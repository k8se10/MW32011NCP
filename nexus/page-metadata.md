# Nexus page metadata (form fields, not free-text)

Reference for setting up/maintaining the actual Nexus page — these are
separate form fields/dropdowns on Nexus, not part of the page's own
description body.

## Category
Utilities / Miscellaneous — closest fit; Nexus's MW3 (2011) category list
doesn't have a dedicated "controller support" or "security patch" bucket.
Re-check at page-creation time in case one's been added.

## Suggested tags
`Controller Support`, `Gamepad`, `XInput`, `Accessibility`, `QoL`,
`Campaign`, `Survival`, `Security Patch`, `Bug Fix`, `Alpha`

Note (2026-09-12): this project's scope expanded from controller-only to a
broader "Native Community Patches" umbrella (controller + visual/performance
enhancements + netcode security). Tags above reflect the expanded scope —
don't drop the controller-specific tags, since that's still the flagship,
most mature piece, just add the security-related ones alongside them.

## Requirements
- Retail Steam copy of Call of Duty: Modern Warfare 3 (2011), current version
  (post the 2026-09-03 64-bit recompile)
- Windows, x64
- For controller play: an Xbox or other XInput controller, or a DualSense

No other mods required. Does not modify any base game file on disk.

## Permissions / credits
Full ready-to-paste text is in `credits.md` (converted to `credits.bbcode.txt`
for the actual Nexus "Credits" field) — don't duplicate it here, update that
file instead. Summary of the permissions logic behind it: source is free to
use/modify/fork; the project's own custom license (see `LICENSE` in the
source repo) forbids selling or charging for this project or any
derivative — it must stay free, otherwise forking/modifying is explicitly
welcomed (see `CONTRIBUTING.md`).

## Install instructions (short form, mirrors `description.md`)
1. Extract everything in the zip (`d3d9.dll`, the `plugins` and
   `custom_assets` folders, `tools`, `NCPConfigurator.exe`) into the MW3
   install folder (same folder as `iw5sp.exe`), overwriting.
2. Launch the game, start Campaign or Survival.
3. Check `proxy_d3d9.log` (appears in the same folder) if anything goes
   wrong.

Uninstall: delete `d3d9.dll`, `d3d9.pdb`, `NCPConfigurator.exe` and the
`plugins`, `tools` and `custom_assets` folders. Nothing else was touched.

## Main file

**`v0.0.7-x64` is live as of 2026-12-27** (`v0.0.6-x64` stays the LTS) — the same release zip built for GitHub Releases
(`d3d9.dll`, the `plugins` folder with `mw32011ncp.dll`,
`mw32011nsp_security.dll` and `vi_emotes.dll`, `NCPConfigurator.exe`, `tools`, `custom_assets`,
`LICENSE`, `PATCHNOTES.md`, `README.txt`), uploaded here rather than maintaining a separate Nexus-only
archive. The `nexus-upload.yml` GitHub Actions workflow pushes future
releases here automatically whenever a GitHub Release is published.

## Things to double check before every Nexus update
- Nexus's own "Adult content"/"Contains mature content" flags — this project
  has no such content itself, but check current Nexus policy on
  injection-based/DLL mods generally in case that classification changes.
- Whether Nexus requires separate disclosure of the anti-cheat risk
  (Plutonium ban warning) in a dedicated warning field vs. just in the
  description body — check the current page-creation flow.
