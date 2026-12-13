# Alpha testing in the ray traced scene: material layout and design (static research, 2026-12-13)

Problem: leaves, grass, brush and wire are flat cards whose transparent parts are invisible in the game but solid in
the traced scene, which reads no textures. Result: noise specks (bounce light off empty air) and dark halos (occlusion).

## Runtime layout (x64)

| Item | Offset | Source |
|---|---|---|
| `GfxSurface` (stride `0x20`): `material` | `+0x10` | struct layout; stride already used by the scene builder |
| `XModel.materialHandles` (`Material**`) | `+0x58` | natural alignment; `lodInfo` at `+0x60` is already confirmed by use |
| `XModelLodInfo.surfIndex` (u16; `numsurfs` is `+0x04`) | `+0x06` | struct layout |
| `Material` size `0x80`: `stateBitsEntry[54]` | `+0x20` | renderer notes section 5, matches the engine's accesses |
| `Material.textureCount` (u8) | `+0x56` | struct layout |
| `Material.textureTable` | `+0x68` | renderer notes section 5 |
| `Material.stateBitsTable` | `+0x78` | renderer notes section 5 |
| `MaterialTextureDef` (`0x10`): `semantic` u8, image pointer | `+0x07`, `+0x08` | struct layout; semantic 2 = colour map |
| `GfxImage`: D3D9 texture pointer | `+0x00` | already used for lightmaps |
| `GfxStateBits` (8 bytes): alpha test disabled, function | word 0 bit 11, bits 12-13 | 1 = `> 0`, 2 = `< 128`, 3 = `>= 128` |

Texture coordinates: world vertices (stride 44) have `float2` at `+20`. Model vertices (stride 32) have a packed pair of
half floats at `+20`, u in the high 16 bits, v in the low.

Not yet verified at runtime: the two "struct layout" rows for `materialHandles` and `surfIndex`, and whether cut-out
world surfaces fall inside the lit-opaque range the scene builder reads today. A first build should log, per level,
the cut-out materials it finds by name, to be compared with the offline dump below.

## Offline check

`Unlinker --include-assets material zone/english/mp_dome.ff`: 527 materials, 158 with an alpha test (112 `> 0`,
46 `>= 128`; many are effects and glass that never enter the traced scene). `mc/mtl_brush_grasslowline` and
`mc/mtl_brush_toujanebigbushy` are `>= 128` cut-outs with a colour map (`grass_lowline_col`) as expected.

**Built 2026-12-13** (`rt_scene_x64.cpp`, `rt_debug.comp`); not yet run in the game.

## Design

1. **Find cut-outs at scene build:** per world surface and per model surface, read the material; take the state bits of
   its first used `stateBitsEntry`; cut-out if the alpha test is enabled and it has a colour map.
2. **Alpha masks, not textures:** for each cut-out material lock a small mip of the colour map, keep only alpha
   (for example 128x128, one byte per texel) in one storage buffer. About 16 KB per material, a few MB at most, and no
   bindless textures.
3. **Geometry:** cut-out surfaces go into their own BLAS geometries without the opaque flag; a per-geometry table gives
   index address, texture coordinate address, mask offset and threshold.
4. **Shader:** drop `gl_RayFlagsOpaqueEXT`; in each `rayQueryProceedEXT` loop, for a candidate triangle interpolate the
   texture coordinate, read the mask, and confirm the hit only if it passes. Applies to the primary, occlusion, bounce
   and sun rays.

Cost: candidate tests only on cut-out geometry; slower around heavy vegetation. Also covers chain-link fences and gives
sun shadows leaf shapes.
