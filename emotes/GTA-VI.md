# VI Emotes for GTA VI

> [!NOTE]
> This is the guide from [skicarver522/VI-Emotes](https://github.com/skicarver522/VI-Emotes) v2.0, who made this version.
> Its download links go to upstream's releases, which do not have this fork's changes. What the fork adds is on the
> [front page](README.md).

> [!IMPORTANT]
> # IF YOU HAVE ANY ISSUES, UPDATE [VISE](https://github.com/letilav0/VISE/releases/latest) TO THE LATEST VERSION!

Fortnite-style emote wheel and custom skeletal pose engine for **GTA VI (build 1.0.2.1)** running on **VODKA** or **larp-more-better** with the **[latest version of VISE](https://github.com/letilav0/VISE/releases/latest)** (required — tested on **VISE 0.9.1**, also with the bundled **Kerosene 0.14.0-alpha**).

> Documentazione in italiano disponibile in [`scripts/vi_emotes/LEGGIMI.txt`](scripts/vi_emotes/LEGGIMI.txt).

## Features

- **157 Emotes (20 Wheel Pages)** retargeted onto GTA VI's live ped skeleton via a native C++20 pose engine (`vi-emotes-pose.asi 1.0.59`), including **28 new emotes in v2.0** (group emotes, squad emotes, moving group emotes, and solo Fortnite dances — see [`RELEASE_NOTES.md`](RELEASE_NOTES.md) for the full list).
- **Group Emotes & Squad Formations**: 2-player synced emotes (**You Never Can Tell**, **Bear Hug**, **High Five**, **Fusion! Hah!!**, **Last Forever**, **Shake & Split**, **Feel It**, **Fist Bump**, **Boop!**, **Illegal**, **Bazooka**, **Business Up Front**), 5-player **Go Go Power Rangers**, and moving group emote **Toony Stride** with waiting poses, dedicated Jason ↔ Lucia calibration, 3D hand-contact IK, and fixed partner facing. Starting a group emote automatically turns Party Mode off.
- **Conga Line (new in v2.0)**: start any moving emote (`W` on the wheel) and press **`C`** (or **`R3` + `D-Pad Up`** on controller) to have up to **50** nearby NPCs line up single file behind you and follow your path with foot-matched timing.
- **v4 Clip Retarget, Foot IK & Smooth Stand ↔ Walk Switch**:
  - **113 emotes re-converted** into clip format **v4** (delta from Fortnite's rest pose, retargeted onto each character's own skeleton), plus fixed fingers (`[fingers] game_palm=1`) and toes.
  - **2-bone Foot IK (1.0.58)**: pins the standing foot to the ground to eliminate hopping, sinking, and sliding, with circular Gaussian ground-bias smoothing.
  - **Seamless stand ↔ walk switch (1.0.59)**: tracks the loop's intro offset (`origin_intro`) so switching between standing and walking on moving emotes lands on the exact same beat.
  - **Get Griddy and all traversal emotes re-extracted** to eliminate lag, jerks, and skipped frames.
- **Zero-Stutter Emote Switching & Off-Thread XAudio2**: asynchronous background WAV loader with gapless intro+loop playback, off-thread `DestroyVoice`, 64-clip RAM cache, and background wheel icon pre-warming.
- **Improved Arm, Shoulder & Cloth Stability**: forearms and clavicles keep their authored roll (`elbow_hinge=0`, `clavicle_clamp=0`), GTA VI's standing idle stances are blocked during emotes, and arm/finger tuning is exposed in `plugins/vi-emotes-pose.ini`.
- **Rotation Lock (`Lock rotation during emotes` — ON by default)**: the character keeps facing the same way while you turn the camera during an emote (walking emotes still turn while they walk).
- **True Pause Menu Sync (Audio + Animation)**: OS-level GTA VI pause-state watcher freezes both the song and every dancing skeleton on the exact frame/sample and resumes in lockstep when unpaused.
- **Simulated Cloth & Expressions Sync**: hooks GTA VI's `cloth_job` (`0x048B0590`), `crExpressions` (`0x0435EC20`), `eval_pose` (`0x04DA5740`), and LOD `fast_pose_job` (`0x048AB040`) so clothing physics and muscle/roll helpers follow every emote cleanly.
- **Party Mode / NPC Sync (up to 500 NPCs)**:
  - Faster recruiting (`48` NPCs per pass instead of `18`), real-time tick (`MISC::GET_GAME_TIMER`), and proper release after one-shot (non-looping) emotes.
  - Interrupts active NPC scenarios/sitting/lying down, freezes synced NPCs in place, and immediately releases/ragdolls any NPC hit by a vehicle, damaged, or killed (no "invisible wall").
  - **Self-Healing Sync** & **Persistent Sync**, optional **Music follows you** (ON by default when leaving the party while NPCs keep dancing), and optional **Quick Party Mode** (`Y` outside the wheel, OFF by default).
- **Wheel, Controls & Universal Input Gate**:
  - **Fortnite-style mouse selection**: hold the wheel key and move the mouse to select a slot (no `Alt` needed), camera locked while open, optional hidden centre cursor (hidden by default).
  - **2-key combos** for wheel and Conga Line on KB/Mouse and controller (default pad combo: **`D-Pad Left` + `R3`**; hold either key to keep the wheel open), plus **PS4 DualShock 4 Bluetooth** native HID support.
  - **Universal input gate**: while the wheel is open, inputs are blocked from other menus/mods (Kerosene, Menyoo, vise-menu), and `L1`/`R1` no longer open the weapon wheel.
  - **Context blocking**: phone disabled during emotes; wheel allowed while walking in shops but blocked during shop menus/counter interactions; blocked in scripted cameras/cutscenes (toggleable, ON by default).
  - **VISE 0.9.x wheel font fix** and overlay keep-alive for frame generation.
  - Reorganised VISE menu (`40` emotes per page, guarded under VISE's 1024-value JSON cap).
- **Reset / Unstuck Button**: instant recovery (`R` on keyboard, `Square` / `X` on controller inside the wheel, or VISE menu) stops all audio, clears any stuck state, and releases all synced NPCs.

## Installation

### Step 1: Install the Latest Version of VISE (Required)

> **Important:** You **must** have the **latest version of [VISE](https://github.com/letilav0/VISE/releases/latest)** installed (tested on **VISE 0.9.1**, optionally with the bundled **Kerosene 0.14.0-alpha**). Older VISE builds will reject the plugin or fail to load wheel fonts properly.

1. Close the game and download the latest **`VISE-Runner-Bundle-*-windows-x64.zip`** from **[letilav0/VISE Releases](https://github.com/letilav0/VISE/releases/latest)**.
2. Extract the VISE zip to a temporary folder (do **not** extract it directly on top of your runner yet).
3. Double-click **`Install-VISE.cmd`** and select your runner folder (**VODKA** or **larp / larp-more-better**):
   - The installer automatically places VISE in the right directory (the **VODKA root folder**, or **`bin/`** inside **larp / larp-more-better**).
   - If you also use **Kerosene**, pick the **Kerosene + VISE** option inside `Install-VISE.cmd` so both run cleanly through VISE's `ViceHook.dll` bridge (`Insert` = VISE Menu, `F4` = Kerosene).
   - Keep VISE's `xinput1_4.dll` in place (do not overwrite it with another loader).

### Step 2: Install VI Emotes

1. Download **`VI-Emotes-v2.0.zip`** from the [Releases](https://github.com/skicarver522/VI-Emotes/releases) page (full package with `vi-emotes-pose.asi 1.0.59`, scripts, all 157 emotes, `.vian` clips, audio, icons, and wheel fonts).
2. Extract the archive directly into your **VISE root folder** (VODKA root, or `bin/` on `larp-more-better`) so the files land in:
   ```
   plugins/vi-emotes-pose.asi
   plugins/vi-emotes-pose.ini
   scripts/vi_emotes.luau
   scripts/lib/vi_emotes_rdr.luau
   scripts/lib/vi_emotes_queue.luau
   scripts/lib/vi_emotes_list.luau
   scripts/vi_emotes/LEGGIMI.txt
   scripts/vi_emotes/poses/*.vian
   scripts/vi_emotes/rdr/...
   scripts/vi_emotes/ui/...
   vi_emotes/ui/fn/fonts/...
   ```
   *(The extra `vi_emotes/ui/fn/fonts/` copy at the VISE root is required so VISE 0.9.x resolves the wheel fonts correctly.)*
3. Launch the game. Look for `vi-emotes-pose: ready (..., xaudio2 music ready, pause watcher ready)` and `[VI Emotes] body animations: vi-emotes-pose 1.0.59` in `vise.log`.

## Controls

### Keyboard & Mouse
| Input | Action |
|---|---|
| **Hold `B`** | Open emote wheel (release to play selected emote) |
| **Tap `B`** *(optional)* | Stop player emote / replay last emote *(enable `Quick-tap emote` in VISE menu; OFF by default)* |
| **Mouse** / **`1`–`8`** | Select wheel slot (`0` clears selection; no `Alt` needed) |
| **Mouse Wheel** / **`, .`** / **`PgUp` `PgDn`** | Previous / next wheel page |
| **`C`** | Toggle **Conga Line** during a moving emote (`W`) |
| **`Y`** | Toggle Party Mode (NPC sync ON/OFF & unlock synced NPCs; *Quick Party* outside the wheel is OFF by default) |
| **`R`** *(while wheel is open)* | **Reset / Unstuck** (stop emote, music & unlock all NPCs) |
| **`W`** | Walk during traversal emotes (marked `W` on the wheel) |
| **`A` `S` `D` `Space`** | Exit player emote (synced NPCs keep dancing until unlocked) |

### Controller (PlayStation / Xbox)
| Input | Action |
|---|---|
| **Hold `D-Pad Left` + `R3`** | Open emote wheel (hold either key once open; release to play) |
| **Tap** *(optional)* | Stop player emote / replay last emote *(enable `Quick-tap emote` in VISE menu; OFF by default)* |
| **Right Stick** | Aim wheel slot |
| **`L1` / `R1`** (`LB` / `RB`) | Previous / next wheel page (weapon wheel blocked while open) |
| **`R3` + `D-Pad Up`** | Toggle **Conga Line** during a moving emote (`W`) |
| **`Circle`** (`B`) | Cancel wheel |
| **`Triangle`** (`Y`) | Toggle Party Mode / unlock NPCs |
| **`Square`** (`X`) | **Reset / Unstuck** while wheel is open |
| **Left Stick** | Walk (traversal emotes) or exit player emote |

Custom bindings (single key or 2-key combo) can be changed directly in-game via **`Insert` -> `Extensions & Custom Menus` -> `VI Emotes`**, or edited in `scripts/.data/vi_emotes.json`. The **`Wheel in vehicles`** toggle (off by default), **`Lock rotation during emotes`** (on by default), **`Block wheel in cutscenes`** (on by default), and **`Hide wheel mouse cursor`** (on by default) are also in the same menu. Phone draw is automatically blocked while performing an emote.

## Arm & Finger Tuning (`plugins/vi-emotes-pose.ini`)

`vi-emotes-pose.ini` is re-read every time you start an emote (edit, save, play an emote again — no restart needed):

- `elbow_hinge=0` — `1` restores v1.2's forced elbow hinge with GTA VI's bind forearm twist.
- `clavicle_clamp=0` — `1` restores v1.2's clavicle soft-clamp (~32° from bind).
- `helper_reset=1` — arm/shoulder helper bones: `0` always live (v1.1.1), `1` guard (default), `2` pinned to bind every frame (v1.2, flat shoulders).
- `helper_max_deg=75` / `helper_max_mm=80` — guard limits for `helper_reset=1`.
- `[fingers] game_palm=1` — `1` keeps GTA VI's palm (metacarpals) with the clip's finger curls on top (default, prevents fused fingers); `0` copies raw clip finger rotations.

## Performance / Lowering Dancing NPCs (Party Mode)

By default, Party Mode (`Y`) recruits up to **500 NPCs** within **500 m**. If you experience FPS drops in crowded areas, you can lower both limits at any time:

- **In-game via VISE Menu**: press **`Insert`** -> **`Extensions & Custom Menus`** -> **`VI Emotes`**, then adjust:
  - **`Max NPCs`** (cycles `50`–`500` in steps of `+50`; wraps back to `50` after `500`)
  - **`NPC sync radius`** (cycles `50`–`500 m` in steps of `+50`)
- **Custom exact values via config file**: close the game and edit `scripts/.data/vi_emotes.json`, setting e.g. `"sync_max": 25` (range `1`–`500`) and `"sync_radius": 30` (range `10`–`500`).

## Building from Source

Requires **Visual Studio 2022 Build Tools** (MSVC x64) on Windows.

```cmd
cd poseplug\build
call p.cmd
call t.cmd
```

- `p.cmd` builds `vi-emotes-pose.asi` (`/std:c++20 /O2 /W4 /WX`, static CRT).
- `t.cmd` builds the offline math/retargeting test harnesses (`test_core.exe`, `test_v3.exe`, and `test_v4.exe`).

Run offline tests (requires a `.vian` clip):
```cmd
poseplug\build\test_v3.exe path\to\v3_clip.vian
poseplug\build\test_v4.exe path\to\v4_clip.vian
```

## Repository Layout

- `scripts/vi_emotes.luau` — Wheel UI/HUD, keyboard/mouse/controller input, traversal locomotion, audio bridge, group emotes, Party Mode NPC sync, Reset/Unstuck, and VISE menu integration.
- `scripts/lib/vi_emotes_rdr.luau` — 157-emote catalog metadata.
- `scripts/lib/vi_emotes_queue.luau` — Moving group emotes & Conga Line formation/path-following controller.
- `poseplug/src/plugin.cpp` — Native VISE plugin `1.0.59` (pose/fast-pose/expr/cloth hooks, universal input gate, DS4 Bluetooth HID bridge, mouse sniff, shop/cutscene hooks, spatial ped grid + pool scanner, off-thread XAudio2 music player, OS-level pause watcher, per-slot frame dedup).
- `poseplug/vi-emotes-pose.ini` — Default arm & finger tuning file shipped as `plugins/vi-emotes-pose.ini`.
- `poseplug/src/pose_core.hpp` — Pure C++20 `.vian` v3/v4 loader, C1 cyclic loop closure, RAGE skeleton retargeter, circular Gaussian ground bias, 2-bone Foot IK, 3D Hand Contact IK, and game-palm finger handling.
- `poseplug/test/` — Offline mathematical verification suite (`test_core.cpp`, `test_v3.cpp`, `test_v4.cpp`).
- `converter/` — Python tools (`rdr_to_vian.py`, `rdr_ycd.py`, `rdr_skel.py`) for converting RDR2 `.ycd` emote clips into `.vian`.
- `third_party/vise/` — VISE C/C++ plugin SDK headers (MIT licensed).

## Requirements & Compatibility

- **GTA VI Xbox Series X build `1.0.2.1`** running on **VODKA** or **larp-more-better**
- **Latest version of [VISE](https://github.com/letilav0/VISE/releases/latest)** (**required** — tested on **VISE 0.9.1**, optionally with the bundled **Kerosene 0.14.0-alpha**; all native RVAs are signature-verified at startup before hooking)

## Credits

- Built on **[VISE](https://github.com/letilav0/VISE)** by `letilav0` (MIT License).
- Based on the Red Dead Redemption 2 **[Emote Wheel and HUD](https://www.nexusmods.com/reddeadredemption2/mods/11628?tab=files&file_id=34928)** mod on Nexus Mods (emote catalog, assets, and animation conversion base).
- The v4 retarget method follows the approach of **[dreddsy/GTA-6-Emotes](https://github.com/dreddsy/GTA-6-Emotes)**, reimplemented in C++ on each character's skeleton.
