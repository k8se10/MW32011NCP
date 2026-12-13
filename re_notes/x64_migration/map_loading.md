# x64 map loading and map content

**Status:** Investigating (2026-12-13). Zone contents and rebuilding are established offline. Nothing rebuilt has been loaded by the game.

## What a map is made of (Dome)

`mp_dome.ff` holds the level itself, one of each, all named `maps/mp/mp_dome.d3dbsp`: `gfxworld` (render geometry), `clipmap` (collision), `comworld` (lights), `mapents` (entities), `glassworld`, `fxworld`, plus its models, materials, images, shaders, effects and sounds.

`so_survival_mp_dome.ff` (771 KB) is Survival laid over that level:

| Content | Purpose | Editable from source |
|---|---|---|
| `scriptfile` | Survival and map scripts | Yes (`.gsc`, compiled by the Linker) |
| `addonmapents` | Extra entities: spawns, triggers, follower points | See below |
| `stringtable` `sp/so_survival/tier_2.csv` | Wave table | Yes |
| `rawfile` `vision/so_survival_mp_dome.vision` | Colour grading | Yes |
| `pathdata` | AI navigation | No, copied from the original |
| vehicles, weapons, models, effects | | Copied from the original |

## Rebuilding the overlay

`Unlinker.exe` dumps the zone (decompiled scripts, entity text, tables, `zone_source/<name>.zone`). `Linker.exe --x64 ... -l <original zone> <name>` builds a new zone, taking anything without a source file from the original.

- An unedited rebuild lists exactly the same assets as the original.
- An edited script is compiled into the rebuilt zone and reads back.
- Edited entity text was silently ignored until a loader was added for `mapents` and `addonmapents` (`tools/iw5oat/src/ObjLoading/Game/IW5/Maps/LoaderMapEntsIW5.cpp`). With it, a changed value and an added entity both read back (271 entities from 270).
- Unresolved indirect sound references are reported while linking; those sounds live in shared zones.
- Pass Windows-style paths in the search-path lists.

## Not yet known

1. Whether the game accepts a rebuilt zone. The retail overlay and the rebuild both start `IWffu100` (the unsigned magic) with version 1, so no signature is expected; size or checksum checks are unknown.
2. The native load chain: which function picks a level's zones (`mp_*`, `so_*`, `patch_*`, `*_load`). Redirecting a zone does not need it: with `[General] ModZones=1` the mod's `CreateFile` hooks open `mods\zones\<name>.ff` in place of `zone\<language>\<name>.ff`, and log `[mod-zone]` when they do. Adding a zone the game never asks for would.
3. New geometry. `gfxworld`, `clipmap`, `glassworld` and `pathdata` can be copied between zones but not built from source. Custom maps with new geometry need a map compiler, which does not exist here. Variants of existing maps (entities, scripts, placed models) do not.

## Patch zones override the zone's own scripts (2026-12-13)

`patch_so_survival_mp_dome.ff` carries its own `maps/so_survival_mp_dome` scriptfile, and it is the one that runs. A hook placed only in `so_survival_mp_dome.ff` loads (the `[mod-zone]` line appears) and does nothing. Confirmed by a live run of the first Outbreak build. Check `patch_<zone>.ff` and `patch_survival.ff` (which replaces the wave manager, script 1571) before editing a script; `tools/mod_installer` now hooks the patch copy too.
