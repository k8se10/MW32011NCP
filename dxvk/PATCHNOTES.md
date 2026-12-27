# Patch Notes — MW32011DXVK

Real, notable changes made in this fork, per release, on top of the real
upstream [doitsujin/dxvk](https://github.com/doitsujin/dxvk) this project is
forked from. This fork's own versioning and release cadence is independent
of the sibling `MW32011NCP` project's own `-x64` releases — see `README.md`
for the real reasoning. See `re_notes/known_issues.md` for the full
investigation/reverse-engineering trail behind each entry.

---

## Unreleased

**Summary:** Synced to upstream DXVK `v3.2.1` (2026-12-08). Adds an opt-in,
host-driven curved-surface tessellation extension (`ID3D9VkExtTessellation`,
PN triangles on indexed D3D9 draws), off unless a host turns it on. Also
carries two patches that are build/host
prerequisites for NVIDIA Streamline/DLSS integration: an opt-in
`dxvk.enableNvCudaInteropNative` option (live-confirmed enabling the real
`VK_NVX_*` extensions DLSS needs), and `DXVK_VULKAN_LOADER_OVERRIDE`, an
opt-in env var that lets a host point DXVK's Vulkan loader at a specific
file instead of the normal winevulkan/vulkan-1 search — needed so
Streamline's own `sl.interposer.dll` can sit in front of DXVK's
`vkCreateInstance`/`vkCreateDevice` calls for its mandatory swapchain hooks.
Both off by default, so behavior is unchanged unless set.

**After a device loss, waits no longer hang (2026-12-13):** query `GetData` returns `D3DERR_DEVICELOST`, and dropped submissions still release their resources, so a lock or a device recreation can finish. Not IW5-specific; only changes behaviour once the Vulkan device is lost.

**One copy of each managed texture (2026-12-27):** `d3d9.dropManagedCopies` (default `False`) uploads a managed texture once all of its subresources have been written and frees its system memory copy; a later lock reads the image back. Not IW5-specific. Checked with a test program: 400 textures, pixel-exact when drawn, read back, dirtied and partly rewritten; 1,692 MB of RAM became 231 MB.

**Per-frame tessellation budget (2026-12-13):** `D3D9VkExtTessellationDesc` version 3 adds `MaxTrianglesPerFrame`. The device counts the source triangles it tessellates each frame (reset at `PresentEx`); a draw past the limit is drawn flat for the rest of the frame. 0 = unlimited, and a version 1 or 2 descriptor is still accepted (no budget). The stats line gains a `kept flat by the per-frame budget` count.

### What's New
1. **`dxvk.enableNvCudaInteropNative` (default `False`).** Upstream enables
   `VK_NVX_binary_import`/`VK_NVX_image_view_handle` only under winevulkan,
   so a native-Windows host running NVIDIA Streamline against DXVK's own
   `VkDevice` can never get them — DXVK owns `vkCreateDevice`. Setting this
   option to `True` allows them on native drivers too; the existing 32-bit,
   safe-mode and `dxvk.enableNvCudaInterop` conditions still apply, and a
   failed device creation still falls back to safe mode without them. Not
   game-specific. **Live-confirmed 2026-09-24**: both extensions report `1`
   (previously `0`) in a real DXVK device-info log with this option set. See
   `re_notes/known_issues.md` issue #2.
2. **`DXVK_VULKAN_LOADER_OVERRIDE` (env var, empty/unset by default).** When
   set to an absolute path, `loadVulkanLibrary()` (`src/vulkan/vulkan_loader.cpp`)
   tries `LoadLibraryA` on that exact path first, before falling back to the
   normal `winevulkan.dll`/`vulkan-1.dll` search — unchanged when unset. Real
   motivation: NVIDIA Streamline's manual-hooking mode still needs its own
   `sl.interposer.dll` acting as the actual Vulkan loader the host's
   `vkGetInstanceProcAddr` resolves through, so it can intercept the
   swapchain/present entry points DLSS needs (`ProgrammingGuideManualHooking.md`
   section 2.7) — `slSetVulkanInfo` alone (already wired on the `MW32011NCP`
   side) isn't sufficient for that. A path, not a bare DLL name, since a host
   that extracts/embeds `sl.interposer.dll` to a private location (as
   `MW32011NCP` now does) can't rely on the normal DLL search order finding
   it. Not game-specific. Not yet build-verified against a real Streamline
   session (built clean; the interposer itself hasn't been exercised through
   this path live yet).

3. **Synced with upstream DXVK `v3.2.1`.** 260 upstream commits since the
   fork's base (upstream `25ca63f17`, 2026-09-23) are merged, up to upstream
   `83247ae03` ("Release 3.2.1", 2026-12-08), including new dxbc-spirv,
   Vulkan-Headers and libdisplay-info submodule versions. Upstream rewrote
   its commit hashes after this fork was made, so the merge is a squash
   (upstream's changes since the base, applied on top) and the upstream
   commit is recorded here for the next sync. The out-of-memory null check
   in `DxvkBuffer::assignStorage` moved with upstream's refactor into
   `dxvk_buffer.cpp`. Build note: an existing build folder needs
   `meson setup --wipe` once, so libdisplay-info picks up upstream's
   `pnp-ids=auto`.
4. **Curved-surface tessellation extension (`ID3D9VkExtTessellation`),
   preview.** A host can ask the device (`QueryInterface`) to tessellate the
   draws it issues while a descriptor is set: indexed TRIANGLELIST draws
   whose vertex shader has POSITION0 and NORMAL0 get a variant of that shader
   plus generated hull and domain shaders. Triangles are curved as PN
   triangles (Vlachos et al. 2001) in object space and mapped to clip space
   through the vertex shader's own transform, with tessellation factors from
   on-screen edge length. The host passes the normal decode, so nothing here
   is game-specific, and with no descriptor set nothing changes. Variants are
   cached per shader and parameters. Verified offline (all three stages pass
   `spirv-val` for 64 of 69 MW3 vertex shaders, the other 5 have no normal
   and are rejected); not yet live-tested. See `re_notes/known_issues.md`
   issue #3.
5. **Crack-free curves for the tessellation extension.** Descriptor version
   2 adds `D3D9VK_TESSELLATION_FLAG_CRACK_FREE` (PN-AEN): draws become
   9-point patches carrying each edge's neighbouring vertices, found once per
   draw range on the CPU by matching positions and cached, so triangles that
   meet with different normals (hard edges, seams) bend their shared edge
   identically and no gaps open, while hard edges stay straight. That makes
   world geometry and props viable, not only characters. Dynamic buffers are
   not patched; those draws stay flat, or get plain curves with
   `D3D9VK_TESSELLATION_FLAG_FALLBACK_TO_PLAIN`. `NormalDeclType` lets the
   host skip draws whose normal isn't the format it described. Verified
   offline (patch builder test; 120 world and model shader runs pass
   `spirv-val`); first in-game test ran clean. Issue #3.
6. **Crack-free tessellation for dynamic buffers.** Draws from dynamic
   buffers (D3DUSAGE_DYNAMIC) used to stay flat. They're now read from a CPU
   copy of the buffer, kept current on every unlock, with per-page generation
   numbers so patches are rebuilt only when their vertices change. Buffers
   rewritten all the time (ring buffers) stop being copied. In MW3 this
   brings in most static props, which live in a dynamic model cache. Issue #3.
7. **`dxvk.enableRayQueryInterop` (default `False`).** Enables
   `VK_KHR_acceleration_structure`, `VK_KHR_ray_query` and
   `VK_KHR_deferred_host_operations` on the device, all three or none, when
   the GPU supports them (64-bit, outside safe mode). DXVK never uses them;
   they are for a host that builds acceleration structures and runs its own
   ray-query passes on DXVK's VkDevice, which it cannot do otherwise because
   DXVK creates the device. Only the base features are enabled (no capture
   and replay, indirect builds or host commands). Not game-specific.
   Issue #4.

### Groundwork
1. **Issue #1 resolved as not a DXVK bug.** A motion-blur post-process pass
   in the sibling `MW32011NCP` project produced no visible effect under this
   DXVK build; the real bug was in `MW32011NCP`'s own game-logic code, so no
   patch landed for it. The native-Windows build toolchain
   (MSYS2/MinGW-w64/Meson/Ninja/glslang) set up during that investigation
   stays in place.
