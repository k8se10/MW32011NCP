# vi_emotes

The emote wheel of [VI Emotes](https://github.com/skicarver522/VI-Emotes), ported to Modern Warfare 3. It ships with
[NCP](../../README.md) from `v0.0.7-x64`:
129 emotes with music, walking emotes, and a party mode that makes everyone nearby dance along. Over 1,100 more are an optional extra
download.

**Status:** works in game. The props of the extra emotes pass every offline check but are not yet tested in game.

**Single player only** (Campaign, Spec Ops, Survival). It reads and draws game characters, which NCP does not do in
Multiplayer, so it is never loaded there.

## Install

1. Install NCP. The wheel is `plugins\vi_emotes.dll`, signed by the project, so it needs no setup. To turn it off, set
   `[Plugins] EmotesEnabled=0` in `mw3ncp_config.ini`.
2. Get the emotes. They are **not** part of NCP. Either:
   - hold **B** on the keyboard in a level and accept the download (latest VI Emotes release, about 600 MB, checked against GitHub's
     SHA-256), or
   - put the release zip, or its unpacked `scripts` folder, in `<game>\plugins\vi_emotes\` and restart.

## Extra emotes (optional)

[CheesyPoofs346's VI Emotes fork](https://github.com/CheesyPoofs346/VI-Emotes) adds over 1,100 Fortnite emotes, most of
them with music. They are off by default and are a separate download: 2.4 GB, or 3.4 GB with their props (3.6 GB
once installed). The download needs about as much free space again while it installs.

- The wheel offers them right after the standard emotes, and once more later if you only have those. You can also turn on
  **Extra emotes** in the plugin menu (F8), or set `[Emotes] ExtraEmotes=1`. The download is the full pack (`fortnite-full-1.2.0`) and its finger fix (`fortnite-fingers-1.3.1`), both
  fixed versions checked against their SHA-256. A dropped connection, or closing the game, carries on where it stopped.
- **Props** (`[Emotes] Props=1`, on by default) adds the props pack, `VI-Emotes-Props-Update-1.4.0.zip` of
  `fortnite-props-1.4.0`: the guitars, karts, thrones and so on of 357 emotes. The plugin turns them into Modern Warfare 3
  models as you play, so they are lit and shadowed like the rest of the level. Nothing is converted or bundled beforehand.
- Or put those zips in `<game>\plugins\vi_emotes\` and use **Import zips** (or restart).
- They go in `plugins\vi_emotes\extra\`, apart from the standard emotes. Only the clips, icons, music and prop
  models are unpacked; the release's own scripts and `.asi` plugin never are.
- In the wheel they come after the standard emotes, A to Z. The letter is shown under the page number; Left and Right
  (D-pad left and right) jump to the next letter. The plugin menu lists only the standard emotes.
- Emotes in both packs appear once, as the standard one. Emotes marked **W** that walk any way follow the stick, not only
  forward.
- About half of these emotes were converted without their loop point: the dance snapped back to its very start and the song
  restarted in the middle. The plugin finds where each dance really loops, joins its song again, and repeats the two
  together. A few more end in the first pose of the dance, which hid where they loop; those are found too. Files on disk are not
  changed.
- The glows, particles and other effects these emotes have in Fortnite are not in the packs. Their author ported effects for
  two emotes, for GTA VI only, and lists the rest as unfinished.
- Turning it off hides them again; the files stay until you delete the `extra` folder.

## Controls

| Action | Keyboard and mouse | Controller |
|---|---|---|
| Open the wheel (hold, release to play) | B | Back/View |
| Choose | Mouse, or 1-8 (0: none) | Right stick |
| Turn the page | Scroll, `,` and `.`, PgUp and PgDn | LB and RB (or LT and RT) |
| Party mode | Y (also without the wheel) | Y in the wheel |
| Reset everything | R in the wheel | X in the wheel |
| Cancel | Esc | B |

Until emotes are installed, Back/View is only the scoreboard. To build the plugin yourself, run `build.bat`.

The original uses D-pad left on a controller. That calls in support in Survival, so Back/View is the default here. The
wheel key and button can be changed in the plugin menu (F8, needs `plugin_menu.dll`), with every other setting. They are
also in `plugins\vi_emotes.ini`, which is read again while the game runs.

Emotes marked **W** keep going while you walk forward. Being hurt, falling, jumping, firing or moving any other way stops
an emote.

## Miku Miku Beam

The standard emote "Miku Miku Beam" counts in first: "1", "2" and "3" pop up over her raised hand and head on the beat,
each with a flash, a disc that empties into a ring of bars, a pillar of light and a glitch as it goes. An equalizer
sweeps round her, and as it fires a flash, rays, spotlights and rings of light on the floor burst out; a big star stands
behind her with small stars and blocks of equalizer bars round her until it ends. The beam itself: the hands gather light, then a beam leaves them for four and a half
seconds. It stays level, follows her hands as they sweep from side to side, and ends at the first wall. You cannot walk during it; the
left stick points where she faces, any way round from the camera's view, to aim it (controller only), and only jump ends it. Everything along it takes damage over time: enemies, hostile vehicles, and objects that can
break, such as barrels and cars. Players, friendly soldiers and turrets are never hurt. Being hurt does not stop this emote, but you can still die.

It hits like a gun: `BeamFireRate` is hits a minute (1000 at first, about a PPSh) and `BeamHitDamage` the health
each hit takes (20 at first, 0 = only the light show), so about 330 damage a second to everything in it. `BeamEffect=0` hides the beam. In
co-op the partner's beam is shown and hurts as well; damage is worked out by the host, with the host's setting. Dancing
party guests do not fire.

## Co-op

When both players have NCP with this plugin, a message says so as the level starts. From then on each sees and hears the
other's emotes, and either can start or end the party. The host's game holds the soldiers; both show the same dancers. The
host's radius and dancer limit apply.

The two copies find each other through a mark in the Steam lobby the game already uses, and talk over Steam. A partner
without the plugin is never sent anything. Only emote names, timing, direction and who is dancing are sent. Both need the
same emote files: one you do not have is not shown. `Share=0` turns all of it off.

## Limits

- Co-op sharing needs this plugin on both sides, see below. A partner without it sees nothing, and a guest in their game
  cannot emote.
- Your partner's Office Chariot has no chair on your screen. Slow motion is off in co-op.
- Party mode holds every soldier in range in place, friend and enemy, so nobody moves or shoots until it ends. Anyone you
  hurt leaves the party and fights again. Soldiers riding something do not join. Dogs stop but do not dance. Helicopters,
  vehicles and turrets carry on as normal.
- Dancing soldiers' guns are hidden and come back when they stop.
- Where a clip bends the neck or head joint very far, the bend is shared by both joints so the neck does not tear. The
  head still faces the same way; only the curve of the neck changes.
- Once you stop dancing, the party's music comes from the dancers themselves, each at full volume within 4 m and silent
  beyond 45 m. You hear which way they are, on headphones or surround speakers; walls muffle them and rooms echo. **3D party
  music** (`Spatial`) turns that part off. The original keeps the music where you started the emote.
- In Campaign, scripted scenes that wait for a held character wait until the party is over.
- Office Chariot sits on whichever chair the level has loaded. Without one, the chair is invisible.
- Props show on your own character only, not on dancing soldiers or your co-op partner. Three props that follow the
  fingers of a grip are left out, and so is one that is empty in the pack. Props use their colour texture without its
  shine or surface detail.
- About 2% of the extra emotes (for example its own "Red Red") have arms twisted in the source clips, so the elbows bend
  oddly. The same dances from the standard pack are fine.
- In co-op, both players need the extra emotes for one of them to be seen.
- The original's GTA-only parts (vehicles, extra wheel pages, custom body animations) have no equivalent here.

## Files

| File | What it does |
|---|---|
| `coop_link.hpp` | Finding and messaging the co-op partner |
| `vi_emotes.cpp` | Plugin entry, input, wheel, menu pages (render thread) |
| `emote.hpp` | The emote: start, stop, walking, party, camera (game thread) |
| `game.hpp` | Engine functions found by signature, the player's body, the pose hook (animation threads) |
| `iw5_rig.hpp` | Fits a clip to a Modern Warfare 3 skeleton |
| `vian_clip.hpp` | Reads the `.vian` clips |
| `zdr_model.hpp`, `prop_clip.hpp` | Read the prop models and their own bone animations |
| `prop_data.hpp` | The prop list, motion tracks, conversion to the engine's vertices, skinning |
| `prop_engine.hpp` | Puts the props in the engine: buffers, materials, models |
| `media.hpp` | Download, import and emote list, standard and extra |
| `beam.hpp` | The Miku Miku Beam: where it goes, its damage, its look |
| `loop_fix.hpp` | Finds the true loop of the extra emotes and their songs |
| `audio.hpp`, `wheel_draw.hpp`, `settings.hpp` | Music, drawing, `vi_emotes.ini` |
| `tests/test_rig.cpp` | Checks the fit of every clip without the game |

Reverse-engineering notes: [`player_body_and_pose_x64.md`](../../re_notes/x64_migration/player_body_and_pose_x64.md) and
[`vi_emotes_props_format.md`](../../re_notes/vi_emotes_props_format.md).

## Credit

VI Emotes is by [skicarver522](https://github.com/skicarver522/VI-Emotes), MIT licence
([`LICENSE-VI-Emotes.txt`](LICENSE-VI-Emotes.txt)). This port follows its clip format, wheel and behaviour. Its release
also contains music and animations that belong to others and that the MIT licence does not cover, which is why none of it
is included here. The same goes for the optional extra emotes, by
[CheesyPoofs346](https://github.com/CheesyPoofs346/VI-Emotes): the plugin only downloads them when asked.
