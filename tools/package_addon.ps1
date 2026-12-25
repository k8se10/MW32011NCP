# Packages and signs an add-on: a plugin of ours released on its own schedule, between NCP releases (2026-12-25).
# The in-game updater offers it to players (loader/src/update_checker.cpp, "Signed add-ons").
#
#   <OutDir>\addon-<id>-r<revision>.zip       plugins\<id>.dll, plugins\<id>.dll.sig, plugins\<ContentTo>\...
#   <OutDir>\addon-<id>-r<revision>.zip.sig   signature of the zip
#   <OutDir>\addon-<id>-r<revision>.json      the entry for addons.json
#
# Both signatures are made here, on the maintainer's PC, with the first-party key (security/signing/README.md). The key
# never goes to GitHub, so a changed file on GitHub is refused by the game. Sign only what may run on every player's PC.
#
# Release: 1. create the GitHub release and attach the zip and its .sig (the command is printed)
#          2. add the entry to addons.json on main. That is the moment players are offered it; removing it takes it back.
#
# Usage: powershell -NoProfile -File tools\package_addon.ps1 -Id example -Name "Example" -About "One line." -Dll path\example.dll
#          -Ncp "v0.0.7-x64.." [-Revision 1] [-Content folder -ContentTo "example"] [-Exclude "cache","notes*"]
#          [-Game sp|mp] [-Until "2027-01-05T12:00:00Z"] [-OutDir folder]
# -Exclude names are matched against the first part of each path inside -Content. .ini, .log and .pdb files are always
# left out: an install never writes a player's settings.

param(
    [Parameter(Mandatory)][string]$Id,
    [Parameter(Mandatory)][string]$Name,
    [Parameter(Mandatory)][string]$About,
    [Parameter(Mandatory)][string]$Dll,
    [Parameter(Mandatory)][string[]]$Ncp,
    [int]$Revision = 1,
    [string]$Content = "",
    [string]$ContentTo = "",
    [string[]]$Exclude = @(),
    [ValidateSet("", "sp", "mp")][string]$Game = "",
    [string]$Until = "",
    [string]$OutDir = (Join-Path $PSScriptRoot "..\release_out")
)
$ErrorActionPreference = "Stop"
if ($Id -cnotmatch '^[a-z0-9_]{1,40}$' -or $Id -match '^mw32011n[cs]p') { throw "-Id must be a-z, 0-9 and _, and not one of the mod's own parts" }
if ($Name.Length -gt 60 -or $About.Length -gt 240 -or "$Name$About" -match '[^ -~]') { throw "-Name (60) and -About (240) must be short, plain ASCII: the game shows them in a notice" }
if ($Revision -lt 1) { throw "-Revision starts at 1" }
foreach ($r in $Ncp) { if ($r -notmatch '^(v?\d+\.\d+\.\d+(-x64)?)?(\.\.)?(v?\d+\.\d+\.\d+(-x64)?)?$' -or $r -in "", "..") { throw "bad -Ncp range '$r' (want 'vA..vB', 'vA..', '..vB' or 'vA')" } }
if ([bool]$Content -ne [bool]$ContentTo) { throw "-Content and -ContentTo go together" }
if ($ContentTo -match '^[\\/]|\.\.|:') { throw "-ContentTo is a folder inside plugins\" }
$tag = "addon-$Id-r$Revision"
$sign = Join-Path $PSScriptRoot "sign_first_party_plugin.ps1"

$stage = Join-Path ([System.IO.Path]::GetTempPath()) ("ncp_addon_" + [guid]::NewGuid().ToString("N"))
$plugins = Join-Path $stage "plugins"
New-Item -ItemType Directory -Force $plugins | Out-Null
try {
    $dllTo = Join-Path $plugins "$Id.dll"
    Copy-Item $Dll $dllTo
    & $sign -Dll $dllTo
    if (-not (Test-Path "$dllTo.sig")) { throw "the plugin could not be signed (no key on this PC); the game would not load it" }
    if ($Content) {
        $root = (Resolve-Path $Content).Path.TrimEnd('\')
        foreach ($f in Get-ChildItem $root -Recurse -File -Force) {
            $rel = $f.FullName.Substring($root.Length + 1)
            $first = $rel.Split('\')[0]
            if ($f.Extension -in ".ini", ".log", ".pdb" -or ($Exclude | Where-Object { $first -like $_ })) { continue }
            $to = Join-Path (Join-Path $plugins $ContentTo) $rel
            New-Item -ItemType Directory -Force (Split-Path $to) | Out-Null
            Copy-Item $f.FullName $to
        }
    }
    New-Item -ItemType Directory -Force $OutDir | Out-Null
    $zip = Join-Path (Resolve-Path $OutDir) "$tag.zip"
    Remove-Item $zip, "$zip.sig" -ErrorAction SilentlyContinue
    & "$env:SystemRoot\System32\tar.exe" -a -c -f $zip -C $stage plugins
    if ($LASTEXITCODE -ne 0) { throw "tar.exe could not write $zip" }
    & $sign -Dll $zip
    if (-not (Test-Path "$zip.sig")) { throw "the zip could not be signed; the game refuses unsigned packages" }

    $entry = [ordered]@{ id = $Id; name = $Name; about = $About; tag = $tag; revision = $Revision; ncp = @($Ncp) }
    if ($Game) { $entry.game = $Game }
    if ($Until) { $entry.until = [DateTimeOffset]::Parse($Until, [cultureinfo]::InvariantCulture, [System.Globalization.DateTimeStyles]::AssumeUniversal).ToUnixTimeSeconds() }
    $json = $entry | ConvertTo-Json
    [System.IO.File]::WriteAllText((Join-Path (Resolve-Path $OutDir) "$tag.json"), $json)

    $size = (Get-Item $zip).Length
    if ($size -gt 512MB) { throw "the zip is $([int]($size/1MB)) MB; the game takes at most 512 MB" }
    Write-Host "`nIn the zip ($([math]::Round($size/1MB, 1)) MB):"
    Get-ChildItem $stage -Recurse -File | ForEach-Object { Write-Host ("  {0,12:N0}  {1}" -f $_.Length, $_.FullName.Substring($stage.Length + 1)) }
    Write-Host "`n1. gh release create $tag `"$zip`" `"$zip.sig`" --title `"$Name`" --notes `"$About`" --latest=false"
    Write-Host "2. add this to `"addons`" in addons.json on main:`n$json"
} finally {
    Remove-Item -Recurse -Force $stage
}
