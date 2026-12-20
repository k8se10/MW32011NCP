# VI Emotes prop models: file format notes

**Status:** Investigating (2026-12-20). The GTA side is solved: all 458 model files parse (every index in range, every texture inside its allocation) and render correctly. The MW3 side is mapped (see "MW3 side" below). Next: the builder in the plugin. Goal: the vi_emotes plugin fetches CheesyPoofs346's `fortnite-props-1.4.0`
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

## MW3 side (x64 iw5sp.exe, static analysis)

**Struct layouts.** Zones load in place, so the zone layout is the memory layout. OpenAssetTools' IW5 headers with
the x64 fork's changes (`ARCH_x64`, 8-byte pointers) match every offset checked in the game code:

| Struct | Size | Fields used | Checked against |
|---|---|---|---|
| XModel | 0x1A0 | +8 numBones, +9 numRootBones, +0xA numsurfs, +0x28 boneNames, +0x30 parentList, +0x50 baseMat, +0x58 materialHandles, +0x60 lodInfo[4] (0x38 each), +0x141 numLods | the plugin's own bone code (+8, +0x28, +0x30, +0x50); the x64 fork's 416-byte header |
| XModelLodInfo | 0x38 | +0 dist, +4 numsurfs, +6 surfIndex, +8 modelSurfs, +0x10 partBits[6], +0x28 surfs | layout arithmetic |
| XSurface | 0x58 | +1 flags (0x40 = skinned), +2 vertCount, +4 triCount, +6 zoneHandle, +0x10 triIndices, +0x18 vertCount[4], +0x20 vertsBlend, +0x28 verts0, +0x30 vertListCount, +0x38 vertList, +0x40 partBits[6] | draw code: surface arrays are walked with stride 0x58 (`FUN_1401b3150`, `FUN_1401b3320`), +6/+0x10/+0x28 read by the buffer helpers, +1 & 0x40 and +0x30/+0x38 read by `FUN_1401a4bc0` |
| XRigidVertList | 0x10 | +0 boneOffset (bone index << 6), +2 vertCount, +4 triOffset, +6 triCount, +8 collisionTree | `FUN_1401a4bc0` (bone = boneOffset >> 6) |
| GfxPackedVertex | 0x20 | xyz, binormalSign, colour RGBA8, texcoord (half u << 16 \| half v), normal, tangent | vertex stride 0x20 (`FUN_14008e2b0`) |
| Material | 0x80 | +0 name, +0x56 textureCount, +0x60 techniqueSet, +0x68 textureTable | x64 fork's 128-byte header (no subMaterials) |
| MaterialTextureDef | 0x10 | +0 nameHash, +4 nameStart, +5 nameEnd, +6 sampler, +7 semantic (2 colour, 5 normal, 8 specular), +8 image | layout arithmetic |
| GfxImage | 0x28 | +0 texture (IDirect3DBaseTexture9*), +8 mapType, +0xB flags (bit 4 = load pending), +0x14 width, +0x16 height, +0x18 depth, +0x1A levelCount, +0x20 name | +0xB confirmed by the core's pending-image pass (`FUN_1400aaa70`) |

Unit vectors pack three bytes plus a scale byte w: component = (byte - 127) * (w + 192) / 32385 (format fact from
OpenAssetTools' `Pack.cpp`, GPL-3.0; our packer is written separately). Image asset type is 0xA.

**Where draws get vertices and indices.** Every surface names a zone slot in its zoneHandle byte. Zone slots are
33 records of 0x100 bytes from 0x140D6B8C8; the per-zone memory part starts at +0x48, so a slot's vertex data base
is +0xA8, index data base +0xB8, D3D vertex buffer +0xE8 and D3D index buffer +0xF0 (addresses in this build:
0x140D6B970 / 0x140D6B980 / 0x140D6B9B0 / 0x140D6B9B8 for slot 0). Two helpers read them and nothing else touches
those fields:

- `FUN_1400a61f0(zone, verts0)`: vertex buffer = slot VB, offset = (int)verts0 - (int)vertex base.
- `FUN_1400a6020(zone, triIndices)`: index buffer = slot IB, first index = (triIndices - index base) / 2.

Draw paths:

- **Rigid surfaces** (flags without 0x40), and every static model: zone vertex and index buffer (`FUN_1401b4fa0`,
  `FUN_1401b3150`, `FUN_1401b3b80`).
- **Skinned surfaces** (flags 0x40) on a body object: `FUN_1401a51f0` skins them on the CPU. If the skin cache is on
  (`DAT_1418331CD`, from `r_fastSkin` via `DAT_1418331CC`, and the cache buffer exists) the result goes in the skin
  cache and the draw (`FUN_140198050`) still takes indices from the zone index buffer. Otherwise the result goes in a
  temp buffer (surface record -2) and `FUN_140198140` copies indices from CPU memory into the dynamic index buffer.
- Two static-model paths also draw straight from CPU memory (`FUN_1401b3320`, `FUN_1401b38f0`).

So a surface built in plugin memory needs its zoneHandle to point at a slot whose buffers are ours. Slot use
(`FUN_1400a8090`): a new zone takes the first slot from 1 to 32 whose name (record +0, 64 bytes) is
empty, and slot 0 is the fallback when every slot is full; slots are never compacted.
Plan: claim slot 32 without a name (zone code skips nameless slots), fill its vertex base, index base, vertex buffer
and index buffer with our own (D3DPOOL_MANAGED, so a device reset leaves them alone), created in the plugin's frame
callback on the render thread. Our props then draw through every path (rigid or skinned, cached or not, shadows).
Risk: if more than 31 zones are ever loaded at once, the engine takes slot 32 and our props draw garbage until it is
unloaded; the plugin checks the slot's name every frame and hides the props if it is taken.

**Materials have to be engine assets.** A draw does not use the surface's material pointer. It reads the material
from the draw key: material = pool[sorted[key & 0x3FFF]] (`FUN_1401b2210`), where the material pool holds Material
structs by value (0x80 each, `FUN_1400a6060`: entries from 0x1409651A8, 0x1260 = 4704 of them) and `sorted` is an
array of 16-bit pool indices (`DAT_141885580`, count `DAT_141887B04`). The sort (`FUN_1401c5e70`, run when zones
finish loading) enumerates asset type 5, sorts, and writes each material's drawSurf (+0x10): sort key (byte +9) at
bits 57-62, sorted index at bits 29-40 (limit 0xFFF), the technique-type bits from the technique set. A copied
material would carry the copied one's sorted index and draw with its textures.

Pools: per-type pool table at 0x1404C2F60 (type 5 = 0x1409651A0: free-list head, then the entries), allocate with
`PTR_1404C2C80[type](pool)`, free with `PTR_1404C2DF0[type](pool, header)` (both used by `FUN_1400a52b0` under the DB
lock, released with `FUN_14024a7f0(&DAT_140C5CEF0)`).

Plan for a prop material: take a pool slot through the engine's own allocator under the DB lock, fill it with a copy
of the body's material (technique set for skinned/rigid model surfaces), our own name and texture table (colour map
= our image; normal and specular maps = the engine's flat images), append its pool index to the sorted list and put
that index in its drawSurf bits 29-40. Every later sort rebuilds the list without our slot (it enumerates registered
assets only), so the plugin hooks the sort and appends again after it, and checks every frame that the slot and list
entry are still ours. Images need no pool slot: drawing reads image->texture only.

Asset types used: 5 material, 0xA image. Pools hold structs by value; the asset entry table (42000 x 0x18) is
separate and is not touched.

Engine globals the plugin needs (all by signature scan, never fixed addresses): the zone slot array (from the
`LEA RCX,[slot+0xF0]` in `FUN_1400a6000`), and the D3D device comes from the frame callback.

## Open

- Header size words (the physical block currently starts at 0x10 + (word 2 rounded down to 16), which holds for the
  files checked).
- Normal type 41 and the vertex buffer's +0x08 word (0x2bb2 for 1859 vertices).
- Which detail level copy belongs to which LOD list, and the 3-vertex placeholder geometries.
- Mip tail placement (only level 0 is needed for conversion; smaller levels can be regenerated).
- Prop skeletons (the pickaxe has a root and trail bones) and the `.zcd` clip format.
- MW3 side: only the material and image fields still need a static check (see below); then the builder itself.

Reference: CodeWalker (`dexyfex/CodeWalker`, `CodeWalker.Core/GameFiles/Resources/Drawable.cs`) reads GTA V Gen9;
this format is a close relative, nearer RDR2 (SOA vertex streams).

## Prop list and motion (from the props release's own scripts, 2026-12-20)

- List: `scripts/lib/vi_emotes_prop_catalog.luau`, `defs["<emote id>"] = { {models={...}, bone="SKEL_R_Hand"|"SKEL_L_Hand"|nil, ox,oy,oz, rx,ry,rz, motion="vi_prop_<hash>", max_guests, scale?, root_space?, native_anim?, grip?}, ... }`. Emote ids are the extra pack's `fn_*` ids. 548 entries: 221 `root_space`, 407 `native_anim`, 16 `scale`, 3 `grip`.
- Motion: `scripts/lib/vi_prop_<hash>.luau` = `{fps=30, frames=N, tag=..., data=<base64>}`; 28 bytes per frame = position xyz + quaternion xyzw (float32), in the source hand's canonical frame. The frame count equals the emote clip's; a walking clip leaves out the intro, so its phase is offset by the difference.
- Sampling: lerp position, slerp rotation, same loop start and loop blend as the clip. `attach(p, q, fix, scale)` = (rotate(inv(fix), p) * scale, inv(fix) * q); `fix` is a per-character calibration. `root_space` entries are relative to the character root.
