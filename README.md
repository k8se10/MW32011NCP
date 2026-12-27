<div align="center">

# 🕺 VI-MW3-Emotes

### Fortnite-style emotes for GTA VI and Call of Duty: Modern Warfare 3 (2011)

**An emote wheel with over a hundred dances, music you can walk around, and a party mode that gets everyone nearby
dancing. One maintained fork, two games.**

[![Last commit](https://img.shields.io/github/last-commit/k8se10/VI-MW3-Emotes)](https://github.com/k8se10/VI-MW3-Emotes/commits/main)
[![License](https://img.shields.io/badge/license-MIT-blue)](LICENSE)
[![Support on Ko-fi](https://img.shields.io/badge/support-ko--fi-FF5E5B?logo=ko-fi&logoColor=white)](https://ko-fi.com/officialk8)

**[🪖 Modern Warfare 3](mw3/README.md)** ·
**[🌴 GTA VI](GTA-VI.md)** ·
**[✨ What this fork adds](#what-this-fork-adds)** ·
**[🚀 Install](#install)** ·
**[🩹 Known gaps](#known-gaps)** ·
**[🎮 NCP](https://github.com/k8se10/MW32011NCP)**

</div>

---

> [!IMPORTANT]
> **No release here yet.** Everything below marked ✅ is in this repository and can be built from source today. The first
> packaged release comes after the known gaps in the extra emotes' songs are closed.

## 🎯 Two games, one wheel

| | 🪖 **Modern Warfare 3 (2011)** | 🌴 **GTA VI** |
|---|---|---|
| **What it is** | A plugin for [NCP](https://github.com/k8se10/MW32011NCP), written for this project | Upstream's VI Emotes v2.0 with our changes |
| **Where it works** | Campaign, Spec Ops and Survival, with co-op | Story mode, build 1.0.2.1 |
| **Emotes** | 129, plus over 1,100 optional extras | 157, with group emotes; or 129 plus over 1,100 extras |
| **Guide** | [`mw3/README.md`](mw3/README.md) | [`GTA-VI.md`](GTA-VI.md) |

<a id="what-this-fork-adds"></a>

## ✨ What this fork adds

[VI Emotes](https://github.com/skicarver522/VI-Emotes) by skicarver522 gave GTA VI its emote wheel, its clip format and
its party mode. This is what has been built on top of it here.

### 🪖 The whole Modern Warfare 3 version

MW3 has no emotes, no third-person player and no way to play custom animations. The plugin brings all of it:

- 🧍 **You can see yourself.** It draws your own body in third person and poses it, then hands the view back when you stop.
- 🦴 **GTA clips on a 2011 skeleton.** Every clip is fitted to the game's own characters as it plays, with neck bends
  shared between joints so heads stay on.
- 🎉 **Party mode on MW3's soldiers.** Friends and enemies nearby stop fighting, put their guns away and dance in time.
- 🔊 **Music with a place in the world.** It comes from whoever is dancing, with direction, walls that muffle it and rooms
  that echo.
- 🤝 **Co-op.** If your partner has the plugin too, you see and hear each other's emotes and share the party.
- 🎸 **Props turned into MW3 models while you play.** The extra pack's guitars, karts and thrones are converted on your PC
  and lit like the rest of the level. Nothing converted is shipped.
- 💙 **A Miku Miku Beam that fires.** A 1-2-3 countdown on the beat, a real beam you aim with the left stick, and a full
  stage show around it: stars, spotlights, equalizers and rings on the floor. It hits enemies, vehicles and barrels like
  a machine gun.

### 🌴 Changes to the GTA VI version

| Change | State |
|---|---|
| Party music comes from the dancers, from the left or right, and fades with distance | ✅ |
| Walls can muffle the party's music (optional) | ✅ |
| NPCs put their weapons out of sight while they dance | ✅ |
| The wheel keeps its buttons to itself. v2.0 does this too; ours also waits for A, the sticks and the mouse buttons to be let go | ✅ |
| Imported emotes loop where the dance really loops, instead of snapping back to the start | ✅ |
| All of it together with the 1,100 extra emotes and their props, on v2.0 ([`gta-extras/`](gta-extras/README.md)) | 🚧 Merged and tested offline, not yet in game |
| Miku Miku Beam with damage, knockback and the full stage show | ✅ [With the extra emotes](gta-extras/README.md), drawn [into the game itself](mikufx/README.md), behind people and walls |

The first five were offered to upstream in
[pull request #17](https://github.com/skicarver522/VI-Emotes/pull/17), closed on 27 December 2026 without an answer. This
fork is maintained on its own from here on.

<a id="install"></a>

## 🚀 Install

**Modern Warfare 3**

1. Install [NCP](https://github.com/k8se10/MW32011NCP#install). The plugin needs a build with Plugin API 2, which is on
   NCP's `main` and comes with its next release.
2. Run `mw3/build.bat` from a 64-bit Visual Studio command prompt and copy `vi_emotes.dll` to `<game>\plugins\`.
3. Set `[Plugins] Enabled=1` in `mw3ncp_config.ini`.
4. Hold **B** (or **Back/View**) in a level and accept the emote download.

Controls, settings and the extra emotes are in the [MW3 guide](mw3/README.md).

**GTA VI**

With the extra emotes and the Miku Miku Beam: follow [`gta-extras/`](gta-extras/README.md).

Without them: follow the [GTA VI guide](GTA-VI.md) for VISE and the emotes, then put this repository's `scripts` folder over it and build
the pose plugin with `poseplug\build\p.cmd`.

<a id="known-gaps"></a>

## 🩹 Known gaps

| Gap | Where |
|---|---|
| Some extra emotes' songs were cut short by their converter, so they jump back on the beat instead of playing on | Both |
| About 2% of the extra emotes have twisted arms in their source clips | Both |
| Glows and particles from Fortnite are missing from nearly every emote; they were never in the packs | Both |
| People hit by the Miku Miku Beam are pushed but do not go limp | GTA VI |
| Props show on your own character only | MW3 |
| No emotes in Multiplayer, on purpose | MW3 |

Found something else? [Open an issue](https://github.com/k8se10/VI-MW3-Emotes/issues) and say which game it is.

## 📦 No emotes in this repository

Dances, music, icons and props belong to other people, so none of them are here. They are downloaded from their authors'
own releases, and checked before they are used. Emote music can be copyrighted: keep that in mind if you stream.

## 🙏 Credits

- **[skicarver522](https://github.com/skicarver522/VI-Emotes)**: VI Emotes, the GTA VI version this is a fork of.
- **[CheesyPoofs346](https://github.com/CheesyPoofs346/VI-Emotes)**: over 1,100 extra emotes and their props.
- **[letilav0/VISE](https://github.com/letilav0/VISE)**: the script extender the GTA VI version runs on.

Licensed under [MIT](LICENSE), both versions. NCP has its own licence, which does not apply here. Not connected to or
endorsed by Epic Games, Rockstar Games or Activision.
