# Build the ETS2 coach overturn hook DLL.
# Requires Zig 0.14.x (https://ziglang.org/download/).
param(
    [string]$Zig = "zig"
)
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$src = Join-Path $root "src\ets2_coach_hook\hook.c"
$out = Join-Path $root "build"
$dist = Join-Path $root "dist"

$zigCmd = Get-Command $Zig -ErrorAction SilentlyContinue
if (-not $zigCmd) {
    throw "zig not found: $Zig. Install Zig 0.14.x or pass -Zig '<path to zig.exe>'."
}

New-Item -ItemType Directory -Force -Path $out, $dist | Out-Null

$common = @(
    "cc",
    "-target", "x86_64-windows-gnu",
    "-shared",
    "-O2",
    "-Wall", "-Wextra"
)
$release = $common + @("-o", (Join-Path $out "ets2_coach_hook.dll"), $src)
$test    = $common + @("-DETS2_HOOK_TEST=1", "-o", (Join-Path $out "ets2_coach_hook_test.dll"), $src)

Write-Host "Building release DLL ..."
& $zigCmd.Source @release
if ($LASTEXITCODE -ne 0) { throw "release build failed" }

Write-Host "Building test DLL ..."
& $zigCmd.Source @test
if ($LASTEXITCODE -ne 0) { throw "test build failed" }

Copy-Item (Join-Path $out "ets2_coach_hook.dll") (Join-Path $dist "ets2_coach_hook.dll") -Force

Get-ChildItem $out -Filter "*.dll" | Select-Object Name, Length, LastWriteTime | Format-Table -AutoSize
Write-Host "ready-to-use DLL: $(Join-Path $dist 'ets2_coach_hook.dll')"
