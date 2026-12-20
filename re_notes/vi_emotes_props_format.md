# VI Emotes prop models: file format notes

**Status:** Investigating (2026-12-20). The GTA side is solved: all 458 model files parse (every index in range, every texture inside its allocation) and render correctly. Next: building the MW3 model at runtime. Goal: the vi_emotes plugin fetches CheesyPoofs346's `fortnite-props-1.4.0`
release and converts its prop models at runtime into MW3 models, which are never bundled. Plugins may build engine
assets (direct decision, 2026-12-20); the core mod still may not.

## The release

`VI-Emotes-Props-Update-1.4.0.zip`, 1,028,834,151 bytes, sha256
`83e5f481ef5390a4ad34df891b781c07959764cd906e02a30fc957791e25867d`. Props for 364 emotes.

| Path | Count | What it is |
|---|---|---|
| `mods/stream/vi-emotes-props/addon/*.zdr` | 458 | Drawables (meshes and their own textures), ~456 models |
| `mods/stream/vi-emotes-props/addon/*.zcd` | 327 | Clip dictionaries: "prop animation banks" |
| `mods/stream/vi-emotes-props/addon/*.ztyp` | 3 | Archetype definitions |
| `scripts/lib/vi_emotes_prop_catalog.luau` | 1 | Per emote: models, bone (`SKEL_R_Hand`...), offset `ox/oy/oz`, rotation `rx/ry/rz`, `scale`, `motion`, optional `native_anim` |
| `scripts/lib/vi_prop_*.luau` | ~580 | Motion tracks: `{ fps, frames, tag, data = <base64> }` |

The fork published animation converters (`converter/*.py`) but not the tool that wrote the `.zdr` files.

## Container

- Magic `RSC8`, then three u32: a version word (`0x1fb1` for `.zdr`, `0x1f41` for `.zcd`) and two size words whose
  encoding is not decoded yet. They are not RSC7's page flags.
- Data is **uncompressed** and starts at file offset 0x10.
- Virtual (system) pointers are `0x50000000 + x` and map to file offset `0x10 + x`. Physical (graphics) pointers are
  `0x60000000 + x`. In the smallest file (`fnp_656e262adcff.zdr`, 155,600 bytes) the physical block starts at file
  offset `0x6010`, which is inferred from the data, not yet from the header.
- Each model reuses a GTA prop as its shell: the strings say `Prop_Am_Camera_Action_01a`, while the mesh and textures
  are the Fortnite prop's (one larger file names `Pickaxe_Mystic_Male_MESH_LOD0`, `AnimTrail_01/02`).

## Drawable (root at file offset 0x10)

Matches GTA V's `gtaDrawable` layout:

| Offset | Field |
|---|---|
| +0x08 | block map |
| +0x10 | shader group (texture dictionary at its +0x08) |
| +0x18 | skeleton |
| +0x20 | bounding centre (vec3), +0x2C radius |
| +0x30, +0x40 | bounding box min / max |
| +0x50..+0x68 | LOD model lists (high, medium, low, very low): `{ptr, u16 count, u16 capacity}`, 0x20 each |
| +0x70..+0x7C | LOD distances (9998 = unused) |
| +0xA8 | name |

**Drawable model:** +0x08 geometry array, +0x10 u16 count / capacity, +0x18 bounds, +0x20 shader mapping.

**Geometry:** +0x08 points at a vertex-buffer object, +0x40 at another buffer object, +0x58 repeats the vertex
buffer's count word. The fields differ from both GTA V Gen8 and CodeWalker's Gen9 reader.

**Vertex buffer object:** +0x08 u32 (50 in geometry 0), +0x0C u16 4, +0x0E u16 9, +0x10 u32 `0x1601`, +0x18 physical
data pointer, +0x28 and +0x40 pointers. +0x40 points at a **vertex format block** in CodeWalker's
`VertexDeclarationG9` shape: `u32 offsets[52]`, `u8 sizes[52]`, `u8 types[52]`, `u64 data` (bit 0 SOA, bits 2-9
vertex size, bits 10-31 vertex count).

Vertex data is SOA: a 0x80-byte header, then one stream per element at the listed offset. Header +0x60 is a float3
minimum and +0x70 a float3 scale, stored in the order (z, y, x). Each detail level's geometry is stored as its own
copy (each copy starts with the same header).

| Semantic index | Size | Type | Decoding |
|---|---|---|---|
| 0 position | 8 | 16 | 64-bit word `v`: z = bits 8-31 (24 bits); y = (bits 32-47 << 8) OR bits 0-7 (24 bits); x = bits 48-63 (16 bits); each axis = min + q * scale. Found from per-bit flip rates; the scales give the widths exactly (extent / 2^bits). |
| 4 normal | 4 | 41 | Octahedral: x = bits 0-9, y = bits 10-19, each `v / 511.5 - 1`, then unfold (z = 1 - abs(x) - abs(y); where z < 0, x and y become `(1 - abs(other)) * sign`). Bits 20-31 are probably the tangent. Median agreement with the triangle normals 0.976. |
| 24/25 colour | 4 | 28 | RGBA8 |
| 28/29 texcoord | 8 or 4 | 16 / 38 | type 16: two float32 in 0..1 |

**Index data (meshlets).** The geometry's buffer object at +0x40 points (+0x18) at physical data laid out as:
12-byte header (u16 meshlet count, u16 flags, u32 triangle count, u32 vertex-reference count), then one 16-byte
record per meshlet (+0 cone/culling word; +4: low 16 bits = the meshlet's first vertex reference, high 16 = its first
triangle; +8, +12 more culling data), then one u32 per triangle (three 7-bit local indices at bits 0, 7, 14; meshlet
index from bit 21), then u16 vertex references. A triangle's vertex = `refs[first_ref[m] + local]`. Meshlets hold up to
128 triangles and 128 vertex references. The buffer object at geometry +0x40 points (+0) at a record whose +0x18 is
the physical data pointer.

**Which geometry and texture to use.** Each model has one real geometry plus 3-vertex placeholders left from the GTA
shell prop (skip them). The model's shader map (+0x20, one u16 per geometry) sends the real geometry to the one shader
whose slot 0 names an embedded texture. A shader's texture slots (+0x10) point at records whose +0x30 name record holds
a 64-bit hash at +8; the dictionary texture whose own name record (texture +0x30) has the same hash is the match.
Checked on all 458 files: slot 0 of that shader is always the colour map (format 72 or 78, sRGB), and every real
geometry uses that shader.

**Textures.** Texture dictionary (shader group +0x08): +0x20 hash array, +0x30 texture pointer array, +0x38 u16
count. Texture record: +0x18 physical data pointer, +0x38 u16 width, +0x3A u16 height, +0x3F u8 DXGI format
(71 BC1, 72 BC1 sRGB = colour, 83 BC5 = normal map), +0x42 u8 mip count.

Texture data is GPU-tiled. Layout (format facts read from 6to5m's `src/texture/rage.rs`, GPL-3.0; our code is
written separately): 4 KB tiles in row order, 32x16 blocks per tile for 8-byte blocks and 16x16 for 16-byte blocks;
within a tile the byte-address bits from bit 3 are x0 y0 y1 x1 x2 y2 x3 y3 x4 (8-byte blocks) or, from bit 4,
x0 y0 y1 x1 x2 y2 x3 y3 (16-byte blocks). Mips are stored smallest first: a 4 KB tile holding the mip tail (levels at
most half a tile wide and one tile high, at most 8 levels), then the remaining levels from small to large, each
padded to whole tiles. The level 0 offset is therefore the sum of everything before it. Checked: computed allocation
sizes equal the gaps between texture data pointers, and the colour map renders cleanly on the decoded mesh.

## Open

- Header size words (the physical block currently starts at 0x10 + (word 2 rounded down to 16), which holds for the
  files checked).
- Normal type 41 and the vertex buffer's +0x08 word (0x2bb2 for 1859 vertices).
- Which detail level copy belongs to which LOD list, and the 3-vertex placeholder geometries.
- Mip tail placement (only level 0 is needed for conversion; smaller levels can be regenerated).
- Prop skeletons (the pickaxe has a root and trail bones) and the `.zcd` clip format.
- MW3 side: XModel/XSurface/Material/GfxImage layouts for x64 IW5 (OpenAssetTools' IW5 headers, Guilherme's x64 fork),
  then building them in plugin memory and attaching them to the hand bone of the plugin's body object.

Reference: CodeWalker (`dexyfex/CodeWalker`, `CodeWalker.Core/GameFiles/Resources/Drawable.cs`) reads GTA V Gen9;
this format is a close relative, nearer RDR2 (SOA vertex streams).
