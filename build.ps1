# Configure and build DevDiskCleaner with the newest Visual Studio that has MFC.
#   .\build.ps1              -> Release
#   .\build.ps1 -Config Debug
param([ValidateSet('Debug', 'Release')][string]$Config = 'Release')
$ErrorActionPreference = 'Stop'

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.ATLMFC -format json | ConvertFrom-Json
if (-not $vs) { throw 'No Visual Studio with the C++ MFC component found.' }
$major = [int]($vs.installationVersion.Split('.')[0])
$years = @{ 16 = '2019'; 17 = '2022'; 18 = '2026' }
$generator = "Visual Studio $major $($years[$major])"

# CMake that ships with this Visual Studio (the one on PATH may be too old for it).
$cmake = Join-Path $vs.installationPath 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
if (-not (Test-Path $cmake)) { $cmake = 'cmake' }

$root = $PSScriptRoot
$build = Join-Path $root 'build'
& $cmake -S $root -B $build -G $generator -A x64
if ($LASTEXITCODE) { exit $LASTEXITCODE }
& $cmake --build $build --config $Config --parallel
exit $LASTEXITCODE
