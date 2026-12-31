[CmdletBinding()]
param(
    [ValidateSet('Debug','Release','RelWithDebInfo')][string]$Config = 'Release',
    [switch]$Headless,
    [switch]$IntegrationTests,
    [string]$VcpkgRoot = $env:VCPKG_ROOT,
    [string]$MlccDir = $env:MLCC_DIR,
    [string]$BuildDir,
    [int]$Jobs = 6,
    [switch]$ConfigureOnly
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
if (-not $BuildDir) {
    $suffix = if ($Headless) { '-headless' } else { '' }
    $BuildDir = Join-Path $PSScriptRoot "build/$Config$suffix"
}
$BuildDir = [IO.Path]::GetFullPath($BuildDir, (Get-Location).Path)
if (-not $MlccDir) { $MlccDir = Join-Path $PSScriptRoot 'mlcc' }
if (-not (Test-Path -LiteralPath "$MlccDir/filefunc.cpp")) {
    throw 'Missing mlcc. Run ./bootstrap.ps1 or pass -MlccDir.'
}
$MlccDir = (Resolve-Path -LiteralPath $MlccDir).Path
if ($IsWindows -and -not (Get-Command cl.exe -ErrorAction SilentlyContinue)) {
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio/Installer/vswhere.exe'
    $vs = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (-not $vs) { throw 'Install Visual Studio with the x64 C++ toolset.' }
    & "$vs/Common7/Tools/Launch-VsDevShell.ps1" -Arch amd64 -HostArch amd64 -SkipAutomaticLocation | Out-Null
}
$gui = if ($Headless) { 'OFF' } else { 'ON' }
$integration = if ($IntegrationTests) { 'ON' } else { 'OFF' }
$arguments = @('-S', "$PSScriptRoot/src", '-B', $BuildDir, '-G', 'Ninja',
    "-DCMAKE_BUILD_TYPE=$Config", "-DMLCC_DIR=$MlccDir", "-DKYS_BUILD_GUI=$gui",
    '-DKYS_BUILD_MCP=ON', '-DBUILD_TESTING=ON', "-DKYS_INTEGRATION_TESTS=$integration")
if ($VcpkgRoot) {
    $toolchain = (Resolve-Path -LiteralPath "$VcpkgRoot/scripts/buildsystems/vcpkg.cmake").Path
    $arguments += "-DCMAKE_TOOLCHAIN_FILE=$toolchain"
}
if ($IsWindows) {
    $arguments += @('-DCMAKE_CXX_COMPILER=cl', '-DVCPKG_TARGET_TRIPLET=x64-windows')
}
cmake @arguments
if ($LASTEXITCODE) { throw 'Native configure failed' }
if ($ConfigureOnly) { return }
cmake --build $BuildDir --parallel $Jobs
if ($LASTEXITCODE) { throw 'Native build failed' }
