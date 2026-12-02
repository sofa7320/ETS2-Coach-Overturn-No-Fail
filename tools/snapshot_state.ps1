# Snapshot the ETS2 installation state (game exe identity + plugins folder).
param(
    [string]$GamePath = "",
    [string]$OutputDirectory = ""
)
$ErrorActionPreference = "Stop"
. (Join-Path $PSScriptRoot "find_ets2.ps1")

$GamePath = Find-ETS2GamePath -Explicit $GamePath
if (-not $OutputDirectory) {
    $OutputDirectory = Join-Path (Split-Path -Parent $PSScriptRoot) "snapshots"
}
New-Item -ItemType Directory -Force -Path $OutputDirectory | Out-Null

$exe = Join-Path $GamePath "bin\win_x64\eurotrucks2.exe"
$plugins = Join-Path $GamePath "bin\win_x64\plugins"
$stamp = Get-Date -Format "yyyyMMdd_HHmmss"

$report = [ordered]@{
    snapshot_time = (Get-Date).ToString("o")
    game_path = $GamePath
    exe = $exe
    exe_size = (Get-Item $exe).Length
    exe_sha256 = (Get-FileHash $exe -Algorithm SHA256).Hash
    exe_version = (Get-Item $exe).VersionInfo.FileVersion
    plugins = @()
}
Get-ChildItem $plugins -File | ForEach-Object {
    $report.plugins += [ordered]@{
        name = $_.Name
        size = $_.Length
        sha256 = (Get-FileHash $_.FullName -Algorithm SHA256).Hash
    }
}
$json = $report | ConvertTo-Json -Depth 5
$path = Join-Path $OutputDirectory "state_$stamp.json"
$json | Out-File -Encoding utf8 $path
Write-Host "snapshot written to $path"
