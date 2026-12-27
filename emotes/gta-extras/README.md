# GTA VI, with the extra emotes and the Miku Miku Beam

[VI Emotes](https://github.com/skicarver522/VI-Emotes) **v2.0** (157 emotes, group emotes, Conga Line) together with
[CheesyPoofs346's](https://github.com/CheesyPoofs346/VI-Emotes/releases) 1,100 extra emotes and their props, plus this fork's
changes: true loops, music from the dancers, and a Miku Miku Beam that fires. This is the version in the videos.

**Status:** the v2.0 merge passes its tests offline (133 clips, standard and extra); **not yet run in game**. The earlier
v1.2.1-based version is confirmed in game (GTA VI 1.0.2.1 on VODKA 0.8.1 with VISE 0.9.0).

**Duplicates:** an emote in both packs is always the base pack's (skicarver522's) version, in the list and in its files.

## Install

The order matters: the extras pack holds older copies of some of the base pack's files.

1. Install [VISE](https://github.com/letilav0/VISE) 0.9.0 or newer.
2. Extract CheesyPoofs346's full release and its props pack.
3. Extract VI Emotes **v2.0** over it, replacing files. This puts the base pack's versions back where both have one.
4. Copy this folder's `scripts` over the game's `scripts`, replacing files.
5. Build [`poseplug/`](poseplug) and [`../mikufx/`](../mikufx) (each `build.bat`, from a 64-bit Visual Studio command prompt) and
   copy both `.asi` files, and `mikufx/vi-miku-fx.ini`, into `plugins`, replacing the pose plugin.
6. Turn DLSS on in VODKA (DLAA counts). Without it the beam is drawn on top of the game instead of in it.

The emotes, music and props come from their authors' releases; none are in this repository.

## What the merge does

- The extras' clip files mark their settings differently from the base pack's. They are translated when they load, so both
  kinds mean the same.
- The extras keep their own finger fix, which was tested in game on GTA's hand; the base pack's new one applies to its clips.
- Props: the extras' seat heights still apply; feet are not pinned to the floor while seated.
- The settings menu lists all 1,277 emotes 20 at a time, as the base pack's 40-a-page lists cannot hold them all.

## Miku Miku Beam

- **1, 2, 3** on the beat, then the beam, for four and a half seconds, with the stage show around it.
- The **left stick** turns her to aim. She cannot walk, and only **jump** ends it.
- It hits people and vehicles 1,000 times a minute, throws them down the beam, and vehicles blow up. It never hurts you or anyone
  dancing, and you take 80% less damage meanwhile.
- People, cars and walls hide it, and the game's own exposure and glow act on it.
- The numbers are at the top of `vi_emotes_miku.luau`; the look is in `plugins/vi-miku-fx.ini`.

Known gaps: props on the v2.0 merge are untested (their test needs a skeleton file that is not published). People it hits are pushed but do not go limp yet, as the game refuses the request. Without `vi-miku-fx` a simpler
version is drawn, which needs pictures that are not here.

## What is whose

The emote script, the pose plugin and the props are from [skicarver522](https://github.com/skicarver522/VI-Emotes) and
[CheesyPoofs346](https://github.com/CheesyPoofs346/VI-Emotes), MIT, with our changes. The beam is ours, also MIT.
