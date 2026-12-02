# Locate the Euro Truck Simulator 2 installation from Steam's configuration.
# Dot-source this file, then call Find-ETS2GamePath.

function Find-ETS2GamePath {
    param(
        [string]$Explicit = ""
    )

    if ($Explicit) {
        if (-not (Test-Path $Explicit)) {
            throw "path does not exist: $Explicit"
        }
        $candidate = (Resolve-Path $Explicit).Path
        if (Test-Path (Join-Path $candidate "bin\win_x64\eurotrucks2.exe")) {
            return $candidate
        }
        throw "not a Euro Truck Simulator 2 installation: $candidate"
    }

    $candidates = New-Object System.Collections.Generic.List[string]
    $steam = $null
    try {
        $steam = (Get-ItemProperty "HKCU:\Software\Valve\Steam" -ErrorAction Stop).SteamPath
    } catch {}
    if (-not $steam) {
        try {
            $steam = (Get-ItemProperty "HKLM:\SOFTWARE\WOW6432Node\Valve\Steam" -ErrorAction Stop).InstallPath
        } catch {}
    }

    if ($steam) {
        $steam = $steam -replace '/', '\'
        $candidates.Add((Join-Path $steam "steamapps\common\Euro Truck Simulator 2"))
        $vdf = Join-Path $steam "steamapps\libraryfolders.vdf"
        if (Test-Path $vdf) {
            $text = Get-Content $vdf -Raw
            foreach ($m in [regex]::Matches($text, '"path"\s+"([^"]+)"')) {
                $lib = $m.Groups[1].Value -replace '\\\\', '\'
                $candidates.Add((Join-Path $lib "steamapps\common\Euro Truck Simulator 2"))
            }
        }
    }

    $candidates.Add("C:\Program Files (x86)\Steam\steamapps\common\Euro Truck Simulator 2")
    $candidates.Add("C:\Program Files\Steam\steamapps\common\Euro Truck Simulator 2")

    foreach ($c in $candidates) {
        if (Test-Path (Join-Path $c "bin\win_x64\eurotrucks2.exe")) {
            return (Resolve-Path $c).Path
        }
    }
    throw "Euro Truck Simulator 2 not found. Pass -GamePath '<your game directory>'."
}
