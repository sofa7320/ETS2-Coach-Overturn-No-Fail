# Collect the hook log and the ETS2 game log into .\logs.
param(
    [string]$GamePath = "",
    [string]$HomeDir = "",
    [string]$OutputDirectory = ""
)
$ErrorActionPreference = "Continue"
. (Join-Path $PSScriptRoot "find_ets2.ps1")

try {
    $GamePath = Find-ETS2GamePath -Explicit $GamePath
} catch {
    Write-Host $_.Exception.Message
    exit 1
}
if (-not $OutputDirectory) {
    $OutputDirectory = Join-Path (Split-Path -Parent $PSScriptRoot) "logs"
}
New-Item -ItemType Directory -Force -Path $OutputDirectory | Out-Null
$stamp = Get-Date -Format "yyyyMMdd_HHmmss"

$hookLog = Join-Path $GamePath "bin\win_x64\plugins\ets2_coach_hook.log"
if (Test-Path $hookLog) {
    $dst = Join-Path $OutputDirectory "hook_$stamp.log"
    Copy-Item $hookLog $dst
    Write-Host "===== ets2_coach_hook.log ====="
    Get-Content $dst -Encoding utf8
} else {
    Write-Host "hook log not found: $hookLog"
}

# ETS2 may be launched with -homedir; detect it from the running process.
if (-not $HomeDir) {
    $proc = Get-CimInstance Win32_Process -Filter "Name='eurotrucks2.exe'" -ErrorAction SilentlyContinue |
        Select-Object -First 1
    if ($proc -and $proc.CommandLine -match '-homedir\s+"([^"]+)"') {
        $HomeDir = $Matches[1]
    } elseif ($proc -and $proc.CommandLine -match '-homedir\s+(\S+)') {
        $HomeDir = $Matches[1]
    }
}

$candidates = @()
if ($HomeDir) {
    $candidates += (Join-Path $HomeDir "Euro Truck Simulator 2\game.log.txt")
}
$candidates += @(
    (Join-Path $env:USERPROFILE "Documents\Euro Truck Simulator 2\game.log.txt"),
    (Join-Path $env:USERPROFILE "OneDrive\Documents\Euro Truck Simulator 2\game.log.txt")
)
foreach ($g in $candidates) {
    if (Test-Path $g) {
        $dst = Join-Path $OutputDirectory "game_$stamp.log"
        Copy-Item $g $dst -Force
        Write-Host "===== game.log plugin-related lines ====="
        Select-String -Path $dst -Pattern "coach_hook|loading '|unloaded '|SDK|plugin" -Encoding utf8 |
            ForEach-Object { $_.Line }
        Write-Host "game log copied to $dst"
        break
    }
}
