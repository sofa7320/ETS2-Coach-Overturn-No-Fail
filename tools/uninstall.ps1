# Remove the ETS2 coach overturn hook from the game's plugin folder.
# The game executable is never touched.
param(
    [string]$GamePath = ""
)
$ErrorActionPreference = "Stop"
. (Join-Path $PSScriptRoot "find_ets2.ps1")

if (Get-Process eurotrucks2 -ErrorAction SilentlyContinue) {
    throw "Euro Truck Simulator 2 is running. Close the game before uninstalling."
}

$GamePath = Find-ETS2GamePath -Explicit $GamePath
$plugins = Join-Path $GamePath "bin\win_x64\plugins"
$dll = Join-Path $plugins "ets2_coach_hook.dll"
$dllNormal = Join-Path $plugins "ets2_coach_hook_normal_overturn.dll"
$off = Join-Path $plugins "ets2_coach_hook.off"
$log = Join-Path $plugins "ets2_coach_hook.log"

$removed = $false
foreach ($p in @($dll, $dllNormal, $off)) {
    if (Test-Path $p) {
        Remove-Item $p -Force
        Write-Host "removed: $p"
        $removed = $true
    }
}
if (Test-Path $log) {
    Write-Host "hook log kept for reference: $log"
}
if (-not $removed) {
    Write-Host "nothing to remove"
}
Write-Host "The hook is now disabled; restart the game."
