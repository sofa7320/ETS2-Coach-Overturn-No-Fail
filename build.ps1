# Build the ETS2 coach hook DLLs (version 1.0.1).
# Produces:
#   - the backward-compatible "overturn unchanged" DLL
#   - the experimental "normal overturn" DLL (adds the physics patches)
#   - matching offline-test DLLs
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
    $candidate = "D:\env\zig-x86_64-windows-0.14.1\zig.exe"
    if (Test-Path $candidate) {
        $zigCmd = Get-Item $candidate
    }
}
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
$normal = @("-DETS2_COACH_HOOK_NORMAL_OVERTURN=1")
$release = $common + @("-o", (Join-Path $out "ets2_coach_hook.dll"), $src)
$releaseNormal = $common + $normal + @("-o", (Join-Path $out "ets2_coach_hook_normal_overturn.dll"), $src)
$test = $common + @("-DETS2_HOOK_TEST=1", "-o", (Join-Path $out "ets2_coach_hook_test.dll"), $src)
$testNormal = $common + $normal + @("-DETS2_HOOK_TEST=1", "-o", (Join-Path $out "ets2_coach_hook_normal_overturn_test.dll"), $src)

Write-Host "Building release DLL (overturn unchanged, job bypass only) ..."
& $zigCmd.Source @release
if ($LASTEXITCODE -ne 0) { throw "release build failed" }

Write-Host "Building normal-overturn release DLL ..."
& $zigCmd.Source @releaseNormal
if ($LASTEXITCODE -ne 0) { throw "normal-overturn release build failed" }

Write-Host "Building test DLL ..."
& $zigCmd.Source @test
if ($LASTEXITCODE -ne 0) { throw "test build failed" }

Write-Host "Building normal-overturn test DLL ..."
& $zigCmd.Source @testNormal
if ($LASTEXITCODE -ne 0) { throw "normal-overturn test build failed" }

Copy-Item (Join-Path $out "ets2_coach_hook.dll") (Join-Path $dist "ets2_coach_hook.dll") -Force
Copy-Item (Join-Path $out "ets2_coach_hook_normal_overturn.dll") (Join-Path $dist "ets2_coach_hook_normal_overturn.dll") -Force

# Keep a deterministic checksum file next to the two release DLLs.
$sums = foreach ($name in @("ets2_coach_hook.dll", "ets2_coach_hook_normal_overturn.dll")) {
    $hash = (Get-FileHash (Join-Path $dist $name) -Algorithm SHA256).Hash.ToLowerInvariant()
    "$hash  $name"
}
Set-Content -Path (Join-Path $dist "SHA256SUMS.txt") -Value $sums -Encoding ascii

Get-ChildItem $out -Filter "*.dll" | Select-Object Name, Length, LastWriteTime | Format-Table -AutoSize
Write-Host "ready-to-use DLLs:"
Write-Host "  $(Join-Path $dist 'ets2_coach_hook.dll')                  (overturn unchanged; job bypass only)"
Write-Host "  $(Join-Path $dist 'ets2_coach_hook_normal_overturn.dll') (normal overturn + job bypass)"
