# Level builder

Builds a level **on the player's PC, out of the player's own game files**. A level that uses the game's maps, models, textures or animations holds game content, so it can't be shipped. A recipe can: it brings what is yours and says what to take from the game.

NCP ships the tools in `tools\level_builder`:

| Part | What it does |
|---|---|
| `Unlinker.exe` | Reads the game's `.ff` files: models, textures, materials, animations, maps |
| `Linker.exe` | Writes a level (`.ff`) |
| `gsc-tool.exe` | Compiles scripts for `Linker.exe` |
| `python\` | Python with NumPy and Pillow, for the recipe. Nothing else can be imported |
| `licenses\` | Licences, and where the source code of each part is |

## A recipe

A folder with two files, and whatever else the recipe needs:

```ini
; level.recipe
[Level]
name=My level
levels=ncp_mylevel;so_ncp_mylevel
needMb=2000
```

- `levels`: the files it makes. Names begin with `ncp` or `so_ncp` and use small letters, digits and `_`. A name the game has itself is refused.
- `needMb`: free disk space it takes while it works.

```python
# recipe.py
import json, os, subprocess, sys
job = json.load(open(sys.argv[1], encoding='utf-8'))
print('NCP 10 Reading the map', flush=True)       # percent, and what the player sees
tools, zone = job['tools'], os.path.join(job['zones'], 'mp_dome.ff')
subprocess.run([os.path.join(tools, 'Unlinker.exe'), '--include-assets', 'image', '-o', os.path.join(job['work'], 'dump'), zone], check=True, cwd=tools)
# ... then write every level into job['out'] and end normally
```

`job` holds `game`, `zones` (the `.ff` files in the player's language), `tools`, `recipe` (this folder), `work` (deleted afterwards), `out` and `levels`. Set `SOURCE_DATE_EPOCH` to a fixed number and the tools write the same file on every PC, so you can check the result against a checksum.

## How it runs

**By itself, for signed add-ons.** `tools/package_addon.ps1` takes the folder along with `-Content`. Once the add-on is installed, NCP builds the levels: the player waits in the main menu with a progress screen (Esc / B puts it off until the next start), then the game restarts by itself. NCP does so again when a file is missing or a new revision came, and tries again at the next start if something went wrong (`ncp_level_build.log`). The levels go when the add-on goes.

**From your own plugin.** `StartLevelBuild`, `GetLevelBuild` and `CancelLevelBuild` (Core API 9).

Finished levels are in `plugins\levels`; NCP opens them without any setting.

## Putting the tools together

`python make_runtime.py <out folder>` collects them from this PC; `tools/package_release.ps1` does it for every release. Build `tools/iw5oat` first.
