param(
    [string]$GameData = $env:KYS_GAME,
    [string]$EmsdkRoot = $env:EMSDK,
    [string]$MlccDir = $env:MLCC_DIR,
    [string]$VcpkgRoot = $env:VCPKG_ROOT,
    [string]$Fighters,
    [string]$Vfx,
    [string]$SourceArchive,
    [switch]$AllowClassicFallback,
    [switch]$CompressSoundFont,
    [switch]$PackageOnly
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$repo = Split-Path -Parent $PSScriptRoot
# Optional local defaults. A source archive needs only the flags or environment.
$defaults = @{}
if ((Test-Path -LiteralPath (Join-Path $repo '.git')) -and (Get-Command git -ErrorAction SilentlyContinue)) {
    $common = git -C $repo rev-parse --path-format=absolute --git-common-dir 2>$null
    if ($LASTEXITCODE -eq 0) {
        $config = Join-Path $common 'dragon-web.json'
        if (Test-Path -LiteralPath $config) {
            $defaults = Get-Content -Raw -LiteralPath $config | ConvertFrom-Json -AsHashtable
        }
    }
}
if (-not $EmsdkRoot) { $EmsdkRoot = $defaults['EmsdkRoot'] }
if (-not $VcpkgRoot) { $VcpkgRoot = $defaults['VcpkgRoot'] }
if (-not $GameData) {
    $GameData = Join-Path $repo 'game-data'
    if (-not (Test-Path -LiteralPath $GameData) -and $defaults['GameData']) {
        $GameData = Join-Path $repo $defaults['GameData']
    }
}
if (-not (Test-Path -LiteralPath (Join-Path $GameData 'kysmod.ini'))) {
    throw "Local game data is missing: $GameData. Provide a complete game data directory via -GameData."
}
$GameData = (Resolve-Path -LiteralPath $GameData).ProviderPath
if (-not $AllowClassicFallback -and -not (Test-Path -LiteralPath (Join-Path $GameData 'hd/pack.json') -PathType Leaf)) {
    throw "Missing $GameData/hd/pack.json. Install HD artwork or use -AllowClassicFallback."
}
Write-Host "Game data source: $GameData"

function Export-GameData {
    $options = @()
    if ($SourceArchive) { $options += @('--source-archive', $SourceArchive) }
    if ($AllowClassicFallback) { $options += '--keep-classic' }
    if ($CompressSoundFont) { $options += '--sf3' }
    $fightersDir = $Fighters
    if (-not $fightersDir -and -not (Test-Path -LiteralPath (Join-Path $GameData 'fighters/pack.json'))) {
        $candidate = Join-Path $repo 'output/fighters'
        if (Test-Path -LiteralPath (Join-Path $candidate 'pack.json')) { $fightersDir = $candidate }
    }
    if ($fightersDir) { $options += @('--fighters', (Resolve-Path -LiteralPath $fightersDir).ProviderPath) }
    $vfxDir = $Vfx
    if (-not $vfxDir -and -not (Test-Path -LiteralPath (Join-Path $GameData 'vfx/pack.json'))) {
        $candidate = Join-Path $repo 'output/vfx'
        if (Test-Path -LiteralPath (Join-Path $candidate 'pack.json')) { $vfxDir = $candidate }
        else { $vfxDir = $defaults['Vfx'] }
    }
    if ($vfxDir) { $options += @('--vfx', (Resolve-Path -LiteralPath $vfxDir).ProviderPath) }
    python -B (Join-Path $PSScriptRoot 'package_assets.py') $GameData (Join-Path $PSScriptRoot 'dist') `
        --player-zip (Join-Path $repo 'output/KYS-Dragon-assets.zip') @options
    if ($LASTEXITCODE -ne 0) { throw 'Asset packaging failed (install Python dependencies from web/requirements.txt)' }
}

if ($PackageOnly) {
    foreach ($name in @('kys-dragon.js', 'kys-dragon.wasm', 'kys-dragon-mt.js', 'kys-dragon-mt.wasm')) {
        if (-not (Test-Path -LiteralPath (Join-Path $PSScriptRoot "dist/$name"))) {
            throw "Missing dist/$name; run web/build.ps1 without -PackageOnly first."
        }
    }
    Export-GameData
    return
}

if (-not $EmsdkRoot) { throw 'Set EMSDK or pass -EmsdkRoot to the Emscripten SDK directory.' }
if (-not $VcpkgRoot) { throw 'Set VCPKG_ROOT or pass -VcpkgRoot to the vcpkg directory.' }
if (-not $MlccDir) { $MlccDir = Join-Path $repo 'mlcc' }

foreach ($required in @(
    (Join-Path $GameData 'kysmod.ini'),
    (Join-Path $EmsdkRoot 'emsdk_env.ps1'),
    (Join-Path $MlccDir 'filefunc.cpp')
    (Join-Path $VcpkgRoot 'vcpkg.exe')
)) {
    if (-not (Test-Path -LiteralPath $required)) { throw "Missing build input: $required" }
}

$env:EMSDK_QUIET = '1'
& (Join-Path $EmsdkRoot 'emsdk_env.ps1') | Out-Null
$toolchain = Join-Path $EmsdkRoot 'upstream/emscripten/cmake/Modules/Platform/Emscripten.cmake'

function Build-WebGame([bool]$Threads) {
    $suffix = if ($Threads) { '-threads' } else { '' }
    $triplet = "wasm32-emscripten$suffix"
    $build = Join-Path $repo "tmp/wasm/build-web$suffix"
    $depsInstall = Join-Path $repo "tmp/wasm/vcpkg_installed$suffix"
    $features = @()
    if ($Threads) { $features += '--x-feature=threads' }
    $oldFlags = $env:EMCC_CFLAGS
    try {
        if ($Threads) { $env:EMCC_CFLAGS = "$oldFlags -pthread".Trim() }
        & (Join-Path $VcpkgRoot 'vcpkg.exe') install --x-wait-for-lock `
            "--x-manifest-root=$PSScriptRoot" "--x-install-root=$depsInstall" `
            "--overlay-triplets=$(Join-Path $PSScriptRoot 'triplets')" `
            "--overlay-ports=$(Join-Path $PSScriptRoot 'ports')" "--triplet=$triplet" @features `
            "--x-buildtrees-root=$(Join-Path $repo 'tmp/wasm/vcpkg-buildtrees')" `
            "--x-packages-root=$(Join-Path $repo 'tmp/wasm/vcpkg-packages')"
        if ($LASTEXITCODE -ne 0) { throw 'WebAssembly dependency build failed' }
    } finally {
        $env:EMCC_CFLAGS = $oldFlags
    }
    cmake -S (Join-Path $repo 'src') -B $build -G Ninja `
        "-DCMAKE_TOOLCHAIN_FILE=$toolchain" "-DWASM_DEPS_DIR=$depsInstall/$triplet" `
        "-DMLCC_DIR=$MlccDir" "-DWASM_ICONV_DIR=$depsInstall/$triplet" `
        "-DKYS_WEB_THREADS=$Threads" -DKYS_BUILD_MCP=OFF -DCMAKE_BUILD_TYPE=Release
    if ($LASTEXITCODE -ne 0) { throw 'WebAssembly configure failed' }
    cmake --build $build --parallel 6
    if ($LASTEXITCODE -ne 0) { throw 'WebAssembly build failed' }
}

Build-WebGame $true
Build-WebGame $false
Export-GameData
