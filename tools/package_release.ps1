# Builds the x64 release zip in the layout the in-game updater expects (2026-12-08, loader/core split).
#
#   MW32011NCP-v<version>.zip
#     d3d9.dll, d3d9.pdb                       loader (loader/ncp_loader.vcxproj)
#     plugins\mw32011ncp.dll, .pdb             core mod (proxy_d3d9/proxy_d3d9.vcxproj)
#     plugins\mw32011nsp_security.dll          netcode security plugin (security/tools/ncp_plugin_netcode_fixes)
#     NCPConfigurator.exe                      settings window for mw3ncp_config.ini (configurator/ncp_configurator.vcxproj)
#     tools\TextureCacheBuilder.exe            standalone full-power texture cache builder (tools/texture_cache_builder)
#     LICENSE, PATCHNOTES.md, README.txt
#
# The updater (loader/src/update_checker.cpp) only installs an asset named exactly MW32011NCP-<tag>.zip that
# contains an x64 d3d9.dll and plugins\mw32011ncp.dll, so keep the name and layout. Upload it to the GitHub release
# as-is: GitHub records the SHA-256 digest the updater checks. Build all four projects (loader, core, NSP, configurator) (Release|x64) first, the loader and core with
# -p:NcpReleaseBuild=true (otherwise the in-game status line reads "Dev build"; this script checks the loader for the marker).
#
# Update flags go in the release notes, not here -- see update_checker.cpp's header comment.
#
# Usage: powershell -NoProfile -File tools\package_release.ps1 [-GameDir <install folder>] [-OutDir <folder>]

param(
    [string]$GameDir = "D:\SteamLibrary\steamapps\common\Call of Duty Modern Warfare 3",
    [string]$OutDir = (Join-Path $PSScriptRoot "..\release_out")
)
$ErrorActionPreference = "Stop"
$repo = Resolve-Path (Join-Path $PSScriptRoot "..")

$versionHeader = Get-Content (Join-Path $repo "proxy_d3d9\src\ncp_version.h") -Raw
if ($versionHeader -notmatch 'kModVersionString\s*=\s*"([^"]+)"') { throw "kModVersionString not found in ncp_version.h" }
$tag = "v" + $Matches[1]
if ($tag -notmatch '^v\d+\.\d+\.\d+-x64$') { throw "unexpected version '$tag' (want vX.Y.Z-x64)" }

$builderExe = Join-Path $repo "tools\texture_cache_builder\x64\Release\TextureCacheBuilder.exe"
$nspDll = Join-Path $repo "security\tools\ncp_plugin_netcode_fixes\bin\x64\Release\mw32011nsp_security.dll"
$files = @(
    @{ From = Join-Path $GameDir "d3d9.dll"; To = "d3d9.dll" },
    @{ From = Join-Path $GameDir "d3d9.pdb"; To = "d3d9.pdb" },
    @{ From = Join-Path $GameDir "NCPConfigurator.exe"; To = "NCPConfigurator.exe" },
    @{ From = Join-Path $GameDir "plugins\mw32011ncp.dll"; To = "plugins\mw32011ncp.dll" },
    @{ From = Join-Path $GameDir "plugins\mw32011ncp.pdb"; To = "plugins\mw32011ncp.pdb" },
    @{ From = $nspDll; To = "plugins\mw32011nsp_security.dll" },
    @{ From = $builderExe; To = "tools\TextureCacheBuilder.exe" },
    @{ From = Join-Path $repo "LICENSE"; To = "LICENSE" },
    @{ From = Join-Path $repo "PATCHNOTES.md"; To = "PATCHNOTES.md" },
    @{ From = Join-Path $repo "README.txt"; To = "README.txt" }
)

$loaderBytes = [System.IO.File]::ReadAllBytes((Join-Path $GameDir "d3d9.dll"))
if ([System.Text.Encoding]::ASCII.GetString($loaderBytes) -notmatch 'NCP_RELEASE_BUILD_OK') {
    throw "d3d9.dll was not built with -p:NcpReleaseBuild=true (no release marker) -- rebuild loader and core with that flag first"
}

$stage = Join-Path ([System.IO.Path]::GetTempPath()) ("ncp_pkg_" + [guid]::NewGuid().ToString("N"))
New-Item -ItemType Directory -Force (Join-Path $stage "plugins") | Out-Null
New-Item -ItemType Directory -Force (Join-Path $stage "tools") | Out-Null
try {
    foreach ($f in $files) {
        if (-not (Test-Path $f.From)) { throw "missing: $($f.From)" }
        Copy-Item $f.From (Join-Path $stage $f.To)
    }
    New-Item -ItemType Directory -Force $OutDir | Out-Null
    $zip = Join-Path (Resolve-Path $OutDir) "MW32011NCP-$tag.zip"
    if (Test-Path $zip) { Remove-Item $zip }
    Compress-Archive -Path (Join-Path $stage "*") -DestinationPath $zip
    $hash = (Get-FileHash $zip -Algorithm SHA256).Hash.ToLower()
    Write-Host "$zip"
    Write-Host "sha256:$hash"
} finally {
    Remove-Item -Recurse -Force $stage
}
