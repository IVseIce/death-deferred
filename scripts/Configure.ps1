[CmdletBinding()]
param(
    [ValidateSet('Debug', 'Release')]
    [string]$Configuration = 'Debug',
    [string]$VcpkgRoot = $env:VCPKG_ROOT,
    [switch]$HealthDamageProbe,
    [switch]$AvgObserver,
    [switch]$Core
)

$ErrorActionPreference = 'Stop'

$projectRoot = Split-Path -Parent $PSScriptRoot
if ([string]::IsNullOrWhiteSpace($VcpkgRoot)) {
    throw 'Set VCPKG_ROOT or pass -VcpkgRoot before configuring Death Deferred.'
}

$vcpkgExe = Join-Path $VcpkgRoot 'vcpkg.exe'
if (-not (Test-Path -LiteralPath $vcpkgExe)) {
    throw "vcpkg.exe was not found at: $vcpkgExe"
}

$vswhere = 'C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe'
if (-not (Test-Path -LiteralPath $vswhere)) {
    throw 'Visual Studio Installer (vswhere.exe) was not found.'
}

$vsRoot = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if ([string]::IsNullOrWhiteSpace($vsRoot)) {
    throw 'Visual Studio 2022 C++ Build Tools were not found.'
}

$devCmd = Join-Path $vsRoot 'Common7\Tools\VsDevCmd.bat'
if (-not (Test-Path -LiteralPath $devCmd)) {
    throw "VsDevCmd.bat was not found at: $devCmd"
}

$localAppData = Join-Path $projectRoot 'out\vcpkg_localappdata'
$vcpkgDownloads = Join-Path $projectRoot 'out\vcpkg_downloads'
$vcpkgBinaryCache = Join-Path $projectRoot 'out\vcpkg_binary_cache'
$probeDefinition = if ($HealthDamageProbe) { '-DDEATH_DEFERRED_ENABLE_HEALTH_DAMAGE_PROBE=ON' } else { '-DDEATH_DEFERRED_ENABLE_HEALTH_DAMAGE_PROBE=OFF' }
$avgObserverDefinition = if ($AvgObserver) { '-DDEATH_DEFERRED_ENABLE_AVG_OBSERVER=ON' } else { '-DDEATH_DEFERRED_ENABLE_AVG_OBSERVER=OFF' }
$coreDefinition = if ($Core) { '-DDEATH_DEFERRED_ENABLE_CORE=ON' } else { '-DDEATH_DEFERRED_ENABLE_CORE=OFF' }
$command = @(
    ('set "VCPKG_ROOT={0}"' -f $VcpkgRoot),
    ('set "LOCALAPPDATA={0}"' -f $localAppData),
    ('set "VCPKG_DOWNLOADS={0}"' -f $vcpkgDownloads),
    ('set "VCPKG_BINARY_SOURCES=clear;files,{0},readwrite"' -f $vcpkgBinaryCache),
    ('call "{0}" -arch=x64 -host_arch=x64' -f $devCmd),
    "cmake --fresh --preset ninja-multi-x64 $probeDefinition $avgObserverDefinition $coreDefinition",
    "cmake --build --preset $($Configuration.ToLowerInvariant())"
) -join ' && '

Push-Location $projectRoot
try {
    & cmd.exe /d /s /c $command
    if ($LASTEXITCODE -ne 0) {
        throw "CMake $Configuration build failed with exit code $LASTEXITCODE."
    }
}
finally {
    Pop-Location
}
