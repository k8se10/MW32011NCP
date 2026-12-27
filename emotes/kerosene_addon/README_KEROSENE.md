# VI Emotes — Standalone Kerosene Addon (`VIEmotes.asi`)

Standalone native C++ version of **VI Emotes** built against **Kerosene Addon API 1.3** (`Kerosene >= 0.13.5-alpha`) and **ViceHook SDK** — **no VISE required**. Works on every GTA VI PC translation layer that runs Kerosene/ViceHook (VODKA, LARP, VIctory, darner, Nerr, SHADDER, MiniXS).

## Installation (Standalone Kerosene — No VISE)
1. Copy `VIEmotes.asi` into your mods folder next to `Kerosene.asi` and `ViceHook.dll`.
2. Copy the asset folders (`poses/`, `rdr/`, `ui/`) into either:
   - `<mods>/Kerosene/addons/io.github.vi-emotes/` *(recommended)*, or
   - `<mods>/VIEmotes/`
   *(If VISE's `scripts/vi_emotes/` already exists in the same game folder, `VIEmotes.asi` automatically finds and reuses it without duplicating 561 MB of assets.)*
3. Launch the game (or press **Insert** to reload plugins). Open **Kerosene → Addons → VI Emotes**, or hold **D-Pad Left** / **`B`** to open the Fortnite / Classic radial emote wheel.

## Coexistence with VISE
If VISE's `vi-emotes-pose.asi` is loaded in the same process, `VIEmotes.asi` automatically detects it (`GetModuleHandleW(L"vi-emotes-pose.asi")`) and yields cleanly without installing duplicate RVA hooks. Remove `vi-emotes-pose.asi` (and `scripts/vi_emotes.luau`) when running purely in Kerosene standalone mode.

## Rebuilding & Keeping in Sync with VISE
```bat
python tools\gen_data.py
python tools\gen_pose_engine.py
cd build && build.cmd
```
- `tools/gen_data.py` exports all custom `.vian` emotes, group roles, `JL_FIXED` Jason/Lucia spots, touch IK contacts, GTA VI scenarios, and verified `1.0.2.1` native hashes directly from the VISE catalogs.
- `tools/gen_pose_engine.py` adapts `poseplug/src/plugin.cpp` (sharing `poseplug/src/pose_core.hpp` v1.0.37 with per-frame `0.0mm` foot planting, 2-bone arm IK, XAudio2 gapless music + UI SFX, and MinHook RVA hooks).
