# Known Issues — MW32011DXVK

Real, tracked issues specific to fitting DXVK to Call of Duty: Modern
Warfare 3 (2011)'s IW5 engine. See `README.md` for why this fork exists
and its own real scope. Same conventions as the sibling `MW32011NCP`
project's own issue trackers: a `**Status:**` line first, dated
investigation rounds after, `issue #N` cross-reference form.

---

## Index

- [#1](#1-motion-blur-post-process-pass-produces-no-visible-effect) — Motion blur post-process pass produces no visible effect — **Resolved (not a DXVK bug)**
- [#2](#2-dlss-required-vk_nvx-extensions-never-enabled-on-native-windows) — DLSS-required `VK_NVX_*` extensions never enabled on native Windows — **Partially Resolved**
- [#3](#3-curved-surface-tessellation-pn-triangles-for-d3d9-draws) — Curved-surface tessellation (PN triangles) for D3D9 draws — **Investigating** (implemented incl. crack-free mode, untested in game)
- [#4](#4-ray-query-extensions-for-a-host-renderer) — Ray query extensions for a host renderer — **Investigating** (option built, untested in game)

---

## #1: Motion blur post-process pass produces no visible effect

**Status: Resolved (not a DXVK bug) — root cause was in `MW32011NCP`'s own game-logic code, fixed there, unrelated to this fork's own source. See the "Resolution" section at the bottom for the full story; the investigation trail below is preserved as-written for the real, useful DXVK-source-level findings it turned up along the way.**

### Summary

`MW32011NCP` (the sibling controller/enhancement mod this DXVK build serves)
ships a real, opt-in `[Video] MotionBlurEnabled` full-screen post-process
pass: a camera-only directional blur, drawn once per frame as a
pre-transformed (`D3DFVF_XYZRHW`) screen-space quad via `DrawPrimitiveUP`,
sampling a captured copy of the real backbuffer through a real, compiled
`ps_2_0` pixel shader.

With `[Video] GraphicsApi=Vulkan` selected (loading this DXVK build in
place of the real system `d3d9.dll`), the game launches and renders
correctly — main menu, in-level gameplay, and `[Video]
InternalRenderScalePercent` (internal render-resolution upscaling) all
confirmed working live, 2026-09-23. Motion blur specifically does not:
the pass runs every real frame with no error of any kind, but produces
**zero visible effect** on screen.

### What's confirmed, via direct investigation on the `MW32011NCP` side

All of the following were confirmed via real diagnostic logging and/or
direct reads of this project's own DXVK source (not assumed):

1. **The pass genuinely executes every frame.** `MW32011NCP`'s own gating
   logic (menu-active / in-level / native `clcState` checks — pure
   native-engine-memory reads, unrelated to which D3D9 backend is active)
   passes, and `DrawFullScreenPass` (the shared capture+quad-draw function
   motion blur, FSR sharpening, and SMAA all use) is genuinely reached and
   called, confirmed via a one-time diagnostic log line.
2. **The pixel shader compiles successfully.** `CreatePixelShader` against
   this DXVK build's own `Direct3DCreate9`-returned device succeeds for the
   real, precompiled `ps_2_0` motion-blur bytecode — no failure logged.
3. **`SetFVF`/vertex declaration is not the cause.** Read directly from
   this fork's own `src/d3d9/d3d9_device.cpp`:
   `D3D9DeviceEx::DrawPrimitiveUP` requires a non-null bound vertex
   declaration to succeed at all (`D3DERR_INVALIDCALL` otherwise), and
   `D3D9DeviceEx::SetFVF` genuinely creates/binds a real, correctly-typed
   `D3D9VertexDecl` for a non-zero FVF value. `MW32011NCP` tried explicitly
   calling `SetFVF(D3DFVF_XYZRHW|D3DFVF_DIFFUSE|D3DFVF_TEX1)` (matching the
   quad's own real vertex layout) immediately before the draw, live-tested
   it — **no visible change**. Reverted on the game-mod side (real, if
   modest, state-mutation risk with zero confirmed benefit) but the source
   read itself stands: declaration state was provably correct during that
   test and still produced nothing, ruling this class of cause out.
4. **The fixed-function-vertex + programmable-pixel-shader combination is
   a real, designed-for DXVK code path, not inherently broken.** Confirmed
   via `D3D9DeviceEx::UseProgrammableVS()`/`UseProgrammablePS()`: a bound
   `D3DFVF_XYZRHW` (`HasPositionT`) declaration correctly routes vertex
   processing through DXVK's own fixed-function emulation
   (`src/d3d9/shaders/d3d9_fixed_function_vert.vert`), independent of
   whether a real programmable pixel shader is also bound (it is, here) —
   this exact combination is real, legitimate D3D9 usage DXVK is built to
   support, not an edge case being hit by accident.
5. **`D3DRS_FOGENABLE` was tried and live-disproven as the cause.** This
   fork's own `UpdateFog()` (`d3d9_device.cpp`) carries a direct comment
   flagging pre-transformed (`PositionT`) vertices as a genuine W-fog edge
   case ("PositionT also implies W fog, some D3D6 jank apparently relies
   on that") — a real, source-grounded lead, since the quad's `rhw=1.0` on
   every vertex is a degenerate input for that computation. `MW32011NCP`
   added an explicit fog-disable (save/force-off/restore) around this
   pass, live-tested it — **"confirmed still no-op."** Kept on the
   game-mod side regardless (a full-screen post-process pass has no
   business being affected by ambient fog state, a real correctness
   improvement independent of whether it was ever the actual cause here),
   but ruled out as the explanation.

### Real, not-yet-tried next steps

- **A genuine live/debug session against this fork's own build**, once a
  working build toolchain exists (see the project-wide "Real status"
  section of `README.md` — Meson build setup is real, unstarted
  groundwork), to observe the actual Vulkan calls DXVK emits for this
  specific draw call and pipeline state, rather than continuing to reason
  about it from source alone.
- **The actual backbuffer-capture step** (`StretchRect` from the real
  swapchain backbuffer into an offscreen, same-size/same-format,
  point-filtered texture) has not yet been directly investigated on the
  DXVK side — real, remaining candidate, not yet ruled in or out.
- **A genuinely useful, zero-code-risk diagnostic already available on the
  `MW32011NCP` side, not yet run**: `[Video] SmaaEnabled=1` +
  `SmaaDebugView=3` ("plain capture-redraw test, no SMAA math") exercises
  the exact same shared capture/quad-draw pipeline, independent of motion
  blur's own pixel-shader math. If that also shows no visible change, it
  isolates the bug to the shared capture/composite pipeline itself, not
  anything motion-blur-specific.

### Resolution, 2026-09-23 (same day) — not a DXVK bug at all

A real, working native-Windows DXVK build toolchain was set up (MSYS2 +
MinGW-w64 GCC + Meson + Ninja + glslang, plus the pinned Vulkan-Headers/
SPIRV-Headers/libdisplay-info/dxbc-spirv submodule commits this fork's
`git subtree` merge preserved as gitlinks but never fetched), producing a
genuine, working, diagnostic-instrumented build of this fork
(`Logger::warn` added to `D3D9DeviceEx::DrawPrimitiveUP` in
`src/d3d9/d3d9_device.cpp`, since reverted — this project's own diagnostic
build was a real, live-tested artifact, not a permanent source change).
Live-testing that build did not itself reveal the cause, but it enabled the
decisive test: **keyboard/mouse motion blur was confirmed working
correctly under this exact DXVK build** ("blur works on vulkan"). If this
fork's own D3D9-to-Vulkan translation were the real cause, K+M motion blur
would show the identical symptom controller did — it didn't. This
conclusively rules out DXVK/the Vulkan backend as the cause.

The real bug was in `MW32011NCP`'s own `proxy_d3d9/src/analog_input_hooks_x64.cpp`
(`Hook_MovementTick`) — a same-day commit (`fa3ae124f`) had replaced the
previously-working controller/gyro-only direct motion-blur delta capture
with a universal pre/post-native-call accumulator diff, intending to add
real K+M support. It did fix K+M, but broke controller: a real, large
single-tick controller-stick delta does not round-trip through the native
compressed usercmd angle-pack step the same way a small, natural mouse
delta does, so the diff under-reported the true controller-intended delta.
Fixed on the `MW32011NCP` side with a hybrid capture (direct controller/
gyro values when they contributed this tick, the diff technique only when
neither did) — see `MW32011NCP/re_notes/known_issues_x64.md` issue #2's
own newest round for the complete root-cause and fix record. Live-confirmed
fixed by the user the same day.

**What this means for this fork going forward**: no real, confirmed
MW3/IW5-specific DXVK patch exists yet. The real, useful outcome of this
investigation is the now-working DXVK build toolchain itself (genuine
groundwork for whatever future MW3-specific DXVK quirk actually does turn
up — see `CLAUDE.md`'s own framing: "the fork will stay useful for future
issues and bugs"), plus five real, source-grounded DXVK behaviors now
directly confirmed correct for this engine's usage pattern (see "What's
confirmed" above) that a future investigation won't need to re-derive.

Also corrected here: the "VULKAN 60 FPS 16.6ms" on-screen corner text
originally cited elsewhere in this project's docs as "DXVK's own built-in
HUD indicator" is a real misattribution — it's RivaTuner Statistics
Server's own overlay, unrelated to DXVK (this fork's own real HUD, gated
behind the `DXVK_HUD` environment variable, was never enabled during this
investigation).

### Cross-references

- `MW32011NCP/re_notes/known_issues_x64.md` issue #2 — the full,
  chronological live-test/investigation trail on the game-mod side,
  including the real positive finding (frame pacing/smoothness under
  DXVK reported as "the best the game has ever felt") independent of this
  specific bug, and the complete root-cause/fix record for the real bug.
- `MW32011NCP/re_notes/x64_migration/vulkan_dlss_pipeline_research.md` —
  the broader Vulkan/DLSS architecture research this DXVK integration
  serves.

---

## #2: DLSS-required `VK_NVX_*` extensions never enabled on native Windows

**Status: Partially Resolved — `dxvk.enableNvCudaInteropNative` built and live-confirmed working (both extensions report `1`, previously `0`). A second, separate patch (`DXVK_VULKAN_LOADER_OVERRIDE`) for Streamline's mandatory swapchain hooks is written and build-verified, not yet live-tested. The actual `slGetFeatureRequirements(DLSS)` call still failed on the same live run (`eErrorFeatureMissing`) — root cause was unrelated to this issue (the DLSS plugin binaries were never deployed alongside the interposer; fixed on the `MW32011NCP` side via embedding, 2026-09-24) — a fresh live run with that fix in place hasn't happened yet.**

### Summary

`MW32011NCP`'s `[Video] GraphicsApi=Vulkan` mode integrates NVIDIA
Streamline (DLSS) directly against the `VkDevice` this DXVK build creates,
registering it via `slSetVulkanInfo`. DLSS on Vulkan needs
`VK_NVX_binary_import` and `VK_NVX_image_view_handle` enabled on that
device — DXVK's own `dxvk.conf` documents them as the "VK_NVX_* extensions
that are required for DLSS".

Upstream `v3.1.1` disables both unconditionally unless running under
winevulkan (`DxvkDeviceCapabilities::disableUnusedFeatures`,
`src/dxvk/dxvk_device_info.cpp`: `!env::isWineVulkan()` in the same
condition as the 32-bit/safe-mode/`enableNvCudaInterop` checks). Upstream
only expects DLSS through dxvk-nvapi under Proton/Wine. On native Windows
no config key or environment variable turns them back on, and a host
cannot add device extensions from outside: DXVK calls `vkCreateDevice`
itself, and this version has no device-import interop API (no
`ImportDevice`/`QueryDeviceExtensions` in `src/d3d9/d3d9_interfaces.h`).

### Patch (2026-09-24)

New option `dxvk.enableNvCudaInteropNative` (`bool`, default `False`,
`src/dxvk/dxvk_options.h`/`.cpp`, documented in `dxvk.conf`). The gate
becomes "winevulkan OR this option", with every other existing condition
unchanged. If device creation fails with the extensions enabled, DXVK's
existing safe-mode retry (`DxvkAdapter::createDevice`) creates the device
without them.

- **Not game-specific**: off by default, so behavior is identical to
  upstream for every game unless a host sets it (e.g. via `DXVK_CONFIG`).
  No executable-detection gate is needed because nothing IW5-specific
  changes. Candidate for proposing upstream.
- **Live-confirmed 2026-09-24**: built via the real MinGW/Meson/Ninja
  toolchain, swapped into `MW32011NCP`'s deployed install, and run against
  the live game with `DXVK_CONFIG=dxvk.enableNvCudaInteropNative=True`.
  The real DXVK device-info log showed both `VK_NVX_binary_import` and
  `VK_NVX_image_view_handle` reporting `1` (previously `0` against stock
  `v3.1.1`) — the gate change works as designed.

### Second patch (2026-09-24): `DXVK_VULKAN_LOADER_OVERRIDE`

DXVK resolves `vkGetInstanceProcAddr` from a plain
`LoadLibraryA("vulkan-1.dll")` (`src/vulkan/vulkan_loader.cpp`) — Streamline's
manual-hooking mode still needs its own `sl.interposer.dll` acting as the
actual Vulkan loader for its mandatory swapchain/present hooks
(`ProgrammingGuideManualHooking.md` section 2.7); `slSetVulkanInfo` alone
isn't sufficient for that. New env var `DXVK_VULKAN_LOADER_OVERRIDE`: when
set to an absolute path, tried via `LoadLibraryA` first, before the normal
winevulkan/vulkan-1 search — unset/empty behaves identically to upstream. A
path rather than a bare name, since a host that extracts/embeds
`sl.interposer.dll` to a private location (as `MW32011NCP` now does, via
`%LOCALAPPDATA%`) can't rely on the normal DLL search order finding it. Not
game-specific, no executable-detection gate needed, same reasoning as the
first patch. `MW32011NCP`'s own `TryLoadVendoredDxvk()` sets this env var
(alongside `DXVK_CONFIG`) whenever `StreamlineEnabled=1`, before DXVK's own
`d3d9.dll` is loaded.

- **Build-verified**: real ninja build, confirmed via a string check on the
  built `d3d9.dll`.
- **Not yet live-tested**: needs a real Streamline session to confirm
  `sl.interposer.dll` actually intercepts DXVK's Vulkan calls correctly
  through this path, rather than just loading without error.

### Remaining work under this issue

- Live-test `DXVK_VULKAN_LOADER_OVERRIDE` against a real Streamline
  session (confirm interception, not just successful load).
- Re-run the live test now that `MW32011NCP`'s own DLSS-plugin deployment
  gap is fixed (`sl.dlss.dll`/`nvngx_dlss.dll` were vendored but never
  reaching the deployed `streamline/` folder — now embedded and extracted
  automatically) — confirm `slGetFeatureRequirements(DLSS)` succeeds and
  inspect the real reported queue/extension/feature requirements.
- Any further Vulkan 1.2/1.3 features or queues Streamline reports as
  required (logged by `MW32011NCP` at init) that DXVK does not already
  enable.

### Cross-references

- `MW32011NCP/re_notes/x64_migration/vulkan_dlss_pipeline_research.md`
  sections 2.7 and 4.4 — the Streamline integration this serves.
- `MW32011NCP/proxy_d3d9/src/streamline_integration_x64.cpp` — the host
  side (`slSetVulkanInfo`, DLSS requirements logging).

## #3: Curved-surface tessellation (PN triangles) for D3D9 draws

**Status: Investigating — implemented 2026-12-08, verified offline, not yet tested in game.** A general, opt-in, off-by-default capability: the host marks which draws to tessellate, and this fork curves them with PN triangles. It contains no MW3-specific code, so it needs no game-identity gate (this file's charter, requirement 3's 2026-09-24 clarification). `MW32011NCP` is the first host (`[Video] CurvedSurfaces`).

### Design (2026-12-08)

D3D9 has no tessellation stage, so it has to be added during translation. The first attempt (branch `k8se10-dxvk-tessellation`, merged and reverted on `MW32011NCP` 2026-09-30/10-01 while that repo bisected an unrelated image-pool bug; it compiled but never ran in game) tessellated the vertex shader's outputs. That is the wrong place: the outputs are already in clip space, and nothing says which output is the normal. The new design:

1. **The game's vertex shader still runs at each triangle corner.** Every new vertex linearly blends the corners' outputs (texcoords, colour, lighting terms), which is correct for them.
2. **Only the position is recomputed, in object space.** The evaluation stage curves the object-space position with PN triangles (Vlachos et al. 2001), using normals decoded from the input whose vertex-declaration usage is NORMAL. It then runs the position path of the game's own vertex shader on that point, so the world/view/projection transform stays the game's.
3. **Why raw inputs can't simply be blended before the vertex shader:** IW5 packs its texcoords as custom 16-bit floats split across bytes (decoded with `frc`/`exp`), so blending raw input bytes gives garbage.
4. **The host tags draws and supplies the normal decode** through a fork interop call (same channel as the existing `ID3D9VkInteropDevice` use). The decode is parameterised as `n = (v*scale + bias).xyz * (v*scale + bias).w`.
5. **Split count comes from on-screen size**, so distant objects cost nothing.

### IW5 findings used by the host (2026-12-08)

- Model vertex shaders (e.g. `vs_lp_sm_skin_sun_fog_tc0_dtex_sm3`, disassembled with `fxc -dumpbin` from `tools/iw5oat`'s `sp_dubai` dump) read `dcl_position v0` (float3), `dcl_color v1`, `dcl_texcoord v2` (packed 16-bit floats) and `dcl_normal v3`.
- The normal decode is `mad r0, v3, (1/127, 1/127, 1/127, 1/255), (-1, -1, -1, 192/255)` then `r0.xyz *= r0.w`: IW's packed unit vector, read from raw bytes (UBYTE4, inferred from the /127 scale, not yet confirmed from the declaration).
- Position is `worldMatrix` (c4-c7) then `viewProjectionMatrix` (c0-c3), an affine transform of `v0` alone.
- IW5 skins on the CPU into a dynamic vertex buffer, so "skin" shaders see already-deformed positions.
- ~~PN triangles round hard edges, so they suit characters and weapons but turn boxy world geometry (crates, walls) into blobs.~~ **Corrected 2026-12-08:** plain PN only bends an edge where a vertex normal isn't perpendicular to it. Hard edges that IW5 shades flat store split vertices with face normals, which are perpendicular to every edge of their face, so those faces stay flat. The real problem with split normals is cracks: the two sides of a split bend the shared edge differently. The crack-free mode below fixes that, which makes world geometry and static props viable.
- World vertex shaders (`vs_lm_*`, lightmapped BSP) decode `NORMAL0` with the same constants as the model shaders (checked in the harness IR: `1/127`, `1/255`, `192/255`). `GfxWorldVertex` is 44 bytes: float3 position at 0, packed normal at 36.
- IW5 builds vertex declarations at runtime from stream routing; the executable holds no static `D3DVERTEXELEMENT9` tables, so the normal's declaration type can only be checked at draw time. The host states it (`NormalDeclType`, UBYTE4) and draws with any other type are skipped and logged.

### Build (2026-12-08)

Native MinGW build from an MSYS2 MINGW64 shell (g++ 15.2.0, Meson 1.9.0, Ninja 1.13.1, glslang), build directory outside the repo: `meson setup --buildtype release --strip -Denable_d3d8=false -Denable_d3d10=false -Denable_d3d11=false -Denable_dxgi=false <builddir>`, then `ninja -C <builddir>`. Produces a 10.8 MB `d3d9.dll` (imports msvcrt, where the official release imports the UCRT). No cross file needed.

### Implementation (2026-12-08)

- **Interface.** `ID3D9VkExtTessellation` (`d3d9_interfaces.h`, IID `f0f987ba-6c09-4cf5-9041-f51f9e15856f`), reached by `QueryInterface` on the device: `IsTessellationSupported()` (the device's `tessellationShader` feature) and `SetDrawTessellation(desc)` / `SetDrawTessellation(nullptr)`. The descriptor carries the normal decode (`NormalScale`, `NormalBias`, `NormalMultiplyByW`), `Strength` (0-2), `MaxFactor` (1-64) and `SegmentsPerNdc`.
- **Per draw.** While a descriptor is set, `DrawIndexedPrimitive` with TRIANGLELIST and a programmable vertex shader looks up a variant of that shader (`D3D9TessShaderSet`, cached per shader and parameters, md5 key includes `mw32011dxvk-tess-v1`). A usable variant binds three stages: the game's vertex shader augmented to also output object-space position, normal and its clip transform (`d3d9_tess_vs_pass.cpp`), a hull stage (`d3d9_tess_stages.cpp`) and a domain stage. The input assembler switches to a 3-point patch list for that draw, batching is off for it, and the original shader and topology are restored after.
- **Hull stage.** Passes the control points through. Edge factors come from on-screen edge length (`SegmentsPerNdc`), clamped to [1, `MaxFactor`]; the outer factor for edge *i* belongs to the edge opposite vertex *i*; the inner factor is the largest outer factor. Patches entirely behind the camera get factor 0 (culled).
- **Domain stage.** Blends every varying linearly, evaluates the PN-triangle position (Vlachos et al. 2001) in object space scaled by `Strength`, and maps it to clip space through the affine object-to-clip transform rebuilt from the three control points (Cramer's rule), so the game's own world/view/projection stays in charge. Degenerate triangles fall back to the flat position.
- **Rejected shaders.** A vertex shader without POSITION0 and NORMAL0 (2D and vertex-colour shaders) gets no variant and draws normally; DXVK's log says "lacks outputs needed for tessellation".
- **Offline check.** `tests/d3d9_tess/` builds a harness against dxbc-spirv. On the 69 `sp_dubai` vertex shaders, 64 tessellate and all three stages pass `spirv-val --target-env vulkan1.3`; 5 are rejected (no normal); none crash. The PN math was checked numerically against a reference (worst relative error 1.8e-14). Re-run after the v3.2.1 sync: same result.

### MW32011NCP host (2026-12-08)

`proxy_d3d9/src/tessellation_x64.cpp`. The renderer's generic draw-surf list dispatches surface runs through a 16-entry surfType jump table; the host hooks entries 7 (`SF_XMODEL_RIGID`) and 8 (`SF_XMODEL_SKINNED`), read from that table by signature, and wraps each run in `SetDrawTessellation(desc)` / `SetDrawTessellation(nullptr)` with IW5's normal decode (scale `1/127` x3, `1/255`; bias `-1` x3, `192/255`; multiply by w). Every pass of those models goes through the same two functions, so the depth, shadow and lit passes see the same treatment wherever their shaders have normals. Depth consistency was checked against `RB_DrawView`: the float-Z pass renders to its own target and the scene target's depth is cleared before the lit list, so a flat float-Z or shadow pass can't cut holes into the curved lit pass; at worst shadows and SSAO see the flat shape.

### Crack-free mode (2026-12-08)

Descriptor version 2 adds `Flags` and `NormalDeclType`; a version 1 (52-byte) descriptor is still accepted.

- **`D3D9VK_TESSELLATION_FLAG_CRACK_FREE`: PN-AEN (McDonald and Kilgard 2010).** The draw becomes 9-point patches: the triangle's corners, then for each edge the neighbouring triangle's two vertices at the same positions (`d3d9_tess_patch.cpp`). The hull passes each corner's two neighbour normals to the domain stage, which averages the edge control point built from its own normal with the one built from the neighbour's. Both triangles on an edge then compute the same curve, so splits for hard edges, smoothing groups and UV seams open no gaps. Edge tessellation factors already depended only on the edge's two corners, so they agree too. A hard edge whose faces carry face normals stays straight, since both normals are perpendicular to it.
- **Patch building.** On the CPU, once per draw range, from the buffers' CPU copies: vertices are matched by the exact bits of their position (`-0.0` = `0.0`), neighbours by reversed directed edges. Cached per index/vertex buffer unique id and write count (new on `D3D9CommonBuffer`, bumped by every non-read-only `Lock`), base vertex, start index and count, in 4 MB host-visible index-buffer chunks; the cache starts over past 128 MB. The draw binds the patch index data instead of the application's index buffer, with the same base vertex; the next draw rebinds the real one.
- **Limits.** Dynamic buffers (`D3DUSAGE_DYNAMIC`, usually write-combined memory that is slow to read) and buffers whose contents changed more than 16 times are not patched. At most 100,000 triangles are built per 16 ms window, so loading a big level spreads the work over several frames. A draw that can't be patched is drawn flat, or with plain per-triangle curves if the host sets `D3D9VK_TESSELLATION_FLAG_FALLBACK_TO_PLAIN`. Neighbours are only searched within one draw, so an edge shared with another draw (a different material) bends from its own normals only; that is still crack-free when the edge is hard, but can open a gap on a smooth edge across a material boundary.
- **Dynamic buffers (2026-12-08, after the first in-game test).** The first test curved world geometry and rigid props, but most static props stayed flat: IW5 draws them from its static-model cache, a 12 MB vertex buffer created `D3DUSAGE_DYNAMIC | D3DUSAGE_WRITEONLY` ("Static Model Cache Verts") and filled with `D3DLOCK_NOOVERWRITE` locks as props stream in, so it was skipped as dynamic. Dynamic buffers are now read from a CPU copy: made once (a full read of the mapped buffer) the first time a tessellated draw uses the buffer, then updated from every write when the buffer is unlocked. Each 64 KiB page carries a generation number bumped by every write to it; a cached patch range stores the sum over the pages its indices and vertices use, and is rebuilt only when that sum changes. A buffer discarded more than 16 times, or written at more than 32 MB/s for 3 seconds running (ring buffers such as the skinned-model one), stops being copied and its draws stay flat (models: plain curves). Buffers over 64 MB are never copied.
- **Log.** Every 10 seconds while it changes: "Crack-free tessellation: N draw ranges built (... triangles, ... KiB cached), ... patched draws; not tessellated: dynamic ..., over build budget ...; rebuilt after data changed ...; CPU copies of dynamic buffers ...". Each copied buffer and each one dropped for churn is logged once.
- **Offline checks.** `tests/d3d9_tess/patch_test.cpp` checks the builder (split edges, shared vertices, `-0.0`, out-of-range vertices, base vertex, a fully split cube). The harness's `--crack-free` flag builds the 9-point stages: 60 world (`vs_lm_*`) and model (`vs_lp_*`) shaders from the `rescue_2` dump, both modes, 120 runs, all pass `spirv-val`. Shader key tag bumped to `mw32011dxvk-tess-v2`.
- **MW32011NCP host.** Also wraps the world BSP drawer (list 3), the two static-model-cache drawers (lists 4/5) and the rigid static model drawer (list 6), gated on `[Video] CurvedSurfacesWorld`. All draws ask for crack-free curves; character and weapon models also set the plain fallback.

### In-game test 1 (2026-12-08)

No crash, no DXVK errors. 37 tessellated shader variants, none rejected. 518 draw ranges built (133,672 triangles, 2.3 MB), 13.9 million patched draws; the build budget was never reached and building stopped once the level was loaded. About 30% of the tessellated draws were skipped as dynamic. Visual result: "looked fine", but static props needed to round more, which led to the dynamic-buffer copy above.

### Still to do

- In-game test: visual result, cost, and which passes tessellate (DXVK log lines above), including the crack-free statistics line and how many world draws are skipped as dynamic.
- Gaps on smooth edges across material boundaries, if they show up: needs neighbours from other draws (for the world, the host could supply a level-wide patch index buffer built from `GfxWorld`).
- The mod's bundled DXVK is stock v3.1.1, which lacks the extension; testing uses this fork's build via `[Video] DxvkUseBundledFile=1` and `dxvk\d3d9.dll` beside the game. Shipping the feature means bundling this fork's build.

---

## #4: Ray query extensions for a host renderer

**Status:** Investigating. The option is built; not yet tested in game.

### Summary

MW32011NCP is adding ray-traced lighting (ambient occlusion, sun shadows, global illumination, reflections, and path-traced rebaked lightmaps) under its `[Video] GraphicsApi=Vulkan` mode. It builds acceleration structures and runs ray-query compute passes on DXVK's own `VkDevice`, through `ID3D9VkInteropDevice`. Device extensions can only be enabled at `vkCreateDevice`, which DXVK owns, so the host cannot add them itself. Upstream DXVK never enables ray tracing extensions because nothing in DXVK uses them.

### Patch (2026-12-08)

- **`dxvk.enableRayQueryInterop`** (`dxvk_options.h/.cpp`, default `False`).
- **`dxvk_device_info.h/.cpp`:** `VK_KHR_acceleration_structure` and `VK_KHR_ray_query` (feature structs) and `VK_KHR_deferred_host_operations` are queried with the other extensions. They are kept only when the option is set, the host is 64-bit, the device is not in safe mode, buffer device address is supported (DXVK already requires it), and all three are supported; otherwise all three are cleared. Only `accelerationStructure` and `rayQuery` are enabled; capture and replay, indirect builds, host commands and update-after-bind stay off. They appear in DXVK's own "Enabled features" log.
- **Not game-specific.** Nothing happens unless the host opts in, so no executable detection gate applies (this project's rule for IW5-specific patches). A candidate to propose upstream.
- **Loader:** no DXVK loader entries are needed. The host resolves the `VK_KHR_acceleration_structure` commands itself with `vkGetDeviceProcAddr`. Those resolve to NULL when the extension is not enabled, which is how the host confirms the option took effect.

### Host side

MW32011NCP sets `DXVK_CONFIG=dxvk.enableRayQueryInterop=True` (combined with `;` with any other option it needs) before loading DXVK when `[Video] RayTracing=1`, and `proxy_d3d9/src/rt_device_x64.cpp` checks the result after device creation.

### Still to do

- In-game check: DXVK's log lists the three extensions, and MW32011NCP's log shows "Ray queries enabled on DXVK's device".
- Submission of the host's own command buffers on DXVK's queue (the Streamline evaluate path already does this) and any synchronisation DXVK needs around them.
