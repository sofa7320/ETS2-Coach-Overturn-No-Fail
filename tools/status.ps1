# Show the current hook installation status at a glance.
param(
    [string]$GamePath = ""
)
$ErrorActionPreference = "Continue"
. (Join-Path $PSScriptRoot "find_ets2.ps1")

try {
    $GamePath = Find-ETS2GamePath -Explicit $GamePath
} catch {
    Write-Host $_.Exception.Message
    exit 1
}

$exe = Join-Path $GamePath "bin\win_x64\eurotrucks2.exe"
$plugins = Join-Path $GamePath "bin\win_x64\plugins"
$dll = Join-Path $plugins "ets2_coach_hook.dll"
$dllNormal = Join-Path $plugins "ets2_coach_hook_normal_overturn.dll"
$log = Join-Path $plugins "ets2_coach_hook.log"
$off = Join-Path $plugins "ets2_coach_hook.off"

Write-Host "== game =="
Write-Host ("path   : {0}" -f $GamePath)
Write-Host ("version: {0}" -f (Get-Item $exe).VersionInfo.FileVersion)
Write-Host ("sha256 : {0}" -f (Get-FileHash $exe -Algorithm SHA256).Hash)
$proc = Get-Process eurotrucks2 -ErrorAction SilentlyContinue
Write-Host ("running: {0}" -f ($(if ($proc) { "yes (pid $($proc.Id))" } else { "no" })))

Write-Host "`n== hook =="
if (Test-Path $dll) {
    Write-Host ("dll    : {0}" -f $dll)
    Write-Host ("sha256 : {0}" -f (Get-FileHash $dll -Algorithm SHA256).Hash)
} elseif (Test-Path $dllNormal) {
    Write-Host ("dll    : {0}" -f $dllNormal)
    Write-Host ("sha256 : {0}" -f (Get-FileHash $dllNormal -Algorithm SHA256).Hash)
} else {
    Write-Host "hook DLL is NOT installed"
}
if ((Test-Path $dll) -and (Test-Path $dllNormal)) {
    Write-Host "WARNING: both variants are present; only one should be installed"
}
if (Test-Path $off) { Write-Host "kill switch: PRESENT (hook disabled on next launch)" }
if (Test-Path $log) {
    Write-Host "`n== last hook log lines =="
    Get-Content $log -Tail 16 -Encoding utf8
} else {
    Write-Host "hook log not found (game may not have loaded a profile yet)"
}
