# Builds Release and the installer: dist\DevDiskCleaner-<version>-setup.exe
#   .\installer\build_installer.ps1            -> build, then the installer
#   .\installer\build_installer.ps1 -NoBuild   -> only the installer, from the existing Release build
# Needs Inno Setup 6.3 or newer (it is not installed by this script: winget install JRSoftware.InnoSetup).
param([switch]$NoBuild)
$ErrorActionPreference = 'Stop'

$root = Split-Path $PSScriptRoot -Parent

# The version is written once, in CMakeLists.txt: project(DevDiskCleaner VERSION x.y.z ...).
$cmakeText = Get-Content (Join-Path $root 'CMakeLists.txt') -Raw
if ($cmakeText -notmatch 'project\(\s*DevDiskCleaner\s+VERSION\s+([0-9.]+)') { throw 'No VERSION in project() of CMakeLists.txt' }
$version = $Matches[1]

# Inno Setup compiler: from its uninstall entry, else the usual folders.
$iscc = $null
foreach ($key in 'HKLM:\SOFTWARE\WOW6432Node\Microsoft\Windows\CurrentVersion\Uninstall\Inno Setup 6_is1',
                 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\Inno Setup 6_is1',
                 'HKCU:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\Inno Setup 6_is1') {
    $loc = (Get-ItemProperty $key -ErrorAction SilentlyContinue).InstallLocation
    if ($loc -and (Test-Path (Join-Path $loc 'ISCC.exe'))) { $iscc = Join-Path $loc 'ISCC.exe'; break }
}
if (-not $iscc) {
    $iscc = @("${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe", "$env:ProgramFiles\Inno Setup 6\ISCC.exe",
              "$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe") | Where-Object { Test-Path $_ } | Select-Object -First 1
}
if (-not $iscc) { throw 'Inno Setup 6 not found. Install it (winget install JRSoftware.InnoSetup) and run again.' }

if (-not $NoBuild) {
    & (Join-Path $root 'build.ps1') -Config Release
    if ($LASTEXITCODE) { throw "Build failed ($LASTEXITCODE)" }
}

$buildDir = Join-Path $root 'build\gui\Release'
foreach ($f in 'DevDiskCleaner.exe', 'DevDiskCleanerCli.exe', 'rules.json') {
    if (-not (Test-Path (Join-Path $buildDir $f))) { throw "Missing $buildDir\${f}: build Release first" }
}

& $iscc /Q"/DAppVersion=$version" "/DBuildDir=$buildDir" (Join-Path $PSScriptRoot 'DevDiskCleaner.iss')
if ($LASTEXITCODE) { throw "Inno Setup failed ($LASTEXITCODE)" }
$setup = Join-Path $root "dist\DevDiskCleaner-$version-setup.exe"
Write-Host "Installer: $setup ($([Math]::Round((Get-Item $setup).Length / 1MB, 2)) MB)"
