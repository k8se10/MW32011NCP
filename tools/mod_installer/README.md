# ncp_mod: map mods with backups

Installs mods that change a Survival or single player zone, and removes them again. Needs the NCP mod in the game.

A mod ships only its own scripts and small edits (added or removed entities, table rows, a call hooked into a map script). The zone is rebuilt on your machine from your own game files.

- **Your game files are not changed.** The rebuilt zone goes to `<game>\mods\zones\`, and the NCP mod loads it in place of the original (`[General] ModZones`, which `install` switches on). The changed scripts, entity lists and tables have their originals saved under `<game>\mods\backup\`.
- **Removing** a mod rebuilds with whatever mods are left; removing the last one deletes the rebuilt zone.
- **Read before you install.** Mod scripts run inside your game. `inspect` prints every change and every file, and `install` asks before doing anything.
- **Single player only.** Multiplayer zones are refused.

After a game update or Steam's file verify, `list` says which mods need reinstalling.

```
python ncp_mod.py inspect  <mod folder or .zip>
python ncp_mod.py install  <mod folder or .zip>
python ncp_mod.py list
python ncp_mod.py uninstall <name>
```

Or drag a mod onto `install_mod.bat`. Use `--game "<path>"` if the game is elsewhere. Needs Python 3 and the zone tools built from `tools/iw5oat` (developer tooling for now; not in the release zip).

If the game ships a `patch_<zone>` that replaces a script a mod hooks, the installer hooks that copy too.

The package format is described at the top of `ncp_mod.py`; `example_mod/` is the smallest one.

## Mods here

| Mod | What it is |
|---|---|
| `outbreak/` | A zombie-style Survival mode on Dome, inspired by the MW2 mod AI Zombies eXtreme and written from scratch. Enemies never shoot and hit you in melee. You start with a pistol and 500 and earn 5 per hit on top of Survival's kill money. On the three armoury crates: weapon box (950), full ammo (750), toughness (2500) then fast reload (3000). Kills sometimes drop max ammo, nuke, double money or freeze. Every fifth round is runners. No win condition yet. |
| `example_mod/` | One line of text at map start. |

**State:** install, merge and removal are tested on a copy of a zone. No rebuilt zone has been loaded by the game yet.
