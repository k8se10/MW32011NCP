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
#          -Ncp "v0.0.7-x64.." -Game sp|mp|both [-Revision 1] [-Content folder -ContentTo "example"] [-Exclude "cache","notes*"]
#          [-Until "2027-01-05T12:00:00Z"] [-OutDir folder]
#          [-AskAgainHours 24] [-Leaves "plugins\example\save.txt"] [-OfferEmotes]
# -Game: sp is Campaign, Spec Ops and Survival. It is offered in that game only, and the other one never loads it.
# -Until is when it expires: from then on it is not offered, and the game deletes it from the disk, with all its files, at its
# next start. -Leaves names files the add-on writes by itself, so that they go with it. -OfferEmotes: whoever takes it is
# asked whether they want the emote packs they do not have yet, too (NCP v0.0.8 on; older versions ignore it).
#
# Fix plugins (emergencies only, LTS_POLICY.md "Fix plugins"): -Fix 1 instead of -Id makes FP1. -Ncp must name the last
# version it is for, and re_notes\fix_plugins\FP1.md must exist with every test ticked (copy TEMPLATE.md). There is no
# second revision of a fix: a corrected one gets the next number.
#   powershell -NoProfile -File tools\package_addon.ps1 -Fix 1 -Name "Crash at ..." -About "One line." -Dll path\fix.dll -Ncp "v0.0.7-x64" -Game sp
# To take an add-on back: remove its entry and add { "id": "fp1", "upTo": 1 } to "remove" in addons.json.
# -Exclude names are matched against the first part of each path inside -Content. .ini, .log and .pdb files are always
# left out: an install never writes a player's settings.

param(
    [string]$Id = "",
    [int]$Fix = 0,
    [Parameter(Mandatory)][string]$Name,
    [Parameter(Mandatory)][string]$About,
    [Parameter(Mandatory)][string]$Dll,
    [Parameter(Mandatory)][string[]]$Ncp,
    [int]$Revision = 1,
    [string]$Content = "",
    [string]$ContentTo = "",
    [string[]]$Exclude = @(),
    [Parameter(Mandatory)][ValidateSet("sp", "mp", "both")][string]$Game,
    [string]$Until = "",
    [int]$AskAgainHours = 0,
    [switch]$OfferEmotes,
    [string[]]$Leaves = @(),
    [string]$FixNotes = "",
    [string]$OutDir = ""
)
$ErrorActionPreference = "Stop"
# Not as defaults above: Windows PowerShell has no $PSScriptRoot yet at that point.
if (-not $OutDir) { $OutDir = Join-Path $PSScriptRoot "..\release_out" }
if (-not $FixNotes) { $FixNotes = Join-Path $PSScriptRoot "..\re_notes\fix_plugins" }
if ($Fix) {
    if ($Id -or $Revision -ne 1) { throw "a fix has a number and nothing else: no -Id, no -Revision (a corrected fix gets the next number)" }
    $Id = "fp$Fix"
    foreach ($r in $Ncp) { if ($r -match '\.\.$') { throw "'$r' has no end: a fix names the last version it is for, because the next release has it built in" } }
    $notes = Join-Path $FixNotes "FP$Fix.md"
    if (-not (Test-Path $notes)) { throw "$notes is missing: copy TEMPLATE.md, and test the fix before it is packaged" }
    $text = Get-Content $notes -Raw
    $open = @([regex]::Matches($text, '(?m)^\s*- \[ \].*$') | ForEach-Object { $_.Value.Trim() })
    $done = [regex]::Matches($text, '(?mi)^\s*- \[x\]').Count
    if ($open.Count) { throw "FP$Fix has not passed all its tests:`n$($open -join "`n")" }
    if ($done -lt 12) { throw "FP$Fix.md lists only $done passed tests: TEMPLATE.md has more than that, do not remove any" }
} elseif ($Id -match '^fp[0-9]+$') { throw "fp and a number is for fixes: use -Fix" }
foreach ($f in $Leaves) { if ($f -notmatch '^plugins\\[^:*?/]+$' -or $f -match '\.\.' -or $f -match '^plugins\\mw32011') { throw "-Leaves '$f': a file below plugins\, with backslashes" } }
if ($AskAgainHours -lt 0 -or $AskAgainHours -gt 8760) { throw "-AskAgainHours is 1 to 8760" }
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
            if ($f.Name -eq 'level.recipe') { # levels NCP builds from it go with the add-on, too (tools\level_builder)
                if (-not (Test-Path (Join-Path $f.DirectoryName 'recipe.py'))) { throw "level.recipe without recipe.py beside it" }
                if ((Get-Content $f.FullName -Raw) -notmatch '(?m)^levels=((?:so_)?ncp[a-z0-9_]*(?:;(?:so_)?ncp[a-z0-9_]*)*)\s*$') { throw "level.recipe: levels=<names beginning with ncp or so_ncp, divided by ;>" }
                $built = $Matches[1].Split(';')
                $Leaves += @($built | ForEach-Object { "plugins\levels\$_.ff" }) + "plugins\levels\$($built[0]).built"
            }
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
    $entry.game = $Game
    if ($Until) { $entry.until = [DateTimeOffset]::Parse($Until, [cultureinfo]::InvariantCulture, [System.Globalization.DateTimeStyles]::AssumeUniversal).ToUnixTimeSeconds() }
    if ($Fix) { $entry.kind = "fix" }
    if ($AskAgainHours) { $entry.askAgainHours = $AskAgainHours }
    if ($OfferEmotes) { $entry.emotes = $true }
    if ($Leaves) { $entry.leaves = @($Leaves) }
    $json = $entry | ConvertTo-Json
    [System.IO.File]::WriteAllText((Join-Path (Resolve-Path $OutDir) "$tag.json"), $json)

    $size = (Get-Item $zip).Length
    if ($size -gt 1536MB) { throw "the zip is $([int]($size/1MB)) MB; the game takes at most 1536 MB" }
    Write-Host "`nIn the zip ($([math]::Round($size/1MB, 1)) MB):"
    Get-ChildItem $stage -Recurse -File | ForEach-Object { Write-Host ("  {0,12:N0}  {1}" -f $_.Length, $_.FullName.Substring($stage.Length + 1)) }
    Write-Host "`n1. gh release create $tag `"$zip`" `"$zip.sig`" --title `"$Name`" --notes `"$About`" --latest=false"
    Write-Host "2. add this to `"addons`" in addons.json on main:`n$json"
} finally {
    Remove-Item -Recurse -Force $stage
}
