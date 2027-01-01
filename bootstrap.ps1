[CmdletBinding()]
param(
    [string]$GameData,
    [string]$ContentDir = (Join-Path $PSScriptRoot 'game-data'),
    [string]$MlccDir = (Join-Path $PSScriptRoot 'mlcc')
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest
git -C $PSScriptRoot submodule update --init --recursive -- kys-map-effects
if ($LASTEXITCODE) { throw 'Could not initialize kys-map-effects' }
$revision = '4e1975c8a8ca4b270c14ca3b7eb250ecb4d87521'
if (-not (Test-Path -LiteralPath $MlccDir)) {
    git clone --no-checkout https://github.com/scarsty/mlcc.git $MlccDir
    if ($LASTEXITCODE) { throw 'Could not fetch mlcc' }
    git -C $MlccDir checkout --detach $revision
    if ($LASTEXITCODE) { throw 'Could not check out mlcc' }
}
if (-not (Test-Path -LiteralPath "$MlccDir/filefunc.cpp")) { throw "Invalid mlcc directory $MlccDir" }
$actual = git -C $MlccDir rev-parse HEAD
if ($actual -ne $revision) { Write-Warning "Existing mlcc is at $actual. Tested revision is $revision." }
if ($GameData) {
    python -B "$PSScriptRoot/tools/stage_game.py" $GameData $ContentDir
    if ($LASTEXITCODE) { throw 'Could not stage game data' }
}
