# FP<number>: <what it fixes>

Copy this file to `FP<number>.md`. The rules are in [`LTS_POLICY.md`](../../LTS_POLICY.md), "Fix plugins".
`tools/package_addon.ps1 -Fix <number>` refuses to package while a box here is open, and
`tools/package_release.ps1` refuses a release while `Released:` is filled in and `Built into:` is not.

For NCP versions:
Problem (tracker link):
Why it cannot wait for a release:
What it changes, and how (functions hooked, memory written):
Source (path and commit):
Released:
Built into:

## Tests

Do every one of them on the signed package itself, and write down what was seen, not only that it passed.

The problem
- [ ] It happens without the fix, on a release build of the version this is for
- [ ] It no longer happens with the fix, the same steps repeated at least ten times

Nothing else changed
- [ ] Survival: a game of at least 30 minutes, controller, with a pause, the shop and a map change
- [ ] Campaign: a mission started, a checkpoint loaded, back to the menu
- [ ] Keyboard and mouse only
- [ ] Multiplayer: menus and a match, or the entry says `"game": "sp"`
- [ ] `GraphicsApi=Vulkan` and `LegacyD3D9`
- [ ] A fresh `mw3ncp_config.ini`, and one with everything switched on
- [ ] With another add-on installed that hooks the same functions, or none does
- [ ] No new lines about it in `proxy_d3d9.log` after the first few, no crash dump

Getting it to players and away again
- [ ] `loader/tests/run_addon_test.bat` and `tools/run_offline_tests.bat` pass
- [ ] Offered, installed and loaded through the updater, on a PC or copy that did not have it
- [ ] Not loaded, and deleted, on the next NCP version
- [ ] Taken back with `"remove"`: gone at the next start
- [ ] The game starts and plays normally after it is gone
