# Downloads the official BLAKE3 C sources (v1.8.9) and verifies them against a fixed SHA256.
# Source: the "blake3" crate of the BLAKE3 team on crates.io. A published crate never changes and crates.io lists its SHA256,
# and its c/ folder is the same as c/ of the 1.8.9 tag on GitHub (BLAKE3-team/BLAKE3). GitHub's own source archives are made
# on demand and their bytes are not guaranteed to stay the same, so they are not pinned.
# Only the C files that lycan_core builds and the license texts are extracted into third_party/blake3.
param(
    [string]$Version = "1.8.9"
)
$ErrorActionPreference = "Stop"
$root = Split-Path $PSScriptRoot -Parent

$pins = @{
    "1.8.9" = @{
        name = "blake3-1.8.9.crate"
        sha256 = "68FE79E887DD9B3D00FFB29973FF39DF3D99B81E6FEFBDE49636989BD56264D6"
    }
}
if (-not $pins.ContainsKey($Version)) { throw "There is no pinned hash for BLAKE3 $Version, add it to `$pins in scripts\fetch-blake3.ps1 first" }
$pin = $pins[$Version]

$dest = Join-Path $root "third_party\blake3"
$mark = Join-Path $dest "LYCAN-VERSION.txt"
if ((Test-Path $mark) -and (Get-Content $mark -Raw).Trim() -eq $Version -and (Test-Path (Join-Path $dest "c\blake3.h"))) {
    Write-Host "BLAKE3 $Version source already present."
    return
}

$url = "https://static.crates.io/crates/blake3/$($pin.name)"
$tmp = Join-Path $env:TEMP $pin.name
if (-not (Test-Path $tmp) -or (Get-FileHash $tmp -Algorithm SHA256).Hash -ne $pin.sha256) {
    Invoke-WebRequest $url -OutFile $tmp -UseBasicParsing
}
$hash = (Get-FileHash $tmp -Algorithm SHA256).Hash
if ($hash -ne $pin.sha256) { throw "SHA256 does not match ($($pin.name)): $hash" }

if (Test-Path $dest) { Remove-Item $dest -Recurse -Force }
New-Item -ItemType Directory -Path $dest -Force | Out-Null

# A .crate is a .tar.gz; take only what is built (the C intrinsics files, no assembly) and the licenses, with the built-in tar.exe
$files = "c/blake3.h", "c/blake3_impl.h", "c/blake3.c", "c/blake3_dispatch.c", "c/blake3_portable.c",
         "c/blake3_sse2.c", "c/blake3_sse41.c", "c/blake3_avx2.c", "c/blake3_avx512.c",
         "LICENSE_A2", "LICENSE_A2LLVM", "LICENSE_CC0"
$members = $files | ForEach-Object { "blake3-$Version/$_" }
tar -xzf $tmp -C $dest --strip-components=1 @members
if ($LASTEXITCODE -ne 0) { throw "Unpacking BLAKE3 failed (tar exit code $LASTEXITCODE)" }
foreach ($f in $files) {
    if (-not (Test-Path (Join-Path $dest $f))) { throw "Unpacking BLAKE3 failed: $f missing" }
}
Set-Content $mark $Version
Write-Host "Extracted BLAKE3 $Version to $dest"
