# THIS NEXUS PAGE IS SUNSET

# [GET MW32011NCP ON GITHUB](https://github.com/k8se10/MW32011NCP/releases/latest)

**No new version of MW32011NCP will be uploaded to Nexus again.** The only file that stays here is the long-term support (LTS) version, `v0.0.6-x64`. You can simply use it, and update from inside the game whenever you want to. It's on GitHub, too.

**Everything newer is on GitHub, and only there.** That goes for every new feature, every fix and every live event.

- **New here?** Get the latest version from [GitHub](https://github.com/k8se10/MW32011NCP/releases/latest). Or start with the LTS from this page and update later: the game offers it when it starts.
- **Already on `v0.0.5-x64` or later?** Start the game and say yes to the update. It comes straight from GitHub.
- **On `v0.0.4-x64` or older?** The game can't update itself yet. Get the zip from [GitHub](https://github.com/k8se10/MW32011NCP/releases/latest) and copy it over the old files.
- **Want nothing to change?** Stay on `v0.0.6-x64` and say no to the update. That is what it is for.

**The mod is not sunset, only this page.** It is in active development and stays free.

## What the mod is

Native Community Patches: real controller support, modern graphics and netcode fixes for **Call of Duty: Modern Warfare 3 (2011)** on PC, built into the game's own engine. Not a key mapper and not an overlay: every part works inside the game itself. There is no aim assist, and there won't be.

What the newest version can do, what is still missing and how to set it up is all on [GitHub](https://github.com/k8se10/MW32011NCP#readme).

## About the file here: v0.0.6-x64, the LTS

- **It never changes:** no new features and no fixes, not even for bugs found later
- **It can't join live events** and can't use add-ons or the emote wheel. Those need the latest version from GitHub
- **We still take bug reports for it.** What they lead to is fixed in the next version on GitHub

## Multiplayer and anti-cheat

- **VAC is active in Multiplayer.** No user of this mod has reported a ban, but the risk is real, a notice says so at every launch, and playing with the mod means accepting it
- **Never use this mod with Plutonium.** Its anti-cheat bans DLL injection: 7 days the first time, then permanently

## Installing the LTS

1. Copy **everything in the zip** into your MW3 folder, next to `iw5sp.exe`, overwriting. Keep your `mw3ncp_config.ini`
2. Start the game from Steam as normal

You need a legitimate Steam copy of the current, 64-bit game. The old 32-bit build `v0.3.5-x86` is only for a copy kept on the version from before 3 September 2026. It is unsupported and also on [GitHub](https://github.com/k8se10/MW32011NCP/releases/tag/v0.3.5).

**Game won't start?** Rename `mw3ncp_config.ini` and try again; the mod writes a fresh one. If something looks wrong, `proxy_d3d9.log` in the game folder is the file to attach to a report.

**Uninstall:** delete `d3d9.dll`, `d3d9.pdb`, `NCPConfigurator.exe` and the `plugins`, `tools` and `custom_assets` folders. The game's own files are never changed.

## Help and bug reports

**Not here any more, please.** Bug reports go to [GitHub Issues](https://github.com/k8se10/MW32011NCP/issues), and the guides are in [the wiki](https://github.com/k8se10/MW32011NCP/wiki). For news, help and clips, join the community on Reddit: [r/MW32011NCP](https://www.reddit.com/r/MW32011NCP/).

## Credits and license

[MinHook](https://github.com/TsudaKageyu/minhook), [DXVK](https://github.com/doitsujin/dxvk), [VI Emotes](https://github.com/skicarver522/VI-Emotes) by skicarver522, [OpenAssetTools](https://github.com/Laupetin/OpenAssetTools), [Real-ESRGAN](https://github.com/xinntao/Real-ESRGAN) and others; the full list is in the GitHub README. DLSS uses NVIDIA's own signed files.

Free to use, modify and fork. Neither this project nor anything made from it may ever be sold or charged for. Not affiliated with or endorsed by Activision.

Built in spare time, with no ads and no paid features. If it has been useful to you, a [Ko-fi donation](https://ko-fi.com/officialk8) is optional and genuinely appreciated.

[![Support on Ko-fi](https://ko-fi.com/img/githubbutton_sm.svg)](https://ko-fi.com/officialk8)
