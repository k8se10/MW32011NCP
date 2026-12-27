## VI Emotes v2.0 (Big Patch)

> [!IMPORTANT]
> # IF YOU HAVE ANY ISSUES, UPDATE [VISE](https://github.com/letilav0/VISE/releases/latest) TO THE LATEST VERSION!

The biggest update since release: **28 new emotes (157 in total, 20 wheel pages)**, real **group emotes** with other people, a **Conga Line** mode, rebuilt animations with feet that stay on the ground, a reworked wheel and controls, and a long list of Party Mode fixes.
This list covers everything since **v1.2.1** (it includes the unreleased v1.2.2).

Pose plugin: **`vi-emotes-pose.asi` 1.0.59** (was 1.0.23 in v1.2.1).

### Keybind Changes (Stock Defaults vs v1.2.1)

| Action | v1.2.1 | v2.0 (new default) |
|---|---|---|
| **Open wheel (Controller)** | Hold **`D-Pad Left`** | Hold **`D-Pad Left` + `R3`** *(2-key conflict-free combo; once open, hold either key to keep it open — old stock `D-Pad Left` configs auto-migrate)* |
| **Open wheel (KB/Mouse)** | Hold **`B`** | Hold **`B`** *(unchanged; optional 2-key combo now supported in the VISE menu)* |
| **Mouse slot selection** | Hold **`Alt`** (or `vise-mnk` look) | **Just move the mouse** while holding the wheel key *(no `Alt` needed; camera locked while open)* |
| **Conga Line (KB/Mouse)** | — | **`C`** *(new; single key or combo, works outside the wheel by default)* |
| **Conga Line (Controller)** | — | **`R3` + `D-Pad Up`** *(new; combo, works outside the wheel by default)* |
| **Party Mode outside the wheel** | **`Y`** (KB/Mouse, always on) | **OFF by default** *(enable `Quick Party Mode (Y)` in the VISE menu to use `Y` / `Triangle` outside the wheel; inside the wheel **`Y` / `Triangle`** is unchanged)* |
| **Phone during emotes** | Allowed | **Blocked** while actively performing an emote *(free again once you stop dancing, even during Party Mode)* |
| **Page / Cancel / Reset** | `L1`/`R1` (`LB`/`RB`) / `Circle` / `R` or `Square` | Unchanged *(now `L1`/`R1` also work on first wheel open and no longer trigger the weapon wheel)* |

All bindings can be customized (single key or 2-key combo) in **`Insert` → `Extensions & Custom Menus` → `VI Emotes`**.

---

### New Emotes (28)

- **Group emotes, 2 people**: You Never Can Tell, Bear Hug, High Five, Fusion! Hah!!, Last Forever, Shake & Split, Feel It, Fist Bump, Boop!, Illegal, Bazooka, Business Up Front.
- **Squad emote**: Go Go Power Rangers (5 people, in the formation of the original emote).
- **Moving group emote**: Toony Stride. People you walk past join the line, up to 50 people.
- **Solo**: Hurt Knee, Me Rehúso, Cicada, Spend Dat, Shake It, Laugh It Up, The Renegade, Say So, Boneless, Infinite Dab, Rollie, It's Dynamite!, I'm Diamond, Bim Bam Boom.

### Conga Line (new)

- Play any moving emote (`W` on the wheel), then press the Conga key: people nearby line up single file behind you, doing the same emote and walking on your path (up to 50 people). Press it again to stop.
- Default keys: **`C`** (KB/Mouse) and **`R3` + `D-Pad Up`** (pad). Both can be changed in the VISE menu, as a single key or a 2-key combo.
- Works from the wheel or, by default, anytime during an emote (`Conga Line key outside the wheel` in the VISE menu).

### Group Emote System

- Group emotes pick the closest person within 3 m as your partner. If nobody is close, you hold the emote's waiting pose until someone arrives.
- Partners are placed and turned to match the original emote, with measured distances per emote and dedicated Jason <-> Lucia calibration in both orders.
- Hands that should touch (handshakes, fist bumps, high fives, Boop!'s finger on the nose) are corrected in 3D for both bodies' heights.
- Partners keep facing the right way (no random 180° turns).
- Starting a group emote turns Party Mode off.
- The waiting toast and the Party Mode toast are optional and off by default.

### Animations

- **113 emotes re-converted** from the source animations in a new clip format (v4). Arms, hands and fingers now follow the original much more closely on Jason, Lucia and NPCs.
- **Get Griddy and all traversal emotes re-extracted**: no more lag, jerks or skipped frames while walking.
- **Fingers**: no more crossed, fused or interpenetrating fingers. The palm keeps GTA VI's shape and the fingers keep the clip's bend.
- **Toes**: toes no longer point up during emotes.
- **Foot IK (1.0.58)**: the standing foot is pinned to the ground by a 2-bone leg IK, so there is no more hopping, sinking or sliding. Toony Stride used to sink up to 6.6 cm and now stays at 0. The height correction is smooth, with no bounce at every step or loop.
- **Smooth stand <-> walk switch (1.0.59)**: 13 moving emotes (Peko Rap, Toony Stride, Summer, Fireball, Around the World, Stay Afloat, Nitro Fueled, Lil' Diplodoculus, Skibidi, Snoop's Walk, Go Cat Go, I Am Evil Homer, TV Off) jumped to a different part of the dance when you started or stopped walking. Now the switch lands on the same beat.
- **Infinite Dab**: the loop no longer stalls on every repeat.
- Moving group emotes: partners walk with you in formation, in time with you, with their feet matched to yours.

### Wheel, Controls & UI

- **Fortnite-style mouse selection**: while you hold the wheel key, just move the mouse to pick a slot (no `Alt` needed). The camera stays still while the wheel is open, and the centre cursor can be hidden (hidden by default).
- **2-key combos** for opening the wheel, on keyboard and pad. The new default pad combo is **`D-Pad Left` + `R3`**, which clashes with neither the game, Kerosene, Menyoo nor the VISE menu. Once the wheel is open, holding either key keeps it open.
- **PS4 DualShock 4 over Bluetooth** now works for the wheel and for rebinding (direct HID reader).
- `L1` / `R1` now work the first time you open the wheel.
- Animated page dots, NEW / EXP / 2P / WALK badges no longer overlap the slot numbers, and the walk tag is larger.
- Fixed the wheel fonts on VISE 0.9.x, and the overlay stays on with frame generation.
- VISE menu reorganised into sections. The emote list now has 40 emotes per page, and the menu stays under VISE's 1024-value limit (it now adds the new Conga Line settings correctly).
- The wheel slow-motion option has been removed.

### Blocking & Conflicts

- **Universal input gate**: while the wheel is open, your key and pad presses don't reach other menus and mods (Kerosene, Menyoo, vise-menu).
- `L1` / `R1` in the wheel no longer open the weapon wheel or draw a weapon.
- **Shops**: the wheel works while you walk around a shop, and is blocked only while you buy or talk at the counter, clothes menu or barber.
- **Scripted cameras and cutscenes** block the wheel (toggle in the menu, on by default).
- **Phone**: you can't take out the phone while you are doing an emote, because it broke the emote. During Party Mode, once you stop dancing, the phone is free again.

### Party Mode (NPC Sync)

- **Quick Party Mode** (off by default): during an emote, `Y` (pad) or the Party key turns Party Mode on or off without opening the wheel.
- **Faster recruiting**: 48 NPCs per pass instead of 18, with fewer full-area rescans.
- **One-shot emotes** (no loop, e.g. Hurt Knee): when the emote ends, the NPCs are released instead of staying stuck on its last frame. The internal clock now uses real time during big parties.
- NPCs hit by a vehicle react and ragdoll right away (no more "invisible wall").
- Fixed a Party Mode crash.
- **Music follows you** (on by default): if you leave the party while the NPCs keep dancing, the music follows you.

### Performance & Stability

- XAudio2 voices are destroyed off the critical thread, so switching or stopping emotes no longer stutters.
- Heavy debug diagnostics are off by default.
- Hitch diagnostics in `vise.log` help find stutters.
- A failing job can no longer stop the wheel, `Y` or Reset from responding.

---

### Requirements

- GTA VI Xbox Series X build **1.0.2.1** on **VODKA** or **larp-more-better**.
- **Latest version of VISE** (required — download from [letilav0/VISE Releases](https://github.com/letilav0/VISE/releases/latest); tested on **VISE 0.9.1**, optionally with the bundled **Kerosene 0.14.0-alpha**, `Insert` = VISE menu, `F4` = Kerosene).

After installing, `vise.log` should show `[VI Emotes] body animations: vi-emotes-pose 1.0.59`.

### Package Contents (`VI-Emotes-v2.0.zip`)

Full drop-in package containing `plugins/vi-emotes-pose.asi` (`1.0.59`), `plugins/vi-emotes-pose.ini`, all Luau scripts (including the new `scripts/lib/vi_emotes_queue.luau`), all **209 `.vian` clips** (`143` v4 + `66` v3), all **157 emote audio tracks and icons** under `scripts/vi_emotes/rdr/`, wheel UI assets/SFX/fonts under `scripts/vi_emotes/ui/`, and the root `vi_emotes/ui/fn/fonts/` copy needed by VISE 0.9.x.

### Credits

- Built on **[VISE](https://github.com/letilav0/VISE)** by `letilav0`.
- Based on the RDR2 **[Emote Wheel and HUD](https://www.nexusmods.com/reddeadredemption2/mods/11628?tab=files&file_id=34928)** mod on Nexus Mods.
- The v4 retarget method follows the approach of **[dreddsy/GTA-6-Emotes](https://github.com/dreddsy/GTA-6-Emotes)**, reimplemented in C++ on each character's skeleton.
