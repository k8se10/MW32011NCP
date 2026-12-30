# Frequently Asked Questions

## General

### What is this project?

**Native Community Patches** for Call of Duty: Modern Warfare 3 (2011). Its main piece is native controller support. It hooks the game's own internal functions to drive analog movement, look and buttons directly, rather than being a keyboard/mouse mapper with a controller icon on it. It also ships visual and performance enhancements and fixes for real vulnerabilities in the game's netcode. See [[Technical Documentation]] for how it works.

### Why was this created?

MW3 (2011) shipped on PC with **no controller input path at all**. The binary's import table shows it, and there's no hidden setting to unlock. The Xbox 360 and PS3 versions supported controllers natively; this project rebuilds that experience for PC.

### Is this official?

No. It's an independent community project, not affiliated with, endorsed by or sponsored by Activision, Infinity Ward or any of their affiliates.

### Is this safe to use? Will I get banned?

- **Campaign/Survival** (`iw5sp.exe`): no anti-cheat has been found active on this binary.
- **Retail Multiplayer** (`iw5mp.exe`): VAC is active there. No user of this mod has reported a ban, but the risk is real, and every Multiplayer launch shows a notice saying so. Using the mod in Multiplayer means accepting that risk.
- **Plutonium Multiplayer: do not use this mod.** Plutonium's anti-cheat bans DLL injection and memory access (7 days on a first offense, permanent after). See [[Compatibility]].

## Technical

### Which download do I need, x64 or x86?

Almost everyone needs the latest **`-x64`** release: MW3 on Steam has been a 64-bit game since its 2026-09-03 update. **`v0.3.5-x86`** is a frozen Legacy build, only for a copy of the game kept on the old 32-bit version. The [[Installation Guide]] explains how to check.

### Does this work with Multiplayer?

**Partly.** Multiplayer has controller menu navigation, plus Vulkan (since `v0.0.7-x64`), render scale, the performance fixes and the netcode security fixes. Controller movement, aiming, firing, Sprint and Hold Breath in a match are built but held back from every release so far over a movement jitter bug, so use keyboard/mouse for those. `iw5mp.exe` is a separate binary from Campaign/Survival and every Multiplayer feature is reverse-engineered for it separately.

### Does this support all controllers?

Any XInput controller works, which covers every Xbox controller. DualSense (PS5) controllers are read natively over USB or Bluetooth, without Steam Input; gyro aim for DualSense is a preview feature, off by default. DualShock 4 works through an XInput wrapper such as Steam Input or DS4Windows. See [[Controller Setup]].

### Does this work on Steam Deck / Linux?

It runs through Proton. Keep `GraphicsApi=Vulkan` (the default), because the game's own Direct3D 9 mode doesn't work there. It isn't regularly tested, and nobody has confirmed the x64 line on a Steam Deck yet; players did report the old 32-bit line working on one. See [[Compatibility]].

### Why doesn't [feature X] work yet?

Check [[Known Issues]] first. It lists what's confirmed working, what's built but not yet live-tested, and what isn't done. This is alpha software, and most gaps are documented and understood rather than silent bugs.

### How does this actually work, technically?

The game loads `d3d9.dll` from its own folder (standard Windows DLL search order). That `d3d9.dll` is a small loader. The mod itself (NCP) is `plugins\mw32011ncp.dll`, the netcode security patches (NSP) are `plugins\mw32011nsp_security.dll`, and the emote wheel is `plugins\vi_emotes.dll`. The mod finds the game's internal input functions by signature scanning once at startup, hooks them, and feeds them from the controller on the game's own frame tick. See [[Technical Documentation]].

## Development

### When is the next release?

There's no fixed date, and after the New Year events things will probably be quieter for a while. `v0.0.8-x64` is the current release and `v0.0.6-x64` is the long-term support (LTS) release. See [[Changelogs]] for what each release shipped.

### Can I contribute?

Yes. Read [`CONTRIBUTING.md`](https://github.com/k8se10/MW32011NCP/blob/main/CONTRIBUTING.md) and [`CODE_STANDARDS.md`](https://github.com/k8se10/MW32011NCP/blob/main/CODE_STANDARDS.md) on GitHub before opening a pull request.

## See Also

- [[Known Issues]]
- [[Compatibility]]
- [[Troubleshooting]]
