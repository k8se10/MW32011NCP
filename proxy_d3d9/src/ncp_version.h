#pragma once

// Release version, shared by the core mod (plugins\mw32011ncp.dll) and the loader (d3d9.dll, loader/).
// Keep in step with the release heading in PATCHNOTES.md, and update the welcome modal's feature list
// (kWelcomeFeatureList, d3d9_hook.cpp) on every version -- see CLAUDE.md. The loader's update checker
// compares this against the latest GitHub release tag (vX.Y.Z-x64).
constexpr const char* kModVersionString = "0.0.4-x64";
