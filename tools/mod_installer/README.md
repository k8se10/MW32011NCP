# ncp_mod: map mods with backups

Installs mods that change a Survival or single player zone, and removes them again.

A mod ships only its own scripts and small edits (added or removed entities, table rows, a call hooked into a map script). The zone is rebuilt on your machine from your own game files.

- **Backups.** The original zone is copied to `<game>\mods\backup\` before the first change, with each changed script, entity list and table beside it. Uninstalling rebuilds from that copy with whatever mods are left; removing the last one restores the original file.
- **Read before you install.** Mod scripts run inside your game. `inspect` prints every change and every file, and `install` asks before doing anything.
- **Single player only.** Multiplayer zones are refused.

```
python ncp_mod.py inspect  <mod folder or .zip>
python ncp_mod.py install  <mod folder or .zip>
python ncp_mod.py list
python ncp_mod.py uninstall <name>
```

Or drag a mod onto `install_mod.bat`. Use `--game "<path>"` if the game is elsewhere. Needs Python 3 and the zone tools built from `tools/iw5oat` (developer tooling for now; not in the release zip).

The package format is described at the top of `ncp_mod.py`; `example_mod/` is the smallest one.

## Mods here

| Mod | What it is |
|---|---|
| `outbreak/` | A Survival mode on Dome, first cut: enemies do not shoot, they hunt you in melee, in rising numbers and speed, with hounds, exploding enemies and juggernaut brutes. Money, armouries and air support are unchanged. |
| `example_mod/` | One line of text at map start. |

**State:** install, merge, removal and restore are tested on a copy of a zone. No rebuilt zone has been loaded by the game yet.
