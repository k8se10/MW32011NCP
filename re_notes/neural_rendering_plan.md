# Plan: baked lighting and the OpenNR host side (2026-12-12)

NCP's half of the neural rendering work. The SDK's half is
[OpenNR `docs/plan.md`](https://github.com/k8se10/OpenNR/blob/main/docs/plan.md). Background:
`neural_rendering_feasibility.md` and `baked_rt_lighting.md`. Nothing here is started.

Order matters: the network only finishes a good frame, so the frame comes first. Each stage ends with something that
can be checked; stop and review if a check fails.

## Stage 1: find out what the lightmaps are (read only)
- Capture the shaders that sample the primary and secondary lightmaps (`rt_diag_x64.cpp`) and work out what each
  channel encodes. **Done (2026-12-12)** — full writeup with shader evidence in `baked_rt_lighting.md`'s "To confirm"
  item 1: primary = single-channel dynamic-light shadow mask; secondary = two-tap bounce radiance (RGB) + packed
  dominant-light direction (alpha), decoded the same way as the normal map. One real tooling gap found along the way:
  `DumpLightmapImage` drops alpha, so the direction channel can't be visually checked yet — needed before Stage 3.
- Find the lightmap texture coordinates in the world vertex data (done, pre-existing — `rt_scene_x64.cpp` already
  reads per-vertex lightmap UVs and the per-triangle lightmap index), and where the light grid lives at run time.
  **Done (2026-12-12), static Ghidra only**: the grid object is the global `DAT_141887c30` (sub-struct at `+0x120`,
  raw data array at `+0x170`, 168 bytes/point), spatial lookup is `FUN_14018feb0`, blend/decode is `FUN_140190da0`.
  Full trail in `baked_rt_lighting.md` item 5. The exact byte layout inside one 168-byte point isn't decoded — not
  needed for this stage, would matter for a light-grid rebake later.
- **Stage 1 is done.** Both lightmap encodings and the light grid's runtime location are written down with evidence.
  Moving to Stage 2.

## Stage 2: prove replacement works
- Swap one lightmap texture for a marked image at level start, behind an off-by-default `[Developer]` key.
- **Done when:** the mark shows on the right surfaces and the level still loads and unloads cleanly.
- **Result, 2026-12-12 (first in-game run, mp_dome level in Survival, user report): the mark shows.** Lightmap 0's secondary texture (512x2048, D3D format 21 = A8R8G8B8) was overwritten in place and the terrain and building meshes turned magenta and yellow while vehicles and other dynamic objects kept their normal lighting (user report), so the engine reads that texture object every frame and a write to it reaches the screen with no pointer swap. The user first took it for a ray tracing colour bug; the log line `[lightmap-test-mark] ... overwritten with test pattern` and the pattern's colours matched. That split matches the engine's two lighting systems: baked lightmaps for the world surfaces, and the light grid for dynamic objects (vehicles, characters, the weapon), which is the separate Stage 3 follow-up. Still to confirm: the 32-pixel checker layout lines up with the surfaces as expected, and that quitting to the menu and loading another level is clean with the switch on. Tested with the switch off afterwards, the world returned to normal colours.

## Stage 3: bake one map
- Offline bake from the ray tracing scene `rt_scene_x64.cpp` already builds, on the player's machine, cached.
- Reproduce the original lighting first, then improve it. Compare the same camera positions side by side.
- Then modifiers for scripted changes, then the light grid for characters and weapon.
- **Done when:** one map looks better with no seams, no run-time cost, and the user approves it.

## Stage 4: produce the OpenNR inputs
- Fix what already exists first: tessellation (preview) and motion vectors (not validated).
- Export depth, normals, albedo, motion, lighting and HUD and weapon masks from the DXVK fork.
- Move anything that draws after the HUD ahead of the neural pass, or mask it.
- **Done when:** every buffer can be shown on screen and checked against the scene.

## Stage 5: integrate OpenNR
- NCP is the reference host: load the SDK, run it last before the HUD, strength setting down to zero, off by default.
- **Done when:** it holds the frame time budget and turning it off changes nothing else.

## Needs from the user
Playtests at each stage, approval of the look, and AMD and Intel testers before any any-GPU claim.

## Rules
No NVIDIA files or binary analysis. No game content, captured frames or bakes in git or releases.
