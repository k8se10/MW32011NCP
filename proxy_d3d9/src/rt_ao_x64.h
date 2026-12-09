#pragma once
// Ray-traced lighting, step 5 (2026-12-09): ray-traced ambient occlusion in place of
// the engine's SSAO. The engine's own pass order stays intact: it draws the SSAO
// calc, blurs it into target 13 and applies it to the scene by multiplying. This
// module detours the calc+blur function (FUN_140196f50, signature-scanned), lets the
// original run, and then overwrites the image the engine just produced with a
// ray-traced result, so the engine's apply pass composites ray-traced AO exactly as
// it would have composited SSAO.
//
// The trace is the same one the debug view's mode 4 uses (rt_debug.comp, mode 5), run at the
// target's own size from the engine's live camera; rt_ao_filter.comp filters it with a depth-
// and normal-aware kernel; a buffer-to-image copy puts it in the engine's image.
// Design: re_notes/x64_migration/rt_design_dxvk.md sections 4 and 8 (step 5).
//
// x64 only, [Video] GraphicsApi=Vulkan + RayTracing=1 + RayTracedAO=1, Campaign/Survival.

// Resolves FUN_140196f50 by signature and detours it. Called once at startup from the
// gameplay hook installer; installs nothing unless RayTracing and RayTracedAO are on.
extern "C" void InstallRtAoHookX64();
