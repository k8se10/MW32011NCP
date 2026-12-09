#pragma once
// Ray-traced lighting, step 2 (2026-12-09): the scene. Builds bottom-level
// acceleration structures for the level's world geometry (one BLAS) and for
// every static model used by the level (one BLAS per XModel, LOD 0), plus a
// top-level structure with one instance per static model placement.
//
// Built once when a level starts, on DXVK's queue, from CPU copies of the
// engine's own zone data (GfxWorld::draw vertices/indices, dpvs.surfaces,
// dpvs.smodelDrawInsts, XSurface verts0/triIndices). Zone memory is only read
// during the build, so level unload can never leave the scene pointing at
// freed memory. Layouts: iw5oat IW5_Assets.h, checked against the binary's
// own drawers (re_notes/x64_migration/rt_design_dxvk.md section 3).
//
// x64 only, [Video] GraphicsApi=Vulkan + RayTracing=1, Campaign/Survival.

#include <vulkan/vulkan_core.h>

// Called once per frame from Hook_EndScene (the D3D9 thread). Builds the
// scene when a level starts, tears it down when the level ends. Cheap when
// nothing changed. No-op unless ray queries are available.
extern "C" void RtSceneFrameTickX64(void* d3d9Device);

// The level's TLAS, once built. False before/after a level or on failure.
bool RtGetSceneTlasX64(VkAccelerationStructureKHR* outTlas, VkDeviceAddress* outAddress);

// Device address of the per-instance geometry table (16 bytes per instance custom index:
// vertex-array address, then index-array address, each as two u32). The vertex array is
// tightly packed float3 positions, the index array u32 triangle indices.
bool RtGetSceneGeometryTableX64(VkDeviceAddress* outAddress);

// Device address of the lightmap data for bounce light (header, lightmap UVs, per-triangle lightmap
// index, decoded RGB9E5 pixels; layout in BuildGiData). False when the level's lightmaps could not be read.
bool RtGetSceneLightmapDataX64(VkDeviceAddress* outAddress);

// Instance masks used in the TLAS (ray queries filter with these).
constexpr uint32_t kRtMaskWorld = 0x01;
constexpr uint32_t kRtMaskStaticModel = 0x02;
