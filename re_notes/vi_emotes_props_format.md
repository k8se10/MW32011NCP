# VI Emotes prop models: file format notes

**Status:** Investigating (2026-12-20). Goal: the vi_emotes plugin fetches CheesyPoofs346's `fortnite-props-1.4.0`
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

The first one decoded is SOA, vertex size 24, 3 vertices, and has four elements:

| Semantic index | Offset | Size | Type | Meaning |
|---|---|---|---|---|
| 0 | 128 | 8 | 16 (`R32G32_TYPELESS`) | position, packed into 64 bits |
| 4 | 152 | 4 | 41 | normal (likely 10:10:10:2) |
| 24 | 164 | 4 | 28 (`R8G8B8A8_UNORM`) | colour |
| 28 | 176 | 8 | 16 | texture coordinates |

The SOA streams start at "offset" bytes into a record whose first 0x40 bytes hold a header. Two float3 values in the
header are the bounding box minimum and a per-axis scale (`4.56e-9, 4.81e-9, 9.81e-7`), which suggests positions are
quantized: `min + q * scale`. This is a guess still to be checked against a larger mesh.

## Open

- Header size words, so the physical block start comes from the header and not from inference.
- The vertex buffer's count/stride words (50 vs the format block's 3 vertices), the packed position bit layout,
  normal type 41, and the index buffer (likely the object at geometry +0x40; one candidate holds `0x4b4` and a
  physical pointer).
- Embedded textures: the texture dictionary at shader group +0x08, and their formats.
- Prop skeletons (the pickaxe has a root and trail bones) and the `.zcd` clip format.
- MW3 side: XModel/XSurface/Material/GfxImage layouts for x64 IW5 (OpenAssetTools' IW5 headers, Guilherme's x64 fork),
  then building them in plugin memory and attaching them to the hand bone of the plugin's body object.

Reference: CodeWalker (`dexyfex/CodeWalker`, `CodeWalker.Core/GameFiles/Resources/Drawable.cs`) reads GTA V Gen9;
this format is a close relative, nearer RDR2 (SOA vertex streams).
