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
1. **What the primary and secondary lightmaps each encode — DONE (2026-12-12), from a real `dump_shaders.txt` capture already on disk
   (`shader_dump\` in the live install, ~8200 pixel-shader dumps, disassembled with `fxc /dumpbin`; no new capture needed).**
   - **Primary** (`lightmapSamplerPrimary`, register `s2`; real captured size 1024x2048): sampled once per world pixel shader, at the
     lightmap UV (`v1.zw`), and only the single red/x channel is used. In the ambient shader (`ps_00a68cc0.asm`) it directly scales a
     dynamic light's contribution (`mul_pp r1.xyz, r1, r2.x`) with no squaring at that point — a per-texel shadow/occlusion mask for
     dynamic lights, not the surface's own baked color. This matches `BuildGiData`'s existing comment ("how bright is the surface that
     blocked this ray") but the no-squaring-here detail is new; the file's `value^2` decode assumption may only be right for *some* of
     the formats this texture ships in, not a universal rule — worth re-checking against the real D3D format once logged (see gap below).
   - **Secondary** (`lightmapSamplerSecondary`, register `s3`; real captured size 512x2048 — half the primary's width, same height) is
     genuinely dual-purpose, and the register name is misleading on its own:
     - In any shader variant that also carries a live dynamic light (`lightDiffuse`/`lightPosition`/`lightSpotDir` present in its
       constant table, e.g. `ps_003b66f1.asm`), slot `s3` is rebound to that light's 1D/2D falloff-ramp texture instead — not the
       secondary lightmap at all. The label is a leftover from a shared shader-permutation source; the two roles never overlap in one
       draw since the ambient and per-light passes are separate draws.
     - In the pure ambient pass (no dynamic-light terms at all, e.g. `ps_03c22af4.asm`), `s3` really is the secondary lightmap, and it's
       sampled **twice** at two different, scaled/offset UVs taken from the same lightmap UV (consistent with the texture being an
       atlas of two regions, not one uniform image). Only the **alpha** (`.w`) channel of each of the two taps is used, decoded with
       the identical `v*4.08-2.08` remap the normal map uses just above it in the same shader, giving a compressed 2-component (X,Y)
       direction. That direction is combined with the per-pixel bump-mapped surface normal's own XY via a half-Lambert-style dot
       product (`dp2add`/`rsq`), and the resulting N·L factor scales the **second** tap's RGB, which is added to the **first** tap's
       RGB (itself scaled by a hemisphere-reconstruction factor from the surface normal) — i.e. the secondary lightmap's RGB is real
       bounce-light *radiance*, split across two taps/regions, and its alpha is a packed *dominant incident-light direction* used to
       orient that radiance (and specular) against the per-pixel normal map. The combined RGB is squared (gamma²) right before use —
       this is the one place the engine's existing `value^2` decode assumption is directly confirmed by the real shader.
   - **Real gap found while confirming this**: `DumpLightmapImage` (`rt_scene_x64.cpp`) always writes a 24-bit RGB TGA and silently
     drops the alpha channel, so the existing `dump_shaders.txt` capture can show the bounce-radiance RGB but can never show the
     direction data the shaders above actually read — needed before Stage 3 can verify a rebake reproduces direction, not just color.
   - Evidence: `shader_dump\ps_00a68cc0.{ctab.txt,bin}` (ambient+dynamic, clean primary read), `shader_dump\ps_003b66f1.{ctab.txt,bin}`
     (ambient+dynamic+shadow, shows the `s3` falloff-ramp reuse), `shader_dump\ps_03c22af4.{ctab.txt,bin}` (pure ambient, the clean
     two-tap secondary-lightmap decode) — all disassembled in place with `fxc /dumpbin ... /Fc ...asm`; `shader_dump\lightmap_primary_0.tga`/`lightmap_secondary_0.tga` for the real captured dimensions. Not yet re-derived independently a second time (one capture session, three
     shader variants cross-checked against each other) — treat the two-tap atlas interpretation as well-evidenced, not fully proven.
2. The lightmap texture coordinates in the world vertex data, and seams between charts. (`rt_scene_x64.cpp` already reads per-vertex
   lightmap UVs and per-triangle lightmap index for the AO trace — not yet checked for seam behavior specifically.)
3. Swap one lightmap texture for a marked test image and see it on screen.
4. Bake one map offline and compare with the original.
5. **Where the light grid lives at run time — DONE (2026-12-12), static Ghidra decompile only (headless, no live session).**
   - Found by tracing every function that reads the `r_lightGrid*`/`r_showLightGrid` dvar storage globals (`FindGlobalRefs.java`),
     landing on the real interpolation function `FUN_140190da0` and its three callers.
   - **A single global pointer, `DAT_141887c30`, is the light-grid object.** The grid's own sub-struct sits at a fixed offset inside
     it (`+0x120`, passed everywhere as the "grid" argument), and the raw per-point data array lives at `*(DAT_141887c30 + 0x170)`
     (i.e. `+0x50` relative to the sub-struct) — a flat C array, one grid point per `ushort` index, **168 bytes (`0xa8`) per point,
     no header found between entries**.
   - **Spatial lookup**: `FUN_14018feb0(grid, worldPos, ...)` takes a world-space position and returns up to 8 nearby grid-point
     indices plus float weights (classic trilinear-cube lookup against whatever irregular grid-point placement the level baked) —
     this is the actual "find my light grid cell for this position" entry point a future bake pass would need to either call
     directly or replicate.
   - **Blend/decode**: `FUN_140190da0` takes those indices+weights, reads each point's raw 168-byte entry out of the array above,
     accumulates them as 16-bit fixed point (168 `ushort`s = the entry widened for integer blending), passes the result through the
     existing `[Developer]`-style tweak dvars (`r_lightGridEnableTweaks`/`UseTweakedValues`/`Intensity`/`Contrast`, read from the
     same dvar-handle globals this search started from, via `FUN_1401902b0`), then re-quantizes back to bytes. Its callers
     (`FUN_140190fb0`, `FUN_1401904c0`) each pack a **final 4-byte RGBA** result per call (one call per entity/model, not per grid
     point) — so each 168-byte raw entry almost certainly packs several direction-indexed byte triples (168 ÷ 3 = 56 directions, or
     some other per-direction grouping) that the caller picks/blends from depending on the surface normal it's lighting, rather than
     one flat RGB per grid point — matches this engine's general "ambient cube"/directional-grid convention, though the *exact*
     per-direction layout inside the 168 bytes is not decoded yet (not needed for Stage 1's "where it lives" bar; would matter for a
     Stage-3-equivalent light-grid rebake later).
   - Evidence: `re_notes/x64_migration/lightgrid_globalrefs.txt`, `lightgrid_decomp.txt`, `lightgrid_callers.txt`,
     `lightgrid_decomp2.txt` (all headless-Ghidra output against `ghidra_project_x64_analyzed\iw5sp_x64_full`, not committed —
     scratch RE output, same convention as this project's other `decomp_*.txt`/`callers_*.txt` files).

## Limits and rules
- Detail is bounded by how the original lightmap coordinates are packed, although the replacement can be higher
  resolution.
- Without ray tracing hardware, baking has to run on compute or CPU and will be slow, though only once per map.
- Bakes derive from game content: made on the player's machine and cached, never committed or shipped.
