# Baked ray-traced lighting (user idea, 2026-12-12: research only, no code)

Instead of tracing every frame, ray trace each map once and give the game better versions of the lighting it already
reads. MW3 maps have a fixed time of day, so most of the light never changes.

## Why it suits this engine
- The game already lights the world from baked **lightmaps** and lights moving things from a **light grid**.
- `rt_scene_x64.cpp` already finds the primary and secondary lightmap textures and each surface's lightmap index, and
  builds ray tracing acceleration structures for the world and static models at level start.
- Replacing the textures means the game's own shaders apply the result. No screen-space composite, so none of the
  ghosting over the weapon and hands that the live version has, and no run-time cost.
- Any GPU can use a finished bake, with or without ray tracing hardware.

## What changes at run time ("modifiers")
Scripted light changes, power cuts, sandstorms and destruction need alternate bakes or an adjustment on top. Muzzle
flashes and explosions stay the game's own dynamic lights. Moving characters and the weapon get light from a re-baked
light grid, or stay as they are at first.

## To confirm, in order
1. What the primary and secondary lightmaps each encode (`rt_diag_x64.cpp` can capture the shaders that read them).
2. The lightmap texture coordinates in the world vertex data, and seams between charts.
3. Swap one lightmap texture for a marked test image and see it on screen.
4. Bake one map offline and compare with the original.
5. Where the light grid lives at run time.

## Limits and rules
- Detail is bounded by how the original lightmap coordinates are packed, although the replacement can be higher
  resolution.
- Without ray tracing hardware, baking has to run on compute or CPU and will be slow, though only once per map.
- Bakes derive from game content: made on the player's machine and cached, never committed or shipped.
