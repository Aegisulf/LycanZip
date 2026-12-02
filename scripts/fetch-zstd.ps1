# Downloads official Zstandard (v1.5.7) sources and verifies against fixed SHA256.
# Only third_party/zstd/lib and LICENSE are extracted into third_party/zstd.
param(
    [string]$Version = "1.5.7"
)
$ErrorActionPreference = "Stop"
$root = Split-Path $PSScriptRoot -Parent

$pins = @{
    "1.5.7" = @{
        name = "zstd-1.5.7.tar.gz"
        sha256 = "EB33E51F49A15E023950CD7825CA74A4A2B43DB8354825AC24FC1B7EE09E6FA3"
    }
}
if (-not $pins.ContainsKey($Version)) { throw "There is no pinned hash for zstd $Version, add it to `$pins in scripts\fetch-zstd.ps1 first" }
$pin = $pins[$Version]

$dest = Join-Path $root "third_party\zstd"
$mark = Join-Path $dest "LYCAN-VERSION.txt"
if ((Test-Path $mark) -and (Get-Content $mark -Raw).Trim() -eq $Version -and (Test-Path (Join-Path $dest "lib\zstd.h"))) {
    Write-Host "Zstandard $Version source already present."
    return
}

$url = "https://github.com/facebook/zstd/releases/download/v$Version/$($pin.name)"
$tmp = Join-Path $env:TEMP $pin.name
if (-not (Test-Path $tmp) -or (Get-FileHash $tmp -Algorithm SHA256).Hash -ne $pin.sha256) {
    Invoke-WebRequest $url -OutFile $tmp -UseBasicParsing
}
$hash = (Get-FileHash $tmp -Algorithm SHA256).Hash
if ($hash -ne $pin.sha256) { throw "SHA256 does not match ($($pin.name)): $hash" }

if (Test-Path $dest) { Remove-Item $dest -Recurse -Force }
New-Item -ItemType Directory -Path $dest -Force | Out-Null

# Extract only zstd-<ver>/lib and zstd-<ver>/LICENSE with strip-components=1 using built-in tar.exe
tar -xzf $tmp -C $dest --strip-components=1 "zstd-$Version/lib" "zstd-$Version/LICENSE"
if (-not (Test-Path (Join-Path $dest "lib\zstd.h"))) { throw "Unpacking zstd failed: lib/zstd.h missing" }
Set-Content $mark $Version
Write-Host "Extracted Zstandard $Version to $dest"
