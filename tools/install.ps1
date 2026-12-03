# Install one ETS2 coach-hook DLL variant into the game's plugin folder.
# Only one variant may be installed at a time; both patch the same job-failure
# branch, and the normal-overturn variant additionally disables the bus/heavy
# auto-right assist.
param(
    [string]$GamePath = "",
    [switch]$Force,
    [ValidateSet("original", "normal")]
    [string]$Variant = "original"
)
$ErrorActionPreference = "Stop"
. (Join-Path $PSScriptRoot "find_ets2.ps1")

if (Get-Process eurotrucks2 -ErrorAction SilentlyContinue) {
    throw "Euro Truck Simulator 2 is running. Close the game before installing."
}

$GamePath = Find-ETS2GamePath -Explicit $GamePath
$exe = Join-Path $GamePath "bin\win_x64\eurotrucks2.exe"
$plugins = Join-Path $GamePath "bin\win_x64\plugins"
$dst = Join-Path $plugins "ets2_coach_hook.dll"
$other = Join-Path $plugins "ets2_coach_hook_normal_overturn.dll"

$srcName = if ($Variant -eq "normal") { "ets2_coach_hook_normal_overturn.dll" } else { "ets2_coach_hook.dll" }
$src = Join-Path $PSScriptRoot "..\dist\$srcName"
if (-not (Test-Path $src)) {
    $src = Join-Path $PSScriptRoot "..\build\$srcName"
}
if (-not (Test-Path $src)) {
    throw "hook DLL not found: $srcName. Build it first with build.ps1."
}

New-Item -ItemType Directory -Force -Path $plugins | Out-Null

$hash = (Get-FileHash $exe -Algorithm SHA256).Hash
$known = "055EC5343D53BD427DE54B06ECA74937F0D348DBB0C5D71862EDDDCF45E2DB66"
Write-Host "game exe: $exe"
Write-Host "sha256  : $hash"
Write-Host "variant : $Variant"
if ($hash -ne $known) {
    Write-Warning "The game executable differs from the analysed 1.62.3.3 build."
    Write-Warning "The DLL fails safe (it refuses to patch unknown layouts), but it may not work."
    if (-not $Force) {
        throw "aborting because the executable is not the analysed build (use -Force to install anyway)"
    }
}

if (Test-Path $dst) {
    $bak = "$dst.bak_$(Get-Date -Format yyyyMMdd_HHmmss)"
    Copy-Item $dst $bak
    Write-Host "existing DLL backed up to $bak"
}

# Only one copy may be loaded.  Remove the alternate filename if present so the
# game does not load two plugins with the same patches.
if (Test-Path $other) {
    Remove-Item $other -Force
    Write-Host "removed alternate variant: $other"
}

Copy-Item $src $dst -Force
Remove-Item (Join-Path $plugins "ets2_coach_hook.off") -Force -ErrorAction SilentlyContinue
Write-Host "installed: $dst"
Write-Host "sha256   : $((Get-FileHash $dst -Algorithm SHA256).Hash)"
if ($Variant -eq "normal") {
    Write-Warning "normal-overturn is experimental: it also disables the bus/heavy auto-right assist."
    Write-Warning "Test in single-player first and check ets2_coach_hook.log for physics_result: ALL_PATCHED."
}
Write-Host ""
Write-Host "Start Euro Truck Simulator 2 normally and load a profile."
Write-Host "Hook log: $(Join-Path $plugins 'ets2_coach_hook.log')"
