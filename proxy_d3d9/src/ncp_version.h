#pragma once

// Release version, shared by the core mod (plugins\mw32011ncp.dll) and the loader (d3d9.dll, loader/).
// Keep in step with the release heading in PATCHNOTES.md, and update the welcome modal's feature list
// (kWelcomeFeatureList, d3d9_hook.cpp) on every version -- see CLAUDE.md. The loader's update checker
// compares this against the latest GitHub release tag (vX.Y.Z-x64).
constexpr const char* kModVersionString = "0.0.5-x64";

// True only in builds made for a release zip (MSBuild -p:NcpReleaseBuild=true, see tools/package_release.ps1). Every
// other build is a dev build: the in-game status line says "Dev build" for it no matter which released version its
// number matches, so a dev build never reads as (for example) "LTS candidate".
#ifdef NCP_RELEASE_BUILD
constexpr bool kIsReleaseBuild = true;
#else
constexpr bool kIsReleaseBuild = false;
#endif
