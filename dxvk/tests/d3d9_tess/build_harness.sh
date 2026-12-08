#!/bin/sh
# Builds the offline tessellation harness against a dxbc-spirv tools build.
# Run from an MSYS2 MINGW64 shell:
#   meson setup --buildtype debugoptimized -Denable_tools=true <dxbc-build> subprojects/dxbc-spirv
#   ninja -C <dxbc-build>
#   tests/d3d9_tess/build_harness.sh <dxbc-build> <out.exe>
set -e
R="$(cd "$(dirname "$0")/../.." && pwd)"
g++ -std=c++20 -O1 -g -DDXBC_SPV_ENABLE_SM3 -DDXBC_SPV_ENABLE_SM5 -DDXBC_SPV_ENABLE_SPIRV \
  -I"$R/subprojects/dxbc-spirv" -I"$R/include/spirv/include" \
  "$R/tests/d3d9_tess/tess_harness.cpp" "$R/src/d3d9/d3d9_tess_vs_pass.cpp" "$R/src/d3d9/d3d9_tess_stages.cpp" \
  "$1/libdxbc_spv.a" -o "$2"
