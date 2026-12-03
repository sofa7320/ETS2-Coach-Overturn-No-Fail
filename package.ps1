# Package the two release DLL variants into separate zip files.
# The zip files are release assets and are ignored by git.
param(
    [string]$Version = "1.0.1"
)
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$dist = Join-Path $root "dist"

$common = @(
    (Join-Path $root "使用说明.txt"),
    (Join-Path $root "README.md"),
    (Join-Path $root "LICENSE"),
    (Join-Path $dist "SHA256SUMS.txt")
)
foreach ($p in $common) {
    if (-not (Test-Path $p)) { throw "missing packaging input: $p" }
}

$variants = @(
    @{ Name = "overturn-unchanged"; Dll = "ets2_coach_hook.dll" },
    @{ Name = "normal-overturn";    Dll = "ets2_coach_hook_normal_overturn.dll" }
)

foreach ($v in $variants) {
    $dll = Join-Path $dist $v.Dll
    if (-not (Test-Path $dll)) { throw "missing DLL: $dll" }
    $zip = Join-Path $dist ("ETS2-Coach-Hook-v{0}-{1}.zip" -f $Version, $v.Name)
    Remove-Item $zip -Force -ErrorAction SilentlyContinue
    Compress-Archive -Path (@($dll) + $common) -DestinationPath $zip -CompressionLevel Optimal
    Write-Host ("packaged: {0} ({1:N0} bytes)" -f $zip, (Get-Item $zip).Length)
}

Get-ChildItem $dist -Filter "ETS2-Coach-Hook-v*.zip" |
    Select-Object Name, Length, LastWriteTime | Format-Table -AutoSize
