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
    [switch]$PackageOnly,
    [switch]$Development,
    [switch]$CodeOnly,
    [switch]$Brotli
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$repo = Split-Path -Parent $PSScriptRoot
if ($CodeOnly -and $PackageOnly) { throw 'Choose either -CodeOnly or -PackageOnly.' }
$engine = Join-Path $repo $(if ($Development) { 'tmp/wasm/engine-dev' } else { 'tmp/wasm/engine' })
$dist = Join-Path $PSScriptRoot $(if ($Development) { 'dist-dev' } else { 'dist' })
if ($CodeOnly -and !(Test-Path -LiteralPath "$dist/assets/manifest.json")) {
    throw 'Run the matching full web build before -CodeOnly.'
}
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
if (!$CodeOnly -and -not (Test-Path -LiteralPath (Join-Path $GameData 'kysmod.ini'))) {
    throw "Local game data is missing: $GameData. Provide a complete game data directory via -GameData."
}
if (!$CodeOnly) { $GameData = (Resolve-Path -LiteralPath $GameData).ProviderPath }
$hasResources = Test-Path -LiteralPath (Join-Path $GameData 'resource/pack.json') -PathType Leaf
if (!$CodeOnly -and !$hasResources -and !$AllowClassicFallback -and !(Test-Path -LiteralPath (Join-Path $GameData 'hd/pack.json') -PathType Leaf)) {
    throw "Missing $GameData/resource/pack.json. Install HD artwork or use -AllowClassicFallback."
}
if (!$CodeOnly) { Write-Host "Game data source: $GameData" }

function Export-GameData {
    $options = @('--engine', $engine)
    if ($Development) { $options += '--development' }
    if ($Brotli) { $options += '--brotli' }
    if ($CodeOnly) {
        python -B (Join-Path $PSScriptRoot 'package_assets.py') $GameData $dist --code-only @options
        if ($LASTEXITCODE) { throw 'Launcher packaging failed' }
        return
    }
    if (!$Development) { $options += @('--player-zip', (Join-Path $repo 'output/KYS-Dragon-assets.zip')) }
    if ($SourceArchive) { $options += @('--source-archive', $SourceArchive) }
    if ($AllowClassicFallback) { $options += '--keep-classic' }
    if ($CompressSoundFont) { $options += '--sf3' }
    $fightersDir = $Fighters
    if (!$hasResources -and !$fightersDir -and !(Test-Path -LiteralPath (Join-Path $GameData 'fighters/pack.json'))) {
        $candidate = Join-Path $repo 'output/fighters'
        if (Test-Path -LiteralPath (Join-Path $candidate 'pack.json')) { $fightersDir = $candidate }
    }
    if ($fightersDir) { $options += @('--fighters', (Resolve-Path -LiteralPath $fightersDir).ProviderPath) }
    $vfxDir = $Vfx
    if (!$hasResources -and !$vfxDir -and !(Test-Path -LiteralPath (Join-Path $GameData 'vfx/pack.json'))) {
        $candidate = Join-Path $repo 'output/vfx'
        if (Test-Path -LiteralPath (Join-Path $candidate 'pack.json')) { $vfxDir = $candidate }
        else { $vfxDir = $defaults['Vfx'] }
    }
    if ($vfxDir) { $options += @('--vfx', (Resolve-Path -LiteralPath $vfxDir).ProviderPath) }
    python -B (Join-Path $PSScriptRoot 'package_assets.py') $GameData $dist @options
    if ($LASTEXITCODE -ne 0) { throw 'Asset packaging failed (install Python dependencies from web/requirements.txt)' }
}

if ($PackageOnly) {
    foreach ($name in @('kys-dragon.js', 'kys-dragon.wasm', 'kys-dragon-mt.js', 'kys-dragon-mt.wasm')) {
        if (-not (Test-Path -LiteralPath (Join-Path $engine $name))) {
            throw "Missing $engine/$name; run web/build.ps1 without -PackageOnly first."
        }
    }
    Export-GameData
    return
}

if (-not $EmsdkRoot) { throw 'Set EMSDK or pass -EmsdkRoot to the Emscripten SDK directory.' }
if (-not $VcpkgRoot) { throw 'Set VCPKG_ROOT or pass -VcpkgRoot to the vcpkg directory.' }
if (-not $MlccDir) { $MlccDir = Join-Path $repo 'mlcc' }

foreach ($required in @(
    (Join-Path $EmsdkRoot 'emsdk_env.ps1'),
    (Join-Path $MlccDir 'filefunc.cpp')
    (Join-Path $VcpkgRoot 'vcpkg.exe')
)) {
    if (-not (Test-Path -LiteralPath $required)) { throw "Missing build input: $required" }
}

$env:EMSDK_QUIET = '1'
& (Join-Path $EmsdkRoot 'emsdk_env.ps1') | Out-Null
$toolchain = Join-Path $EmsdkRoot 'upstream/emscripten/cmake/Modules/Platform/Emscripten.cmake'

function Initialize-WebBuild([bool]$Threads, $suffix, $build) {
    $triplet = "wasm32-emscripten$suffix"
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
        "-DKYS_WEB_THREADS=$Threads" "-DKYS_WEB_DEVELOPMENT=$Development" "-DKYS_WEB_OUTPUT=$engine" `
        -DKYS_BUILD_MCP=OFF -DBUILD_TESTING=OFF -DCMAKE_BUILD_TYPE=Release
    if ($LASTEXITCODE -ne 0) { throw 'WebAssembly configure failed' }
}

function Build-WebGame([bool]$Threads) {
    $suffix = if ($Threads) { '-threads' } else { '' }
    $build = Join-Path $repo "tmp/wasm/build-web$suffix"
    if ($Development) { $build += '-dev' }
    $binary = if ($Threads) { 'kys-dragon-mt.wasm' } else { 'kys-dragon.wasm' }
    if (!$CodeOnly -or !(Test-Path -LiteralPath "$build/build.ninja") -or !(Test-Path -LiteralPath "$engine/$binary")) {
        Initialize-WebBuild $Threads $suffix $build
    }
    $oldWrapper = $env:EM_COMPILER_WRAPPER
    try {
        if ($Development -and !$oldWrapper -and (Get-Command ccache -ErrorAction SilentlyContinue)) {
            $env:EM_COMPILER_WRAPPER = 'ccache'
        }
        cmake --build $build --parallel 6
        if ($LASTEXITCODE) { throw 'WebAssembly build failed' }
    } finally {
        $env:EM_COMPILER_WRAPPER = $oldWrapper
    }
}

Build-WebGame $true
Build-WebGame $false
Export-GameData
