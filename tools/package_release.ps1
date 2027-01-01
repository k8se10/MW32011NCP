# Builds the x64 release zip in the layout the in-game updater expects (2026-12-08, loader/core split).
#
#   MW32011NCP-v<version>.zip
#     d3d9.dll, d3d9.pdb                       loader (loader/ncp_loader.vcxproj)
#     plugins\mw32011ncp.dll, .pdb             core mod (proxy_d3d9/proxy_d3d9.vcxproj)
#     plugins\mw32011nsp_security.dll          netcode security plugin (security/tools/ncp_plugin_netcode_fixes)
#     NCPConfigurator.exe                      settings window for mw3ncp_config.ini (configurator/ncp_configurator.vcxproj)
#     tools\level_builder\                     builds add-ons' levels from the player's own game files (make_runtime.py)
#     tools\TextureCacheBuilder.exe            standalone full-power texture cache builder (tools/texture_cache_builder)
#     custom_assets\*.iwi                      menu logo/background substitutes read from disk (proxy_d3d9/custom_assets)
#     realesrgan_models\*                      ONLY with -IncludeModels (33 MB, texture upscaling is off by default)
#   Embedded inside plugins\mw32011ncp.dll (extracted at run time, NOT separate files): the MW32011DXVK fork d3d9.dll, the
#   Streamline/DLSS DLLs and the cache builder. This script refuses a core DLL too small to contain them.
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
    [string]$OutDir = (Join-Path $PSScriptRoot "..\release_out"),
    [switch]$IncludeModels,
    # A hotfix keeps the level builder of the release before: take tools\level_builder out of that release's zip, byte for byte,
    # instead of putting it together from the sources as they are now. What it builds has to come out the same on every PC
    # (events check it), so it only changes in a release where that has been tried. The zip has to be one of ours (its .sig).
    [string]$LevelBuilderFrom = ""
)
$ErrorActionPreference = "Stop"
$repo = Resolve-Path (Join-Path $PSScriptRoot "..")

$versionHeader = Get-Content (Join-Path $repo "proxy_d3d9\src\ncp_version.h") -Raw
if ($versionHeader -notmatch 'kModVersionString\s*=\s*"([^"]+)"') { throw "kModVersionString not found in ncp_version.h" }
$tag = "v" + $Matches[1]
if ($tag -notmatch '^v\d+\.\d+\.\d+-x64$') { throw "unexpected version '$tag' (want vX.Y.Z-x64)" }

# Every fix plugin that reached players has to be part of the next release (LTS_POLICY.md, "Fix plugins").
foreach ($n in Get-ChildItem (Join-Path $repo "re_notes\fix_plugins") -Filter "FP*.md" -ErrorAction SilentlyContinue) {
    $t = Get-Content $n.FullName -Raw
    if ($t -match '(?m)^Released:[ \t]*\S' -and $t -notmatch '(?m)^Built into:[ \t]*v\d') {
        throw "$($n.BaseName) was released to players but is not built into NCP yet (no 'Built into:' in $($n.Name)). A release has to contain every fix plugin before it."
    }
}

$builderExe = Join-Path $repo "tools\texture_cache_builder\x64\Release\TextureCacheBuilder.exe"
$nspDll = Join-Path $repo "security\tools\ncp_plugin_netcode_fixes\bin\x64\Release\mw32011nsp_security.dll"
& (Join-Path $PSScriptRoot "sign_first_party_plugin.ps1") -Dll $nspDll
if (-not (Test-Path "$nspDll.sig")) { throw "mw32011nsp_security.dll.sig is missing: the signing key (~\.ncp-signing) is not on this machine, and without the signature the shipped security plugin would not load" }
# The emote wheel (emotes\mw3\build.bat): signed like the security plugin. The emotes themselves are never in the zip.
$emotesDll = Join-Path $repo "emotes\mw3\vi_emotes.dll"
if (-not (Test-Path $emotesDll)) { throw "emotes\mw3\vi_emotes.dll is missing: run emotes\mw3\build.bat first" }
$newest = Get-ChildItem (Join-Path $repo "emotes\mw3") -Include *.cpp, *.hpp -Recurse | Sort-Object LastWriteTime | Select-Object -Last 1
if ($newest.LastWriteTime -gt (Get-Item $emotesDll).LastWriteTime) { throw "vi_emotes.dll is older than $($newest.Name): run emotes\mw3\build.bat again" }
& (Join-Path $PSScriptRoot "sign_first_party_plugin.ps1") -Dll $emotesDll
if (-not (Test-Path "$emotesDll.sig")) { throw "vi_emotes.dll could not be signed" }
$files = @(
    @{ From = Join-Path $GameDir "d3d9.dll"; To = "d3d9.dll" },
    @{ From = Join-Path $GameDir "d3d9.pdb"; To = "d3d9.pdb" },
    @{ From = Join-Path $GameDir "NCPConfigurator.exe"; To = "NCPConfigurator.exe" },
    @{ From = Join-Path $GameDir "plugins\mw32011ncp.dll"; To = "plugins\mw32011ncp.dll" },
    @{ From = Join-Path $GameDir "plugins\mw32011ncp.pdb"; To = "plugins\mw32011ncp.pdb" },
    @{ From = $nspDll; To = "plugins\mw32011nsp_security.dll" },
    @{ From = "$nspDll.sig"; To = "plugins\mw32011nsp_security.dll.sig" },
    @{ From = $emotesDll; To = "plugins\vi_emotes.dll" },
    @{ From = "$emotesDll.sig"; To = "plugins\vi_emotes.dll.sig" },
    @{ From = Join-Path $repo "emotes\mw3\LICENSE-VI-Emotes.txt"; To = "LICENSE-VI-Emotes.txt" },
    @{ From = $builderExe; To = "tools\TextureCacheBuilder.exe" },
    @{ From = Join-Path $repo "LICENSE"; To = "LICENSE" },
    @{ From = Join-Path $repo "PATCHNOTES.md"; To = "PATCHNOTES.md" },
    @{ From = Join-Path $repo "README.txt"; To = "README.txt" }
)

# The core DLL embeds the DXVK fork, Streamline/DLSS binaries and the cache builder (resource.h) only when they
# existed at build time; a core DLL without them silently loses Vulkan/DLSS. A good build is far above this size.
$coreSize = (Get-Item (Join-Path $GameDir "plugins\mw32011ncp.dll")).Length
if ($coreSize -lt 30MB) { throw "plugins\mw32011ncp.dll is only $([int]($coreSize/1MB)) MB -- embedded DXVK/Streamline/builder binaries are missing; build the DXVK fork and TextureCacheBuilder first (see proxy_d3d9.vcxproj HaveEmbedded*)" }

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
    $ca = Join-Path $repo "proxy_d3d9\custom_assets"
    New-Item -ItemType Directory -Force (Join-Path $stage "custom_assets") | Out-Null
    $iwis = @(Get-ChildItem $ca -Filter *.iwi -ErrorAction SilentlyContinue)
    if ($iwis.Count -eq 0) { throw "no custom_assets\*.iwi found in $ca" }
    $iwis | Copy-Item -Destination (Join-Path $stage "custom_assets")
    # What builds levels out of the player's own game files (tools\level_builder): put together afresh from the tools just built.
    if ($LevelBuilderFrom) {
        $from = (Resolve-Path $LevelBuilderFrom).Path
        if (-not (Test-Path "$from.sig")) { throw "$from has no .sig beside it: only the zip of a release of ours will do" }
        $cert = [System.Security.Cryptography.X509Certificates.X509Certificate2]::new((Join-Path $repo "security\signing\ncp_first_party.cer"))
        $ours = [System.Security.Cryptography.X509Certificates.ECDsaCertificateExtensions]::GetECDsaPublicKey($cert)
        if (-not $ours.VerifyData([System.IO.File]::ReadAllBytes($from), [System.IO.File]::ReadAllBytes("$from.sig"), [System.Security.Cryptography.HashAlgorithmName]::SHA256)) { throw "$from does not carry our signature" }
        & "$env:SystemRoot\System32\tar.exe" -x -f $from -C $stage "tools/level_builder"
        if ($LASTEXITCODE -ne 0 -or -not (Test-Path (Join-Path $stage "tools\level_builder\Linker.exe"))) { throw "no tools\level_builder in $from" }
        Write-Host "tools\level_builder: as in $(Split-Path $from -Leaf)"
    } else {
        & python (Join-Path $repo "tools\level_builder\make_runtime.py") (Join-Path $stage "tools\level_builder")
        if ($LASTEXITCODE -ne 0) { throw "tools\level_builder could not be put together" }
    }
    if ($IncludeModels) {
        $md = Join-Path $GameDir "realesrgan_models"
        if (-not (Test-Path $md)) { throw "-IncludeModels given but $md is missing" }
        Copy-Item $md (Join-Path $stage "realesrgan_models") -Recurse
    }
    New-Item -ItemType Directory -Force $OutDir | Out-Null
    $zip = Join-Path (Resolve-Path $OutDir) "MW32011NCP-$tag.zip"
    if (Test-Path $zip) { Remove-Item $zip }
    Compress-Archive -Path (Join-Path $stage "*") -DestinationPath $zip
    if (Test-Path "$zip.sig") { Remove-Item "$zip.sig" }
    & (Join-Path $PSScriptRoot "sign_first_party_plugin.ps1") -Dll $zip
    if (-not (Test-Path "$zip.sig")) { throw "the release zip could not be signed; the in-game updater refuses unsigned releases" }
    $hash = [BitConverter]::ToString([System.Security.Cryptography.SHA256]::Create().ComputeHash([System.IO.File]::ReadAllBytes((Resolve-Path $zip)))).Replace("-", "").ToLower()
    Write-Host "$zip"
    Write-Host "sha256:$hash"
    Write-Host "Attach BOTH files to the GitHub release: $zip and $zip.sig"
} finally {
    Remove-Item -Recurse -Force $stage
}
