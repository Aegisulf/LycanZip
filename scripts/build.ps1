# Loads the MSVC environment and builds / tests with CMake + Ninja.
# Usage: .\scripts\build.ps1 [-Config Debug|Release] [-Test] [-Clean]
param(
    [ValidateSet("Debug", "Release")][string]$Config = "Debug",
    [switch]$Test,
    [switch]$Clean,
    [string]$BuildName = "",        # build folder name under build\ (default: the config name); lets a second build tree coexist
    [string[]]$CMakeArgs = @(),     # extra cmake configure arguments, e.g. -DLYCAN_SANITIZE=ON
    [string]$Target = ""            # build only this target
)
$ErrorActionPreference = "Stop"
$root = Split-Path $PSScriptRoot -Parent

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vsPath = & $vswhere -latest -products * -property installationPath
$vcvars = if ($vsPath) { Join-Path $vsPath "VC\Auxiliary\Build\vcvars64.bat" }
if (-not $vcvars -or -not (Test-Path $vcvars)) { throw "No Visual Studio / Build Tools with MSVC found" }

# Import the environment variables of vcvars64 into the current PowerShell
$env:Path += ";${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer"
$ErrorActionPreference = "Continue"   # the stderr noise of vcvars must not stop the script
# The default MSVC of Visual Studio 2026: the app (app\LycanZip.vcxproj) is built by MSBuild with the same one (platform toolset v145), and the Core
# library must not come from a newer compiler than the app that links it.
$envDump = cmd /c "`"$vcvars`" >nul 2>nul && set"
$ErrorActionPreference = "Stop"
$envDump | ForEach-Object {
    if ($_ -match '^([^=]+)=(.*)$') { Set-Item -Path "env:$($Matches[1])" -Value $Matches[2] }
}
$cl = Get-Command cl -ErrorAction SilentlyContinue
if (-not $cl) { throw "Loading the MSVC environment failed (cl.exe not found)" }
if ([version]$env:VCToolsVersion -lt [version]"14.52") { throw "MSVC 14.52 or later is needed (Visual Studio 2026), found $env:VCToolsVersion in $vsPath" }

$build = Join-Path $root ("build\" + $(if ($BuildName) { $BuildName } else { $Config.ToLower() }))
if ($Clean -and (Test-Path $build)) { Remove-Item $build -Recurse -Force }
# CMake keeps the compiler that the build folder was made with, but the headers come from the environment: after an update of Visual Studio start afresh
$cache = Join-Path $build "CMakeCache.txt"
$cached = if (Test-Path $cache) { Select-String $cache -Pattern '^CMAKE_CXX_COMPILER:\w+=(.+)$' }
$fresh = @(if ($cached -and $cached.Matches[0].Groups[1].Value.Replace("/", "\") -ne $cl.Source) { "--fresh" })
cmake -S $root -B $build -G Ninja "-DCMAKE_BUILD_TYPE=$Config" @fresh @CMakeArgs
if ($LASTEXITCODE) { throw "cmake configure failed" }
if ($Target) { cmake --build $build --target $Target } else { cmake --build $build }
if ($LASTEXITCODE) { throw "build failed" }
if ($Test) {
    ctest --test-dir $build --output-on-failure
    if ($LASTEXITCODE) { throw "tests failed" }
}
