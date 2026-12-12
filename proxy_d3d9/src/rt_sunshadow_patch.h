// rt_sunshadow_patch.h -- rewrites the engine's sun-shadow pixel shaders so they read a screen-space shadow
// visibility texture instead of the shadow map (ray-traced sun shadows, 2026-12-12).
//
// Design and the shader findings behind it: re_notes/x64_migration/rt_design_dxvk.md section 5.3.
//
// What it does to one ps_3_0 shader whose constant table names `shadowmapSamplerSun`:
//   * declares vPos (dcl vPos.xy) and adds `mul rT.xy, vPos.xy, c<constReg>.xy` ahead of the first real
//     instruction, where rT is a temp register the shader does not use and c<constReg>.xy is 1 / render size;
//   * turns every `texldl rD, rC, s5` into `texld rD, rT, s5`, so the taps read the screen-space texture
//     (lit = a large value, shadowed = 0) at this pixel, whatever the original coordinate was.
// The depth compare, cascade blend and every other instruction are left exactly as the engine wrote them.
//
// Pure functions, no game or D3D dependency, so the offline test can run them on captured shaders.
#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

namespace RtSunShadow {

// True if this ps_3_0 bytecode is a sun-shadow shader this patcher understands (constant table names
// shadowmapSamplerSun, has a dcl_2d s5 and at least one texldl from s5).
bool IsSunShadowShader(const uint32_t* tokens, size_t dwordCount);

// Writes the patched bytecode to `out`. `constReg` is the pixel-shader constant register holding
// 1 / render size in .xy. Returns false (out untouched) if the shader is not eligible, uses all 32 temps, or is
// malformed; the caller then keeps the original shader.
bool PatchSunShadowShader(const uint32_t* tokens, size_t dwordCount, int constReg, std::vector<uint32_t>& out);

} // namespace RtSunShadow
