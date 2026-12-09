#pragma once
// Ray-traced lighting, step 3 (2026-12-09): the debug view. With
// [Video] RayTracing=1 and RayTracingDebugView=1 or 2, one primary ray per
// pixel is traced through the level's TLAS every frame and drawn over the
// game as a translucent image (distance heat map with contour lines, or an
// instance-id map). When the acceleration structures match the rasterised
// world, the picture lines up with it exactly: that validates the vertex and
// index data, the static-model transforms and the camera matrices before any
// lighting is built on them. Developer tooling; not part of the final effect.
// Design: re_notes/x64_migration/rt_design_dxvk.md section 8, step 3.

#include <cstdint>

// Called at the engine's per-viewport 3D boundary (TriggerMotionBlurFromEngineHook):
// remembers the current perspective view so the EndScene-time trace uses the
// camera the frame was actually drawn with. No-op unless the debug view is on.
extern "C" void RtDebugCaptureCameraX64();

// Called once per frame from EndScene, after the scene tick. Traces and reads
// the image back (synchronously, a few hundred microseconds at 640x360).
extern "C" void RtDebugFrameTickX64(void* d3d9Device);

// The latest traced image: A8R8G8B8 pixels, transparent where no ray hit.
// False when there is no fresh image this frame.
bool RtDebugGetImageX64(const uint32_t** pixels, int* width, int* height);

// The engine's current perspective view, for the other ray tracing passes (rt_ao_x64.cpp).
// Read live from the engine's GfxViewParms, so it is correct inside RB_DrawView.
struct RtCameraX64
{
    float origin[3];
    float right[3], up[3], fwd[3];
    float tanX, tanY, aspect;
};
bool RtGetEngineCameraX64(RtCameraX64& out);
