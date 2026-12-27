# MW32011DXVK — a fork of DXVK for Call of Duty: Modern Warfare 3 (2011)

This is `k8se10/MW32011DXVK` (github.com/k8se10/MW32011DXVK), a fork of
[doitsujin/dxvk](https://github.com/doitsujin/dxvk), the real, independently-
maintained D3D9/10/11-to-Vulkan translation layer. Everything else in this
directory is upstream DXVK, unmodified except where this file's own scope
below says otherwise. **This file replaces upstream's own `README.md`** (real
DXVK build/usage/architecture documentation, entirely unmodified, now lives at
[`DXVK_UPSTREAM_README.md`](DXVK_UPSTREAM_README.md) instead) — see
`LICENSE` for DXVK's own real, unchanged license (zlib/libpng).

## What it is for

[NCP](https://github.com/k8se10/MW32011NCP) renders Modern Warfare 3 through this fork: it is the default renderer
(`[Video] GraphicsApi=Vulkan`), in Campaign, Special Ops, Survival and, since `v0.0.7-x64`, Multiplayer. The built
`d3d9.dll` is embedded in NCP's `plugins\mw32011ncp.dll` and unpacked when the game starts.

It is based on upstream DXVK `v3.2.1`. The scope is narrow: only what this game and its mod need. It is not a rewrite or a
general improvement effort, and it does not try to outpace upstream.

## What it adds

Everything is off unless a host turns it on, so without NCP this behaves like upstream.

| Addition | What it does |
|---|---|
| `dxvk.enableNvCudaInteropNative`, `DXVK_VULKAN_LOADER_OVERRIDE` | Let NVIDIA Streamline (DLSS, DLAA) run on DXVK's own device on native Windows |
| `dxvk.enableRayQueryInterop` | Turns on Vulkan ray queries for a host that traces its own rays |
| `ID3D9VkExtTessellation` | Curved surfaces: splits flat triangles into smooth ones, without gaps, with a budget per frame |
| Recovery after a lost device | Reports the loss to the game and stops waits from hanging, so the renderer can be restarted |
| `d3d9.dropManagedCopies` | Keeps each managed texture once instead of twice, which saves a lot of memory |

Details of each are in [`PATCHNOTES.md`](PATCHNOTES.md), open questions in
[`re_notes/known_issues.md`](re_notes/known_issues.md).

## Rules for this fork

- **It stands on its own.** Nothing here may depend on NCP's code. It builds and works as a normal DXVK for anyone.
- **Anything specific to one game must check which program it runs in.** General options are off by default instead.
- **Anything useful to everybody belongs upstream**, not here.
- It is nested in NCP's repository at `dxvk/` with its full upstream history.

## Building

DXVK's own way: Meson and a MinGW-w64 toolchain, as described in [`DXVK_UPSTREAM_README.md`](DXVK_UPSTREAM_README.md).
NCP's release build then embeds the result.
