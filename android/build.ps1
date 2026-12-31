[CmdletBinding()]
param(
    [string]$Sdk = $env:ANDROID_HOME,
    [string]$VcpkgRoot = $env:VCPKG_ROOT,
    [string]$GameData = $env:KYS_GAME,
    [string]$Fighters = $env:KYS_FIGHTERS,
    [string]$Vfx = $env:KYS_VFX,
    [switch]$DebugBuild
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
if (-not $Sdk) { $Sdk = $env:ANDROID_SDK_ROOT }
if (-not $Sdk) { $Sdk = "$env:LOCALAPPDATA/Android/Sdk" }
if (-not $GameData) { $GameData = "$PSScriptRoot/../game-data" }
if (-not (Test-Path "$PSScriptRoot/../mlcc/filefunc.cpp")) { throw 'Run ./bootstrap.ps1 first.' }
if (-not (Test-Path "$GameData/kysmod.ini")) { throw 'Specify a staged Dragon directory with -GameData.' }
$hasResources = Test-Path -LiteralPath (Join-Path $GameData 'resource/pack.json') -PathType Leaf
if (!$hasResources -and !(Test-Path -LiteralPath (Join-Path $GameData 'hd/pack.json') -PathType Leaf)) {
    throw "Missing $GameData/resource/pack.json. Install the HD pack before building Android."
}
if (-not (Test-Path "$VcpkgRoot/vcpkg.exe")) { throw 'Set VCPKG_ROOT or pass -VcpkgRoot.' }
$env:ANDROID_HOME = (Resolve-Path -LiteralPath $Sdk).Path
$env:ANDROID_NDK_HOME = "$env:ANDROID_HOME/ndk/30.0.14904198"
if (-not (Test-Path "$env:ANDROID_NDK_HOME/source.properties")) { throw "Missing NDK at $env:ANDROID_NDK_HOME" }
$GameData = (Resolve-Path -LiteralPath $GameData).Path

& "$VcpkgRoot/vcpkg.exe" install "--x-manifest-root=$PSScriptRoot" --triplet=arm64-android "--overlay-triplets=$PSScriptRoot/triplets"
if ($LASTEXITCODE) { throw 'Android dependencies failed' }

$variant = if ($DebugBuild) { 'Debug' } else { 'Local' }
$arguments = @('-p', $PSScriptRoot, "-PgameDir=$GameData", "assemble$variant")
foreach ($pack in @{ fighters = $Fighters; vfx = $Vfx }.GetEnumerator()) {
    $path = $pack.Value
    if (!$hasResources -and !$path -and !(Test-Path "$GameData/$($pack.Key)/pack.json")) {
        $candidate = "$PSScriptRoot/../output/$($pack.Key)"
        if (Test-Path "$candidate/pack.json") { $path = $candidate }
    }
    if ($path) { $arguments += "-P$($pack.Key)=$((Resolve-Path -LiteralPath $path).Path)" }
}
& "$PSScriptRoot/gradlew.bat" @arguments
if ($LASTEXITCODE) { throw 'Android build failed' }
$name = $variant.ToLowerInvariant()
$output = [IO.Directory]::CreateDirectory("$PSScriptRoot/../output")
Copy-Item -LiteralPath "$PSScriptRoot/app/build/outputs/apk/$name/app-$name.apk" `
    -Destination "$($output.FullName)/KYS-Dragon-arm64-$name.apk" -PassThru
