# Downloads par2cmdline-turbo (the PAR2 recovery data tool LycanZip ships next to lycanzip-cli.exe) and verifies it against a fixed SHA256
# (the hashes come from the asset digest of the official GitHub release). Result in third_party/par2-bin:
#   par2.exe      the official Windows x64 build
#   COPYING       its license (GPL-2.0-or-later), taken from the source archive (the zip of the build has none)
#   src/          the source archive itself: the corresponding source a release must make available (GPL)
#   VERSION.txt   what is there
param([string]$Version = "1.5.0")
$ErrorActionPreference = "Stop"
$root = Split-Path $PSScriptRoot -Parent

# version -> (file name, SHA256). To upgrade add a row here (hashes: see the asset digest at https://github.com/animetosho/par2cmdline-turbo/releases)
$pins = @{
    "1.5.0" = @{
        x64 = @{ name = "par2cmdline-turbo-1.5.0-win-x64.zip"; sha256 = "873A6F25822415F432224CC6F734407CA2732004184E002960FC68ED1E99C5D7" }
        src = @{ name = "par2cmdline-turbo-1.5.0.tar.xz";      sha256 = "035584144D3AC3B08FB5D7D4B844F60CF97404B6469F6AED7D9B9430A25BEF0E" }
    }
}
if (-not $pins.ContainsKey($Version)) { throw "There is no pinned hash for $Version, add it to `$pins in scripts\fetch-par2.ps1 first" }
$pin = $pins[$Version]

$dest = Join-Path $root "third_party\par2-bin"
$mark = Join-Path $dest "VERSION.txt"
if ((Test-Path $mark) -and (Get-Content $mark -Raw) -like "par2cmdline-turbo $Version *") { Write-Host "par2cmdline-turbo $Version already present."; return }

function Get-Verified($asset) {
    $url = "https://github.com/animetosho/par2cmdline-turbo/releases/download/v$Version/$($asset.name)"
    $tmp = Join-Path $env:TEMP $asset.name
    if (-not (Test-Path $tmp) -or (Get-FileHash $tmp -Algorithm SHA256).Hash -ne $asset.sha256) {
        Invoke-WebRequest $url -OutFile $tmp -UseBasicParsing
    }
    $hash = (Get-FileHash $tmp -Algorithm SHA256).Hash
    if ($hash -ne $asset.sha256) { throw "SHA256 does not match ($($asset.name)): $hash" }
    return $tmp
}

$sevenZip = (Get-Command 7z -ErrorAction SilentlyContinue).Source
if (-not $sevenZip) { $sevenZip = "$env:ProgramFiles\7-Zip\7z.exe" }
if (-not (Test-Path $sevenZip)) { $sevenZip = Join-Path $root "third_party\7zip-bin\7z.exe" }
if (-not (Test-Path $sevenZip)) { throw "A 7z.exe is needed to unpack the source archive (run .\scripts\fetch-7zip.ps1 -Binaries, or install 7-Zip)" }

if (Test-Path $dest) { Remove-Item $dest -Recurse -Force }   # another version: replace it
New-Item -ItemType Directory -Path (Join-Path $dest "src") | Out-Null
$zip = Get-Verified $pin.x64
$src = Get-Verified $pin.src
Expand-Archive -LiteralPath $zip -DestinationPath $dest
if (-not (Test-Path (Join-Path $dest "par2.exe"))) { throw "par2.exe is not in $($pin.x64.name)" }
Copy-Item $src (Join-Path $dest "src")

# COPYING from the source: .tar.xz -> .tar -> the one file
$work = Join-Path $env:TEMP "lycan-par2-src"
if (Test-Path $work) { Remove-Item $work -Recurse -Force }
& $sevenZip x $src "-o$work" -y | Out-Null
$tar = Get-ChildItem $work -Filter *.tar | Select-Object -First 1
if (-not $tar) { throw "Unpacking $($pin.src.name) failed" }
& $sevenZip e $tar.FullName "-o$dest" -y -r COPYING | Out-Null
Remove-Item $work -Recurse -Force
if (-not (Test-Path (Join-Path $dest "COPYING"))) { throw "COPYING is not in $($pin.src.name)" }

Set-Content $mark "par2cmdline-turbo $Version win-x64 ($($pin.x64.name), SHA256 $($pin.x64.sha256)); source $($pin.src.name), SHA256 $($pin.src.sha256)"
Write-Host "Extracted to $dest"
